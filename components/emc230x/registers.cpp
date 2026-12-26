#include "registers.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace esphome::emc230x {

bool is_valid_edge_count(uint8_t edges) { return edges == 3 || edges == 5 || edges == 7 || edges == 9; }

uint8_t config1_value(uint8_t edges, uint8_t multiplier) {
  const uint8_t range_bits = std::countr_zero(multiplier);
  const uint8_t edge_bits = (edges - 3) / 2;
  return range_bits << 5 | edge_bits << 3;
}

uint16_t count_from_bytes(uint8_t high, uint8_t low) { return high << 5 | low >> 3; }

RpmReading rpm_from_count(uint16_t count, uint8_t edges, uint8_t multiplier) {
  if (count == 0)
    return {};
  if (count > MAX_TURNING_COUNT)
    return {RpmState::STOPPED, 0.0f};
  // Equation 4-3, for 5 edges: one turn of a two-pole fan
  constexpr float RPM_TIMES_COUNT = 3932160.0f;
  const float turns = (edges - 1) / 4.0f;
  return {RpmState::TURNING, RPM_TIMES_COUNT * multiplier * turns / count};
}

uint8_t ramp_step(uint16_t ramp_time_ms) {
  const int periods = ramp_time_ms / RAMP_PERIOD_MS;
  return (DUTY_FULL + periods - 1) / periods;
}

uint8_t duty_from_level(float level) {
  if (std::isnan(level))
    return DUTY_FULL;
  return std::lround(std::clamp(level, 0.0f, 1.0f) * DUTY_FULL);
}

}  // namespace esphome::emc230x
