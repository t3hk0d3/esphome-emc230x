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
  this->clear_readings_();
  const bool start = this->start_is_due_;
  this->last_attempt_failed_ = !(start ? this->start_sequence_() : this->normal_update_());
  this->start_is_due_ = this->last_attempt_failed_;

  if (this->last_attempt_failed_) {
    this->clear_readings_();
    if (now_ms - this->last_ok_ms_ >= LOST_AFTER_MS)
      this->lost_ = true;
    return UpdateResult::FAILED;
  }
  if (start)
    return UpdateResult::STARTED;  // not yet a sign of a healthy chip: it may be resetting again and again
  this->last_ok_ms_ = now_ms;
  this->lost_ = false;
  return UpdateResult::OK;
}

bool Driver::set_duty(uint8_t channel, uint8_t duty) {
  if (!this->is_in_use_(channel))
    return false;
  this->duties_[channel - 1] = duty;
  return true;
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
  if (paused)
    this->clear_readings_();
}

RpmReading Driver::get_rpm(uint8_t channel) const {
  return this->is_in_use_(channel) ? this->rpm_[channel - 1] : RpmReading{};
}

bool Driver::is_stalled(uint8_t channel) const {
  return this->is_in_use_(channel) && (this->stalled_ & (1 << (channel - 1)));
}

bool Driver::take_watchdog_expired() {
  const bool expired = this->watchdog_expired_;
  this->watchdog_expired_ = false;
  return expired;
}

bool Driver::is_in_use_(uint8_t channel) const {
  return channel >= 1 && channel <= this->settings_.channel_count &&
         (this->settings_.channels_in_use & (1 << (channel - 1)));
}

void Driver::clear_readings_() {
  this->rpm_.fill({});
  this->stalled_ = 0;
}

uint8_t Driver::configuration_() const {
  return CONFIGURATION_NO_BUS_TIMEOUT | (this->settings_.watchdog ? CONFIGURATION_WATCHDOG : 0);
}

uint8_t Driver::configuration_1_() const {
  return config1_value(this->settings_.tach_edges, this->settings_.tach_multiplier);
}

bool Driver::start_sequence_() {
  const Settings &settings = this->settings_;
  const uint8_t configuration = this->configuration_();
  const uint8_t configuration_1 = this->configuration_1_();
  const uint8_t configuration_2_no_ramp =
      CONFIGURATION_2_BASE | (settings.noise_filter ? CONFIGURATION_2_NOISE_FILTER : 0);
  const bool ramp = settings.ramp_time_ms != 0;
  const uint8_t configuration_2 = configuration_2_no_ramp | (ramp ? CONFIGURATION_2_RAMP : 0);
  const uint8_t max_step = ramp ? ramp_step(settings.ramp_time_ms) : MAX_STEP_DEFAULT;
  const uint8_t alerts = settings.fan_alerts ? settings.channels_in_use : 0;
  const uint8_t base = static_cast<uint8_t>(settings.pwm_frequency);
  const uint8_t base_45 = base << 2 | base;
  const uint8_t base_123 = base << 4 | base << 2 | base;

  // The chip keeps its registers while the ESP32 restarts, so the order matters. If this is interrupted anywhere, the
  // watchdog is already on. Then everything goes that could keep full speed from being full: inverted outputs, a ramp,
  // and RPM mode, in which the chip ignores speed writes. When RPM mode ends, the chip falls back to the last speed it
  // was given (4.1), so full speed follows at once, channel by channel.
  if (!this->write_(REG_CONFIGURATION, configuration) || !this->write_(REG_PWM_POLARITY, 0) ||
      !this->write_(REG_PWM_OUTPUT_TYPE, 0))
    return false;
  for (uint8_t channel = 1; channel <= this->settings_.channel_count; channel++) {
    if (!this->write_(channel_register(channel, REG_FAN_CONFIGURATION_2), configuration_2_no_ramp) ||
        !this->write_(channel_register(channel, REG_FAN_CONFIGURATION_1), configuration_1) ||
        !this->write_(channel_register(channel, REG_FAN_SETTING), DUTY_FULL))
      return false;
  }

  if (!this->write_(REG_PWM_BASE_45, base_45) || !this->write_(REG_PWM_BASE_123, base_123) ||
      !this->write_all_channels_(REG_PWM_DIVIDE, 1) ||
      !this->write_all_channels_(REG_VALID_TACH_COUNT, VALID_TACH_COUNT) ||
      !this->write_all_channels_(REG_MAX_STEP, max_step) ||
      !this->write_all_channels_(REG_FAN_CONFIGURATION_2, configuration_2) ||
      !this->write_(REG_FAN_INTERRUPT_ENABLE, alerts))
    return false;

  constexpr auto NOT_STORED = Failure::Kind::NOT_STORED;
  return this->check_(REG_CONFIGURATION, CONFIGURATION_MASK, configuration, NOT_STORED) &&
         this->check_all_channels_(REG_FAN_CONFIGURATION_1, 0xFF, configuration_1, NOT_STORED) &&
         this->check_(REG_PWM_POLARITY, CHANNELS_MASK, 0, NOT_STORED) &&
         this->check_(REG_PWM_OUTPUT_TYPE, CHANNELS_MASK, 0, NOT_STORED) &&
         this->check_all_channels_(REG_FAN_SETTING, 0xFF, DUTY_FULL, NOT_STORED) &&
         this->check_(REG_PWM_BASE_45, 0x0F, base_45, NOT_STORED) &&
         this->check_(REG_PWM_BASE_123, 0x3F, base_123, NOT_STORED) &&
         this->check_all_channels_(REG_PWM_DIVIDE, 0xFF, 1, NOT_STORED) &&
         this->check_all_channels_(REG_VALID_TACH_COUNT, 0xFF, VALID_TACH_COUNT, NOT_STORED) &&
         this->check_all_channels_(REG_MAX_STEP, MAX_STEP_MASK, max_step, NOT_STORED) &&
         this->check_all_channels_(REG_FAN_CONFIGURATION_2, CONFIGURATION_2_MASK, configuration_2, NOT_STORED) &&
         this->check_(REG_FAN_INTERRUPT_ENABLE, CHANNELS_MASK, alerts, NOT_STORED);
}

bool Driver::normal_update_() {
  // A chip that reset by itself answers normally, but its watchdog is off and its tach settings are wrong.
  constexpr auto SETTINGS_LOST = Failure::Kind::SETTINGS_LOST;
  if (!this->check_(REG_CONFIGURATION, CONFIGURATION_MASK, this->configuration_(), SETTINGS_LOST))
    return false;

  uint8_t status[3];  // of the chip, stall and spin-up; all cleared by reading
  if (!this->read_(REG_FAN_STATUS, status, sizeof(status)))
    return false;
  if (status[0] & STATUS_WATCHDOG_EXPIRED)
    this->watchdog_expired_ = true;
  this->stalled_ = status[1];

  for (uint8_t channel = 1; channel <= this->settings_.channel_count; channel++) {
    if (this->is_in_use_(channel) && !this->check_(channel_register(channel, REG_FAN_CONFIGURATION_1), 0xFF,
                                                   this->configuration_1_(), SETTINGS_LOST))
      return false;
  }

  for (uint8_t channel = 1; channel <= this->settings_.channel_count; channel++) {
    if (!this->is_in_use_(channel))
      continue;
    uint8_t tach[2];  // the high byte first: reading it latches the low byte (6.1)
    if (!this->read_(channel_register(channel, REG_TACH_READING), tach, sizeof(tach)))
      return false;
    this->rpm_[channel - 1] =
        rpm_from_count(count_from_bytes(tach[0], tach[1]), this->settings_.tach_edges, this->settings_.tach_multiplier);
  }

  // Last, so that a fan is only slowed down by an update in which the chip has proved that it can be read.
  for (uint8_t channel = 1; channel <= this->settings_.channel_count; channel++) {
    if (this->is_in_use_(channel) &&
        !this->write_(channel_register(channel, REG_FAN_SETTING), this->duties_[channel - 1]))
      return false;
  }
  return true;
}

bool Driver::write_(uint8_t address, uint8_t value) {
  if (this->bus_.write(address, value))
    return true;
  this->last_failure_ = {Failure::Kind::TRANSFER, address, 0, 0};
  this->failed_transfers_++;
  return false;
}

bool Driver::write_all_channels_(uint8_t channel_1_address, uint8_t value) {
  for (uint8_t channel = 1; channel <= this->settings_.channel_count; channel++) {
    if (!this->write_(channel_register(channel, channel_1_address), value))
      return false;
  }
  return true;
}

bool Driver::read_(uint8_t address, uint8_t *data, size_t length) {
  if (this->bus_.read(address, data, length))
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
  for (uint8_t channel = 1; channel <= this->settings_.channel_count; channel++) {
    if (!this->check_(channel_register(channel, channel_1_address), mask, expected, mismatch))
      return false;
  }
  return true;
}

}  // namespace esphome::emc230x
