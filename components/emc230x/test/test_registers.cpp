#include <gtest/gtest.h>

#include <limits>

#include "registers.h"

using namespace esphome::emc230x;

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

TEST(Registers_channel_register, channel_1_and_5__are_0x30_and_0x70) {
  EXPECT_EQ(channel_register(1, REG_FAN_SETTING), 0x30);
  EXPECT_EQ(channel_register(5, REG_FAN_SETTING), 0x70);
}
