#pragma once

// What to say to the chip, in which order and when. No ESPHome includes, so that it can be tested on the PC.

#include <cstddef>
#include <cstdint>

#include "registers.h"

namespace esphome::emc230x {

/// Access to the chip's registers. True means that the transfer worked.
class RegisterBus {
 public:
  virtual ~RegisterBus() = default;
  /// Reads consecutive registers.
  virtual bool read(uint8_t address, uint8_t *data, size_t length) = 0;
  virtual bool write(uint8_t address, uint8_t value) = 0;
};

enum class UpdateResult : uint8_t {
  OK,       // every reading is fresh and every speed was written
  STARTED,  // the start sequence succeeded: all fans at full speed, no readings yet; the caller's speeds follow with
            // the next update
  FAILED,   // a transfer failed, or the chip had lost its settings
  WAITING,  // no access made: the chip is being left alone between retries
  PAUSED,   // no access made: set_paused(true)
};

struct Settings {
  uint8_t channel_count{5};
  uint8_t channels_in_use{CHANNELS_MASK};  // bit n-1 is channel n
  bool watchdog{true};
  PwmFrequency pwm_frequency{PwmFrequency::HZ_26000};
  uint8_t tach_edges{5};
  uint8_t tach_multiplier{1};
  uint16_t ramp_time_ms{0};  // 0 is off
  bool noise_filter{true};
  bool fan_alerts{false};
};

struct Failure {
  enum class Kind : uint8_t {
    NONE,
    TRANSFER,       // the chip did not answer
    SETTINGS_LOST,  // a setting that had been in the chip has changed
    NOT_STORED,     // the chip did not keep what the start sequence wrote
  } kind{Kind::NONE};
  uint8_t address{0};
  uint8_t expected{0};
  uint8_t actual{0};
};

class Driver {
 public:
  Driver(RegisterBus &bus, const Settings &settings) : bus_(bus), settings_(settings) {}

  /// The only call that accesses the chip.
  UpdateResult run_update(uint32_t now_ms);

  RpmReading get_rpm(uint8_t channel) const;
  const Failure &last_failure() const { return this->last_failure_; }

 protected:
  bool start_sequence_();
  bool write_(uint8_t address, uint8_t value);
  bool write_all_channels_(uint8_t channel_1_address, uint8_t value);
  bool read_(uint8_t address, uint8_t *data, size_t length);
  bool check_(uint8_t address, uint8_t mask, uint8_t expected, Failure::Kind mismatch);
  bool check_all_channels_(uint8_t channel_1_address, uint8_t mask, uint8_t expected, Failure::Kind mismatch);

  RegisterBus &bus_;
  Settings settings_;
  Failure last_failure_;
};

}  // namespace esphome::emc230x
