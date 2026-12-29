#include <gtest/gtest.h>

#include <limits>
#include <optional>
#include <vector>

#include "registers.h"

using namespace esphome::emc230x;

TEST(Registers_model_from_ids, product_ids_of_the_family__give_the_model) {
  EXPECT_EQ(model_from_ids(0x34, 0x5D), Model::EMC2305);
  EXPECT_EQ(model_from_ids(0x35, 0x5D), Model::EMC2303);
  EXPECT_EQ(model_from_ids(0x36, 0x5D), Model::EMC2302);
  EXPECT_EQ(model_from_ids(0x37, 0x5D), Model::EMC2301);
}
TEST(Registers_model_from_ids, other_product_id__gives_none) {
  for (uint8_t id : {0x00, 0x33, 0x38, 0xFF})
    EXPECT_EQ(model_from_ids(id, 0x5D), std::nullopt) << int(id);
}
TEST(Registers_model_from_ids, other_manufacturer_id__gives_none) {
  for (uint8_t id : {0x00, 0x5C, 0xFF})
    EXPECT_EQ(model_from_ids(0x34, id), std::nullopt) << int(id);
}

TEST(Registers_channel_count, each_model__is_its_number_of_fans) {
  EXPECT_EQ(channel_count(Model::EMC2301), 1);
  EXPECT_EQ(channel_count(Model::EMC2302), 2);
  EXPECT_EQ(channel_count(Model::EMC2303), 3);
  EXPECT_EQ(channel_count(Model::EMC2305), 5);
}
TEST(Registers_channel_count, auto__is_5) { EXPECT_EQ(channel_count(Model::AUTO), 5); }

TEST(Registers_model_name, each_model__is_as_in_the_yaml) {
  EXPECT_STREQ(model_name(Model::EMC2301), "EMC2301");
  EXPECT_STREQ(model_name(Model::EMC2302), "EMC2302");
  EXPECT_STREQ(model_name(Model::EMC2303), "EMC2303");
  EXPECT_STREQ(model_name(Model::EMC2305), "EMC2305");
  EXPECT_STREQ(model_name(Model::AUTO), "auto");
}

namespace {

std::vector<int> addresses_of(Model model) {
  std::vector<int> result;
  for (int address = 0; address < 256; address++) {
    if (is_possible_address(model, address))
      result.push_back(address);
  }
  return result;
}

}  // namespace

TEST(Registers_is_possible_address, each_model__is_true_for_its_addresses_only) {
  const std::vector<int> all{0x2C, 0x2D, 0x2E, 0x2F, 0x4C, 0x4D};
  EXPECT_EQ(addresses_of(Model::EMC2301), (std::vector<int>{0x2F}));
  EXPECT_EQ(addresses_of(Model::EMC2302), (std::vector<int>{0x2E, 0x2F}));
  EXPECT_EQ(addresses_of(Model::EMC2303), all);
  EXPECT_EQ(addresses_of(Model::EMC2305), all);
  EXPECT_EQ(addresses_of(Model::AUTO), all);
}

TEST(Registers_channels_mask, each_count__has_the_lowest_bits) {
  EXPECT_EQ(channels_mask(1), 0x01);
  EXPECT_EQ(channels_mask(2), 0x03);
  EXPECT_EQ(channels_mask(3), 0x07);
  EXPECT_EQ(channels_mask(5), 0x1F);
}

TEST(Registers_pwm_base_mask_123, each_count__has_two_bits_per_channel_up_to_3) {
  EXPECT_EQ(pwm_base_mask_123(1), 0x03);
  EXPECT_EQ(pwm_base_mask_123(2), 0x0F);
  EXPECT_EQ(pwm_base_mask_123(3), 0x3F);
  EXPECT_EQ(pwm_base_mask_123(5), 0x3F);
}
TEST(Registers_pwm_base_mask_45, up_to_3_channels__is_0) {
  for (uint8_t count : {1, 2, 3})
    EXPECT_EQ(pwm_base_mask_45(count), 0) << int(count);
}
TEST(Registers_pwm_base_mask_45, 5_channels__has_two_bits_for_each) { EXPECT_EQ(pwm_base_mask_45(5), 0x0F); }

TEST(Registers_config1_value, edges_3_multiplier_1__is_0x00) { EXPECT_EQ(config1_value(3, 1), 0x00); }
TEST(Registers_config1_value, edges_5_multiplier_2__is_0x28) { EXPECT_EQ(config1_value(5, 2), 0x28); }
TEST(Registers_config1_value, edges_9_multiplier_8__is_0x78) { EXPECT_EQ(config1_value(9, 8), 0x78); }

TEST(Registers_is_valid_edge_count, edges_3_5_7_9__is_true) {
  for (uint8_t edges : {3, 5, 7, 9})
    EXPECT_TRUE(is_valid_edge_count(edges)) << int(edges);
}
TEST(Registers_is_valid_edge_count, any_other__is_false) {
  for (uint8_t edges : {0, 1, 2, 4, 6, 8, 10, 11, 255})
    EXPECT_FALSE(is_valid_edge_count(edges)) << int(edges);
}

TEST(Registers_rpm_from_count, edges_3_count_1966__is_1000_rpm) {
  const RpmReading reading = rpm_from_count(1966, 3, 1);
  EXPECT_EQ(reading.state, RpmState::TURNING);
  EXPECT_NEAR(reading.rpm, 1000.0f, 1.0f);
}
TEST(Registers_rpm_from_count, edges_5_count_3932__is_1000_rpm) {
  const RpmReading reading = rpm_from_count(3932, 5, 1);
  EXPECT_EQ(reading.state, RpmState::TURNING);
  EXPECT_NEAR(reading.rpm, 1000.0f, 1.0f);
}
TEST(Registers_rpm_from_count, multiplier_2_count_7840__is_1003_rpm) {
  const RpmReading reading = rpm_from_count(7840, 5, 2);
  EXPECT_EQ(reading.state, RpmState::TURNING);
  EXPECT_NEAR(reading.rpm, 1003.0f, 1.0f);
}
TEST(Registers_rpm_from_count, count_at_the_stall_limit__is_turning) {
  const RpmReading reading = rpm_from_count(7840, 3, 1);
  EXPECT_EQ(reading.state, RpmState::TURNING);
  EXPECT_NEAR(reading.rpm, 250.8f, 0.1f);
}
TEST(Registers_rpm_from_count, count_above_the_stall_limit__is_stopped) {
  const RpmReading reading = rpm_from_count(7841, 3, 1);
  EXPECT_EQ(reading.state, RpmState::STOPPED);
  EXPECT_EQ(reading.rpm, 0.0f);
}
TEST(Registers_rpm_from_count, full_scale__is_stopped) {
  const RpmReading reading = rpm_from_count(8191, 3, 1);
  EXPECT_EQ(reading.state, RpmState::STOPPED);
  EXPECT_EQ(reading.rpm, 0.0f);
}
TEST(Registers_rpm_from_count, count_0__is_no_reading) {
  const RpmReading reading = rpm_from_count(0, 3, 1);
  EXPECT_EQ(reading.state, RpmState::NO_READING);
  EXPECT_EQ(reading.rpm, 0.0f);
}

TEST(Registers_count_from_bytes, power_on_value__is_full_scale) { EXPECT_EQ(count_from_bytes(0xFF, 0xF8), 8191); }
TEST(Registers_count_from_bytes, high_0x3d_low_0x70__is_1966) { EXPECT_EQ(count_from_bytes(0x3D, 0x70), 1966); }

TEST(Registers_ramp_step, ms_800__is_32) { EXPECT_EQ(ramp_step(800), 32); }
TEST(Registers_ramp_step, ms_900__is_29) { EXPECT_EQ(ramp_step(900), 29); }
TEST(Registers_ramp_step, ms_500__is_51) { EXPECT_EQ(ramp_step(500), 51); }
TEST(Registers_ramp_step, ms_25500__is_1) { EXPECT_EQ(ramp_step(25500), 1); }
TEST(Registers_ramp_step, ms_850__is_never_longer_than_asked) { EXPECT_EQ(ramp_step(850), 32); }

TEST(Registers_duty_from_level, level_0__is_0) { EXPECT_EQ(duty_from_level(0.0f), 0); }
TEST(Registers_duty_from_level, level_30_percent__is_77) { EXPECT_EQ(duty_from_level(0.3f), 77); }
TEST(Registers_duty_from_level, level_1__is_255) { EXPECT_EQ(duty_from_level(1.0f), 255); }
TEST(Registers_duty_from_level, below_0__is_0) { EXPECT_EQ(duty_from_level(-0.5f), 0); }
TEST(Registers_duty_from_level, above_1__is_255) { EXPECT_EQ(duty_from_level(1.5f), 255); }
TEST(Registers_duty_from_level, not_a_number__is_255) {
  EXPECT_EQ(duty_from_level(std::numeric_limits<float>::quiet_NaN()), 255);
}

TEST(Registers_config1_rpm_mode_value, edges_3_multiplier_1__is_0x83) { EXPECT_EQ(config1_rpm_mode_value(3, 1), 0x83); }
TEST(Registers_config1_rpm_mode_value, edges_5_multiplier_2__is_0xab) { EXPECT_EQ(config1_rpm_mode_value(5, 2), 0xAB); }

namespace {

void expect_accepted(const Target &target, uint16_t count) {
  EXPECT_EQ(target.result, TargetResult::ACCEPTED);
  EXPECT_EQ(target.count, count);
}

void expect_not_accepted(const Target &target, TargetResult result) {
  EXPECT_EQ(target.result, result);
  EXPECT_EQ(target.count, 0);
}

}  // namespace

TEST(Registers_target_from_rpm, rpm_1000_edges_3__is_accepted_with_count_1966) {
  expect_accepted(target_from_rpm(1000.0f, 3, 1), 1966);
}
TEST(Registers_target_from_rpm, rpm_1000_edges_5__is_accepted_with_count_3932) {
  expect_accepted(target_from_rpm(1000.0f, 5, 1), 3932);
}
TEST(Registers_target_from_rpm, rpm_2000_edges_5_multiplier_2__is_accepted_with_count_3932) {
  expect_accepted(target_from_rpm(2000.0f, 5, 2), 3932);
}
TEST(Registers_target_from_rpm, rpm_560_edges_5__is_accepted_with_count_7022) {
  expect_accepted(target_from_rpm(560.0f, 5, 1), 7022);
}
TEST(Registers_target_from_rpm, rpm_16000__is_accepted_with_count_246) {
  expect_accepted(target_from_rpm(16000.0f, 5, 1), 246);
}
TEST(Registers_target_from_rpm, below_the_lowest_target__is_refused) {
  expect_not_accepted(target_from_rpm(550.0f, 5, 1), TargetResult::REFUSED);
  expect_not_accepted(target_from_rpm(1000.0f, 5, 2), TargetResult::REFUSED);
}
TEST(Registers_target_from_rpm, zero_tiny_or_negative__is_refused) {
  for (float rpm : {0.0f, -0.0f, 1e-30f, -1.0f, -1000.0f, -std::numeric_limits<float>::infinity()})
    expect_not_accepted(target_from_rpm(rpm, 5, 1), TargetResult::REFUSED);
}
TEST(Registers_target_from_rpm, above_16000_or_not_a_number__is_full_speed) {
  for (float rpm : {16001.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
    expect_not_accepted(target_from_rpm(rpm, 5, 1), TargetResult::FULL_SPEED);
}

TEST(Registers_target_bytes, count_1966__are_0x70_and_0x3d) {
  EXPECT_EQ(target_low_byte(1966), 0x70);
  EXPECT_EQ(target_high_byte(1966), 0x3D);
}

TEST(Registers_channel_register, channel_1_and_5__are_0x30_and_0x70) {
  EXPECT_EQ(channel_register(1, REG_FAN_SETTING), 0x30);
  EXPECT_EQ(channel_register(5, REG_FAN_SETTING), 0x70);
}
