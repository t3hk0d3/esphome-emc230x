#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "driver.h"
#include "fake_bus.h"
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
  settings.stagger_time_ms = 0;
  return settings;
}

struct Bench {
  explicit Bench(const Settings &settings = rack_settings()) : driver(chip, settings) {}

  FakeChip chip;
  Driver driver;
  uint32_t now{0};  // of the last update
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

  // Everything that could keep full speed from being full goes first. When RPM mode ends, the chip falls back to an old
  // speed, so full speed follows for each channel at once.
  EXPECT_EQ(std::vector<uint8_t>(writes.begin(), writes.begin() + 18),
            (std::vector<uint8_t>{0x20, 0x2A, 0x2B, 0x33, 0x32, 0x30, 0x43, 0x42, 0x40, 0x53, 0x52, 0x50, 0x63, 0x62,
                                  0x60, 0x73, 0x72, 0x70}));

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

TEST(Driver_run_update, chip_was_in_rpm_mode_and_any_transfer_fails__at_most_one_channel_is_at_its_old_speed) {
  size_t transfers = 1;
  for (size_t k = 0; k < transfers; k++) {
    SCOPED_TRACE("transfer " + std::to_string(k));
    Bench bench;
    for (uint8_t base = 0x30; base <= 0x70; base += 0x10) {
      bench.chip.registers[base] = 40;
      bench.chip.registers[base + 2] = 0xAB;
    }
    if (k > 0)  // the first round counts the transfers
      bench.chip.fail_transfer(k - 1);
    bench.driver.run_update(0);
    if (k == 0)
      transfers = bench.chip.accesses.size() + 1;
    EXPECT_LE(std::count_if(std::begin(ALL_CHANNELS), std::end(ALL_CHANNELS),
                            [&bench](uint8_t channel) {
                              return !bench.chip.is_in_rpm_mode(channel) && bench.chip.effective_duty(channel) < 255;
                            }),
              1);
  }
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
    bool read(uint8_t device, uint8_t address, uint8_t *data, size_t length) override {
      const bool ok = FakeChip::read(device, address, data, length);
      if (address == 0x20)
        data[0] |= 0x1C;
      return ok;
    }
  } chip;
  Driver driver(chip, rack_settings());
  EXPECT_EQ(driver.run_update(0), UpdateResult::STARTED);
}

// --- run_update: normal ---

namespace {

/// A bench whose start sequence has run, so that the next update is a normal one. The access list is empty.
struct StartedBench : Bench {
  explicit StartedBench(const Settings &settings = rack_settings()) : Bench(settings) {
    EXPECT_EQ(this->driver.run_update(0), UpdateResult::STARTED);
    this->chip.accesses.clear();
  }
};

void expect_no_readings(const Driver &driver) {
  for (uint8_t channel : ALL_CHANNELS) {
    EXPECT_EQ(driver.get_rpm(channel).state, RpmState::NO_READING) << "channel " << int(channel);
    EXPECT_FALSE(driver.is_stalled(channel)) << "channel " << int(channel);
  }
}

}  // namespace

TEST(Driver_run_update, second_update__returns_ok) {
  StartedBench bench;
  EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::OK);
}

TEST(Driver_run_update, second_update__reads_the_status_right_after_the_configuration) {
  StartedBench bench;
  bench.chip.registers[0x26] = 0x01;
  bench.driver.run_update(1000);
  ASSERT_GE(bench.chip.accesses.size(), 3u);
  EXPECT_EQ(bench.chip.accesses[0].address, 0x20);
  EXPECT_EQ(bench.chip.accesses[1].address, 0x24);
  EXPECT_EQ(bench.chip.registers[0x26], 0x00);  // read in the same transfer, which clears it
  EXPECT_EQ(bench.chip.accesses[2].address, 0x32);
}

TEST(Driver_run_update, first_update_after_boot__does_not_write_the_callers_speeds) {
  Bench bench;
  EXPECT_TRUE(bench.driver.set_duty(1, 77));
  bench.driver.run_update(0);
  EXPECT_EQ(bench.chip.registers[0x30], 255);
}

TEST(Driver_run_update, second_update__writes_the_callers_speeds) {
  StartedBench bench;
  for (uint8_t channel : {1, 2, 3, 4})
    EXPECT_TRUE(bench.driver.set_duty(channel, channel * 10));
  bench.driver.run_update(1000);
  for (uint8_t channel : {1, 2, 3, 4})
    EXPECT_EQ(bench.chip.effective_duty(channel), channel * 10);
}

TEST(Driver_run_update, second_update__leaves_unused_channels_alone) {
  StartedBench bench;
  bench.driver.run_update(1000);
  for (const Access &access : bench.chip.accesses)
    EXPECT_NE(access.address & 0xF0, 0x70);
  EXPECT_EQ(bench.chip.effective_duty(5), 255);
}

TEST(Driver_run_update, second_update__writes_only_speeds_and_writes_them_last) {
  StartedBench bench;
  bench.driver.run_update(1000);
  const auto &accesses = bench.chip.accesses;
  ASSERT_GE(accesses.size(), 4u);
  std::vector<uint8_t> last;
  for (auto it = accesses.end() - 4; it != accesses.end(); ++it) {
    EXPECT_EQ(it->kind, Access::Kind::WRITE);
    last.push_back(it->address);
  }
  EXPECT_EQ(last, (std::vector<uint8_t>{0x30, 0x40, 0x50, 0x60}));
  EXPECT_EQ(bench.chip.written_addresses(), last);
}

TEST(Driver_run_update, speeds_unchanged__are_written_again) {
  StartedBench bench;
  bench.driver.run_update(1000);
  bench.chip.accesses.clear();
  bench.driver.run_update(2000);
  EXPECT_EQ(bench.chip.written_addresses(), (std::vector<uint8_t>{0x30, 0x40, 0x50, 0x60}));
}

TEST(Driver_run_update, speed_never_set__stays_at_full) {
  StartedBench bench;
  bench.driver.set_duty(1, 77);
  bench.driver.run_update(1000);
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
}

TEST(Driver_run_update, fan_turning__gives_its_speed) {
  StartedBench bench;
  bench.chip.set_count(2, 1966);
  bench.driver.run_update(1000);
  EXPECT_EQ(bench.driver.get_rpm(2).state, RpmState::TURNING);
  EXPECT_NEAR(bench.driver.get_rpm(2).rpm, 1000.0f, 1.0f);
}

TEST(Driver_run_update, fan_stopped__gives_stopped) {
  StartedBench bench;
  bench.driver.run_update(1000);
  EXPECT_EQ(bench.driver.get_rpm(2).state, RpmState::STOPPED);
}

TEST(Driver_run_update, unknown_channel__gives_no_reading) {
  StartedBench bench;
  bench.driver.run_update(1000);
  for (uint8_t channel : {0, 5, 6, 255}) {
    EXPECT_EQ(bench.driver.get_rpm(channel).state, RpmState::NO_READING) << int(channel);
    EXPECT_FALSE(bench.driver.is_stalled(channel)) << int(channel);
  }
}

TEST(Driver_run_update, stall_flag_of_channel_2__is_reported_for_channel_2_only) {
  StartedBench bench;
  bench.chip.registers[0x25] = 0b00010;
  bench.driver.run_update(1000);
  EXPECT_FALSE(bench.driver.is_stalled(1));
  EXPECT_TRUE(bench.driver.is_stalled(2));
  EXPECT_FALSE(bench.driver.is_stalled(3));
}

TEST(Driver_run_update, watchdog_had_expired__is_reported_once) {
  StartedBench bench;
  EXPECT_FALSE(bench.driver.take_watchdog_expired());
  bench.chip.registers[0x24] = 0x80;
  bench.driver.run_update(1000);
  EXPECT_TRUE(bench.driver.take_watchdog_expired());
  EXPECT_FALSE(bench.driver.take_watchdog_expired());
}

// --- run_update: errors ---

namespace {

/// Fails every transfer of one update in turn, each time on a fresh bench. The next good update must have every channel
/// at full speed.
template<typename MakeBench>
void expect_every_failed_transfer_ends_the_update(MakeBench make_bench) {
  size_t transfers;
  {
    auto bench = make_bench();
    bench->driver.run_update(bench->now + 1000);
    transfers = bench->chip.accesses.size();
  }
  ASSERT_GT(transfers, 10u);
  for (size_t k = 0; k < transfers; k++) {
    SCOPED_TRACE("transfer " + std::to_string(k));
    auto bench = make_bench();
    bench->chip.fail_transfer(k);
    EXPECT_EQ(bench->driver.run_update(bench->now + 1000), UpdateResult::FAILED);
    EXPECT_EQ(bench->chip.accesses.size(), k + 1);
    EXPECT_EQ(bench->driver.get_failed_transfers(), 1u);
    EXPECT_EQ(bench->driver.get_chip_resets(), 0u);
    EXPECT_EQ(bench->driver.last_failure().kind, Failure::Kind::TRANSFER);
    EXPECT_EQ(bench->driver.last_failure().address, bench->chip.accesses.back().address);
    expect_no_readings(bench->driver);

    EXPECT_EQ(bench->driver.run_update(bench->now + 2000), UpdateResult::STARTED);
    for (uint8_t channel : ALL_CHANNELS)
      EXPECT_EQ(bench->chip.effective_duty(channel), 255) << "channel " << int(channel);
  }
}

}  // namespace

TEST(Driver_run_update, any_transfer_of_the_start_sequence_fails__ends_the_update) {
  expect_every_failed_transfer_ends_the_update([] { return std::make_unique<Bench>(); });
}

TEST(Driver_run_update, any_transfer_of_a_normal_update_fails__ends_the_update) {
  expect_every_failed_transfer_ends_the_update([] {
    auto bench = std::make_unique<StartedBench>();
    bench->chip.set_count(1, 1966);
    bench->chip.registers[0x25] = 0b00001;
    return bench;
  });
}

TEST(Driver_run_update, update_fails_after_a_good_one__takes_the_readings_back) {
  StartedBench bench;
  bench.chip.set_count(1, 1966);
  bench.chip.registers[0x25] = 0b00001;
  bench.driver.run_update(1000);
  ASSERT_TRUE(bench.driver.is_stalled(1));
  bench.chip.silent = true;
  bench.driver.run_update(2000);
  expect_no_readings(bench.driver);
}

TEST(Driver_run_update, a_read_fails__no_speed_was_written) {
  StartedBench bench;
  bench.driver.run_update(1000);
  const size_t reads = bench.chip.accesses.size() - bench.chip.written_addresses().size();
  for (size_t k = 0; k < reads; k++) {
    StartedBench failing;
    failing.driver.set_duty(1, 20);
    failing.chip.fail_transfer(k);
    failing.driver.run_update(1000);
    EXPECT_TRUE(failing.chip.written_addresses().empty()) << "transfer " << k;
  }
}

TEST(Driver_run_update, update_after_a_failed_one__runs_the_start_sequence) {
  StartedBench bench;
  bench.driver.set_duty(1, 20);
  bench.driver.run_update(1000);
  bench.chip.fail_transfer(0);
  EXPECT_EQ(bench.driver.run_update(2000), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.run_update(3000), UpdateResult::STARTED);
  EXPECT_EQ(bench.chip.effective_duty(1), 255);
  EXPECT_EQ(bench.driver.run_update(4000), UpdateResult::OK);
  EXPECT_EQ(bench.chip.effective_duty(1), 20);
}

TEST(Driver_run_update, chip_reset_by_itself__is_noticed_and_started_again) {
  StartedBench bench;
  bench.driver.run_update(1000);
  bench.chip.reset();
  EXPECT_EQ(bench.driver.run_update(2000), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.get_chip_resets(), 1u);
  EXPECT_EQ(bench.driver.get_failed_transfers(), 0u);
  EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::SETTINGS_LOST);
  EXPECT_EQ(bench.driver.run_update(3000), UpdateResult::STARTED);
  EXPECT_EQ(bench.driver.run_update(4000), UpdateResult::OK);
}

TEST(Driver_run_update, configuration_1_of_a_used_channel_changed__counts_as_a_reset) {
  for (uint8_t address : {0x32, 0x42, 0x52, 0x62}) {
    StartedBench bench;
    bench.chip.registers[address] = 0x2B;
    EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::FAILED) << int(address);
    EXPECT_EQ(bench.driver.get_chip_resets(), 1u) << int(address);
  }
}

TEST(Driver_run_update, setting_not_stored__does_not_count_as_a_reset) {
  Bench bench;
  bench.chip.not_stored = 0x37;
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.get_chip_resets(), 0u);
  EXPECT_EQ(bench.driver.get_failed_transfers(), 0u);
}

// --- set_duty ---

TEST(Driver_set_duty, channel_not_in_use__is_refused_and_stays_at_full) {
  Bench bench;
  for (uint8_t channel : {0, 5, 6, 255})
    EXPECT_FALSE(bench.driver.set_duty(channel, 10)) << int(channel);
  bench.driver.run_update(0);
  bench.driver.run_update(1000);
  for (uint8_t channel : ALL_CHANNELS)
    EXPECT_EQ(bench.chip.effective_duty(channel), 255) << int(channel);
}

// --- set_target_rpm ---

namespace {

/// Fans 1 to 4 turn, and their counts jitter as those of real fans do. The access list is empty.
struct TurningBench : StartedBench {
  explicit TurningBench(const Settings &settings = rack_settings()) : StartedBench(settings) { this->measure(); }

  void measure() {
    this->jitter = !this->jitter;
    for (uint8_t channel : {1, 2, 3, 4}) {
      const uint16_t count = this->counts[channel - 1];
      this->chip.set_count(channel, this->frozen || count == 8191 ? count : count + this->jitter);
    }
  }

  /// One more update, 1 s later. Afterwards the access list holds only this update.
  UpdateResult update(uint32_t after_ms = 1000) {
    this->now += after_ms;
    this->measure();
    this->chip.accesses.clear();
    return this->driver.run_update(this->now);
  }

  std::array<uint16_t, 4> counts{1500, 1500, 1500, 1500};  // 1311 RPM with 3 edges; 8191 is a stopped fan
  bool frozen{false};
  bool jitter{false};
};

/// The chip holds 1000 RPM on channel 2. The access list is empty.
struct HandedOverBench : TurningBench {
  explicit HandedOverBench(const Settings &settings = rack_settings()) : TurningBench(settings) {
    EXPECT_EQ(this->driver.set_target_rpm(2, 1000.0f), TargetResult::ACCEPTED);
    EXPECT_EQ(this->update(), UpdateResult::OK);
    EXPECT_TRUE(this->driver.is_rpm_controlled(2));
    this->chip.accesses.clear();
  }
};

using Writes = std::vector<std::pair<uint8_t, uint8_t>>;

/// Address and value of every write to the registers of a channel, in order
Writes writes_to_channel(const FakeChip &chip, uint8_t channel) {
  Writes result;
  for (const Access &access : chip.accesses) {
    if (access.kind == Access::Kind::WRITE && access.address >> 4 == channel + 2)
      result.emplace_back(access.address, access.value);
  }
  return result;
}

void expect_writes_of_channel_are_read_back(const FakeChip &chip, uint8_t channel) {
  for (auto write = chip.accesses.begin(); write != chip.accesses.end(); ++write) {
    if (write->kind != Access::Kind::WRITE || write->address >> 4 != channel + 2)
      continue;
    EXPECT_TRUE(std::any_of(write, chip.accesses.end(),
                            [write](const Access &access) {
                              return access.kind == Access::Kind::READ && access.address == write->address;
                            }))
        << std::hex << int(write->address);
  }
}

constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();

}  // namespace

TEST(Driver_set_target_rpm, reachable_speed__is_accepted_and_makes_no_access) {
  StartedBench bench;
  EXPECT_EQ(bench.driver.set_target_rpm(1, 1000.0f), TargetResult::ACCEPTED);
  EXPECT_TRUE(bench.chip.accesses.empty());
}

TEST(Driver_set_target_rpm, channel_not_in_use__is_refused) {
  TurningBench bench;
  for (uint8_t channel : {0, 5, 6, 255}) {
    EXPECT_EQ(bench.driver.set_target_rpm(channel, 1000.0f), TargetResult::REFUSED) << int(channel);
    EXPECT_EQ(bench.driver.set_target_rpm(channel, NOT_A_NUMBER), TargetResult::REFUSED) << int(channel);
    EXPECT_FALSE(bench.driver.is_rpm_controlled(channel)) << int(channel);
  }
  bench.update();
  EXPECT_FALSE(bench.chip.is_in_rpm_mode(5));
}

TEST(Driver_set_target_rpm, below_the_lowest_target__is_refused_and_keeps_the_percentage) {
  TurningBench bench;
  bench.driver.set_duty(2, 77);
  EXPECT_EQ(bench.driver.set_target_rpm(2, 200.0f), TargetResult::REFUSED);
  bench.update();
  EXPECT_EQ(bench.chip.effective_duty(2), 77);
}

TEST(Driver_set_target_rpm, below_the_lowest_target__is_refused_and_keeps_the_old_target) {
  HandedOverBench bench;
  EXPECT_EQ(bench.driver.set_target_rpm(2, 0.0f), TargetResult::REFUSED);
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.applied_targets[1], 1966);
}

TEST(Driver_set_target_rpm, not_a_number_or_above_16000__gives_full_speed) {
  for (float rpm : {NOT_A_NUMBER, 16001.0f}) {
    TurningBench from_percentage;
    from_percentage.driver.set_duty(2, 77);
    EXPECT_EQ(from_percentage.driver.set_target_rpm(2, rpm), TargetResult::FULL_SPEED);
    from_percentage.update();
    EXPECT_EQ(from_percentage.chip.effective_duty(2), 255);

    HandedOverBench from_target;
    EXPECT_EQ(from_target.driver.set_target_rpm(2, rpm), TargetResult::FULL_SPEED);
    from_target.update();
    EXPECT_EQ(from_target.chip.effective_duty(2), 255);
    EXPECT_FALSE(from_target.driver.is_rpm_controlled(2));
  }
}

TEST(Driver_set_target_rpm, before_the_first_update__starts_at_full_speed_and_is_handed_over_by_the_second) {
  Bench bench;
  for (uint8_t channel : ALL_CHANNELS)
    bench.chip.set_count(channel, 1500);
  EXPECT_EQ(bench.driver.set_target_rpm(2, 1000.0f), TargetResult::ACCEPTED);
  EXPECT_EQ(bench.driver.run_update(0), UpdateResult::STARTED);
  for (uint8_t channel : ALL_CHANNELS)
    EXPECT_EQ(bench.chip.effective_duty(channel), 255) << "channel " << int(channel);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::OK);
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

// --- run_update: handover ---

TEST(Driver_run_update, target_and_fan_turning__chip_holds_the_target) {
  Settings settings = rack_settings();
  settings.min_drive = 128;
  TurningBench bench(settings);
  for (uint8_t offset : {5, 6, 7, 8})  // left behind by other firmware
    bench.chip.registers[0x40 + offset] = 0;
  bench.driver.set_target_rpm(2, 1000.0f);
  EXPECT_EQ(bench.update(), UpdateResult::OK);

  const auto &registers = bench.chip.registers;
  EXPECT_EQ(registers[0x42], 0x83);
  EXPECT_EQ(registers[0x43], 0x28);
  EXPECT_EQ(registers[0x45], 0x2A);
  EXPECT_EQ(registers[0x46], 0x19);
  EXPECT_EQ(registers[0x47], 0x10);
  EXPECT_EQ(registers[0x48], 128);
  EXPECT_EQ(registers[0x4C], 0x70);
  EXPECT_EQ(registers[0x4D], 0x3D);
  EXPECT_EQ(bench.chip.applied_targets[1], 1966);
}

TEST(Driver_run_update, target_and_fan_turning__only_that_channel_is_rpm_controlled) {
  HandedOverBench bench;
  for (uint8_t channel : ALL_CHANNELS) {
    EXPECT_EQ(bench.driver.is_rpm_controlled(channel), channel == 2) << int(channel);
    EXPECT_EQ(bench.chip.is_in_rpm_mode(channel), channel == 2) << int(channel);
  }
}

TEST(Driver_run_update, handover__switches_rpm_mode_on_last_and_writes_no_speed) {
  TurningBench bench;
  bench.driver.set_duty(2, 77);
  bench.update();
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.update();
  std::vector<uint8_t> addresses;
  for (const auto &[address, value] : writes_to_channel(bench.chip, 2))
    addresses.push_back(address);
  ASSERT_FALSE(addresses.empty());
  EXPECT_EQ(addresses.back(), 0x42);
  EXPECT_EQ(std::count(addresses.begin(), addresses.end(), 0x42), 1);
  EXPECT_EQ(std::count(addresses.begin(), addresses.end(), 0x40), 0);
  EXPECT_LT(std::find(addresses.begin(), addresses.end(), 0x4C), std::find(addresses.begin(), addresses.end(), 0x4D));
}

TEST(Driver_run_update, handover__is_read_back) {
  TurningBench bench;
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.update();
  ASSERT_EQ(writes_to_channel(bench.chip, 2).size(), 8u);
  expect_writes_of_channel_are_read_back(bench.chip, 2);
}

namespace {

struct BadSignal {
  const char *name;
  uint16_t count;
  uint8_t stall_status;
  uint8_t spin_up_status;
};

constexpr BadSignal BAD_SIGNALS[] = {
    {"stopped", 8191, 0, 0},          {"too slow", 7841, 0, 0},           {"impossibly fast", 110, 0, 0},
    {"stall flag", 1500, 0b00010, 0}, {"spin-up flag", 1500, 0, 0b00010},
};

}  // namespace

TEST(Driver_run_update, target_without_a_good_signal__gives_full_speed_until_the_fan_turns) {
  for (const BadSignal &signal : BAD_SIGNALS) {
    SCOPED_TRACE(signal.name);
    TurningBench bench;
    bench.driver.set_duty(2, 77);
    bench.update();
    bench.driver.set_target_rpm(2, 1000.0f);
    bench.counts[1] = signal.count;
    bench.chip.registers[0x25] = signal.stall_status;
    bench.chip.registers[0x26] = signal.spin_up_status;
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x40, 255}}));
    EXPECT_FALSE(bench.driver.is_rpm_controlled(2));

    bench.counts[1] = 1500;
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
  }
}

TEST(Driver_run_update, flags_of_another_channel__do_not_prevent_the_handover) {
  TurningBench bench;
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.chip.registers[0x25] = 0b11101;
  bench.chip.registers[0x26] = 0b11101;
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, percentage_and_target_on_different_channels__each_gets_its_own) {
  HandedOverBench bench;
  bench.driver.set_duty(1, 77);
  for (int i = 0; i < 2; i++) {
    bench.update();
    EXPECT_EQ(writes_to_channel(bench.chip, 1), (Writes{{0x30, 77}}));
    EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
    EXPECT_FALSE(bench.driver.is_rpm_controlled(1));
  }
}

TEST(Driver_run_update, percentage_then_target_before_the_update__percentage_is_never_written) {
  TurningBench bench;
  bench.driver.set_duty(2, 77);
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
  EXPECT_NE(bench.chip.registers[0x40], 77);
}

TEST(Driver_run_update, target_then_percentage_before_the_update__rpm_mode_is_never_switched_on) {
  TurningBench bench;
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.driver.set_duty(2, 77);
  bench.update();
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x40, 77}}));
}

TEST(Driver_run_update, handover_not_stored__returns_failed_and_counts_no_reset) {
  for (uint8_t address : {0x4C, 0x4D, 0x42}) {
    SCOPED_TRACE(int(address));
    TurningBench bench;
    bench.driver.set_target_rpm(2, 1000.0f);
    bench.chip.not_stored = address;
    EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::NOT_STORED);
    EXPECT_EQ(bench.driver.last_failure().address, address);
    EXPECT_EQ(bench.driver.get_chip_resets(), 0u);
    EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  }
}

TEST(Driver_run_update, any_transfer_of_a_handover_fails__ends_the_update) {
  expect_every_failed_transfer_ends_the_update([] {
    auto bench = std::make_unique<TurningBench>();
    bench->driver.set_duty(1, 20);
    bench->driver.set_target_rpm(2, 1000.0f);
    return bench;
  });
}

// --- run_update: handed over ---

TEST(Driver_run_update, handed_over_and_nothing_changed__writes_nothing_to_the_channel) {
  HandedOverBench bench;
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), Writes{});
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, same_target_again__writes_nothing_to_the_channel) {
  HandedOverBench bench;
  bench.driver.set_target_rpm(2, 1000.0f);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), Writes{});
}

TEST(Driver_run_update, new_target__writes_only_its_two_bytes) {
  HandedOverBench bench;
  bench.driver.set_target_rpm(2, 2000.0f);  // count 983
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x4C, 0xB8}, {0x4D, 0x1E}}));
  EXPECT_EQ(bench.chip.applied_targets[1], 983);
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.update(), UpdateResult::OK);
}

TEST(Driver_run_update, new_target_not_stored__returns_failed_and_counts_no_reset) {
  HandedOverBench bench;
  bench.driver.set_target_rpm(2, 2000.0f);
  bench.chip.not_stored = 0x4D;
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::NOT_STORED);
  EXPECT_EQ(bench.driver.get_chip_resets(), 0u);
}

TEST(Driver_run_update, back_to_a_percentage__ends_rpm_mode_and_restores_the_ramp) {
  HandedOverBench bench;
  bench.driver.set_duty(2, 77);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x42, 0x00}, {0x40, 77}, {0x47, 32}, {0x43, 0x68}}));
  expect_writes_of_channel_are_read_back(bench.chip, 2);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));

  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x40, 77}}));
}

TEST(Driver_run_update, any_transfer_of_the_way_back_to_a_percentage_fails__ends_the_update) {
  expect_every_failed_transfer_ends_the_update([] {
    auto bench = std::make_unique<HandedOverBench>();
    bench->driver.set_duty(2, 77);
    return bench;
  });
}

TEST(Driver_run_update, target_or_configuration_1_changed_by_itself__counts_as_a_reset) {
  for (uint8_t address : {0x42, 0x4C, 0x4D}) {
    SCOPED_TRACE(int(address));
    HandedOverBench bench;
    bench.chip.registers[address] ^= 0x80;
    EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    EXPECT_EQ(bench.driver.get_chip_resets(), 1u);
    EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::SETTINGS_LOST);
  }
}

TEST(Driver_run_update, handed_over_and_an_update_fails__starts_and_hands_over_again) {
  HandedOverBench bench;
  bench.chip.fail_transfer(0);
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, handed_over_and_an_update_fails_and_a_new_percentage__writes_only_the_percentage) {
  HandedOverBench bench;
  bench.chip.fail_transfer(0);
  bench.update();
  bench.driver.set_duty(2, 77);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.chip.registers[0x43], 0x68);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x40, 77}}));
}

TEST(Driver_run_update, handed_over_and_the_watchdog_expired__goes_to_full_speed_and_is_handed_over_again) {
  for (bool clears_rpm_mode : {true, false}) {
    SCOPED_TRACE(clears_rpm_mode);
    HandedOverBench bench;
    bench.chip.expire_watchdog(clears_rpm_mode);
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_EQ(bench.driver.get_chip_resets(), 0u);
    EXPECT_TRUE(bench.driver.take_watchdog_expired());
    EXPECT_FALSE(bench.driver.take_watchdog_expired());
    EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x42, 0x00}, {0x40, 255}}));
    EXPECT_EQ(bench.chip.effective_duty(2), 255);
    EXPECT_FALSE(bench.driver.is_rpm_controlled(2));

    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
  }
}

TEST(Driver_run_update, watchdog_expired_and_a_new_percentage__gets_the_percentage) {
  HandedOverBench bench;
  bench.chip.expire_watchdog(true);
  bench.driver.set_duty(2, 77);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(bench.chip.effective_duty(2), 77);
  EXPECT_EQ(bench.chip.registers[0x43], 0x68);
}

TEST(Driver_set_tach_edges, handed_over_and_target_still_reachable__is_handed_over_with_the_new_count) {
  HandedOverBench bench;
  bench.driver.set_tach_edges(5);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.applied_targets[1], 3932);
  EXPECT_EQ(bench.chip.registers[0x42], 0x8B);
}

TEST(Driver_set_tach_edges, handed_over_and_target_no_longer_reachable__stays_at_full_speed) {
  HandedOverBench bench;
  bench.driver.set_target_rpm(2, 300.0f);
  bench.update();
  bench.driver.set_tach_edges(5);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  for (int i = 0; i < 3; i++) {
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_EQ(bench.chip.effective_duty(2), 255);
    EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  }
}

TEST(Driver_set_paused, handed_over__is_no_longer_rpm_controlled_at_once) {
  HandedOverBench bench;
  bench.driver.set_paused(true);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  bench.driver.set_paused(false);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_set_paused, handed_over_and_resumed_in_time__needs_no_other_handover) {
  HandedOverBench bench;
  bench.driver.set_paused(true);
  EXPECT_EQ(bench.update(), UpdateResult::PAUSED);
  bench.driver.set_paused(false);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), Writes{});
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

// --- run_update: supervision of the tach signal ---

namespace {

/// The tach signal of channel 2 has been dead for 5 s, and the driver has taken the fan back. The access list holds
/// that update.
struct TakenBackBench : HandedOverBench {
  TakenBackBench() {
    this->counts[1] = 8191;
    for (int seconds = 0; seconds <= 5; seconds++)
      EXPECT_EQ(this->update(), UpdateResult::OK);
    EXPECT_FALSE(this->driver.is_rpm_controlled(2));
    this->taken_back_at = this->now;
  }

  uint32_t taken_back_at;
};

}  // namespace

TEST(Driver_run_update, tach_signal_dead_for_less_than_5_s__chip_keeps_the_fan) {
  HandedOverBench bench;
  bench.counts[1] = 8191;
  bench.update();
  for (uint32_t after_ms : {1000, 1000, 1000, 1000, 999}) {
    EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
    EXPECT_EQ(bench.update(after_ms), UpdateResult::OK);
    EXPECT_EQ(writes_to_channel(bench.chip, 2), Writes{});
  }
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0);
}

TEST(Driver_run_update, tach_signal_dead_for_5_s__fan_is_taken_back_to_full_speed) {
  TakenBackBench bench;
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x42, 0x00}, {0x40, 255}}));
  const auto &accesses = bench.chip.accesses;
  const auto rpm_mode_off = std::find_if(accesses.begin(), accesses.end(), [](const Access &access) {
    return access.kind == Access::Kind::WRITE && access.address == 0x42;
  });
  ASSERT_LT(rpm_mode_off + 1, accesses.end());
  EXPECT_EQ((rpm_mode_off + 1)->address, 0x40);
  EXPECT_EQ(bench.chip.registers[0x43], 0x28);  // no ramp, although ramp_time is set
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
}

TEST(Driver_take_lost_tach_signals, fan_taken_back__names_its_channel_once) {
  TakenBackBench bench;
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0b00010);
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0);
  bench.update();
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0);
}

TEST(Driver_run_update, count_frozen__fan_is_taken_back_after_15_s) {
  HandedOverBench bench;
  bench.frozen = true;  // at the count of the handover
  for (int seconds = 1; seconds < 15; seconds++) {
    bench.update();
    EXPECT_TRUE(bench.driver.is_rpm_controlled(2)) << seconds;
  }
  bench.update();
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
}

TEST(Driver_run_update, updates_every_3_s_and_signal_dead__fan_is_taken_back_after_9_s) {
  HandedOverBench bench;
  bench.counts[1] = 8191;
  for (int i = 0; i < 2; i++) {
    bench.update(3000);
    EXPECT_TRUE(bench.driver.is_rpm_controlled(2)) << i;
  }
  bench.update(3000);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, updates_every_3_s_and_count_frozen__fan_is_taken_back_after_33_s) {
  HandedOverBench bench;
  bench.frozen = true;  // at the count of the handover
  for (int i = 1; i < 11; i++) {
    bench.update(3000);
    EXPECT_TRUE(bench.driver.is_rpm_controlled(2)) << i;
  }
  bench.update(3000);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, updates_every_60_s_without_watchdog__dead_and_frozen_signals_are_given_up) {
  Settings settings = rack_settings();
  settings.watchdog = false;
  HandedOverBench dead(settings);
  dead.counts[1] = 8191;
  for (int i = 0; i < 2; i++)
    dead.update(60000);
  EXPECT_FALSE(dead.driver.is_rpm_controlled(2));

  HandedOverBench frozen(settings);
  frozen.frozen = true;
  for (int i = 0; i < 11; i++)
    frozen.update(60000);
  EXPECT_FALSE(frozen.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, highest_target_and_the_fan_a_little_faster__chip_keeps_the_fan) {
  HandedOverBench bench;
  bench.driver.set_target_rpm(2, 16000.0f);  // count 123
  for (int seconds = 0; seconds < 20; seconds++) {
    bench.counts[1] = seconds % 2 ? 120 : 124;  // up to 16384 RPM
    bench.update();
    ASSERT_TRUE(bench.driver.is_rpm_controlled(2)) << seconds;
  }
}

TEST(Driver_run_update, fan_stalls_and_restarts_again_and_again__is_taken_back) {
  HandedOverBench bench;
  for (int seconds = 0; seconds < 10; seconds++) {
    bench.counts[1] = seconds % 3 == 0 ? 8191 : 1500;
    bench.update();
  }
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0b00010);
}

TEST(Driver_run_update, taken_back_and_fan_turns_again__waits_30_s_whatever_targets_are_set) {
  TakenBackBench bench;
  bench.counts[1] = 1500;
  float target = 1000.0f;
  while (bench.now < bench.taken_back_at + 29000) {
    target = target == 1000.0f ? 2000.0f : 1000.0f;
    bench.driver.set_target_rpm(2, target);
    ASSERT_EQ(bench.update(), UpdateResult::OK);
    ASSERT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x40, 255}})) << bench.now;
  }
  bench.driver.set_target_rpm(2, 1500.0f);
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.applied_targets[1], 1311);
}

TEST(Driver_run_update, handed_over_again_after_30_s__starts_with_a_new_episode) {
  TakenBackBench bench;
  bench.counts[1] = 1500;
  bench.update(30000);
  ASSERT_TRUE(bench.driver.is_rpm_controlled(2));
  bench.counts[1] = 8191;
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, signal_was_bad_before_the_handover__starts_with_a_new_episode) {
  TurningBench bench;
  bench.driver.set_duty(2, 77);
  bench.counts[1] = 8191;
  for (int seconds = 0; seconds < 10; seconds++)
    bench.update();
  bench.counts[1] = 1500;
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.update();
  ASSERT_TRUE(bench.driver.is_rpm_controlled(2));
  bench.counts[1] = 8191;
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, taken_back_and_a_new_percentage__gets_it_with_the_usual_ramp) {
  TakenBackBench bench;
  bench.driver.set_duty(2, 77);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x40, 77}, {0x47, 32}, {0x43, 0x68}}));
}

TEST(Driver_run_update, taken_back_then_percentage_then_target__still_waits_for_the_30_s) {
  TakenBackBench bench;
  bench.counts[1] = 1500;
  bench.driver.set_duty(2, 77);
  bench.update();
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.update();
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
}

TEST(Driver_run_update, taken_back_then_an_update_fails__still_waits_for_the_30_s) {
  TakenBackBench bench;
  bench.counts[1] = 1500;
  bench.chip.fail_transfer(0);
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
}

TEST(Driver_run_update, one_tach_signal_dead__only_that_fan_is_taken_back) {
  HandedOverBench bench;
  bench.driver.set_target_rpm(3, 1000.0f);
  bench.update();
  bench.counts[1] = 8191;
  for (int seconds = 0; seconds <= 5; seconds++)
    bench.update();
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_TRUE(bench.driver.is_rpm_controlled(3));
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0b00010);
}

TEST(Driver_run_update, new_target_when_the_signal_is_given_up__fan_is_taken_back) {
  HandedOverBench bench;
  bench.counts[1] = 8191;
  for (int seconds = 0; seconds < 5; seconds++)
    bench.update();
  ASSERT_TRUE(bench.driver.is_rpm_controlled(2));
  bench.driver.set_target_rpm(2, 2000.0f);
  bench.update();
  EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x42, 0x00}, {0x40, 255}}));
}

TEST(Driver_run_update, any_transfer_of_taking_a_fan_back_fails__ends_the_update) {
  expect_every_failed_transfer_ends_the_update([] {
    auto bench = std::make_unique<HandedOverBench>();
    bench->driver.set_duty(1, 20);
    bench->counts[1] = 8191;
    for (int seconds = 0; seconds < 5; seconds++)
      bench->update();
    EXPECT_TRUE(bench->driver.is_rpm_controlled(2));
    bench->chip.accesses.clear();
    return bench;
  });
}

TEST(Driver_run_update, watchdog_expired_with_a_dead_signal__reports_no_lost_signal_and_does_not_wait) {
  HandedOverBench bench;
  bench.counts[1] = 8191;
  bench.update();
  bench.chip.expire_watchdog(true);
  EXPECT_EQ(bench.update(5000), UpdateResult::OK);
  EXPECT_EQ(bench.chip.effective_duty(2), 255);
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0);
  bench.counts[1] = 1500;
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, percentage_and_a_dead_signal__changes_nothing) {
  TurningBench bench;
  bench.driver.set_duty(2, 77);
  bench.counts[1] = 8191;
  for (int seconds = 0; seconds < 20; seconds++) {
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_EQ(writes_to_channel(bench.chip, 2), (Writes{{0x40, 77}}));
  }
  EXPECT_EQ(bench.driver.take_lost_tach_signals(), 0);
}

// --- set_tach_edges, set_watchdog ---

TEST(Driver_set_tach_edges, new_value__is_sent_with_the_next_update) {
  StartedBench bench;
  bench.driver.run_update(1000);
  bench.chip.accesses.clear();
  EXPECT_TRUE(bench.driver.set_tach_edges(5));
  EXPECT_TRUE(bench.chip.accesses.empty());
  EXPECT_EQ(bench.driver.run_update(2000), UpdateResult::STARTED);
  EXPECT_EQ(bench.chip.registers[0x32], 0x08);
}

TEST(Driver_set_tach_edges, new_value__is_used_for_the_speed) {
  StartedBench bench;
  bench.driver.set_tach_edges(5);
  bench.chip.set_count(1, 3932);
  bench.driver.run_update(1000);
  bench.driver.run_update(2000);
  EXPECT_NEAR(bench.driver.get_rpm(1).rpm, 1000.0f, 1.0f);
}

TEST(Driver_set_tach_edges, same_value__changes_nothing) {
  StartedBench bench;
  EXPECT_TRUE(bench.driver.set_tach_edges(3));
  EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::OK);
}

TEST(Driver_set_tach_edges, edges_4__is_refused) {
  StartedBench bench;
  EXPECT_FALSE(bench.driver.set_tach_edges(4));
  EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::OK);
}

TEST(Driver_set_watchdog, new_value__is_sent_with_the_next_update) {
  StartedBench bench;
  bench.driver.set_watchdog(false);
  EXPECT_TRUE(bench.chip.accesses.empty());
  EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::STARTED);
  EXPECT_EQ(bench.chip.registers[0x20], 0x40);
  EXPECT_EQ(bench.driver.run_update(2000), UpdateResult::OK);
}

TEST(Driver_set_watchdog, same_value__changes_nothing) {
  StartedBench bench;
  bench.driver.set_watchdog(true);
  EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::OK);
}

// --- set_paused ---

TEST(Driver_set_paused, paused__makes_no_access) {
  StartedBench bench;
  bench.driver.set_paused(true);
  EXPECT_EQ(bench.driver.run_update(1000), UpdateResult::PAUSED);
  EXPECT_TRUE(bench.chip.accesses.empty());
}

TEST(Driver_set_paused, paused__takes_the_readings_back_at_once) {
  StartedBench bench;
  bench.chip.set_count(1, 1966);
  bench.driver.run_update(1000);
  ASSERT_EQ(bench.driver.get_rpm(1).state, RpmState::TURNING);
  bench.driver.set_paused(true);
  expect_no_readings(bench.driver);
}

TEST(Driver_set_paused, resumed_with_a_healthy_chip__returns_ok) {
  StartedBench bench;
  bench.driver.run_update(1000);
  bench.driver.set_paused(true);
  bench.driver.run_update(2000);
  bench.driver.set_paused(false);
  EXPECT_EQ(bench.driver.run_update(60000), UpdateResult::OK);
}

// --- is_lost, run_update: lost chip ---

namespace {

/// Last OK at `last_ok`, then silence: failed updates 1, 2 and 3 s later. The access list is empty.
struct LostBench : Bench {
  explicit LostBench(uint32_t last_ok = 1000) {
    this->driver.run_update(last_ok - 1000);
    EXPECT_EQ(this->driver.run_update(last_ok), UpdateResult::OK);
    this->chip.silent = true;
    for (uint32_t seconds = 1; seconds <= 3; seconds++) {
      this->last_attempt = last_ok + seconds * 1000;
      EXPECT_EQ(this->driver.run_update(this->last_attempt), UpdateResult::FAILED);
    }
    EXPECT_TRUE(this->driver.is_lost());
    this->chip.accesses.clear();
  }

  uint32_t last_attempt;
};

}  // namespace

TEST(Driver_is_lost, after_boot_and_after_good_updates__is_false) {
  Bench bench;
  EXPECT_FALSE(bench.driver.is_lost());
  bench.driver.run_update(0);
  EXPECT_FALSE(bench.driver.is_lost());
  bench.driver.run_update(1000);
  EXPECT_FALSE(bench.driver.is_lost());
}

TEST(Driver_is_lost, failing_for_less_than_3_s__is_false_and_every_call_tries_again) {
  StartedBench bench;
  bench.driver.run_update(1000);
  bench.chip.silent = true;
  for (uint32_t now : {2000, 3000, 3999}) {
    bench.chip.accesses.clear();
    EXPECT_EQ(bench.driver.run_update(now), UpdateResult::FAILED);
    EXPECT_EQ(bench.chip.accesses.size(), 1u);
    EXPECT_FALSE(bench.driver.is_lost());
  }
}

TEST(Driver_is_lost, update_fails_3_s_after_the_last_ok__is_true) {
  StartedBench bench;
  bench.driver.run_update(1000);
  bench.chip.silent = true;
  bench.driver.run_update(4000);
  EXPECT_TRUE(bench.driver.is_lost());
}

TEST(Driver_is_lost, no_success_for_3_s_since_boot__is_true) {
  Bench bench;
  bench.chip.silent = true;
  for (uint32_t now : {50000, 51000, 52000}) {
    bench.driver.run_update(now);
    EXPECT_FALSE(bench.driver.is_lost()) << now;
  }
  bench.driver.run_update(53000);
  EXPECT_TRUE(bench.driver.is_lost());
}

TEST(Driver_is_lost, chip_resets_after_every_start__is_true_after_3_s) {
  Bench bench;
  for (uint32_t now : {0, 2000}) {
    EXPECT_EQ(bench.driver.run_update(now), UpdateResult::STARTED);
    EXPECT_FALSE(bench.driver.is_lost());
    bench.chip.reset();
    EXPECT_EQ(bench.driver.run_update(now + 1000), UpdateResult::FAILED);
  }
  EXPECT_TRUE(bench.driver.is_lost());
}

TEST(Driver_run_update, lost_and_less_than_5_s_since_the_last_access__makes_no_access) {
  LostBench bench;
  for (uint32_t pause : {1, 1000, 4999}) {
    EXPECT_EQ(bench.driver.run_update(bench.last_attempt + pause), UpdateResult::WAITING) << pause;
    EXPECT_TRUE(bench.chip.accesses.empty()) << pause;
  }
}

TEST(Driver_run_update, lost_and_still_silent_after_5_s__tries_once_and_waits_again) {
  LostBench bench;
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 5000), UpdateResult::FAILED);
  EXPECT_EQ(bench.chip.accesses.size(), 1u);
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 9999), UpdateResult::WAITING);
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 10000), UpdateResult::FAILED);
  EXPECT_TRUE(bench.driver.is_lost());
}

TEST(Driver_run_update, lost_chip_answers_again__is_back_after_a_full_update) {
  LostBench bench;
  bench.chip.silent = false;
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 5000), UpdateResult::STARTED);
  EXPECT_TRUE(bench.driver.is_lost());
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 6000), UpdateResult::OK);
  EXPECT_FALSE(bench.driver.is_lost());
}

TEST(Driver_run_update, healthy_chip_and_caller_silent_for_60_s__returns_ok) {
  StartedBench bench;
  bench.driver.run_update(1000);
  EXPECT_EQ(bench.driver.run_update(61000), UpdateResult::OK);
  EXPECT_FALSE(bench.driver.is_lost());
}

TEST(Driver_run_update, setting_changed_while_lost__still_waits) {
  LostBench bench;
  bench.driver.set_tach_edges(5);
  bench.driver.set_watchdog(false);
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 4999), UpdateResult::WAITING);
  EXPECT_TRUE(bench.chip.accesses.empty());
}

TEST(Driver_run_update, clock_wraps_with_a_healthy_chip__stays_ok) {
  Bench bench;
  const uint32_t before_the_wrap = UINT32_MAX - 1500;
  EXPECT_EQ(bench.driver.run_update(before_the_wrap), UpdateResult::STARTED);
  EXPECT_EQ(bench.driver.run_update(before_the_wrap + 1000), UpdateResult::OK);
  EXPECT_EQ(bench.driver.run_update(before_the_wrap + 2000), UpdateResult::OK);
  bench.chip.fail_transfer(0);
  EXPECT_EQ(bench.driver.run_update(before_the_wrap + 3000), UpdateResult::FAILED);
  EXPECT_FALSE(bench.driver.is_lost());
}

TEST(Driver_run_update, clock_wraps_with_a_lost_chip__tries_again_after_5_s) {
  LostBench bench(UINT32_MAX - 3500);
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 100), UpdateResult::WAITING);  // before the wrap
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 4999), UpdateResult::WAITING);
  EXPECT_EQ(bench.driver.run_update(bench.last_attempt + 5000), UpdateResult::FAILED);
}

// --- staggered start ---

namespace {

/// Five fans on a chip that keeps them stopped at power-on.
struct StaggerBench : Bench {
  static Settings settings() {
    Settings settings;
    settings.tach_edges = 3;
    return settings;
  }
  explicit StaggerBench(const Settings &settings = StaggerBench::settings()) : Bench(settings) {}

  UpdateResult update(uint32_t after_ms = 1000) {
    this->now += after_ms;
    return this->driver.run_update(this->now);
  }
  void update_times(int times) {
    for (int i = 0; i < times; i++)
      this->update();
  }

  std::array<int, 5> speeds() const {
    std::array<int, 5> result;
    for (uint8_t channel : ALL_CHANNELS)
      result[channel - 1] = this->chip.effective_duty(channel);
    return result;
  }
};

using Speeds = std::array<int, 5>;

/// All five fans turn at 100.
struct AllTurningBench : StaggerBench {
  explicit AllTurningBench(const Settings &settings = StaggerBench::settings()) : StaggerBench(settings) {
    this->set_all(100);
    this->update_times(6);
    EXPECT_EQ(this->speeds(), (Speeds{100, 100, 100, 100, 100}));
  }
  void set_all(uint8_t duty) {
    for (uint8_t channel : ALL_CHANNELS)
      this->driver.set_duty(channel, duty);
  }
};

/// The same, but stopped by the caller, long after the last start.
struct AllStoppedBench : AllTurningBench {
  explicit AllStoppedBench(const Settings &settings = StaggerBench::settings()) : AllTurningBench(settings) {
    this->set_all(0);
    this->update(3000);
    this->update(3000);
    EXPECT_EQ(this->speeds(), (Speeds{0, 0, 0, 0, 0}));
  }
};

/// Runs updates until every fan turns, and checks that no two start together and that none stops again.
void expect_staggered_starts(StaggerBench &bench, int updates) {
  Speeds before = bench.speeds();
  uint32_t last_start = 0;
  bool started = false;
  for (int i = 0; i < updates; i++) {
    bench.update();
    const Speeds after = bench.speeds();
    int starts = 0;
    for (size_t index = 0; index < after.size(); index++) {
      starts += before[index] == 0 && after[index] != 0;
      EXPECT_FALSE(before[index] != 0 && after[index] == 0) << "channel " << index + 1 << " at " << bench.now;
    }
    EXPECT_LE(starts, 1) << "at " << bench.now;
    if (starts != 0) {
      if (started) {
        EXPECT_GE(bench.now - last_start, 900u);
      }
      last_start = bench.now;
      started = true;
    }
    before = after;
  }
  EXPECT_EQ(std::count(before.begin(), before.end(), 0), 0) << "a fan was never started";
}

}  // namespace

TEST(Driver_run_update, chip_starts_at_0__first_update_starts_only_channel_1) {
  StaggerBench bench;
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.speeds(), (Speeds{255, 0, 0, 0, 0}));
}

TEST(Driver_run_update, chip_starts_at_0__watchdog_is_on_before_the_first_start) {
  StaggerBench bench;
  bench.update();
  const std::vector<uint8_t> writes = bench.chip.written_addresses();
  EXPECT_EQ(writes.front(), 0x20);
  EXPECT_EQ(bench.chip.registers[0x20], 0x60);
  EXPECT_EQ(std::count_if(writes.begin(), writes.end(), FakeChip::is_speed), 1);
}

TEST(Driver_run_update, chip_starts_at_0__every_channel_gets_its_other_settings) {
  Settings settings = StaggerBench::settings();
  settings.ramp_time_ms = 800;
  StaggerBench bench(settings);
  bench.update();
  for (uint8_t base = 0x30; base <= 0x70; base += 0x10) {
    SCOPED_TRACE(int(base));
    EXPECT_EQ(bench.chip.registers[base + 1], 0x01);
    EXPECT_EQ(bench.chip.registers[base + 2], 0x00);
    EXPECT_EQ(bench.chip.registers[base + 3], 0x68);
    EXPECT_EQ(bench.chip.registers[base + 7], 32);
    EXPECT_EQ(bench.chip.registers[base + 9], 0xF5);
  }
}

TEST(Driver_run_update, chip_starts_at_0__every_update_starts_the_next_channel) {
  StaggerBench bench;
  bench.update();
  for (const Speeds &expected : {Speeds{255, 255, 0, 0, 0}, Speeds{255, 255, 255, 0, 0}, Speeds{255, 255, 255, 255, 0},
                                 Speeds{255, 255, 255, 255, 255}}) {
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_EQ(bench.speeds(), expected);
  }
}

TEST(Driver_run_update, chip_starts_at_0__each_fan_gets_the_callers_speed_at_its_turn) {
  StaggerBench bench;
  bench.update();
  bench.driver.set_duty(1, 10);
  bench.driver.set_duty(2, 20);
  bench.driver.set_duty(3, 30);
  bench.update();
  EXPECT_EQ(bench.speeds(), (Speeds{10, 20, 0, 0, 0}));
  bench.driver.set_duty(3, 33);
  bench.update();
  EXPECT_EQ(bench.speeds(), (Speeds{10, 20, 33, 0, 0}));
}

TEST(Driver_run_update, chip_starts_at_0__channels_not_in_use_come_last_and_get_full_speed) {
  Settings settings = StaggerBench::settings();
  settings.channels_in_use = 0b11010;
  StaggerBench bench(settings);
  for (uint8_t channel : {2, 4, 5})
    bench.driver.set_duty(channel, 100);
  std::vector<Speeds> seen;
  for (int i = 0; i < 6; i++) {
    EXPECT_NE(bench.update(), UpdateResult::FAILED);
    seen.push_back(bench.speeds());
  }
  EXPECT_EQ(seen, (std::vector<Speeds>{{0, 255, 0, 0, 0},
                                       {0, 100, 0, 100, 0},
                                       {0, 100, 0, 100, 100},
                                       {255, 100, 0, 100, 100},
                                       {255, 100, 255, 100, 100},
                                       {255, 100, 255, 100, 100}}));
}

TEST(Driver_run_update, start_of_an_unused_channel_not_stored__returns_failed) {
  Settings settings = StaggerBench::settings();
  settings.channels_in_use = 0b01111;
  StaggerBench bench(settings);
  bench.update_times(4);
  bench.chip.not_stored = 0x70;
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().address, 0x70);
}

TEST(Driver_run_update, chip_starts_above_0__all_are_at_full_speed_at_once) {
  StaggerBench bench;
  for (uint8_t base = 0x30; base <= 0x70; base += 0x10)
    bench.chip.registers[base] = 1;
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.speeds(), (Speeds{255, 255, 255, 255, 255}));
}

TEST(Driver_run_update, some_fans_turn_already__they_get_full_speed_at_once_and_one_other_starts) {
  StaggerBench bench;
  bench.chip.registers[0x40] = 40;
  bench.chip.registers[0x70] = 40;
  bench.update();
  EXPECT_EQ(bench.speeds(), (Speeds{255, 255, 0, 0, 255}));
}

TEST(Driver_run_update, caller_wants_0_before_a_fans_turn__fan_never_starts_and_the_next_one_does) {
  StaggerBench bench;
  bench.driver.set_duty(1, 0);
  bench.update();
  EXPECT_EQ(bench.speeds(), (Speeds{0, 255, 0, 0, 0}));
  bench.driver.set_duty(3, 0);
  bench.update();
  EXPECT_EQ(bench.speeds(), (Speeds{0, 255, 0, 255, 0}));
  bench.update_times(5);
  EXPECT_EQ(bench.speeds(), (Speeds{0, 255, 0, 255, 255}));
}

TEST(Driver_run_update, stagger_time_0_or_watchdog_off__all_are_at_full_speed_at_once) {
  Settings no_stagger = StaggerBench::settings();
  no_stagger.stagger_time_ms = 0;
  Settings no_watchdog = StaggerBench::settings();
  no_watchdog.watchdog = false;
  for (const Settings &settings : {no_stagger, no_watchdog}) {
    StaggerBench bench(settings);
    bench.update();
    EXPECT_EQ(bench.speeds(), (Speeds{255, 255, 255, 255, 255}));
  }
}

TEST(Driver_run_update, any_transfer_of_a_staggered_start_fails__all_fans_still_start_one_after_the_other) {
  size_t transfers = 1;
  for (const bool failed_writes_arrive : {false, true}) {
    for (size_t k = 0; k < transfers; k++) {
      SCOPED_TRACE("transfer " + std::to_string(k) + (failed_writes_arrive ? ", arrives" : ""));
      StaggerBench bench;
      bench.chip.failed_writes_arrive = failed_writes_arrive;
      if (k == 0) {  // the first round counts the transfers
        bench.update_times(5);
        transfers = bench.chip.accesses.size() + 1;
        continue;
      }
      bench.chip.fail_transfer(k - 1);
      expect_staggered_starts(bench, 10);
      EXPECT_EQ(bench.driver.get_failed_transfers(), 1u);
    }
  }
}

TEST(Driver_run_update, one_stopped_fan_is_switched_on__starts_in_the_same_update) {
  AllStoppedBench bench;
  bench.driver.set_duty(4, 80);
  bench.update();
  EXPECT_EQ(bench.speeds(), (Speeds{0, 0, 0, 80, 0}));
}

TEST(Driver_run_update, several_stopped_fans_are_switched_on__start_one_after_the_other) {
  AllStoppedBench bench;
  bench.set_all(80);
  expect_staggered_starts(bench, 5);
  EXPECT_EQ(bench.speeds(), (Speeds{80, 80, 80, 80, 80}));
}

TEST(Driver_run_update, waiting_fan__gets_no_write) {
  AllStoppedBench bench;
  bench.set_all(80);
  bench.chip.accesses.clear();
  bench.update();
  EXPECT_EQ(bench.chip.written_addresses(), (std::vector<uint8_t>{0x30}));
}

TEST(Driver_run_update, updates_every_100_ms__next_fan_starts_after_90_percent_of_the_stagger_time) {
  AllStoppedBench bench;
  bench.set_all(80);
  bench.update(100);
  for (int i = 0; i < 8; i++) {
    bench.update(100);
    EXPECT_EQ(bench.speeds(), (Speeds{80, 0, 0, 0, 0})) << i;
  }
  bench.update(99);
  EXPECT_EQ(bench.speeds(), (Speeds{80, 0, 0, 0, 0}));
  bench.update(1);
  EXPECT_EQ(bench.speeds(), (Speeds{80, 80, 0, 0, 0}));
}

TEST(Driver_run_update, updates_every_3_s__one_fan_starts_with_each) {
  AllStoppedBench bench;
  bench.set_all(80);
  bench.update(3000);
  EXPECT_EQ(bench.speeds(), (Speeds{80, 0, 0, 0, 0}));
  bench.update(3000);
  EXPECT_EQ(bench.speeds(), (Speeds{80, 80, 0, 0, 0}));
}

TEST(Driver_run_update, one_fan_is_switched_on_and_off_all_the_time__the_others_get_their_turn) {
  AllStoppedBench bench;
  for (uint8_t channel : {2, 3, 4, 5})
    bench.driver.set_duty(channel, 80);
  for (int i = 0; i < 12; i++) {
    bench.driver.set_duty(1, i % 2 == 0 ? 80 : 0);  // on whenever a fan may start
    bench.update(500);
  }
  for (uint8_t channel : {2, 3, 4, 5})
    EXPECT_EQ(bench.chip.effective_duty(channel), 80) << int(channel);
}

TEST(Driver_run_update, turning_fan_changes_speed_while_others_wait__is_written_at_once) {
  AllStoppedBench bench;
  bench.set_all(80);
  bench.update();
  bench.driver.set_duty(1, 200);
  bench.update(100);
  EXPECT_EQ(bench.speeds(), (Speeds{200, 0, 0, 0, 0}));
  bench.driver.set_duty(1, 0);
  bench.update(100);
  EXPECT_EQ(bench.speeds(), (Speeds{0, 0, 0, 0, 0}));
}

TEST(Driver_run_update, watchdog_expired_while_fans_wait__nobody_waits_any_more) {
  Settings settings = StaggerBench::settings();
  settings.channels_in_use = 0b00111;
  StaggerBench bench(settings);
  bench.driver.set_duty(2, 80);
  bench.driver.set_duty(3, 0);
  bench.update();
  bench.chip.expire_watchdog(true);
  bench.chip.accesses.clear();
  EXPECT_EQ(bench.update(5000), UpdateResult::OK);
  EXPECT_EQ(bench.speeds(), (Speeds{255, 80, 0, 255, 255}));
  const std::vector<uint8_t> writes = bench.chip.written_addresses();
  for (uint8_t address : {0x60, 0x70})
    EXPECT_EQ(std::count(writes.begin(), writes.end(), address), 1) << "must not depend on the watchdog any more";
}

TEST(Driver_run_update, watchdog_expired_before_the_start__no_turning_fan_is_stopped) {
  for (const bool hidden : {false, true}) {
    size_t transfers = 1;
    for (size_t k = 0; k < transfers; k++) {
      SCOPED_TRACE("transfer " + std::to_string(k) + (hidden ? ", hidden" : ""));
      StaggerBench bench;
      bench.chip.watchdog_is_hidden = hidden;
      bench.chip.expire_watchdog(true);
      if (k > 0) {  // the first round counts the transfers
        bench.chip.fail_transfer(k - 1);
        EXPECT_EQ(bench.update(), UpdateResult::FAILED);
      }
      EXPECT_EQ(bench.update(), UpdateResult::STARTED);
      if (k == 0)
        transfers = bench.chip.accesses.size() + 1;
      EXPECT_EQ(bench.speeds(), (Speeds{255, 255, 255, 255, 255}));
      EXPECT_TRUE(bench.driver.take_watchdog_expired());
    }
  }
}

TEST(Driver_run_update, watchdog_expired_in_a_failed_update__no_turning_fan_is_stopped) {
  size_t transfers = 1;
  for (size_t k = 0; k < transfers; k++) {
    SCOPED_TRACE("transfer " + std::to_string(k));
    AllStoppedBench bench;
    bench.set_all(80);
    bench.update();
    bench.chip.watchdog_is_hidden = true;
    bench.chip.expire_watchdog(true);
    bench.chip.accesses.clear();
    if (k > 0) {
      bench.chip.fail_transfer(k - 1);
      EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    }
    bench.update();
    if (k == 0)
      transfers = bench.chip.accesses.size() + 1;
    bench.update();
    EXPECT_EQ(bench.speeds(), (Speeds{80, 80, 80, 80, 80}));
  }
}

TEST(Driver_run_update, chip_resets_after_an_expired_watchdog__fans_are_staggered_again) {
  AllTurningBench bench;
  bench.chip.expire_watchdog(true);
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  bench.chip.reset();
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  expect_staggered_starts(bench, 6);
}

TEST(Driver_run_update, watchdog_expired_in_a_failed_update__fans_already_stopped_again_do_not_start_together) {
  size_t transfers = 1;
  for (size_t k = 0; k < transfers; k++) {
    SCOPED_TRACE("transfer " + std::to_string(k));
    AllStoppedBench bench;
    bench.chip.expire_watchdog(true);
    bench.chip.accesses.clear();
    if (k == 0) {
      bench.update();
      transfers = bench.chip.accesses.size() + 1;
      continue;
    }
    bench.chip.fail_transfer(k - 1);
    EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    const Speeds before = bench.speeds();
    EXPECT_EQ(bench.update(), UpdateResult::STARTED);
    const Speeds after = bench.speeds();
    for (size_t index = 0; index < after.size(); index++)
      EXPECT_EQ(after[index] != 0, before[index] != 0) << "channel " << index + 1;
  }
}

TEST(Driver_run_update, watchdog_expired_in_a_failed_update_and_the_chip_resets__fans_are_staggered) {
  AllTurningBench bench;
  bench.chip.expire_watchdog(true);
  bench.chip.fail_transfer(2);  // after the status has been read
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  bench.chip.reset();
  expect_staggered_starts(bench, 6);
}

TEST(Driver_run_update, chip_resets_right_after_a_start_with_an_expired_watchdog__fans_are_staggered) {
  StaggerBench bench;
  bench.chip.expire_watchdog(true);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  bench.chip.reset();
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  expect_staggered_starts(bench, 6);
}

TEST(Driver_run_update, watchdog_expired_while_a_fan_with_a_target_waits__gets_full_speed_before_the_handover) {
  StaggerBench bench;
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.update();
  bench.chip.expire_watchdog(true);
  bench.chip.set_count(2, 1500);
  EXPECT_EQ(bench.update(5000), UpdateResult::OK);
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  EXPECT_EQ(bench.chip.registers[0x40], 255);
  bench.chip.set_count(2, 1501);
  bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, unused_channel_starts_with_a_ramp__is_no_failure) {
  Settings settings = StaggerBench::settings();
  settings.channels_in_use = 0b00111;
  settings.ramp_time_ms = 800;
  StaggerBench bench(settings);
  bench.chip.slow_ramp = true;
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  for (int i = 0; i < 6; i++)
    EXPECT_EQ(bench.update(), UpdateResult::OK) << "at " << bench.now;
  EXPECT_EQ(bench.speeds(), (Speeds{255, 255, 255, 255, 255}));
}

TEST(Driver_run_update, all_fans_are_to_stay_stopped__start_sequence_still_writes_their_speed) {
  // Only that ends the watchdog that runs after power-on (4.11.1).
  StaggerBench bench;
  for (uint8_t channel : ALL_CHANNELS)
    bench.driver.set_duty(channel, 0);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  const std::vector<uint8_t> writes = bench.chip.written_addresses();
  EXPECT_EQ(std::count_if(writes.begin(), writes.end(), FakeChip::is_speed), 5);
  EXPECT_EQ(bench.speeds(), (Speeds{0, 0, 0, 0, 0}));
}

TEST(Driver_run_update, chip_resets_to_0__fans_start_one_after_the_other_again) {
  AllTurningBench bench;
  bench.chip.reset();
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  expect_staggered_starts(bench, 6);
}

TEST(Driver_run_update, update_fails_while_fans_wait__turning_fans_get_full_speed_and_the_gap_stays) {
  AllStoppedBench bench;
  bench.set_all(80);
  bench.update();
  bench.chip.fail_transfer(0);
  EXPECT_EQ(bench.update(100), UpdateResult::FAILED);
  EXPECT_EQ(bench.update(100), UpdateResult::STARTED);
  EXPECT_EQ(bench.speeds(), (Speeds{255, 0, 0, 0, 0}));
}

TEST(Driver_run_update, clock_wraps_between_two_starts__gap_stays_the_same) {
  StaggerBench bench;
  bench.now = UINT32_MAX - 500;
  bench.update(0);
  bench.update(899);
  EXPECT_EQ(bench.speeds(), (Speeds{255, 0, 0, 0, 0}));
  bench.update(1);
  EXPECT_EQ(bench.speeds(), (Speeds{255, 255, 0, 0, 0}));
}

TEST(Driver_run_update, target_on_a_stopped_fan_that_still_runs_down__waits_then_full_speed_then_handover) {
  AllStoppedBench bench;
  bench.driver.set_duty(1, 80);
  bench.driver.set_target_rpm(2, 1000.0f);
  auto update = [&bench, count = uint16_t{1500}]() mutable {
    bench.chip.set_count(2, count++);
    EXPECT_EQ(bench.update(), UpdateResult::OK);
  };
  update();
  EXPECT_EQ(bench.speeds(), (Speeds{80, 0, 0, 0, 0}));
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  update();
  EXPECT_EQ(bench.speeds(), (Speeds{80, 255, 0, 0, 0}));
  EXPECT_FALSE(bench.driver.is_rpm_controlled(2));
  update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_run_update, handed_over_fan_is_stopped_and_gets_a_target_again__waits_its_turn) {
  AllTurningBench bench;
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.chip.set_count(2, 1500);
  bench.update();
  ASSERT_TRUE(bench.driver.is_rpm_controlled(2));
  bench.driver.set_duty(1, 0);
  bench.driver.set_duty(2, 0);
  bench.update();
  bench.driver.set_duty(1, 80);
  bench.driver.set_target_rpm(2, 1000.0f);
  bench.update();
  EXPECT_EQ(bench.speeds(), (Speeds{80, 0, 100, 100, 100}));
}

TEST(Driver_set_watchdog, switched_off_while_fans_wait__all_are_at_full_speed_at_once) {
  StaggerBench bench;
  bench.update();
  bench.driver.set_watchdog(false);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.speeds(), (Speeds{255, 255, 255, 255, 255}));
}

TEST(Driver_set_watchdog, switched_off_while_unused_channels_wait__leaves_them_alone_afterwards) {
  Settings settings = StaggerBench::settings();
  settings.channels_in_use = 0b00001;
  StaggerBench bench(settings);
  bench.update();
  bench.driver.set_watchdog(false);
  bench.update();
  bench.chip.accesses.clear();
  bench.update();
  EXPECT_EQ(bench.chip.written_addresses(), (std::vector<uint8_t>{0x30}));
}

TEST(Driver_is_stalled, fan_waits_or_has_just_started__is_false) {
  AllStoppedBench bench;
  bench.set_all(80);
  for (uint8_t flags : {0b11111, 0b11111, 0b11110}) {  // channels 1, 2 and 3 start; 1 is measured properly by the third
    bench.chip.registers[0x25] = flags;
    bench.update();
    for (uint8_t channel : ALL_CHANNELS)
      EXPECT_FALSE(bench.driver.is_stalled(channel)) << "channel " << int(channel) << " at " << bench.now;
  }
}

TEST(Driver_is_stalled, still_stalled_in_the_second_update_after_the_start__is_true) {
  AllStoppedBench bench;
  bench.driver.set_duty(1, 80);
  bench.update();
  bench.chip.registers[0x25] = 0b00001;
  bench.update();
  EXPECT_FALSE(bench.driver.is_stalled(1));
  bench.chip.registers[0x25] = 0b00001;
  bench.update();
  EXPECT_TRUE(bench.driver.is_stalled(1));
}

TEST(Driver_is_stalled, first_fan_of_a_staggered_start__is_false_in_the_next_update) {
  StaggerBench bench;
  bench.update();
  bench.chip.registers[0x25] = 0b11111;
  bench.update();
  for (uint8_t channel : ALL_CHANNELS)
    EXPECT_FALSE(bench.driver.is_stalled(channel)) << int(channel);
}

// --- every model ---

namespace {

constexpr Model ALL_MODELS[] = {Model::EMC2301, Model::EMC2302, Model::EMC2303, Model::EMC2305};

/// A chip whose fans all turn at a power-on speed of 30 %. All of them are in use.
struct ModelBench {
  ModelBench(Model model, bool has_spare_registers, Settings settings = {})
      : chip(model, has_spare_registers), driver(chip, for_chip(settings, model, chip.fan_count())) {
    for (uint8_t channel = 1; channel <= this->chip.fan_count(); channel++) {
      this->chip.registers[0x20 + channel * 0x10] = 77;
      this->chip.set_count(channel, 2000);
    }
  }

  static Settings for_chip(Settings settings, Model model, uint8_t fan_count) {
    settings.model = model;
    settings.channels_in_use &= (1 << fan_count) - 1;
    return settings;
  }

  UpdateResult update() {
    this->now += 1000;
    return this->driver.run_update(this->now);
  }

  std::vector<int> speeds() const {
    std::vector<int> result;
    for (uint8_t channel = 1; channel <= this->chip.fan_count(); channel++)
      result.push_back(this->chip.effective_duty(channel));
    return result;
  }
  std::vector<int> all(int speed) const { return std::vector<int>(this->chip.fan_count(), speed); }

  FakeChip chip;
  Driver driver;
  uint32_t now{0};
};

/// Every model, with and without the registers of the fans it lacks
template<typename Check>
void for_every_chip(Check check) {
  for (Model model : ALL_MODELS) {
    for (bool has_spare_registers : {false, true}) {
      SCOPED_TRACE(std::string(model_name(model)) + (has_spare_registers ? " with spare registers" : ""));
      check(model, has_spare_registers);
    }
  }
}

}  // namespace

TEST(Driver_run_update, any_model__first_update_returns_started_with_every_fan_at_full_speed) {
  for_every_chip([](Model model, bool spare) {
    ModelBench bench(model, spare);
    EXPECT_EQ(bench.update(), UpdateResult::STARTED);
    EXPECT_EQ(bench.speeds(), bench.all(255));
  });
}

TEST(Driver_run_update, any_model__no_register_of_missing_fans_is_accessed) {
  for_every_chip([](Model model, bool spare) {
    ModelBench bench(model, spare);
    bench.driver.set_target_rpm(1, 1000.0f);
    for (int i = 0; i < 5; i++)
      bench.update();
    bench.chip.expire_watchdog(true);
    for (int i = 0; i < 5; i++)
      bench.update();
    for (const Access &access : bench.chip.accesses)
      EXPECT_FALSE(bench.chip.is_spare(access.address)) << std::hex << int(access.address);
  });
}

TEST(Driver_run_update, any_model__second_update_writes_the_percentages) {
  for_every_chip([](Model model, bool spare) {
    ModelBench bench(model, spare);
    for (uint8_t channel = 1; channel <= bench.chip.fan_count(); channel++)
      EXPECT_TRUE(bench.driver.set_duty(channel, 100));
    bench.update();
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_EQ(bench.speeds(), bench.all(100));
  });
}

TEST(Driver_run_update, any_model_at_any_pwm_frequency__is_set_for_every_fan) {
  for_every_chip([](Model model, bool spare) {
    for (uint8_t base : {0, 1, 2, 3}) {
      SCOPED_TRACE(int(base));
      Settings settings;
      settings.pwm_frequency = static_cast<PwmFrequency>(base);
      ModelBench bench(model, spare, settings);
      EXPECT_EQ(bench.update(), UpdateResult::STARTED);
      for (uint8_t channel = 1; channel <= bench.chip.fan_count(); channel++) {
        const uint8_t bits = channel <= 3 ? bench.chip.registers[0x2D] >> 2 * (channel - 1)
                                          : bench.chip.registers[0x2C] >> 2 * (channel - 4);
        EXPECT_EQ(bits & 0x03, base) << "channel " << int(channel);
      }
    }
  });
}

TEST(Driver_run_update, any_model_with_stopped_fans__starts_one_per_update) {
  for_every_chip([](Model model, bool spare) {
    ModelBench bench(model, spare);
    bench.chip.reset();
    for (int started = 1; started <= bench.chip.fan_count(); started++) {
      bench.update();
      const std::vector<int> speeds = bench.speeds();
      EXPECT_EQ(std::count(speeds.begin(), speeds.end(), 255), started);
      EXPECT_EQ(std::count(speeds.begin(), speeds.end(), 0), bench.chip.fan_count() - started);
    }
    EXPECT_EQ(bench.update(), UpdateResult::OK);
  });
}

TEST(Driver_run_update, any_model_with_a_target__is_handed_over) {
  for_every_chip([](Model model, bool spare) {
    ModelBench bench(model, spare);
    const uint8_t last = bench.chip.fan_count();
    EXPECT_EQ(bench.driver.set_target_rpm(last, 1000.0f), TargetResult::ACCEPTED);
    for (int i = 0; i < 4; i++)
      bench.update();
    EXPECT_EQ(bench.update(), UpdateResult::OK);
    EXPECT_TRUE(bench.driver.is_rpm_controlled(last));
    EXPECT_TRUE(bench.chip.is_in_rpm_mode(last));
  });
}

TEST(Driver_run_update, any_model_with_only_channel_1_in_use__the_other_fans_stay_at_full_speed) {
  for_every_chip([](Model model, bool spare) {
    Settings settings;
    settings.channels_in_use = 0x01;
    ModelBench bench(model, spare, settings);
    bench.driver.set_duty(1, 50);
    EXPECT_FALSE(bench.driver.set_duty(2, 50));
    bench.update();
    bench.update();
    std::vector<int> expected = bench.all(255);
    expected[0] = 50;
    EXPECT_EQ(bench.speeds(), expected);
  });
}

TEST(Driver_run_update, any_model_with_fan_alerts__sets_only_bits_of_existing_fans) {
  for_every_chip([](Model model, bool spare) {
    Settings settings;
    settings.fan_alerts = true;
    ModelBench bench(model, spare, settings);
    EXPECT_EQ(bench.update(), UpdateResult::STARTED);
    EXPECT_EQ(bench.chip.registers[0x29], (1 << bench.chip.fan_count()) - 1);
  });
}

TEST(Driver_run_update, any_model_whose_watchdog_expired__the_next_start_takes_no_extra_read) {
  // The driver remembers which fans the watchdog has started. A fan that does not exist must not stay in that list.
  for_every_chip([](Model model, bool spare) {
    const auto accesses_of_a_later_start = [&](bool expires) {
      ModelBench bench(model, spare);
      bench.update();
      if (expires)
        bench.chip.expire_watchdog(true);
      bench.update();
      bench.update();
      bench.driver.set_tach_edges(3);
      bench.chip.accesses.clear();
      EXPECT_EQ(bench.update(), UpdateResult::STARTED);
      return bench.chip.accesses.size();
    };
    EXPECT_EQ(accesses_of_a_later_start(true), accesses_of_a_later_start(false));
  });
}

TEST(Driver_run_update, any_model_whose_watchdog_expired_before_a_start__the_next_start_takes_no_extra_read) {
  for_every_chip([](Model model, bool spare) {
    const auto accesses_of_a_later_start = [&](bool expires) {
      ModelBench bench(model, spare);
      bench.update();
      if (expires)
        bench.chip.expire_watchdog(true);
      bench.driver.set_tach_edges(3);
      bench.update();
      bench.update();
      bench.update();
      bench.driver.set_tach_edges(5);
      bench.chip.accesses.clear();
      EXPECT_EQ(bench.update(), UpdateResult::STARTED);
      return bench.chip.accesses.size();
    };
    EXPECT_EQ(accesses_of_a_later_start(true), accesses_of_a_later_start(false));
  });
}

TEST(Driver_run_update, any_model_whose_bits_of_missing_fans_read_as_1__starts_anyway) {
  class NoisyChip : public FakeChip {
   public:
    using FakeChip::FakeChip;
    bool read(uint8_t device, uint8_t address, uint8_t *data, size_t length) override {
      const bool ok = FakeChip::read(device, address, data, length);
      if (address == 0x29 || address == 0x2A || address == 0x2B)
        data[0] |= 0xFF << this->fan_count();
      if (address == 0x2D && this->fan_count() < 3)
        data[0] |= 0xFF << 2 * this->fan_count();
      return ok;
    }
  };
  for (Model model : ALL_MODELS) {
    SCOPED_TRACE(model_name(model));
    NoisyChip chip(model);
    Settings settings;
    settings.fan_alerts = true;
    Driver driver(chip, ModelBench::for_chip(settings, model, chip.fan_count()));
    EXPECT_EQ(driver.run_update(0), UpdateResult::STARTED);
  }
}

TEST(Driver_run_update, any_model_and_transfer_k_of_the_start_fails__the_next_good_updates_bring_full_speed) {
  for_every_chip([](Model model, bool spare) {
    ModelBench complete(model, spare);
    complete.update();
    for (size_t k = 0; k < complete.chip.accesses.size(); k++) {
      SCOPED_TRACE(k);
      ModelBench bench(model, spare);
      bench.chip.fail_transfer(k);
      EXPECT_EQ(bench.update(), UpdateResult::FAILED);
      EXPECT_EQ(bench.chip.accesses.size(), k + 1);
      EXPECT_EQ(bench.update(), UpdateResult::STARTED);
      EXPECT_EQ(bench.speeds(), bench.all(255));
    }
  });
}

TEST(Driver_run_update, emc2305__first_start_writes_what_v0_2_1_wrote) {
  Settings settings;
  settings.channels_in_use = 0b01111;
  settings.pwm_frequency = PwmFrequency::HZ_19531;
  settings.tach_edges = 3;
  settings.ramp_time_ms = 800;
  settings.stagger_time_ms = 0;
  settings.fan_alerts = true;
  Bench bench(settings);
  bench.driver.run_update(0);
  std::vector<std::pair<int, int>> writes;
  for (const Access &access : bench.chip.accesses) {
    if (access.kind == Access::Kind::WRITE)
      writes.emplace_back(access.address, access.value);
  }
  const std::vector<std::pair<int, int>> expected{
      {0x20, 0x60}, {0x2A, 0x00}, {0x2B, 0x00}, {0x33, 0x28}, {0x32, 0x00}, {0x30, 0xFF}, {0x43, 0x28},
      {0x42, 0x00}, {0x40, 0xFF}, {0x53, 0x28}, {0x52, 0x00}, {0x50, 0xFF}, {0x63, 0x28}, {0x62, 0x00},
      {0x60, 0xFF}, {0x73, 0x28}, {0x72, 0x00}, {0x70, 0xFF}, {0x2C, 0x05}, {0x2D, 0x15}, {0x31, 0x01},
      {0x41, 0x01}, {0x51, 0x01}, {0x61, 0x01}, {0x71, 0x01}, {0x39, 0xF5}, {0x49, 0xF5}, {0x59, 0xF5},
      {0x69, 0xF5}, {0x79, 0xF5}, {0x37, 0x20}, {0x47, 0x20}, {0x57, 0x20}, {0x67, 0x20}, {0x77, 0x20},
      {0x33, 0x68}, {0x43, 0x68}, {0x53, 0x68}, {0x63, 0x68}, {0x73, 0x68}, {0x29, 0x0F},
  };
  EXPECT_EQ(writes, expected);
}

// --- run_update: ID check ---

namespace {

constexpr uint8_t ADDRESS = 0x2F;  // the only one that every model can have

/// A driver that expects a model at ADDRESS, on a bus where the test decides what is there.
struct BusBench {
  explicit BusBench(Model expected, Settings settings = {}) : driver(bus, at_address(settings, expected)) {}

  static Settings at_address(Settings settings, Model model) {
    settings.model = model;
    settings.address = model == Model::AUTO ? 0 : ADDRESS;
    settings.channels_in_use &= (1 << channel_count(model)) - 1;
    return settings;
  }

  UpdateResult update() {
    this->now += 1000;
    return this->driver.run_update(this->now);
  }

  FakeBus bus;
  Driver driver;
  uint32_t now{0};
};

bool reads_ids(const BusAccess &it) {
  return it.access.kind == Access::Kind::READ && it.access.address == 0xFD && it.access.value == 2;
}

std::vector<std::array<int, 3>> as_numbers(const std::vector<BusAccess> &writes) {
  std::vector<std::array<int, 3>> result;
  for (const BusAccess &it : writes)
    result.push_back({it.device, it.access.address, it.access.value});
  return result;
}

using DeviceWrites = std::vector<std::array<int, 3>>;

/// Every model that is expected, with every other one that is there instead
template<typename Check>
void for_every_wrong_chip(Check check) {
  for (Model expected : ALL_MODELS) {
    for (Model actual : ALL_MODELS) {
      if (expected == actual)
        continue;
      SCOPED_TRACE(std::string(model_name(expected)) + " expected, " + model_name(actual) + " found");
      check(expected, actual);
    }
  }
}

}  // namespace

TEST(Driver_run_update, right_chip__ids_are_read_before_anything_else_in_every_start) {
  for (Model model : ALL_MODELS) {
    SCOPED_TRACE(model_name(model));
    BusBench bench(model);
    FakeChip chip(model);
    bench.bus.devices[ADDRESS] = &chip;
    for (int start = 0; start < 2; start++) {
      bench.bus.accesses.clear();
      EXPECT_EQ(bench.update(), UpdateResult::STARTED);
      EXPECT_TRUE(reads_ids(bench.bus.accesses.front()));
      bench.driver.set_tach_edges(3);  // asks for the second start
    }
  }
}

TEST(Driver_run_update, right_chip__normal_update_does_not_read_the_ids) {
  BusBench bench(Model::EMC2305);
  FakeChip chip;
  bench.bus.devices[ADDRESS] = &chip;
  bench.update();
  bench.bus.accesses.clear();
  EXPECT_EQ(bench.update(), UpdateResult::OK);
  EXPECT_EQ(std::count_if(bench.bus.accesses.begin(), bench.bus.accesses.end(), reads_ids), 0);
}

TEST(Driver_run_update, another_model__fails_and_names_both) {
  for_every_wrong_chip([](Model expected, Model actual) {
    BusBench bench(expected);
    FakeChip chip(actual);
    bench.bus.devices[ADDRESS] = &chip;
    EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::WRONG_MODEL);
    EXPECT_EQ(bench.driver.last_failure().expected, static_cast<uint8_t>(expected));
    EXPECT_EQ(bench.driver.last_failure().actual, static_cast<uint8_t>(actual));
  });
}

TEST(Driver_run_update, another_model__only_its_watchdog_is_switched_on) {
  for_every_wrong_chip([](Model expected, Model actual) {
    for (bool watchdog : {true, false}) {
      SCOPED_TRACE(watchdog);
      Settings settings;
      settings.watchdog = watchdog;
      BusBench bench(expected, settings);
      FakeChip chip(actual);
      bench.bus.devices[ADDRESS] = &chip;
      bench.update();
      EXPECT_EQ(as_numbers(bench.bus.writes()), (DeviceWrites{{ADDRESS, 0x20, 0x60}}));
    }
  });
}

TEST(Driver_run_update, another_model__counts_no_failed_transfer_and_no_reset) {
  BusBench bench(Model::EMC2303);
  FakeChip chip(Model::EMC2305);
  bench.bus.devices[ADDRESS] = &chip;
  for (int i = 0; i < 3; i++)
    bench.update();
  EXPECT_EQ(bench.driver.get_failed_transfers(), 0u);
  EXPECT_EQ(bench.driver.get_chip_resets(), 0u);
}

TEST(Driver_run_update, another_model__is_left_alone_long_enough_for_its_watchdog) {
  BusBench bench(Model::EMC2303);
  FakeChip chip(Model::EMC2305);
  bench.bus.devices[ADDRESS] = &chip;
  uint32_t last_access = 0, longest_pause = 0;
  for (int i = 0; i < 20; i++) {
    bench.bus.accesses.clear();
    bench.update();
    if (bench.bus.accesses.empty())
      continue;
    longest_pause = std::max(longest_pause, bench.now - last_access);
    last_access = bench.now;
  }
  EXPECT_GT(longest_pause, 4000u);
}

TEST(Driver_run_update, another_model_and_its_watchdog_cannot_be_switched_on__tries_again) {
  BusBench bench(Model::EMC2303);
  FakeChip chip(Model::EMC2305);
  bench.bus.devices[ADDRESS] = &chip;
  bench.bus.fail_transfer(1);
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::TRANSFER);
  EXPECT_EQ(bench.driver.get_failed_transfers(), 1u);
  EXPECT_EQ(chip.registers[0x20], 0x40);
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(chip.registers[0x20], 0x60);
}

TEST(Driver_run_update, foreign_device__fails_without_a_write) {
  for (uint8_t value : {0x00, 0x34, 0x5D, 0xFF}) {
    SCOPED_TRACE(int(value));
    BusBench bench(Model::EMC2305);
    ForeignDevice device(value);
    bench.bus.devices[ADDRESS] = &device;
    EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::OTHER_DEVICE);
    EXPECT_NE(bench.driver.last_failure().expected, bench.driver.last_failure().actual);
    EXPECT_TRUE(bench.bus.writes().empty());
    EXPECT_EQ(bench.driver.get_failed_transfers(), 0u);
  }
}

TEST(Driver_run_update, ids_cannot_be_read__fails_like_every_transfer) {
  BusBench bench(Model::EMC2305);
  FakeChip chip;
  bench.bus.devices[ADDRESS] = &chip;
  bench.bus.fail_transfer(0);
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::TRANSFER);
  EXPECT_EQ(bench.driver.last_failure().address, 0xFD);
  EXPECT_EQ(bench.driver.get_failed_transfers(), 1u);
  EXPECT_EQ(bench.bus.accesses.size(), 1u);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
}

TEST(Driver_run_update, right_chip_comes_after_a_wrong_one__starts) {
  BusBench bench(Model::EMC2303);
  FakeChip wrong(Model::EMC2305), right(Model::EMC2303);
  bench.bus.devices[ADDRESS] = &wrong;
  bench.update();
  bench.bus.devices[ADDRESS] = &right;
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
}

// --- run_update: report for a named model ---

namespace {

/// The number of searches that found nothing at 0x2C. If they found a chip elsewhere, they looked there twice.
size_t searches(const FakeBus &bus, size_t looks = 1) { return bus.count_accesses_to(0x2C) / looks; }

SearchReport report_of(std::initializer_list<FoundChip> chips) {
  SearchReport report;
  for (const FoundChip &chip : chips)
    report.chips[report.count++] = chip;
  return report;
}

}  // namespace

TEST(Driver_run_update, chip_never_seen__is_searched_for_once_when_it_counts_as_lost) {
  BusBench bench(Model::EMC2305);
  FakeChip elsewhere(Model::EMC2303);
  bench.bus.devices[0x4C] = &elsewhere;
  for (int i = 0; i < 3; i++) {
    bench.update();
    EXPECT_FALSE(bench.driver.is_lost());
    EXPECT_EQ(searches(bench.bus), 0u);
  }
  bench.update();
  EXPECT_TRUE(bench.driver.is_lost());
  EXPECT_EQ(searches(bench.bus, 2), 1u);
  for (int i = 0; i < 30; i++)
    bench.update();
  EXPECT_EQ(searches(bench.bus, 2), 1u);
}

TEST(Driver_take_search_report, chip_never_seen__gives_the_chips_that_were_found_once) {
  BusBench bench(Model::EMC2305);
  FakeChip elsewhere(Model::EMC2303);
  bench.bus.devices[0x4C] = &elsewhere;
  EXPECT_EQ(bench.driver.take_search_report(), std::nullopt);
  for (int i = 0; i < 4; i++)
    bench.update();
  EXPECT_EQ(bench.driver.take_search_report(), report_of({{Model::EMC2303, 0x4C}}));
  for (int i = 0; i < 30; i++) {
    EXPECT_EQ(bench.driver.take_search_report(), std::nullopt);
    bench.update();
  }
}

TEST(Driver_take_search_report, nothing_on_the_bus__is_empty) {
  BusBench bench(Model::EMC2305);
  for (int i = 0; i < 4; i++)
    bench.update();
  EXPECT_EQ(bench.driver.take_search_report(), report_of({}));
}

TEST(Driver_run_update, only_chip_is_elsewhere__is_never_used) {
  BusBench bench(Model::EMC2305);
  FakeChip elsewhere;
  bench.bus.devices[0x4C] = &elsewhere;
  for (int i = 0; i < 30; i++)
    EXPECT_NE(bench.update(), UpdateResult::STARTED);
  EXPECT_TRUE(bench.bus.writes().empty());
  EXPECT_EQ(bench.bus.count_accesses_to(0x4C), 1u);
}

TEST(Driver_run_update, search__does_not_count_failed_transfers) {
  BusBench bench(Model::EMC2305);
  for (int i = 0; i < 4; i++)
    bench.update();
  EXPECT_EQ(searches(bench.bus), 1u);
  EXPECT_EQ(bench.driver.get_failed_transfers(), 4u);
}

TEST(Driver_take_search_report, another_model_at_the_address__names_it_and_the_right_one) {
  BusBench bench(Model::EMC2303);
  FakeChip wrong(Model::EMC2305), right(Model::EMC2303);
  bench.bus.devices = {{ADDRESS, &wrong}, {0x4C, &right}};
  for (int i = 0; i < 4; i++)
    bench.update();
  EXPECT_EQ(bench.driver.take_search_report(), report_of({{Model::EMC2305, ADDRESS}, {Model::EMC2303, 0x4C}}));
}

TEST(Driver_take_search_report, foreign_device_at_the_address__names_the_chip_elsewhere) {
  BusBench bench(Model::EMC2305);
  ForeignDevice foreign(0);
  FakeChip right;
  bench.bus.devices = {{ADDRESS, &foreign}, {0x4C, &right}};
  for (int i = 0; i < 4; i++)
    bench.update();
  EXPECT_EQ(bench.driver.take_search_report(), report_of({{Model::EMC2305, 0x4C}}));
}

TEST(Driver_run_update, chip_worked_before_and_drops_out__is_not_searched_for) {
  BusBench bench(Model::EMC2305);
  FakeChip chip;
  bench.bus.devices[ADDRESS] = &chip;
  bench.update();
  bench.update();
  bench.bus.devices.clear();
  for (int i = 0; i < 30; i++)
    bench.update();
  EXPECT_TRUE(bench.driver.is_lost());
  EXPECT_EQ(searches(bench.bus), 0u);
  EXPECT_EQ(bench.driver.take_search_report(), std::nullopt);
}

TEST(Driver_run_update, only_the_first_update_fails__there_is_no_search) {
  BusBench bench(Model::EMC2305);
  FakeChip chip;
  bench.bus.devices[ADDRESS] = &chip;
  bench.bus.fail_transfer(0);
  for (int i = 0; i < 10; i++)
    bench.update();
  EXPECT_EQ(searches(bench.bus), 0u);
}

TEST(Driver_run_update, chips_of_others__are_skipped_in_the_search) {
  Settings settings;
  settings.other_addresses = 0b010001;  // 0x2C and 0x4C
  BusBench bench(Model::EMC2305, settings);
  FakeChip others[3];
  bench.bus.devices = {{0x2C, &others[0]}, {0x2D, &others[1]}, {0x4C, &others[2]}};
  for (int i = 0; i < 30; i++)
    bench.update();
  EXPECT_EQ(bench.bus.count_accesses_to(0x2C), 0u);
  EXPECT_EQ(bench.bus.count_accesses_to(0x4C), 0u);
  EXPECT_EQ(bench.driver.take_search_report(), report_of({{Model::EMC2305, 0x2D}}));
}

TEST(Driver_run_update, paused_before_the_chip_counts_as_lost__there_is_no_search) {
  BusBench bench(Model::EMC2305);
  bench.update();
  bench.driver.set_paused(true);
  for (int i = 0; i < 30; i++)
    bench.update();
  EXPECT_EQ(searches(bench.bus), 0u);
}

// --- run_update: model auto ---

TEST(Driver_run_update, auto_with_one_chip__uses_it_from_the_first_update) {
  for (Model model : ALL_MODELS) {
    for (uint8_t address : POSSIBLE_ADDRESSES) {
      if (!is_possible_address(model, address))
        continue;
      SCOPED_TRACE(std::string(model_name(model)) + " at " + std::to_string(address));
      BusBench bench(Model::AUTO);
      FakeChip chip(model);
      bench.bus.devices[address] = &chip;
      EXPECT_EQ(bench.driver.get_model(), Model::AUTO);
      EXPECT_EQ(bench.driver.get_address(), 0);
      EXPECT_EQ(bench.update(), UpdateResult::STARTED);
      EXPECT_EQ(bench.driver.get_model(), model);
      EXPECT_EQ(bench.driver.get_address(), address);
      EXPECT_EQ(bench.driver.take_search_report(), report_of({{model, address}}));

      const size_t all = bench.bus.accesses.size(), its = bench.bus.count_accesses_to(address);
      for (int i = 0; i < 10; i++)
        bench.update();
      EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::NONE);
      EXPECT_EQ(bench.bus.accesses.size() - all, bench.bus.count_accesses_to(address) - its) << "other addresses";
      EXPECT_EQ(bench.driver.take_search_report(), std::nullopt);
    }
  }
}

TEST(Driver_run_update, auto_with_fan_alerts__asks_only_for_existing_fans) {
  Settings settings;
  settings.fan_alerts = true;
  BusBench bench(Model::AUTO, settings);
  FakeChip chip(Model::EMC2302, true);
  bench.bus.devices[0x2E] = &chip;
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(chip.registers[0x29], 0b00011);
}

TEST(Driver_run_update, auto_and_chips_of_others__are_not_accessed) {
  Settings settings;
  settings.other_addresses = 0b000001;  // 0x2C
  BusBench bench(Model::AUTO, settings);
  FakeChip other, chip;
  bench.bus.devices = {{0x2C, &other}, {0x4D, &chip}};
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.driver.get_address(), 0x4D);
  EXPECT_EQ(bench.bus.count_accesses_to(0x2C), 0u);
}

TEST(Driver_run_update, auto_without_a_chip__fails_and_writes_nothing) {
  BusBench bench(Model::AUTO);
  ForeignDevice foreign(0x5D);
  bench.bus.devices[0x2D] = &foreign;
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::NOT_FOUND);
  for (int i = 0; i < 20; i++)
    bench.update();
  EXPECT_TRUE(bench.bus.writes().empty());
  EXPECT_EQ(bench.driver.get_failed_transfers(), 0u);
}

TEST(Driver_run_update, auto_without_a_chip__searches_in_every_update_and_after_3_s_every_5_s) {
  BusBench bench(Model::AUTO);
  std::vector<uint32_t> times;
  for (int i = 0; i < 16; i++) {
    const size_t before = searches(bench.bus);
    bench.update();
    if (searches(bench.bus) != before)
      times.push_back(bench.now);
  }
  EXPECT_EQ(times, (std::vector<uint32_t>{1000, 2000, 3000, 4000, 9000, 14000}));
}

TEST(Driver_take_search_report, auto_without_a_chip__gives_one_report_for_all_searches) {
  BusBench bench(Model::AUTO);
  int reports = 0;
  for (int i = 0; i < 30; i++) {
    bench.update();
    const auto report = bench.driver.take_search_report();
    if (report.has_value()) {
      reports++;
      EXPECT_EQ(report->count, 0);
    }
  }
  EXPECT_EQ(reports, 1);
}

TEST(Driver_run_update, auto_and_the_chip_comes_later__is_found_without_a_restart) {
  BusBench bench(Model::AUTO);
  FakeChip chip(Model::EMC2302);
  for (int i = 0; i < 9; i++)
    bench.update();
  bench.driver.take_search_report();
  bench.bus.devices[0x2E] = &chip;
  std::vector<UpdateResult> results;
  for (int i = 0; i < 5; i++)
    results.push_back(bench.update());
  EXPECT_EQ(std::count(results.begin(), results.end(), UpdateResult::STARTED), 1);
  EXPECT_EQ(bench.driver.take_search_report(), report_of({{Model::EMC2302, 0x2E}}));
}

TEST(Driver_run_update, auto_with_several_chips__only_switches_every_watchdog_on) {
  for (bool watchdog : {true, false}) {
    SCOPED_TRACE(watchdog);
    Settings settings;
    settings.watchdog = watchdog;
    BusBench bench(Model::AUTO, settings);
    FakeChip first(Model::EMC2303), second(Model::EMC2305);
    bench.bus.devices = {{0x2C, &first}, {0x4D, &second}};
    EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::SEVERAL_FOUND);
    EXPECT_EQ(as_numbers(bench.bus.writes()), (DeviceWrites{{0x2C, 0x20, 0x60}, {0x4D, 0x20, 0x60}}));
    for (int i = 0; i < 20; i++)
      EXPECT_NE(bench.update(), UpdateResult::STARTED);
    for (const BusAccess &it : bench.bus.writes()) {
      EXPECT_EQ(it.access.address, 0x20);
      EXPECT_EQ(it.access.value, 0x60);
    }
    EXPECT_EQ(bench.driver.get_failed_transfers(), 0u);
  }
}

TEST(Driver_run_update, auto_with_several_chips__leaves_them_alone_long_enough_for_their_watchdogs) {
  BusBench bench(Model::AUTO);
  FakeChip first(Model::EMC2303), second(Model::EMC2305);
  bench.bus.devices = {{0x2C, &first}, {0x4D, &second}};
  uint32_t last_access = 0, longest_pause = 0;
  for (int i = 0; i < 20; i++) {
    bench.bus.accesses.clear();
    bench.update();
    if (bench.bus.accesses.empty())
      continue;
    longest_pause = std::max(longest_pause, bench.now - last_access);
    last_access = bench.now;
  }
  EXPECT_GT(longest_pause, 4000u);
}

TEST(Driver_take_search_report, auto_with_several_chips__names_all_of_them_once) {
  BusBench bench(Model::AUTO);
  FakeChip first(Model::EMC2303), second(Model::EMC2305);
  bench.bus.devices = {{0x2C, &first}, {0x4D, &second}};
  bench.update();
  EXPECT_EQ(bench.driver.take_search_report(), report_of({{Model::EMC2303, 0x2C}, {Model::EMC2305, 0x4D}}));
  for (int i = 0; i < 20; i++) {
    bench.update();
    EXPECT_EQ(bench.driver.take_search_report(), std::nullopt);
  }
}

TEST(Driver_run_update, auto_with_several_chips_and_one_write_fails__the_others_still_get_theirs) {
  BusBench bench(Model::AUTO);
  FakeChip first(Model::EMC2303), second(Model::EMC2305);
  bench.bus.devices = {{0x2C, &first}, {0x4D, &second}};
  bench.bus.fail_transfer(10);  // the first after the search: 6 addresses, and the 4 empty ones again
  EXPECT_EQ(bench.update(), UpdateResult::FAILED);
  EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::SEVERAL_FOUND);
  EXPECT_EQ(bench.driver.get_failed_transfers(), 1u);
  EXPECT_EQ(first.registers[0x20], 0x40);
  EXPECT_EQ(second.registers[0x20], 0x60);
  bench.update();
  EXPECT_EQ(first.registers[0x20], 0x60);
}

TEST(Driver_run_update, auto_with_two_chips_and_any_read_of_the_search_fails__uses_neither) {
  for (size_t k = 0; k < 10; k++) {
    SCOPED_TRACE(k);
    BusBench bench(Model::AUTO);
    FakeChip first(Model::EMC2305), second(Model::EMC2302);
    bench.bus.devices = {{0x2C, &first}, {0x2E, &second}};
    bench.bus.fail_transfer(k);
    EXPECT_EQ(bench.update(), UpdateResult::FAILED);
    EXPECT_EQ(bench.driver.last_failure().kind, Failure::Kind::SEVERAL_FOUND);
    EXPECT_EQ(first.registers[0x20], 0x60);
    EXPECT_EQ(second.registers[0x20], 0x60);
  }
}

TEST(Driver_run_update, auto_and_all_but_one_of_several_chips_go__uses_the_last_one) {
  BusBench bench(Model::AUTO);
  FakeChip first(Model::EMC2303), second(Model::EMC2305);
  bench.bus.devices = {{0x2C, &first}, {0x4D, &second}};
  bench.update();
  bench.bus.devices.erase(0x2C);
  EXPECT_EQ(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(bench.driver.get_address(), 0x4D);
}

TEST(Driver_run_update, auto_and_the_chip_drops_out__stays_with_its_address) {
  BusBench bench(Model::AUTO);
  FakeChip chip, other;
  bench.bus.devices[0x2D] = &chip;
  bench.update();
  bench.update();
  const size_t before = searches(bench.bus);
  bench.bus.devices = {{0x4C, &other}};
  for (int i = 0; i < 20; i++)
    EXPECT_NE(bench.update(), UpdateResult::STARTED);
  EXPECT_EQ(searches(bench.bus), before);
  EXPECT_EQ(bench.bus.count_accesses_to(0x4C), 2u) << "the first search";
  bench.bus.devices[0x2D] = &chip;
  std::vector<UpdateResult> results;
  for (int i = 0; i < 6; i++)
    results.push_back(bench.update());
  EXPECT_EQ(std::count(results.begin(), results.end(), UpdateResult::STARTED), 1);
}

TEST(Driver_run_update, auto_and_transfer_k_of_the_first_update_fails__no_other_device_is_written) {
  BusBench complete(Model::AUTO);
  FakeChip whole(Model::EMC2303);
  complete.bus.devices[0x2D] = &whole;
  complete.update();
  for (size_t k = 0; k < complete.bus.accesses.size(); k++) {
    SCOPED_TRACE(k);
    BusBench bench(Model::AUTO);
    FakeChip chip(Model::EMC2303);
    bench.bus.devices[0x2D] = &chip;
    bench.bus.fail_transfer(k);
    // The search reads 6 addresses, and the 5 empty ones again. Without the chip's own answer it finds nothing.
    const bool harmless = k < 11 && k != 1;
    EXPECT_EQ(bench.update(), harmless ? UpdateResult::STARTED : UpdateResult::FAILED);
    EXPECT_EQ(bench.update(), harmless ? UpdateResult::OK : UpdateResult::STARTED);
    for (const BusAccess &it : bench.bus.writes())
      EXPECT_EQ(it.device, 0x2D);
  }
}

// --- the other methods with model auto ---

TEST(Driver_set_duty, auto_before_the_chip_is_known__is_in_effect_later) {
  BusBench bench(Model::AUTO);
  FakeChip chip(Model::EMC2303);
  for (uint8_t channel = 1; channel <= 5; channel++)
    EXPECT_TRUE(bench.driver.set_duty(channel, 40 + channel));
  bench.update();
  bench.bus.devices[0x2C] = &chip;
  for (int i = 0; i < 6; i++)
    bench.update();
  EXPECT_EQ(chip.effective_duty(1), 41);
  EXPECT_EQ(chip.effective_duty(2), 42);
  EXPECT_EQ(chip.effective_duty(3), 43);
}

TEST(Driver_set_target_rpm, auto_before_the_chip_is_known__is_in_effect_later) {
  BusBench bench(Model::AUTO);
  FakeChip chip(Model::EMC2302);
  chip.set_count(2, 2000);
  EXPECT_EQ(bench.driver.set_target_rpm(2, 1000.0f), TargetResult::ACCEPTED);
  bench.bus.devices[0x2F] = &chip;
  for (int i = 0; i < 8; i++)
    bench.update();
  EXPECT_TRUE(bench.driver.is_rpm_controlled(2));
}

TEST(Driver_set_duty, auto_and_a_channel_the_chip_lacks__is_accepted_without_effect) {
  BusBench bench(Model::AUTO);
  FakeChip chip(Model::EMC2302);
  bench.bus.devices[0x2F] = &chip;
  bench.driver.set_duty(3, 100);
  bench.driver.set_target_rpm(4, 1000.0f);
  bench.update();
  bench.update();
  EXPECT_TRUE(bench.driver.set_duty(3, 50));
  EXPECT_EQ(bench.driver.set_target_rpm(4, 1000.0f), TargetResult::ACCEPTED);
  for (int i = 0; i < 5; i++)
    EXPECT_EQ(bench.update(), UpdateResult::OK);
  for (uint8_t channel : {3, 4, 5}) {
    EXPECT_EQ(bench.driver.get_rpm(channel).state, RpmState::NO_READING);
    EXPECT_FALSE(bench.driver.is_stalled(channel));
    EXPECT_FALSE(bench.driver.is_rpm_controlled(channel));
  }
  for (const BusAccess &it : bench.bus.accesses)
    EXPECT_FALSE(it.device == 0x2F && chip.is_spare(it.access.address)) << std::hex << int(it.access.address);
}

TEST(Driver_set_duty, auto_and_a_channel_that_is_not_listed__is_refused) {
  Settings settings;
  settings.channels_in_use = 0b00011;
  BusBench bench(Model::AUTO, settings);
  FakeChip chip;
  bench.bus.devices[0x2F] = &chip;
  EXPECT_FALSE(bench.driver.set_duty(3, 100));
  bench.update();
  EXPECT_FALSE(bench.driver.set_duty(3, 100));
  EXPECT_FALSE(bench.driver.set_duty(6, 100));
}

TEST(Driver_get_missing_channels, chip_not_known_yet__is_none) {
  BusBench bench(Model::AUTO);
  bench.update();
  EXPECT_EQ(bench.driver.get_missing_channels(), 0);
}
TEST(Driver_get_missing_channels, chip_has_every_channel_in_use__is_none) {
  Settings settings;
  settings.channels_in_use = 0b00101;
  BusBench bench(Model::AUTO, settings);
  FakeChip chip(Model::EMC2303);
  bench.bus.devices[0x2C] = &chip;
  bench.update();
  EXPECT_EQ(bench.driver.get_missing_channels(), 0);
}
TEST(Driver_get_missing_channels, chip_lacks_channels_in_use__are_these) {
  Settings settings;
  settings.channels_in_use = 0b10110;
  BusBench bench(Model::AUTO, settings);
  FakeChip chip(Model::EMC2302);
  bench.bus.devices[0x2E] = &chip;
  bench.update();
  EXPECT_EQ(bench.driver.get_missing_channels(), 0b10100);
}

TEST(Driver_get_model, named_model__is_that_of_the_settings) {
  BusBench bench(Model::EMC2303);
  EXPECT_EQ(bench.driver.get_model(), Model::EMC2303);
  EXPECT_EQ(bench.driver.get_address(), ADDRESS);
  for (int i = 0; i < 5; i++)
    bench.update();
  EXPECT_EQ(bench.driver.get_model(), Model::EMC2303);
  EXPECT_EQ(bench.driver.get_address(), ADDRESS);
}
