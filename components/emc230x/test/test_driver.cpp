#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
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

/// Fails every transfer of one update in turn, each time on a fresh bench.
template<typename MakeBench>
void expect_every_failed_transfer_ends_the_update(MakeBench make_bench) {
  size_t transfers;
  {
    auto bench = make_bench();
    bench->driver.run_update(1000);
    transfers = bench->chip.accesses.size();
  }
  ASSERT_GT(transfers, 10u);
  for (size_t k = 0; k < transfers; k++) {
    SCOPED_TRACE("transfer " + std::to_string(k));
    auto bench = make_bench();
    bench->chip.fail_transfer(k);
    EXPECT_EQ(bench->driver.run_update(1000), UpdateResult::FAILED);
    EXPECT_EQ(bench->chip.accesses.size(), k + 1);
    EXPECT_EQ(bench->driver.get_failed_transfers(), 1u);
    EXPECT_EQ(bench->driver.get_chip_resets(), 0u);
    EXPECT_EQ(bench->driver.last_failure().kind, Failure::Kind::TRANSFER);
    EXPECT_EQ(bench->driver.last_failure().address, bench->chip.accesses.back().address);
    expect_no_readings(bench->driver);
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
