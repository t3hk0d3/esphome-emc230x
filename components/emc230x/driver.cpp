#include "driver.h"

namespace esphome::emc230x {

UpdateResult Driver::run_update(uint32_t /*now_ms*/) {
  return this->start_sequence_() ? UpdateResult::STARTED : UpdateResult::FAILED;
}

RpmReading Driver::get_rpm(uint8_t /*channel*/) const { return {}; }

bool Driver::start_sequence_() {
  const Settings &settings = this->settings_;
  const uint8_t configuration = CONFIGURATION_NO_BUS_TIMEOUT | (settings.watchdog ? CONFIGURATION_WATCHDOG : 0);
  const uint8_t configuration_1 = config1_value(settings.tach_edges, settings.tach_multiplier);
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
  // watchdog is already on. Then everything goes that could keep full speed from being full: RPM mode, in which the
  // chip ignores speed writes, a ramp, inverted outputs. Only then does it make sense to write full speed.
  if (!this->write_(REG_CONFIGURATION, configuration) ||
      !this->write_all_channels_(REG_FAN_CONFIGURATION_1, configuration_1) ||
      !this->write_all_channels_(REG_FAN_CONFIGURATION_2, configuration_2_no_ramp) ||
      !this->write_(REG_PWM_POLARITY, 0) || !this->write_(REG_PWM_OUTPUT_TYPE, 0) ||
      !this->write_all_channels_(REG_FAN_SETTING, DUTY_FULL))
    return false;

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

bool Driver::write_(uint8_t address, uint8_t value) {
  if (this->bus_.write(address, value))
    return true;
  this->last_failure_ = {Failure::Kind::TRANSFER, address, 0, 0};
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
  return false;
}

bool Driver::check_(uint8_t address, uint8_t mask, uint8_t expected, Failure::Kind mismatch) {
  uint8_t actual;
  if (!this->read_(address, &actual, 1))
    return false;
  if ((actual & mask) == expected)
    return true;
  this->last_failure_ = {mismatch, address, expected, actual};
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
