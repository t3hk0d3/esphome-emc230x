#pragma once

#include <array>
#include <cstdint>

#include "esphome/components/i2c/i2c.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif

#include "driver.h"

namespace esphome::emc230x {

/// One EMC230x chip. Channels count from 1, as in the data sheet. All calls belong on ESPHome's main loop.
/// With `model: auto`, calls for a channel that the chip turns out not to have do nothing.
///
/// The chip's watchdog sets every fan to full speed 4 s after the last access, whatever kind of access that was. So
/// run_update() is the only call that accesses the chip, and there is no setup().
class EMC230xComponent final : public PollingComponent, public i2c::I2CDevice {
 public:
  explicit EMC230xComponent(const Settings &settings)
      : settings_(settings), bus_adapter_(this), driver_(bus_adapter_, settings) {}

  /// Runs one update: checks the chip, reads speeds and stall flags, writes the speeds. The first failure ends it.
  UpdateResult run_update();

  /// 0-255, sent with the next update, or when it is a stopped fan's turn to start. 255 until something sets it.
  void set_duty(uint8_t channel, uint8_t duty);

  /// Has the chip hold a speed instead; the last call of the two wins. Sent with the next update. The fan runs at full
  /// speed until it has been measured turning, and for 30 s after its tach signal was lost.
  /// A speed that is too low to measure is refused, and changes nothing. One that is not a number, or above 16000,
  /// gives full speed.
  void set_target_rpm(uint8_t channel, float rpm);
  /// The chip is holding a target on this channel, as of the last update, if that returned OK.
  bool is_rpm_controlled(uint8_t channel) const { return this->driver_.is_rpm_controlled(channel); }

  // From the last update, if that returned OK. Otherwise NO_READING and false.
  RpmReading get_rpm(uint8_t channel) const { return this->driver_.get_rpm(channel); }
  bool is_stalled(uint8_t channel) const { return this->driver_.is_stalled(channel); }

  /// An update failed 3 s or more after the last OK. The chip is then left alone for 5 s after every failed attempt.
  bool is_lost() const { return this->driver_.is_lost(); }
  uint32_t get_failed_transfers() const { return this->driver_.get_failed_transfers(); }
  /// How often an update found that the chip had lost its settings, since boot. A reset during a failure is not
  /// noticed.
  uint32_t get_chip_resets() const { return this->driver_.get_chip_resets(); }

  // For tests on the bench; a restart returns to the YAML values. The first two take effect with the next update, which
  // runs the start sequence.
  void set_watchdog(bool enabled);
  void set_tach_edges(uint8_t edges);
  /// While paused, run_update() makes no access.
  void set_paused(bool paused);

  // ========== INTERNAL METHODS ==========
  void update() override { this->run_update(); }
  void dump_config() override;
#ifdef USE_SENSOR
  void set_rpm_sensor(uint8_t channel, sensor::Sensor *sensor) { this->rpm_sensors_[channel - 1] = sensor; }
  void set_failed_transfers_sensor(sensor::Sensor *sensor) { this->failed_transfers_sensor_ = sensor; }
  void set_chip_resets_sensor(sensor::Sensor *sensor) { this->chip_resets_sensor_ = sensor; }
#endif
#ifdef USE_BINARY_SENSOR
  void set_stall_binary_sensor(uint8_t channel, binary_sensor::BinarySensor *sensor) {
    this->stall_binary_sensors_[channel - 1] = sensor;
  }
#endif

 protected:
  void log_result_(UpdateResult result, bool was_lost);
  bool log_failure_(const Failure &failure);
  void log_search_report_(const SearchReport &report);
  void publish_();

  Settings settings_;  // as in the YAML
  /// The driver names the device with every access, so this goes past the component's own address.
  class BusAdapter final : public RegisterBus {
   public:
    explicit BusAdapter(EMC230xComponent *component) : component_(component) {}
    bool read(uint8_t device, uint8_t address, uint8_t *data, size_t length) override {
      return this->component_->bus_->write_readv(device, &address, 1, data, length) == i2c::ERROR_OK;
    }
    bool write(uint8_t device, uint8_t address, uint8_t value) override {
      const uint8_t bytes[] = {address, value};
      return this->component_->bus_->write_readv(device, bytes, sizeof(bytes), nullptr, 0) == i2c::ERROR_OK;
    }

   protected:
    EMC230xComponent *component_;
  };

  BusAdapter bus_adapter_;
  Driver driver_;
  bool failing_{false};  // from the first failed update to the next OK
  // The last failure that shows a wrong chip, until the next OK. It is worth a line even after another failure.
  Failure::Kind wrong_chip_{Failure::Kind::NONE};
  bool failure_logged_{false};  // since the last OK

#ifdef USE_SENSOR
  std::array<sensor::Sensor *, MAX_CHANNELS> rpm_sensors_{};
  sensor::Sensor *failed_transfers_sensor_{nullptr};
  sensor::Sensor *chip_resets_sensor_{nullptr};
#endif
#ifdef USE_BINARY_SENSOR
  std::array<binary_sensor::BinarySensor *, MAX_CHANNELS> stall_binary_sensors_{};
#endif
};

}  // namespace esphome::emc230x
