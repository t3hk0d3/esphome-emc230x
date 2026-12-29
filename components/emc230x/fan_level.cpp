#include "fan_level.h"

#include <algorithm>

#include "registers.h"

namespace esphome::emc230x {

namespace {

constexpr FanLevel FULL_SPEED{true, FAN_SPEED_COUNT};

/// "On" always turns.
FanLevel usable(bool on, uint8_t speed) { return on && speed == 0 ? FULL_SPEED : FanLevel{on, speed}; }

}  // namespace

FanLevel level_at_start(bool restored, bool on, int speed) {
  if (!restored)
    return FULL_SPEED;
  return usable(on, std::clamp<int>(speed, 0, FAN_SPEED_COUNT));
}

FanLevel level_after_call(FanLevel present, std::optional<bool> on, std::optional<int> speed) {
  if (speed.has_value())
    present.speed = std::clamp<int>(*speed, 1, FAN_SPEED_COUNT);
  return usable(on.value_or(present.on), present.speed);
}

uint8_t duty_from_fan(FanLevel level) {
  return level.on ? duty_from_level(static_cast<float>(level.speed) / FAN_SPEED_COUNT) : 0;
}

}  // namespace esphome::emc230x
