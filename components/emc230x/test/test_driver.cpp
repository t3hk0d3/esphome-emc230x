#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "driver.h"
#include "fake_chip.h"

using namespace esphome::emc230x;

namespace {

constexpr uint8_t ALL_CHANNELS[] = {1, 2, 3, 4, 5};

/// The rack fan controller's settings.
Settings rack_settings() {
  Settings settings;
  settings.channels_in_use = 0b01111;
  settings.tach_edges = 3;
  settings.ramp_time_ms = 800;
  return settings;
}

struct Bench {
  explicit Bench(const Settings &settings = rack_settings()) : driver(chip, settings) {}

  FakeChip chip;
  Driver driver;
};

}  // namespace

// --- run_update: start sequence ---

TEST(Driver_run_update, before_the_first_call__has_made_no_access) {
  Bench bench;
  EXPECT_TRUE(bench.chip.accesses.empty());
}

TEST(Driver_run_update, first_update_after_boot__returns_started) {
  Bench bench;
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::STARTED);
}

TEST(Driver_run_update, first_update_after_boot__writes_in_the_fail_safe_order) {
  Bench bench;
  bench.driver.run_update(0);
  const std::vector<uint8_t> writes = bench.chip.written_addresses();
  ASSERT_GE(writes.size(), 18u);

  EXPECT_EQ(writes[0], 0x20);

  // Everything that could keep full speed from being full
  std::vector<uint8_t> before_speeds(writes.begin() + 1, writes.begin() + 13);
  std::sort(before_speeds.begin(), before_speeds.end());
  EXPECT_EQ(before_speeds,
            (std::vector<uint8_t>{0x2A, 0x2B, 0x32, 0x33, 0x42, 0x43, 0x52, 0x53, 0x62, 0x63, 0x72, 0x73}));

  EXPECT_EQ(std::vector<uint8_t>(writes.begin() + 13, writes.begin() + 18),
            (std::vector<uint8_t>{0x30, 0x40, 0x50, 0x60, 0x70}));

  std::vector<uint8_t> after_speeds(writes.begin() + 18, writes.end());
  std::sort(after_speeds.begin(), after_speeds.end());
  EXPECT_EQ(after_speeds, (std::vector<uint8_t>{0x29, 0x2C, 0x2D, 0x31, 0x33, 0x37, 0x39, 0x41, 0x43, 0x47, 0x49, 0x51,
                                                0x53, 0x57, 0x59, 0x61, 0x63, 0x67, 0x69, 0x71, 0x73, 0x77, 0x79}));
}

TEST(Driver_run_update, first_update_after_boot__puts_every_channel_at_full_speed) {
  Bench bench;
  bench.driver.run_update(0);
  for (uint8_t channel : ALL_CHANNELS)
    EXPECT_EQ(bench.chip.effective_duty(channel), 255) << "channel " << int(channel);
}

TEST(Driver_run_update, first_update_after_boot__reads_back_every_register_it_wrote) {
  Bench bench;
  bench.driver.run_update(0);
  for (uint8_t address : bench.chip.written_addresses()) {
    EXPECT_TRUE(std::any_of(
        bench.chip.accesses.begin(), bench.chip.accesses.end(),
        [address](const Access &access) { return access.kind == Access::Kind::READ && access.address == address; }))
        << std::hex << int(address);
  }
}

TEST(Driver_run_update, first_update_after_boot__leaves_the_settings_in_the_chip) {
  Settings settings = rack_settings();
  settings.pwm_frequency = PwmFrequency::HZ_4882;
  settings.fan_alerts = true;
  Bench bench(settings);
  bench.driver.run_update(0);

  const auto &registers = bench.chip.registers;
  EXPECT_EQ(registers[0x20], 0x60);
  EXPECT_EQ(registers[0x29], 0x0F);
  EXPECT_EQ(registers[0x2A], 0x00);
  EXPECT_EQ(registers[0x2B], 0x00);
  EXPECT_EQ(registers[0x2C], 0x0A);
  EXPECT_EQ(registers[0x2D], 0x2A);
  for (uint8_t base = 0x30; base <= 0x70; base += 0x10) {
    SCOPED_TRACE(int(base));
    EXPECT_EQ(registers[base + 1], 0x01);
    EXPECT_EQ(registers[base + 2], 0x00);
    EXPECT_EQ(registers[base + 3], 0x68);
    EXPECT_EQ(registers[base + 7], 32);
    EXPECT_EQ(registers[base + 9], 0xF5);
  }
}

TEST(Driver_run_update, default_settings__match_the_yaml_defaults) {
  Bench bench{Settings{}};
  bench.driver.run_update(0);
  EXPECT_EQ(bench.chip.registers[0x20], 0x60);
  EXPECT_EQ(bench.chip.registers[0x29], 0x00);
  EXPECT_EQ(bench.chip.registers[0x2D], 0x00);
  EXPECT_EQ(bench.chip.registers[0x32], 0x08);  // 5 edges, multiplier 1
  EXPECT_EQ(bench.chip.registers[0x33], 0x28);  // noise filter, no ramp
  EXPECT_EQ(bench.chip.registers[0x37], 0x10);
}

TEST(Driver_run_update, noise_filter_off__clears_its_bit) {
  Settings settings;
  settings.noise_filter = false;
  Bench bench(settings);
  bench.driver.run_update(0);
  EXPECT_EQ(bench.chip.registers[0x33], 0x08);
}

TEST(Driver_run_update, watchdog_off__clears_its_bit) {
  Settings settings;
  settings.watchdog = false;
  Bench bench(settings);
  bench.driver.run_update(0);
  EXPECT_EQ(bench.chip.registers[0x20], 0x40);
}

TEST(Driver_run_update, first_update_after_boot__gives_no_reading) {
  Bench bench;
  bench.chip.set_count(1, 1966);
  bench.driver.run_update(0);
  EXPECT_EQ(bench.driver.get_rpm(1).state, RpmState::NO_READING);
}

TEST(Driver_run_update, chip_was_in_rpm_mode__every_channel_is_at_full_speed) {
  Bench bench;
  for (uint8_t base = 0x30; base <= 0x70; base += 0x10) {
    bench.chip.registers[base] = 40;
    bench.chip.registers[base + 2] = 0xAB;
  }
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::STARTED);
  for (uint8_t channel : ALL_CHANNELS)
    EXPECT_EQ(bench.chip.effective_duty(channel), 255) << "channel " << int(channel);
}

TEST(Driver_run_update, chip_had_inverted_polarity__every_channel_is_at_full_speed) {
  Bench bench;
  bench.chip.registers[0x2A] = 0x1F;
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::STARTED);
  for (uint8_t channel : ALL_CHANNELS)
    EXPECT_EQ(bench.chip.effective_duty(channel), 255) << "channel " << int(channel);
}

TEST(Driver_run_update, ramp_that_never_moves_at_low_speed__every_channel_is_at_full_speed) {
  Bench bench;
  bench.chip.ramp_is_stuck = true;
  for (uint8_t base = 0x30; base <= 0x70; base += 0x10) {
    bench.chip.registers[base] = 40;
    bench.chip.registers[base + 3] = 0x68;
  }
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::STARTED);
  for (uint8_t channel : ALL_CHANNELS)
    EXPECT_EQ(bench.chip.effective_duty(channel), 255) << "channel " << int(channel);
}

TEST(Driver_run_update, setting_not_stored__returns_failed_and_names_the_register) {
  Bench bench;
  bench.chip.not_stored = 0x37;
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::NOT_STORED);
  EXPECT_EQ(bench.driver.last_failure().address, 0x37);
  EXPECT_EQ(bench.driver.last_failure().expected, 32);
  EXPECT_EQ(bench.driver.last_failure().actual, 0x10);
}

TEST(Driver_run_update, full_speed_not_stored__returns_failed) {
  Bench bench;
  bench.chip.not_stored = 0x40;
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().address, 0x40);
}

TEST(Driver_run_update, unused_bits_read_as_1__are_ignored) {
  class NoisyChip : public FakeChip {
   public:
    bool read(uint8_t address, uint8_t *data, size_t length) override {
      const bool ok = FakeChip::read(address, data, length);
      if (address == 0x20)
        data[0] |= 0x1C;
      return ok;
    }
  } chip;
  Driver driver(chip, rack_settings());
  EXPECT_EQ(driver.run_update(0), UpdateResult::STARTED);
}
