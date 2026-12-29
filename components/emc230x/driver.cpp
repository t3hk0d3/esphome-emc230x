#include "driver.h"

namespace esphome::emc230x {

UpdateResult Driver::run_update(uint32_t now_ms) {
  if (this->paused_)
    return UpdateResult::PAUSED;
  if (!this->attempted_) {
    this->attempted_ = true;
    this->last_ok_ms_ = now_ms;
  }
  // Every access restarts the chip's watchdog, so a chip that does not take orders must be left alone for it to expire.
  // Times are compared as unsigned differences, which survive the wrap of the clock.
  if (this->lost_ && this->last_attempt_failed_ && now_ms - this->last_attempt_ms_ < RETRY_PAUSE_MS)
    return UpdateResult::WAITING;

  this->last_attempt_ms_ = now_ms;
  this->last_result_was_ok_ = false;
  this->clear_readings_();
  const bool start = this->start_is_due_;
  this->last_attempt_failed_ = !(start ? this->start_sequence_(now_ms) : this->normal_update_(now_ms));
  this->start_is_due_ = this->last_attempt_failed_;

  if (this->last_attempt_failed_) {
    this->clear_readings_();
    if (now_ms - this->last_ok_ms_ >= LOST_AFTER_MS && !this->lost_) {
      this->lost_ = true;
      // Probably the YAML does not fit the board. This reads other chips, but the pause that follows is long enough for
      // the watchdog of each of them.
      if (!this->seen_ && this->settings_.model != Model::AUTO)
        this->search_report_ = find_chips(this->bus_, this->settings_.other_addresses);
    }
    return UpdateResult::FAILED;
  }
  if (start)
    return UpdateResult::STARTED;  // not yet a sign of a healthy chip: it may be resetting again and again
  this->last_ok_ms_ = now_ms;
  this->last_result_was_ok_ = true;
  this->lost_ = false;
  return UpdateResult::OK;
}

bool Driver::set_duty(uint8_t channel, uint8_t duty) {
  if (!this->is_in_use_(channel))
    return false;
  this->channels_[channel - 1].wants_target = false;
  this->channels_[channel - 1].duty = duty;
  return true;
}

TargetResult Driver::set_target_rpm(uint8_t channel, float rpm) {
  if (!this->is_in_use_(channel))
    return TargetResult::REFUSED;
  const TargetResult result = target_from_rpm(rpm, this->settings_.tach_edges, this->settings_.tach_multiplier).result;
  if (result == TargetResult::FULL_SPEED)
    this->set_duty(channel, DUTY_FULL);
  if (result == TargetResult::ACCEPTED) {
    this->channels_[channel - 1].wants_target = true;
    this->channels_[channel - 1].target_rpm = rpm;
  }
  return result;
}

bool Driver::is_rpm_controlled(uint8_t channel) const {
  return this->last_result_was_ok_ && this->is_in_use_(channel) && this->channels_[channel - 1].held_count != 0;
}

bool Driver::set_tach_edges(uint8_t edges) {
  if (!is_valid_edge_count(edges))
    return false;
  if (edges != this->settings_.tach_edges) {
    this->settings_.tach_edges = edges;
    this->start_is_due_ = true;
  }
  return true;
}

void Driver::set_watchdog(bool enabled) {
  if (enabled != this->settings_.watchdog) {
    this->settings_.watchdog = enabled;
    this->start_is_due_ = true;
  }
}

void Driver::set_paused(bool paused) {
  this->paused_ = paused;
  if (paused) {
    this->last_result_was_ok_ = false;
    this->clear_readings_();
  }
}

RpmReading Driver::get_rpm(uint8_t channel) const {
  return this->is_in_use_(channel) ? this->channels_[channel - 1].rpm : RpmReading{};
}

bool Driver::is_stalled(uint8_t channel) const {
  return this->is_in_use_(channel) && (this->stalled_ & (1 << (channel - 1)));
}

bool Driver::take_watchdog_expired() {
  const bool expired = this->watchdog_expired_;
  this->watchdog_expired_ = false;
  return expired;
}

std::optional<SearchReport> Driver::take_search_report() {
  std::optional<SearchReport> report;
  report.swap(this->search_report_);
  return report;
}

uint8_t Driver::take_lost_tach_signals() {
  const uint8_t channels = this->lost_tach_signals_;
  this->lost_tach_signals_ = 0;
  return channels;
}

uint8_t Driver::get_missing_channels() const {
  return this->settings_.channels_in_use & ~channels_mask(this->channel_count_());
}

bool Driver::is_in_use_(uint8_t channel) const {
  return channel >= 1 && channel <= MAX_CHANNELS && (this->settings_.channels_in_use & (1 << (channel - 1)));
}

void Driver::clear_readings_() {
  for (Channel &channel : this->channels_)
    channel.rpm = {};
  this->stalled_ = 0;
}

uint8_t Driver::configuration_() const {
  return CONFIGURATION_NO_BUS_TIMEOUT | (this->settings_.watchdog ? CONFIGURATION_WATCHDOG : 0);
}

uint8_t Driver::configuration_1_(bool rpm_mode) const {
  return rpm_mode ? config1_rpm_mode_value(this->settings_.tach_edges, this->settings_.tach_multiplier)
                  : config1_value(this->settings_.tach_edges, this->settings_.tach_multiplier);
}

uint8_t Driver::configuration_2_(bool ramp) const {
  return CONFIGURATION_2_BASE | (this->settings_.noise_filter ? CONFIGURATION_2_NOISE_FILTER : 0) |
         (ramp ? CONFIGURATION_2_RAMP : 0);
}

uint8_t Driver::max_step_() const {
  return this->settings_.ramp_time_ms != 0 ? ramp_step(this->settings_.ramp_time_ms) : MAX_STEP_DEFAULT;
}

uint8_t Driver::wanted_duty_(uint8_t channel) const {
  const Channel &state = this->channels_[channel - 1];
  return state.wants_target ? DUTY_FULL : state.duty;  // the duty of a channel that is not in use is always full
}

/// Searches for the chip to use. Once found it stays the one until the ESP32 restarts: if it drops out later, another
/// chip that answers is not a replacement.
bool Driver::find_chip_() {
  const SearchReport report = find_chips(this->bus_, this->settings_.other_addresses);
  if (report != this->last_search_) {
    this->last_search_ = report;
    this->search_report_ = report;
  }
  if (report.count == 1) {
    this->chip_ = report.chips[0];
    return true;
  }
  // Nobody controls the fans of several chips, so their watchdogs have to help. One that cannot be reached must not
  // keep the others from it.
  for (uint8_t i = 0; i < report.count; i++) {
    if (!this->bus_.write(report.chips[i].address, REG_CONFIGURATION, WATCHDOG_ONLY))
      this->failed_transfers_++;
  }
  this->last_failure_ = {report.count == 0 ? Failure::Kind::NOT_FOUND : Failure::Kind::SEVERAL_FOUND, REG_PRODUCT_ID, 0,
                         0};
  return false;
}

/// Whether the chip is the one it should be. With another one the driver would leave fans that it does not know of at
/// whatever speed they have, and its traffic would keep that chip's watchdog from helping them.
bool Driver::check_ids_() {
  uint8_t ids[2];  // of the product and of the manufacturer
  if (!this->read_(REG_PRODUCT_ID, ids, sizeof(ids)))
    return false;
  const std::optional<Model> model = model_from_ids(ids[0], ids[1]);
  const uint8_t expected = static_cast<uint8_t>(this->chip_.model);
  if (model == this->chip_.model) {
    this->seen_ = true;
    return true;
  }
  if (!model.has_value()) {
    // Not even a watchdog is switched on: nobody knows what a write does to it.
    this->last_failure_ = ids[1] != MANUFACTURER_ID
                              ? Failure{Failure::Kind::OTHER_DEVICE, REG_PRODUCT_ID + 1, MANUFACTURER_ID, ids[1]}
                              : Failure{Failure::Kind::OTHER_DEVICE, REG_PRODUCT_ID, expected, ids[0]};
    return false;
  }
  // Whatever the settings say about the watchdog: it is all that can bring these fans to full speed.
  if (this->write_(REG_CONFIGURATION, WATCHDOG_ONLY))
    this->last_failure_ = {Failure::Kind::WRONG_MODEL, REG_PRODUCT_ID, expected, ids[0]};
  return false;
}

bool Driver::start_sequence_(uint32_t now_ms) {
  if (this->chip_.model == Model::AUTO && !this->find_chip_())
    return false;
  if (!this->check_ids_())
    return false;

  const Settings &settings = this->settings_;
  const uint8_t configuration = this->configuration_();
  const uint8_t configuration_1 = this->configuration_1_(false);
  const uint8_t configuration_2 = this->configuration_2_(settings.ramp_time_ms != 0);
  const uint8_t max_step = this->max_step_();
  const uint8_t channels = channels_mask(this->channel_count_());
  const uint8_t alerts = settings.fan_alerts ? settings.channels_in_use & channels : 0;
  const uint8_t base = static_cast<uint8_t>(settings.pwm_frequency);
  const uint8_t base_45_mask = pwm_base_mask_45(this->channel_count_());
  const uint8_t base_123_mask = pwm_base_mask_123(this->channel_count_());
  const uint8_t base_45 = (base << 2 | base) & base_45_mask;
  const uint8_t base_123 = (base << 4 | base << 2 | base) & base_123_mask;

  if (this->staggers_() && this->started_by_watchdog_ != 0) {
    uint8_t present;
    if (!this->read_(REG_CONFIGURATION, &present, 1))
      return false;
    if (!(present & CONFIGURATION_WATCHDOG))
      this->started_by_watchdog_ = 0;  // the chip has reset since, and its fans are at the power-on speed
  }

  // The chip keeps its registers while the ESP32 restarts, so the order matters. If this is interrupted anywhere, the
  // watchdog is already on. Then everything goes that could keep full speed from being full: inverted outputs, a ramp,
  // and RPM mode, in which the chip ignores speed writes. When RPM mode ends, the chip falls back to the last speed it
  // was given (4.1), so full speed follows at once, channel by channel. Only a fan that stands still anyway may have to
  // wait, so that not all of them start together.
  if (!this->write_(REG_CONFIGURATION, configuration) || !this->write_(REG_PWM_POLARITY, 0) ||
      !this->write_(REG_PWM_OUTPUT_TYPE, 0))
    return false;
  if (this->staggers_()) {
    uint8_t status;  // cleared by reading
    if (!this->read_(REG_FAN_STATUS, &status, 1))
      return false;
    if (status & STATUS_WATCHDOG_EXPIRED) {
      this->watchdog_expired_ = true;
      this->started_by_watchdog_ = channels;
    }
  }
  for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
    Channel &state = this->channels_[channel - 1];
    if (!this->find_stopped_(channel, now_ms) ||
        !this->write_(channel_register(channel, REG_FAN_CONFIGURATION_2), this->configuration_2_(false)) ||
        !this->write_(channel_register(channel, REG_FAN_CONFIGURATION_1), configuration_1) ||
        (!state.waiting && !this->write_(channel_register(channel, REG_FAN_SETTING), state.stopped ? 0 : DUTY_FULL)))
      return false;
    state.held_count = 0;
    state.has_rpm_settings = false;
    if (!state.waiting)
      this->started_by_watchdog_ &= ~(1 << (channel - 1));
  }
  const uint8_t next = this->next_to_start_(now_ms);
  if (next != 0 && !this->start_fan_(next, DUTY_FULL, now_ms))
    return false;

  // Only a chip with fans 4 and 5 is sure to have the first register.
  if ((base_45_mask != 0 && !this->write_(REG_PWM_BASE_45, base_45)) || !this->write_(REG_PWM_BASE_123, base_123) ||
      !this->write_all_channels_(REG_PWM_DIVIDE, 1) ||
      !this->write_all_channels_(REG_VALID_TACH_COUNT, VALID_TACH_COUNT) ||
      !this->write_all_channels_(REG_MAX_STEP, max_step) ||
      !this->write_all_channels_(REG_FAN_CONFIGURATION_2, configuration_2) ||
      !this->write_(REG_FAN_INTERRUPT_ENABLE, alerts))
    return false;

  constexpr auto NOT_STORED = Failure::Kind::NOT_STORED;
  return this->check_(REG_CONFIGURATION, CONFIGURATION_MASK, configuration, NOT_STORED) &&
         this->check_all_channels_(REG_FAN_CONFIGURATION_1, 0xFF, configuration_1, NOT_STORED) &&
         this->check_(REG_PWM_POLARITY, channels, 0, NOT_STORED) &&
         this->check_(REG_PWM_OUTPUT_TYPE, channels, 0, NOT_STORED) && this->check_full_speeds_() &&
         (base_45_mask == 0 || this->check_(REG_PWM_BASE_45, base_45_mask, base_45, NOT_STORED)) &&
         this->check_(REG_PWM_BASE_123, base_123_mask, base_123, NOT_STORED) &&
         this->check_all_channels_(REG_PWM_DIVIDE, 0xFF, 1, NOT_STORED) &&
         this->check_all_channels_(REG_VALID_TACH_COUNT, 0xFF, VALID_TACH_COUNT, NOT_STORED) &&
         this->check_all_channels_(REG_MAX_STEP, MAX_STEP_MASK, max_step, NOT_STORED) &&
         this->check_all_channels_(REG_FAN_CONFIGURATION_2, CONFIGURATION_2_MASK, configuration_2, NOT_STORED) &&
         this->check_(REG_FAN_INTERRUPT_ENABLE, channels, alerts, NOT_STORED);
}

bool Driver::normal_update_(uint32_t now_ms) {
  // A chip that reset by itself answers normally, but its watchdog is off and its tach settings are wrong.
  if (!this->check_(REG_CONFIGURATION, CONFIGURATION_MASK, this->configuration_(), Failure::Kind::SETTINGS_LOST))
    return false;

  uint8_t status[3];  // of the chip, stall and spin-up; all cleared by reading
  if (!this->read_(REG_FAN_STATUS, status, sizeof(status)))
    return false;
  const bool watchdog_expired = status[0] & STATUS_WATCHDOG_EXPIRED;
  if (watchdog_expired) {
    this->watchdog_expired_ = true;
    this->started_by_watchdog_ = channels_mask(this->channel_count_());
  }
  this->stalled_ = status[1] & ~this->just_started_;
  this->just_started_ = 0;
  const uint8_t bad_signals = status[1] | status[2];

  for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
    if (this->is_in_use_(channel) && !this->check_channel_(channel, watchdog_expired))
      return false;
  }

  for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
    if (!this->is_in_use_(channel))
      continue;
    uint8_t tach[2];  // the high byte first: reading it latches the low byte (6.1)
    if (!this->read_(channel_register(channel, REG_TACH_READING), tach, sizeof(tach)))
      return false;
    const uint16_t count = count_from_bytes(tach[0], tach[1]);
    const RpmReading rpm = rpm_from_count(count, this->settings_.tach_edges, this->settings_.tach_multiplier);
    const bool plausible =
        rpm.state == RpmState::TURNING && rpm.rpm <= MAX_PLAUSIBLE_RPM && !(bad_signals & (1 << (channel - 1)));
    this->channels_[channel - 1].rpm = rpm;
    this->channels_[channel - 1].tach.add(count, plausible, now_ms);
  }

  // Last, so that a fan is only slowed down by an update in which the chip has proved that it can be read.
  for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
    Channel &state = this->channels_[channel - 1];
    const uint8_t wanted = this->wanted_duty_(channel);
    if (state.stopped && wanted != 0) {
      if (!watchdog_expired) {
        this->wait_(channel, now_ms);
      } else if (!this->start_fan_(channel, wanted, now_ms)) {  // the chip has started them all
        return false;
      }
    } else if (this->is_in_use_(channel)) {
      state.waiting = false;
      if (!this->write_channel_(channel, watchdog_expired, now_ms))
        return false;
      state.stopped = this->staggers_() && wanted == 0;
      this->started_by_watchdog_ &= ~(1 << (channel - 1));
    }
  }
  const uint8_t next = this->next_to_start_(now_ms);
  return next == 0 || this->start_fan_(next, this->wanted_duty_(next), now_ms);
}

bool Driver::check_full_speeds_() {
  for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
    if (!this->channels_[channel - 1].stopped &&
        !this->check_(channel_register(channel, REG_FAN_SETTING), 0xFF, DUTY_FULL, Failure::Kind::NOT_STORED))
      return false;
  }
  return true;
}

/// Reads whether the chip drives the channel at 0. If it is not to stay so, it waits from now on, or goes on waiting.
bool Driver::find_stopped_(uint8_t channel, uint32_t now_ms) {
  Channel &state = this->channels_[channel - 1];
  state.stopped = false;
  if (this->staggers_() && !(this->started_by_watchdog_ & (1 << (channel - 1)))) {
    uint8_t speed;
    if (!this->read_(channel_register(channel, REG_FAN_SETTING), &speed, 1))
      return false;
    state.stopped = speed == 0;
  }
  if (state.stopped && this->wanted_duty_(channel) != 0) {
    this->wait_(channel, now_ms);
  } else {
    state.waiting = false;
  }
  return true;
}

void Driver::wait_(uint8_t channel, uint32_t now_ms) {
  Channel &state = this->channels_[channel - 1];
  if (!state.waiting) {
    state.waiting = true;
    state.waiting_since_ms = now_ms;
  }
  this->stalled_ &= ~(1 << (channel - 1));
}

/// The channel that has waited longest; at a tie one in use, then the lower number. 0 if none may start now.
uint8_t Driver::next_to_start_(uint32_t now_ms) const {
  // Without some tolerance, a timer that is a little early would double the time.
  const uint32_t gap = this->settings_.stagger_time_ms * 9u / 10u;
  if (this->has_started_a_fan_ && now_ms - this->last_fan_start_ms_ < gap)
    return 0;
  uint8_t next = 0;
  uint32_t longest = 0;
  for (const bool in_use : {true, false}) {
    for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
      const Channel &state = this->channels_[channel - 1];
      if (!state.waiting || this->is_in_use_(channel) != in_use)
        continue;
      const uint32_t waited = now_ms - state.waiting_since_ms;
      if (next == 0 || waited > longest) {
        next = channel;
        longest = waited;
      }
    }
  }
  return next;
}

bool Driver::start_fan_(uint8_t channel, uint8_t duty, uint32_t now_ms) {
  Channel &state = this->channels_[channel - 1];
  state.stopped = false;
  state.waiting = false;
  this->just_started_ |= 1 << (channel - 1);
  // Before the write, which may have arrived even if it is reported as failed
  this->has_started_a_fan_ = true;
  this->last_fan_start_ms_ = now_ms;
  const uint8_t setting = channel_register(channel, REG_FAN_SETTING);
  if (!this->write_(setting, duty))
    return false;
  this->started_by_watchdog_ &= ~(1 << (channel - 1));
  // Nothing else ever looks at a channel that is not in use. During a ramp the register does not show the new speed yet
  // (6.12).
  return this->is_in_use_(channel) || this->settings_.ramp_time_ms != 0 ||
         this->check_(setting, 0xFF, duty, Failure::Kind::NOT_STORED);
}

bool Driver::check_channel_(uint8_t channel, bool watchdog_expired) {
  constexpr auto SETTINGS_LOST = Failure::Kind::SETTINGS_LOST;
  const uint16_t held_count = this->channels_[channel - 1].held_count;
  const bool rpm_mode = held_count != 0;
  // The watchdog ends RPM mode (4.11). That is no loss of settings.
  const uint8_t mask = rpm_mode && watchdog_expired ? 0xFF & ~CONFIGURATION_1_RPM_MODE : 0xFF;
  if (!this->check_(channel_register(channel, REG_FAN_CONFIGURATION_1), mask, this->configuration_1_(rpm_mode) & mask,
                    SETTINGS_LOST))
    return false;
  return !rpm_mode ||
         (this->check_(channel_register(channel, REG_TARGET_LOW), TARGET_LOW_MASK, target_low_byte(held_count),
                       SETTINGS_LOST) &&
          this->check_(channel_register(channel, REG_TARGET_HIGH), 0xFF, target_high_byte(held_count), SETTINGS_LOST));
}

bool Driver::write_channel_(uint8_t channel, bool watchdog_expired, uint32_t now_ms) {
  Channel &state = this->channels_[channel - 1];
  const bool handed_over = state.held_count != 0;

  if (!state.wants_target) {
    if (handed_over ? !this->end_rpm_mode_(channel, state.duty)
                    : !this->write_(channel_register(channel, REG_FAN_SETTING), state.duty))
      return false;
    return !state.has_rpm_settings || this->restore_ramp_(channel);
  }

  // Not accepted if the tach settings have changed since it was set
  const Target target = target_from_rpm(state.target_rpm, this->settings_.tach_edges, this->settings_.tach_multiplier);
  if (handed_over && (watchdog_expired || target.result != TargetResult::ACCEPTED))
    return this->end_rpm_mode_(channel, DUTY_FULL);
  if (handed_over && state.tach.has_failed()) {
    // Without a tach signal the chip takes the fan for stopped, and may keep it slow with its attempts to restart it.
    state.tach.start_hold(now_ms);
    this->lost_tach_signals_ |= 1 << (channel - 1);
    return this->end_rpm_mode_(channel, DUTY_FULL);
  }
  if (handed_over)
    return target.count == state.held_count || this->write_target_(channel, target.count);
  if (target.result == TargetResult::ACCEPTED && state.tach.is_good() && !state.tach.is_held()) {
    state.tach.start_watch();
    return this->hand_over_(channel, target.count);
  }
  return this->write_(channel_register(channel, REG_FAN_SETTING), DUTY_FULL);
}

bool Driver::hand_over_(uint8_t channel, uint16_t count) {
  constexpr auto NOT_STORED = Failure::Kind::NOT_STORED;
  const uint8_t gain = channel_register(channel, REG_GAIN);
  const uint8_t spin_up = channel_register(channel, REG_SPIN_UP);
  const uint8_t max_step = channel_register(channel, REG_MAX_STEP);
  const uint8_t min_drive = channel_register(channel, REG_MIN_DRIVE);
  const uint8_t configuration_2 = channel_register(channel, REG_FAN_CONFIGURATION_2);
  const uint8_t configuration_1 = channel_register(channel, REG_FAN_CONFIGURATION_1);

  // The ramp goes, so that full speed comes at once whenever RPM mode ends. RPM mode comes last, when the chip has a
  // target.
  this->channels_[channel - 1].has_rpm_settings = true;
  if (!this->write_(gain, GAIN_DEFAULT) || !this->write_(spin_up, SPIN_UP_DEFAULT) ||
      !this->write_(max_step, MAX_STEP_DEFAULT) || !this->write_(min_drive, this->settings_.min_drive) ||
      !this->write_(configuration_2, this->configuration_2_(false)) || !this->write_target_(channel, count) ||
      !this->write_(configuration_1, this->configuration_1_(true)))
    return false;
  return this->check_(gain, GAIN_MASK, GAIN_DEFAULT, NOT_STORED) &&
         this->check_(spin_up, 0xFF, SPIN_UP_DEFAULT, NOT_STORED) &&
         this->check_(max_step, MAX_STEP_MASK, MAX_STEP_DEFAULT, NOT_STORED) &&
         this->check_(min_drive, 0xFF, this->settings_.min_drive, NOT_STORED) &&
         this->check_(configuration_2, CONFIGURATION_2_MASK, this->configuration_2_(false), NOT_STORED) &&
         this->check_(configuration_1, 0xFF, this->configuration_1_(true), NOT_STORED);
}

bool Driver::write_target_(uint8_t channel, uint16_t count) {
  constexpr auto NOT_STORED = Failure::Kind::NOT_STORED;
  const uint8_t low = channel_register(channel, REG_TARGET_LOW);
  const uint8_t high = channel_register(channel, REG_TARGET_HIGH);
  this->channels_[channel - 1].held_count = count;
  return this->write_(low, target_low_byte(count)) && this->write_(high, target_high_byte(count)) &&
         this->check_(low, TARGET_LOW_MASK, target_low_byte(count), NOT_STORED) &&
         this->check_(high, 0xFF, target_high_byte(count), NOT_STORED);
}

bool Driver::end_rpm_mode_(uint8_t channel, uint8_t duty) {
  constexpr auto NOT_STORED = Failure::Kind::NOT_STORED;
  const uint8_t configuration_1 = channel_register(channel, REG_FAN_CONFIGURATION_1);
  const uint8_t setting = channel_register(channel, REG_FAN_SETTING);
  this->channels_[channel - 1].held_count = 0;
  // The chip falls back to the last speed it was given (4.1), so nothing may come between these two.
  return this->write_(configuration_1, this->configuration_1_(false)) && this->write_(setting, duty) &&
         this->check_(configuration_1, 0xFF, this->configuration_1_(false), NOT_STORED) &&
         this->check_(setting, 0xFF, duty, NOT_STORED);
}

bool Driver::restore_ramp_(uint8_t channel) {
  constexpr auto NOT_STORED = Failure::Kind::NOT_STORED;
  const uint8_t max_step = channel_register(channel, REG_MAX_STEP);
  const uint8_t configuration_2 = channel_register(channel, REG_FAN_CONFIGURATION_2);
  const uint8_t configuration_2_value = this->configuration_2_(this->settings_.ramp_time_ms != 0);
  this->channels_[channel - 1].has_rpm_settings = false;
  return this->write_(max_step, this->max_step_()) && this->write_(configuration_2, configuration_2_value) &&
         this->check_(max_step, MAX_STEP_MASK, this->max_step_(), NOT_STORED) &&
         this->check_(configuration_2, CONFIGURATION_2_MASK, configuration_2_value, NOT_STORED);
}

bool Driver::write_(uint8_t address, uint8_t value) {
  if (this->bus_.write(this->chip_.address, address, value))
    return true;
  this->last_failure_ = {Failure::Kind::TRANSFER, address, 0, 0};
  this->failed_transfers_++;
  return false;
}

bool Driver::write_all_channels_(uint8_t channel_1_address, uint8_t value) {
  for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
    if (!this->write_(channel_register(channel, channel_1_address), value))
      return false;
  }
  return true;
}

bool Driver::read_(uint8_t address, uint8_t *data, size_t length) {
  if (this->bus_.read(this->chip_.address, address, data, length))
    return true;
  this->last_failure_ = {Failure::Kind::TRANSFER, address, 0, 0};
  this->failed_transfers_++;
  return false;
}

bool Driver::check_(uint8_t address, uint8_t mask, uint8_t expected, Failure::Kind mismatch) {
  uint8_t actual;
  if (!this->read_(address, &actual, 1))
    return false;
  if ((actual & mask) == expected)
    return true;
  this->last_failure_ = {mismatch, address, expected, actual};
  if (mismatch == Failure::Kind::SETTINGS_LOST)
    this->chip_resets_++;
  return false;
}

bool Driver::check_all_channels_(uint8_t channel_1_address, uint8_t mask, uint8_t expected, Failure::Kind mismatch) {
  for (uint8_t channel = 1; channel <= this->channel_count_(); channel++) {
    if (!this->check_(channel_register(channel, channel_1_address), mask, expected, mismatch))
      return false;
  }
  return true;
}

}  // namespace esphome::emc230x
