#pragma once

// What a fan entity shows and asks for. No ESPHome includes, so that it can be tested on the PC.

#include <cstdint>
#include <optional>

namespace esphome::emc230x {

constexpr uint8_t FAN_SPEED_COUNT = 100;

struct FanLevel {
  bool on;
  uint8_t speed;  // 1 to FAN_SPEED_COUNT, or 0 for "none yet" while off. Kept while the fan is off.

  bool operator==(const FanLevel &) const = default;
};

/// The state a fan starts with. ESPHome restores "on" with speed 0 if nothing has been saved, which would leave the fan
/// off until somebody sets a speed.
/// @param restored false if there is nothing to go by; the other two are ignored then
FanLevel level_at_start(bool restored, bool on, int speed);

/// The state after a call that sets one of the two, or both.
FanLevel level_after_call(FanLevel present, std::optional<bool> on, std::optional<int> speed);

uint8_t duty_from_fan(FanLevel level);

}  // namespace esphome::emc230x
