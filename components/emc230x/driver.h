#pragma once

// What to say to the chip, in which order and when. No ESPHome includes, so that it can be tested on the PC.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "register_bus.h"
#include "registers.h"
#include "search.h"
#include "tach_monitor.h"

namespace esphome::emc230x {

enum class UpdateResult : uint8_t {
  OK,       // every reading is fresh and every speed was written
  STARTED,  // the start sequence succeeded: all fans at full speed, except stopped ones that wait for their turn or are
            // to stay off; no readings yet; the caller's speeds follow with the next update
  FAILED,   // a transfer failed, or the chip had lost its settings
  WAITING,  // no access made: the chip is being left alone between retries
  PAUSED,   // no access made: set_paused(true)
};

constexpr uint32_t LOST_AFTER_MS = 3000;
/// Longer than the 4 s after which the chip's watchdog sets full speed (4.11).
constexpr uint32_t RETRY_PAUSE_MS = 5000;

struct Settings {
  Model model{Model::EMC2305};
  uint8_t address{0};             // on the I2C bus
  uint8_t other_addresses{0};     // of other chips that are taken care of; bit n is POSSIBLE_ADDRESSES[n]
  uint8_t channels_in_use{0x1F};  // bit n-1 is channel n
  bool channels_listed{false};    // by the user; the driver does not care, but a warning may
  bool watchdog{true};
  PwmFrequency pwm_frequency{PwmFrequency::HZ_26000};
  uint8_t tach_edges{5};
  uint8_t tach_multiplier{1};
  uint16_t ramp_time_ms{0};        // 0 is off
  uint16_t stagger_time_ms{1000};  // between the starts of two stopped fans; 0 is off, and so is watchdog = false
  bool noise_filter{true};
  bool fan_alerts{false};
  uint8_t min_drive{51};  // the lowest speed the chip may use to hold a target, 0 to 255
};

struct Failure {
  enum class Kind : uint8_t {
    NONE,
    TRANSFER,       // the chip did not answer
    SETTINGS_LOST,  // a setting that had been in the chip has changed
    NOT_STORED,     // the chip did not keep what this update wrote
    WRONG_MODEL,    // another chip of the family; expected and actual are product IDs
    OTHER_DEVICE,   // not a chip of the family
    NOT_FOUND,      // Model::AUTO: no chip of the family is on the bus
    SEVERAL_FOUND,  // Model::AUTO: it cannot be told which one is meant
  } kind{Kind::NONE};
  uint8_t address{0};
  uint8_t expected{0};
  uint8_t actual{0};
};

class Driver {
 public:
  Driver(RegisterBus &bus, const Settings &settings)
      : bus_(bus), settings_(settings), chip_{settings.model, settings.address} {}

  /// The only call that accesses the chip.
  UpdateResult run_update(uint32_t now_ms);

  // Sent with the next update, a speed for a stopped fan at its turn. False means refused, with nothing changed: a
  // channel that is not in use, or an edge count other than 3, 5, 7 and 9.
  bool set_duty(uint8_t channel, uint8_t duty);
  bool set_tach_edges(uint8_t edges);
  void set_watchdog(bool enabled);

  /// Has the chip hold a speed, instead of a percentage from set_duty(); the last call of the two wins. Sent with the
  /// next update. Until the fan has been measured turning, it gets full speed.
  /// REFUSED changes nothing: the channel is not in use, or the speed is too low to measure. FULL_SPEED is for a speed
  /// that is not a number or impossibly high, and does the same as set_duty(channel, 255).
  TargetResult set_target_rpm(uint8_t channel, float rpm);
  /// The chip is holding a target on this channel, as of the last update, if that returned OK.
  bool is_rpm_controlled(uint8_t channel) const;
  /// The channels taken back from the chip since the last call, because their tach signal was lost. Bit n-1 is channel
  /// n. They stay at full speed for 30 s, whatever targets are set.
  uint8_t take_lost_tach_signals();

  /// While paused, run_update() makes no access.
  void set_paused(bool paused);

  // From the last update, if that returned OK. Otherwise there are no readings and no stall flags.
  RpmReading get_rpm(uint8_t channel) const;
  bool is_stalled(uint8_t channel) const;

  /// An update failed 3 s or more after the last one that returned OK. Retries are then at least 5 s apart.
  bool is_lost() const { return this->lost_; }
  uint32_t get_failed_transfers() const { return this->failed_transfers_; }
  /// How often an update found that the chip had lost its settings. A reset during a failure is not noticed, because
  /// the start sequence that follows writes them again.
  uint32_t get_chip_resets() const { return this->chip_resets_; }
  /// True once after an update found that the chip's watchdog had expired.
  bool take_watchdog_expired();
  const Failure &last_failure() const { return this->last_failure_; }
  /// Which chips are on the bus; once after each search. There is one search, if the chip counts as lost without ever
  /// having been seen. The driver does not use what it finds.
  std::optional<SearchReport> take_search_report();
  /// Model::AUTO until a chip has been found
  Model get_model() const { return this->chip_.model; }
  /// 0 until a chip has been found
  uint8_t get_address() const { return this->chip_.address; }
  /// Channels in use that the chip does not have; bit n-1 is channel n. Only with Model::AUTO, once it is found.
  uint8_t get_missing_channels() const;

 protected:
  struct Channel {
    // What the caller wants. The target is kept as a speed, because its count depends on the tach settings.
    bool wants_target{false};
    float target_rpm{0.0f};
    uint8_t duty{DUTY_FULL};

    // What the chip has
    uint16_t held_count{0};        // the target it is holding; 0 with RPM mode off
    bool has_rpm_settings{false};  // the ramp is off, because of a handover
    bool stopped{false};           // driven at 0

    // Stopped, but not to stay so. Nothing is written to its speed until its turn.
    bool waiting{false};
    uint32_t waiting_since_ms{0};

    RpmReading rpm;
    TachMonitor tach;
  };

  uint8_t channel_count_() const { return channel_count(this->chip_.model); }
  bool is_in_use_(uint8_t channel) const;
  void clear_readings_();
  uint8_t configuration_() const;
  uint8_t configuration_1_(bool rpm_mode) const;
  uint8_t configuration_2_(bool ramp) const;
  uint8_t max_step_() const;
  bool staggers_() const { return this->settings_.watchdog && this->settings_.stagger_time_ms != 0; }
  uint8_t wanted_duty_(uint8_t channel) const;

  bool find_chip_();
  bool check_ids_();
  bool start_sequence_(uint32_t now_ms);
  bool check_full_speeds_();
  bool normal_update_(uint32_t now_ms);
  bool check_channel_(uint8_t channel, bool watchdog_expired);
  bool write_channel_(uint8_t channel, bool watchdog_expired, uint32_t now_ms);
  bool find_stopped_(uint8_t channel, uint32_t now_ms);
  void wait_(uint8_t channel, uint32_t now_ms);
  uint8_t next_to_start_(uint32_t now_ms) const;
  bool start_fan_(uint8_t channel, uint8_t duty, uint32_t now_ms);
  bool hand_over_(uint8_t channel, uint16_t count);
  bool write_target_(uint8_t channel, uint16_t count);
  bool end_rpm_mode_(uint8_t channel, uint8_t duty);
  bool restore_ramp_(uint8_t channel);
  bool write_(uint8_t address, uint8_t value);
  bool write_all_channels_(uint8_t channel_1_address, uint8_t value);
  bool read_(uint8_t address, uint8_t *data, size_t length);
  bool check_(uint8_t address, uint8_t mask, uint8_t expected, Failure::Kind mismatch);
  bool check_all_channels_(uint8_t channel_1_address, uint8_t mask, uint8_t expected, Failure::Kind mismatch);

  RegisterBus &bus_;
  Settings settings_;
  FoundChip chip_;  // the one that is used; Model::AUTO until it is found
  Failure last_failure_;

  std::array<Channel, MAX_CHANNELS> channels_{};  // index 0 is channel 1
  uint8_t stalled_{0};                            // bit n-1 is channel n
  uint8_t lost_tach_signals_{0};                  // the same

  uint8_t just_started_{0};  // the same; since the last time the stall flags were read
  bool has_started_a_fan_{false};
  // Channels that the chip's watchdog has set to full speed and that have got no speed since. The data sheet does not
  // say what their speed registers read until then.
  uint8_t started_by_watchdog_{0};
  uint32_t last_fan_start_ms_{0};

  uint32_t failed_transfers_{0};
  uint32_t chip_resets_{0};
  uint32_t last_ok_ms_{0};  // or the first attempt since boot
  uint32_t last_attempt_ms_{0};
  bool attempted_{false};
  bool last_attempt_failed_{false};
  bool last_result_was_ok_{false};
  bool lost_{false};
  bool seen_{false};                           // the right chip has answered since boot
  std::optional<SearchReport> search_report_;  // not taken yet
  std::optional<SearchReport> last_search_;    // Model::AUTO only
  bool start_is_due_{true};
  bool paused_{false};
  bool watchdog_expired_{false};
};

}  // namespace esphome::emc230x
