#include "emc230x.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::emc230x {

static const char *const TAG = "emc230x";

UpdateResult EMC230xComponent::run_update() {
  const bool was_lost = this->driver_.is_lost();
  const UpdateResult result = this->driver_.run_update(millis());
  this->log_result_(result, was_lost);
  this->publish_();
  return result;
}

void EMC230xComponent::set_duty(uint8_t channel, uint8_t duty) {
  if (!this->driver_.set_duty(channel, duty))
    ESP_LOGE(TAG, "Channel %u is not in use, speed ignored", channel);
}

void EMC230xComponent::set_target_rpm(uint8_t channel, float rpm) {
  switch (this->driver_.set_target_rpm(channel, rpm)) {
    case TargetResult::ACCEPTED:
      break;
    case TargetResult::REFUSED:
      ESP_LOGE(TAG, "Channel %u: target of %.0f RPM ignored. The channel is not in use, or the speed is too low",
               channel, rpm);
      break;
    case TargetResult::FULL_SPEED:
      ESP_LOGE(TAG, "Channel %u: %.0f RPM is not a possible target, full speed instead", channel, rpm);
      break;
  }
}

void EMC230xComponent::set_watchdog(bool enabled) {
  ESP_LOGI(TAG, "Watchdog %s from the next update", enabled ? "on" : "off");
  this->driver_.set_watchdog(enabled);
}

void EMC230xComponent::set_tach_edges(uint8_t edges) {
  if (this->driver_.set_tach_edges(edges)) {
    ESP_LOGI(TAG, "%u tach edges from the next update", edges);
  } else {
    ESP_LOGE(TAG, "%u tach edges are not possible, only 3, 5, 7 or 9", edges);
  }
}

void EMC230xComponent::set_paused(bool paused) {
  ESP_LOGI(TAG, "Access to the chip %s", paused ? "stopped" : "resumed");
  this->driver_.set_paused(paused);
  if (paused)
    this->publish_();
}

// One line per event. A chip that stays away would otherwise fill the log with one line per second.
void EMC230xComponent::log_result_(UpdateResult result, bool was_lost) {
  const uint8_t device = this->driver_.get_address();
  if (this->driver_.take_watchdog_expired())
    ESP_LOGW(TAG, "The watchdog of the chip at 0x%02X had expired: all fans were at full speed", device);

  const uint8_t lost_tach_signals = this->driver_.take_lost_tach_signals();
  for (uint8_t channel = 1; channel <= MAX_CHANNELS; channel++) {
    if (lost_tach_signals & (1 << (channel - 1))) {
      ESP_LOGW(TAG,
               "Chip 0x%02X, channel %u: tach signal lost while the chip held a target. Full speed for 30 s, then "
               "another try. "
               "Check the tach wire. If the fan had stopped, raise min_drive",
               device, channel);
    }
  }

  if (result == UpdateResult::FAILED) {
    const Failure &failure = this->driver_.last_failure();
    const bool is_wrong_chip =
        failure.kind == Failure::Kind::WRONG_MODEL || failure.kind == Failure::Kind::OTHER_DEVICE;
    if (!this->failure_logged_ || (is_wrong_chip && failure.kind != this->wrong_chip_))
      this->failure_logged_ = this->log_failure_(failure);
    if (is_wrong_chip)
      this->wrong_chip_ = failure.kind;
    this->failing_ = true;
    this->status_set_warning();
  }
  if (this->driver_.is_lost() && !was_lost && device != 0)
    ESP_LOGE(TAG, "Chip at 0x%02X lost: no good update for 3 s. Trying again every 5 s", device);
  const std::optional<SearchReport> report = this->driver_.take_search_report();
  if (report.has_value())
    this->log_search_report_(*report);
  if (result == UpdateResult::OK && this->failing_) {
    ESP_LOGI(TAG, "The chip at 0x%02X works again", device);
    this->failing_ = false;
    this->failure_logged_ = false;
    this->wrong_chip_ = Failure::Kind::NONE;
    this->status_clear_warning();
  }
}

/// Returns false if there is nothing to say yet.
bool EMC230xComponent::log_failure_(const Failure &failure) {
  const uint8_t device = this->driver_.get_address();
  switch (failure.kind) {
    case Failure::Kind::SETTINGS_LOST:
      ESP_LOGW(TAG, "The chip at 0x%02X has lost its settings: register 0x%02X is 0x%02X, not 0x%02X", device,
               failure.address, failure.actual, failure.expected);
      break;
    case Failure::Kind::NOT_STORED:
      ESP_LOGW(TAG, "The chip at 0x%02X did not store a setting: register 0x%02X is 0x%02X, not 0x%02X", device,
               failure.address, failure.actual, failure.expected);
      break;
    case Failure::Kind::WRONG_MODEL: {
      const char *expected = model_name(static_cast<Model>(failure.expected));
      const char *actual = model_name(static_cast<Model>(failure.actual));
      if (this->settings_.model == Model::AUTO) {
        ESP_LOGE(TAG, "The chip at 0x%02X is now an %s, not the %s that was found first. Restart the ESP32 to use it",
                 device, actual, expected);
      } else {
        ESP_LOGE(TAG, "The chip at 0x%02X is an %s, not an %s. Set 'model: %s'", device, actual, expected, actual);
      }
      ESP_LOGE(TAG, "It is not controlled. Its watchdog sets all its fans to full speed");
      break;
    }
    case Failure::Kind::OTHER_DEVICE:
      ESP_LOGE(TAG, "The device at 0x%02X is not an EMC230x: register 0x%02X is 0x%02X, not 0x%02X%s", device,
               failure.address, failure.actual, failure.expected,
               this->settings_.model == Model::AUTO ? "" : ". Check 'address'");
      break;
    case Failure::Kind::NOT_FOUND:
    case Failure::Kind::SEVERAL_FOUND:
      return false;  // the search report says more, and what fails afterwards is still news
    default:
      ESP_LOGW(TAG, "No answer from 0x%02X at register 0x%02X", device, failure.address);
      break;
  }
  return true;
}

void EMC230xComponent::log_search_report_(const SearchReport &report) {
  const bool is_auto = this->settings_.model == Model::AUTO;
  if (report.count == 0) {
    ESP_LOGE(TAG, "No %sEMC230x answers on the I2C bus. Check the wiring and the supply",
             this->settings_.other_addresses != 0 ? "other " : "");
    return;
  }
  if (is_auto && report.count == 1) {
    ESP_LOGI(TAG, "Found an %s at 0x%02X", model_name(report.chips[0].model), report.chips[0].address);
    const uint8_t missing = this->settings_.channels_listed ? this->driver_.get_missing_channels() : 0;
    if (missing != 0) {
      char names[3 * MAX_CHANNELS] = "";  // "3, 4, 5"
      size_t length = 0;
      for (uint8_t channel = 1; channel <= MAX_CHANNELS; channel++) {
        if (missing & (1 << (channel - 1)))
          length += snprintf(names + length, sizeof(names) - length, length == 0 ? "%u" : ", %u", channel);
      }
      ESP_LOGW(TAG, "The channels list has channels that an %s does not have: %s", model_name(report.chips[0].model),
               names);
    }
    return;
  }
  if (is_auto) {
    ESP_LOGE(TAG, "'model: auto' needs exactly one chip on the bus, but there are %u. None of them is controlled",
             report.count);
  }
  for (uint8_t i = 0; i < report.count; i++) {
    const FoundChip &chip = report.chips[i];
    if (chip == FoundChip{this->settings_.model, this->settings_.address}) {
      ESP_LOGW(TAG, "Found the %s at 0x%02X after all. The bus may be unreliable", model_name(chip.model),
               chip.address);
      continue;
    }
    ESP_LOGW(TAG, "Found an %s. To use it, set 'model: %s' and 'address: 0x%02X'", model_name(chip.model),
             model_name(chip.model), chip.address);
  }
}

void EMC230xComponent::publish_() {
#ifdef USE_SENSOR
  for (uint8_t channel = 1; channel <= MAX_CHANNELS; channel++) {
    sensor::Sensor *sensor = this->rpm_sensors_[channel - 1];
    if (sensor == nullptr)
      continue;
    const RpmReading reading = this->driver_.get_rpm(channel);
    sensor->publish_state(reading.state == RpmState::NO_READING ? NAN : reading.rpm);
  }
  const auto publish_counter = [](sensor::Sensor *sensor, uint32_t count) {
    if (sensor != nullptr && (!sensor->has_state() || sensor->get_raw_state() != count))
      sensor->publish_state(count);
  };
  publish_counter(this->failed_transfers_sensor_, this->driver_.get_failed_transfers());
  publish_counter(this->chip_resets_sensor_, this->driver_.get_chip_resets());
#endif
#ifdef USE_BINARY_SENSOR
  for (uint8_t channel = 1; channel <= MAX_CHANNELS; channel++) {
    binary_sensor::BinarySensor *sensor = this->stall_binary_sensors_[channel - 1];
    if (sensor == nullptr)
      continue;
    if (this->driver_.get_rpm(channel).state == RpmState::NO_READING) {
      sensor->invalidate_state();
    } else {
      sensor->publish_state(this->driver_.is_stalled(channel));
    }
  }
#endif
}

void EMC230xComponent::dump_config() {
  static const char *const PWM_FREQUENCIES[] = {"26 kHz", "19.5 kHz", "4.9 kHz", "2.4 kHz"};
  const Settings &settings = this->settings_;
  ESP_LOGCONFIG(TAG, "EMC230x:");
  if (this->driver_.get_model() == Model::AUTO) {
    ESP_LOGCONFIG(TAG, "  Model: auto, no chip found yet");
  } else {
    ESP_LOGCONFIG(TAG,
                  "  Model: %s%s\n"
                  "  Address: 0x%02X",
                  model_name(this->driver_.get_model()), settings.model == Model::AUTO ? " (auto)" : "",
                  this->driver_.get_address());
  }
  ESP_LOGCONFIG(TAG,
                "  Channels in use: 0x%02X (bit 0 is channel 1)\n"
                "  Watchdog: %s\n"
                "  PWM frequency: %s\n"
                "  Tach: %u edges, multiplier %u, lowest speed %.0f RPM\n"
                "  Ramp time: %u ms\n"
                "  Stagger time: %u ms%s\n"
                "  Noise filter: %s\n"
                "  Fan alerts: %s\n"
                "  Minimum drive for targets: %.0f %%",
                settings.channels_in_use, ONOFF(settings.watchdog),
                PWM_FREQUENCIES[static_cast<uint8_t>(settings.pwm_frequency)], settings.tach_edges,
                settings.tach_multiplier,
                rpm_from_count(MAX_TURNING_COUNT, settings.tach_edges, settings.tach_multiplier).rpm,
                settings.ramp_time_ms, settings.stagger_time_ms,
                settings.watchdog || settings.stagger_time_ms == 0 ? "" : " (off, because the watchdog is off)",
                ONOFF(settings.noise_filter), ONOFF(settings.fan_alerts), settings.min_drive / 2.55f);
  LOG_UPDATE_INTERVAL(this);
}

}  // namespace esphome::emc230x
