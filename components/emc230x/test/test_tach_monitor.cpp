#include <gtest/gtest.h>

#include <cstdint>

#include "tach_monitor.h"

using namespace esphome::emc230x;

namespace {

/// Feeds a monitor with readings whose count changes every time, as a real fan's does.
struct MonitorBench {
  void add_good(uint32_t now) { this->monitor.add(this->next_count++, true, now); }
  void add_bad(uint32_t now) { this->monitor.add(this->next_count++, false, now); }
  void add_frozen(uint32_t now) { this->monitor.add(1966, true, now); }

  TachMonitor monitor;
  uint16_t next_count{3000};
};

}  // namespace

// --- add, is_good ---

TEST(TachMonitor_is_good, before_the_first_reading__is_false) { EXPECT_FALSE(TachMonitor{}.is_good()); }

TEST(TachMonitor_is_good, plausible_reading__is_true) {
  MonitorBench bench;
  bench.add_good(0);
  EXPECT_TRUE(bench.monitor.is_good());
}

TEST(TachMonitor_is_good, implausible_reading__is_false) {
  MonitorBench bench;
  bench.add_good(0);
  bench.add_bad(1000);
  EXPECT_FALSE(bench.monitor.is_good());
}

TEST(TachMonitor_is_good, same_count_for_10_s__is_false_from_then_on) {
  MonitorBench bench;
  for (uint32_t now = 50000; now < 60000; now += 1000) {
    bench.add_frozen(now);
    EXPECT_TRUE(bench.monitor.is_good()) << now;
  }
  for (uint32_t now : {60000, 61000}) {
    bench.add_frozen(now);
    EXPECT_FALSE(bench.monitor.is_good()) << now;
  }
}

TEST(TachMonitor_is_good, same_count_20_times_in_2_s__stays_true) {
  MonitorBench bench;
  for (uint32_t i = 0; i < 20; i++) {
    bench.add_frozen(i * 100);
    EXPECT_TRUE(bench.monitor.is_good()) << i;
  }
}

TEST(TachMonitor_is_good, same_count_every_3_s__stays_true_until_the_10th) {
  MonitorBench bench;
  for (uint32_t i = 1; i <= 9; i++) {
    bench.add_frozen(i * 3000);
    EXPECT_TRUE(bench.monitor.is_good()) << i;
  }
  bench.add_frozen(30000);
  EXPECT_FALSE(bench.monitor.is_good());
}

TEST(TachMonitor_is_good, count_changes_after_it_was_frozen__is_true_again) {
  MonitorBench bench;
  for (uint32_t now = 0; now <= 10000; now += 1000)
    bench.add_frozen(now);
  ASSERT_FALSE(bench.monitor.is_good());
  bench.add_good(11000);
  EXPECT_TRUE(bench.monitor.is_good());
}

// --- has_failed ---

TEST(TachMonitor_has_failed, good_readings_only__is_false) {
  MonitorBench bench;
  for (uint32_t now = 0; now <= 60000; now += 1000) {
    bench.add_good(now);
    EXPECT_FALSE(bench.monitor.has_failed()) << now;
  }
}

TEST(TachMonitor_has_failed, bad_for_less_than_5_s__is_false) {
  MonitorBench bench;
  for (uint32_t now : {1000, 2000, 5999}) {
    bench.add_bad(now);
    EXPECT_FALSE(bench.monitor.has_failed()) << now;
  }
}

TEST(TachMonitor_has_failed, bad_reading_5_s_after_the_first__is_true) {
  MonitorBench bench;
  bench.add_bad(1000);
  bench.add_bad(6000);
  EXPECT_TRUE(bench.monitor.has_failed());
}

TEST(TachMonitor_has_failed, good_readings_between_two_bad_ones__is_true) {
  MonitorBench bench;
  bench.add_bad(1000);
  for (uint32_t now : {2000, 3000, 4000, 5000})
    bench.add_good(now);
  bench.add_bad(6000);
  EXPECT_TRUE(bench.monitor.has_failed());
}

TEST(TachMonitor_has_failed, good_for_30_s_between_two_bad_ones__is_false) {
  MonitorBench bench;
  bench.add_bad(1000);
  for (uint32_t now = 2000; now <= 31000; now += 1000)
    bench.add_good(now);
  bench.add_bad(32000);
  EXPECT_FALSE(bench.monitor.has_failed());
}

TEST(TachMonitor_has_failed, good_for_29_s_between_two_bad_ones__is_true) {
  MonitorBench bench;
  bench.add_bad(1000);
  for (uint32_t now = 2000; now <= 30000; now += 1000)
    bench.add_good(now);
  bench.add_bad(31000);
  EXPECT_TRUE(bench.monitor.has_failed());
}

TEST(TachMonitor_has_failed, good_reading_5_s_after_the_first_bad_one__is_false) {
  MonitorBench bench;
  bench.add_bad(1000);
  bench.add_good(6000);
  EXPECT_FALSE(bench.monitor.has_failed());
}

TEST(TachMonitor_has_failed, frozen_count__is_true_after_15_s_and_not_before) {
  MonitorBench bench;
  for (uint32_t now = 0; now < 15000; now += 1000) {
    bench.add_frozen(now);
    EXPECT_FALSE(bench.monitor.has_failed()) << now;
  }
  bench.add_frozen(15000);
  EXPECT_TRUE(bench.monitor.has_failed());
}

TEST(TachMonitor_has_failed, bad_readings_60_s_apart__is_true_at_the_second) {
  MonitorBench bench;
  bench.add_bad(1000);
  EXPECT_FALSE(bench.monitor.has_failed());
  bench.add_bad(61000);
  EXPECT_TRUE(bench.monitor.has_failed());
}

TEST(TachMonitor_start_watch, during_an_episode__forgets_it) {
  MonitorBench bench;
  bench.add_bad(1000);
  bench.add_bad(6000);
  bench.monitor.start_watch();
  EXPECT_FALSE(bench.monitor.has_failed());
  bench.add_bad(7000);
  EXPECT_FALSE(bench.monitor.has_failed());
  bench.add_bad(12000);
  EXPECT_TRUE(bench.monitor.has_failed());
}

// --- start_hold, is_held ---

TEST(TachMonitor_is_held, never_held__is_false) {
  MonitorBench bench;
  bench.add_good(0);
  EXPECT_FALSE(bench.monitor.is_held());
}

TEST(TachMonitor_is_held, less_than_5_minutes_after_the_start__is_true) {
  MonitorBench bench;
  bench.monitor.start_hold(1000);
  EXPECT_TRUE(bench.monitor.is_held());
  bench.add_good(300999);
  EXPECT_TRUE(bench.monitor.is_held());
}

TEST(TachMonitor_is_held, minutes_5_after_the_start__is_false) {
  MonitorBench bench;
  bench.monitor.start_hold(1000);
  bench.add_good(301000);
  EXPECT_FALSE(bench.monitor.is_held());
}

// --- the clock wraps ---

TEST(TachMonitor_has_failed, clock_wraps_during_an_episode__is_true_after_the_same_time) {
  const uint32_t start = UINT32_MAX - 2000;
  MonitorBench bench;
  bench.add_bad(start);
  bench.add_bad(start + 4999);
  EXPECT_FALSE(bench.monitor.has_failed());
  bench.add_bad(start + 5000);
  EXPECT_TRUE(bench.monitor.has_failed());
}

TEST(TachMonitor_is_held, clock_wraps_during_a_hold__ends_after_the_same_time) {
  const uint32_t start = UINT32_MAX - 2000;
  MonitorBench bench;
  bench.monitor.start_hold(start);
  bench.add_good(start + 299999);
  EXPECT_TRUE(bench.monitor.is_held());
  bench.add_good(start + 300000);
  EXPECT_FALSE(bench.monitor.is_held());
}
