#include <gtest/gtest.h>

#include <optional>

#include "fan_level.h"

using namespace esphome::emc230x;

constexpr FanLevel FULL{true, 100};

namespace esphome::emc230x {
void PrintTo(const FanLevel &level, std::ostream *out) { *out << (level.on ? "on " : "off ") << int(level.speed); }
}  // namespace esphome::emc230x

TEST(FanLevel_level_at_start, nothing_restored__is_full_speed) {
  EXPECT_EQ(level_at_start(false, false, 0), FULL);
  EXPECT_EQ(level_at_start(false, true, 40), FULL);
}
TEST(FanLevel_level_at_start, usual_speed__is_as_restored) {
  for (int speed : {1, 40, 100}) {
    EXPECT_EQ(level_at_start(true, true, speed), (FanLevel{true, uint8_t(speed)}));
    EXPECT_EQ(level_at_start(true, false, speed), (FanLevel{false, uint8_t(speed)}));
  }
}
TEST(FanLevel_level_at_start, on_with_speed_0__is_full_speed) { EXPECT_EQ(level_at_start(true, true, 0), FULL); }
TEST(FanLevel_level_at_start, off_with_speed_0__is_off) {
  EXPECT_EQ(level_at_start(true, false, 0), (FanLevel{false, 0}));
}
TEST(FanLevel_level_at_start, speed_out_of_range__is_limited) {
  EXPECT_EQ(level_at_start(true, true, 101), FULL);
  EXPECT_EQ(level_at_start(true, true, 256), FULL);
  EXPECT_EQ(level_at_start(true, false, 300), (FanLevel{false, 100}));
  EXPECT_EQ(level_at_start(true, true, -1), FULL);
  EXPECT_EQ(level_at_start(true, false, -1), (FanLevel{false, 0}));
}

TEST(FanLevel_level_after_call, speed_while_on__is_set) {
  EXPECT_EQ(level_after_call({true, 40}, std::nullopt, 60), (FanLevel{true, 60}));
}
TEST(FanLevel_level_after_call, on_with_a_speed__is_both) {
  EXPECT_EQ(level_after_call({false, 40}, true, 60), (FanLevel{true, 60}));
}
TEST(FanLevel_level_after_call, on_without_a_speed__takes_the_last_one) {
  EXPECT_EQ(level_after_call({false, 40}, true, std::nullopt), (FanLevel{true, 40}));
}
TEST(FanLevel_level_after_call, on_without_any_speed__is_full_speed) {
  EXPECT_EQ(level_after_call({false, 0}, true, std::nullopt), FULL);
}
TEST(FanLevel_level_after_call, off__keeps_the_speed) {
  EXPECT_EQ(level_after_call({true, 40}, false, std::nullopt), (FanLevel{false, 40}));
}
TEST(FanLevel_level_after_call, off_with_a_speed__keeps_the_new_speed) {
  EXPECT_EQ(level_after_call({true, 40}, false, 60), (FanLevel{false, 60}));
}
TEST(FanLevel_level_after_call, speed_while_off__stays_off) {
  EXPECT_EQ(level_after_call({false, 40}, std::nullopt, 60), (FanLevel{false, 60}));
}
TEST(FanLevel_level_after_call, nothing_set__changes_nothing) {
  EXPECT_EQ(level_after_call({true, 40}, std::nullopt, std::nullopt), (FanLevel{true, 40}));
}
TEST(FanLevel_level_after_call, speed_out_of_range__is_limited) {
  EXPECT_EQ(level_after_call({true, 40}, std::nullopt, 0), (FanLevel{true, 1}));
  EXPECT_EQ(level_after_call({true, 40}, std::nullopt, 300), FULL);
}

TEST(FanLevel_duty_from_fan, off__is_0) { EXPECT_EQ(duty_from_fan({false, 60}), 0); }
TEST(FanLevel_duty_from_fan, on__is_the_percentage) {
  EXPECT_EQ(duty_from_fan({true, 1}), 3);
  EXPECT_EQ(duty_from_fan({true, 50}), 128);
  EXPECT_EQ(duty_from_fan({true, 100}), 255);
}
