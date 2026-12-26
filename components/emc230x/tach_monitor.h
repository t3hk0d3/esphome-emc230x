#pragma once

// Judges the tach signal of one channel. No ESPHome includes, so that it can be tested on the PC.

#include <cstdint>

namespace esphome::emc230x {

/// The count of a turning fan always jitters. The same one for this long and this often is not a measurement; both are
/// needed, because the chip measures more slowly than it can be asked.
constexpr uint32_t FROZEN_AFTER_MS = 10000;
constexpr uint8_t FROZEN_READINGS = 10;

constexpr uint32_t GIVE_UP_AFTER_MS = 5000;
constexpr uint32_t EPISODE_ENDS_AFTER_MS = 30000;
constexpr uint32_t HOLD_MS = 5 * 60 * 1000;

/// Bad readings less than 30 s apart belong to one episode, so that a fan that stalls and restarts over and over is
/// given up as well. All times are unsigned differences, which survive the wrap of the clock.
class TachMonitor {
 public:
  /// @param plausible the reading taken by itself looks like a turning fan
  void add(uint16_t count, bool plausible, uint32_t now_ms);

  /// The last reading was plausible, and the count is not frozen.
  bool is_good() const { return this->good_; }

  /// Forgets the current episode.
  void start_watch();
  /// The last reading was bad, 5 s or more after the first bad one of its episode.
  bool has_failed() const { return this->failed_; }

  /// For the next 5 minutes, is_held() is true.
  void start_hold(uint32_t now_ms);
  /// As of the last reading.
  bool is_held() const { return this->held_; }

 protected:
  uint32_t same_count_since_ms_{0};
  uint32_t first_bad_ms_{0};
  uint32_t last_bad_ms_{0};
  uint32_t hold_start_ms_{0};
  uint16_t last_count_{0};
  uint8_t same_readings_{0};  // stops at FROZEN_READINGS
  bool good_{false};
  bool in_episode_{false};
  bool failed_{false};
  bool held_{false};
};

}  // namespace esphome::emc230x
