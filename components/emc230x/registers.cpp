#include "registers.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace esphome::emc230x {

namespace {

/// Speed times tach count of a two-pole fan (equation 4-3, which is for 5 edges: one turn)
float rpm_times_count(uint8_t edges, uint8_t multiplier) { return 3932160.0f * multiplier * (edges - 1) / 4.0f; }

}  // namespace

std::optional<Model> model_from_ids(uint8_t product_id, uint8_t manufacturer_id) {
  const auto model = static_cast<Model>(product_id);
  if (manufacturer_id != MANUFACTURER_ID)
    return std::nullopt;
  switch (model) {
    case Model::EMC2305:
    case Model::EMC2303:
    case Model::EMC2302:
    case Model::EMC2301:
      return model;
    default:
      return std::nullopt;
  }
}

uint8_t channel_count(Model model) {
  switch (model) {
    case Model::EMC2301:
      return 1;
    case Model::EMC2302:
      return 2;
    case Model::EMC2303:
      return 3;
    default:
      return MAX_CHANNELS;
  }
}

const char *model_name(Model model) {
  switch (model) {
    case Model::EMC2301:
      return "EMC2301";
    case Model::EMC2302:
      return "EMC2302";
    case Model::EMC2303:
      return "EMC2303";
    case Model::EMC2305:
      return "EMC2305";
    default:
      return "auto";
  }
}

bool is_possible_address(Model model, uint8_t address) {
  switch (model) {
    case Model::EMC2301:
      return address == 0x2F;
    case Model::EMC2302:
      return address == 0x2E || address == 0x2F;
    default:
      return std::find(POSSIBLE_ADDRESSES.begin(), POSSIBLE_ADDRESSES.end(), address) != POSSIBLE_ADDRESSES.end();
  }
}

uint8_t channels_mask(uint8_t channel_count) { return (1 << channel_count) - 1; }

uint8_t pwm_base_mask_123(uint8_t channel_count) { return (1 << 2 * std::min<int>(channel_count, 3)) - 1; }

uint8_t pwm_base_mask_45(uint8_t channel_count) { return (1 << 2 * std::max(channel_count - 3, 0)) - 1; }

bool is_valid_edge_count(uint8_t edges) { return edges == 3 || edges == 5 || edges == 7 || edges == 9; }

uint8_t config1_value(uint8_t edges, uint8_t multiplier) {
  const uint8_t range_bits = std::countr_zero(multiplier);
  const uint8_t edge_bits = (edges - 3) / 2;
  return range_bits << 5 | edge_bits << 3;
}

uint8_t config1_rpm_mode_value(uint8_t edges, uint8_t multiplier) {
  return config1_value(edges, multiplier) | CONFIGURATION_1_RPM_MODE | CONFIGURATION_1_UPDATE_400_MS;
}

uint16_t count_from_bytes(uint8_t high, uint8_t low) { return high << 5 | low >> 3; }

RpmReading rpm_from_count(uint16_t count, uint8_t edges, uint8_t multiplier) {
  if (count == 0)
    return {};
  if (count > MAX_TURNING_COUNT)
    return {RpmState::STOPPED, 0.0f};
  return {RpmState::TURNING, rpm_times_count(edges, multiplier) / count};
}

Target target_from_rpm(float rpm, uint8_t edges, uint8_t multiplier) {
  if (std::isnan(rpm) || rpm > MAX_TARGET_RPM)
    return {TargetResult::FULL_SPEED, 0};
  if (rpm <= 0.0f)
    return {TargetResult::REFUSED, 0};
  const float count = std::round(rpm_times_count(edges, multiplier) / rpm);
  if (count > MAX_TARGET_COUNT)
    return {TargetResult::REFUSED, 0};
  return {TargetResult::ACCEPTED, static_cast<uint16_t>(count)};
}

uint8_t target_low_byte(uint16_t count) { return count << 3; }

uint8_t target_high_byte(uint16_t count) { return count >> 5; }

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
