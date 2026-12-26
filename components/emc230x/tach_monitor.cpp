#include "tach_monitor.h"

namespace esphome::emc230x {

void TachMonitor::add(uint16_t count, bool plausible, uint32_t now_ms) {
  if (this->held_ && now_ms - this->hold_start_ms_ >= HOLD_MS)
    this->held_ = false;

  if (this->same_readings_ == 0 || count != this->last_count_) {
    this->last_count_ = count;
    this->same_count_since_ms_ = now_ms;
    this->same_readings_ = 0;
  }
  if (this->same_readings_ < FROZEN_READINGS)
    this->same_readings_++;
  const bool frozen = this->same_readings_ >= FROZEN_READINGS && now_ms - this->same_count_since_ms_ >= FROZEN_AFTER_MS;

  this->good_ = plausible && !frozen;
  if (this->good_) {
    // Only a good reading ends an episode. Otherwise a dead signal would never be given up when updates are far apart.
    if (this->in_episode_ && now_ms - this->last_bad_ms_ >= EPISODE_ENDS_AFTER_MS)
      this->in_episode_ = false;
    this->failed_ = false;
    return;
  }
  if (!this->in_episode_) {
    this->in_episode_ = true;
    this->first_bad_ms_ = now_ms;
  }
  this->last_bad_ms_ = now_ms;
  this->failed_ = now_ms - this->first_bad_ms_ >= GIVE_UP_AFTER_MS;
}

void TachMonitor::start_watch() {
  this->in_episode_ = false;
  this->failed_ = false;
}

void TachMonitor::start_hold(uint32_t now_ms) {
  this->held_ = true;
  this->hold_start_ms_ = now_ms;
}

}  // namespace esphome::emc230x
