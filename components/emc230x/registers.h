#pragma once

// Registers and arithmetic of the EMC2301/2/3/5. No ESPHome includes, so that it can be tested on the PC.
// Section and table numbers refer to Microchip's data sheet DS20006532A.

#include <cstdint>

namespace esphome::emc230x {

// Chip registers (table 6-1)
constexpr uint8_t REG_CONFIGURATION = 0x20;
constexpr uint8_t REG_FAN_STATUS = 0x24;  // followed by the stall status in 0x25 and the spin-up status in 0x26
constexpr uint8_t REG_FAN_INTERRUPT_ENABLE = 0x29;
constexpr uint8_t REG_PWM_POLARITY = 0x2A;
constexpr uint8_t REG_PWM_OUTPUT_TYPE = 0x2B;
constexpr uint8_t REG_PWM_BASE_45 = 0x2C;
constexpr uint8_t REG_PWM_BASE_123 = 0x2D;

// Registers of channel 1; see channel_register() for the others
constexpr uint8_t REG_FAN_SETTING = 0x30;
constexpr uint8_t REG_PWM_DIVIDE = 0x31;
constexpr uint8_t REG_FAN_CONFIGURATION_1 = 0x32;
constexpr uint8_t REG_FAN_CONFIGURATION_2 = 0x33;
constexpr uint8_t REG_GAIN = 0x35;
constexpr uint8_t REG_SPIN_UP = 0x36;
constexpr uint8_t REG_MAX_STEP = 0x37;
constexpr uint8_t REG_MIN_DRIVE = 0x38;
constexpr uint8_t REG_VALID_TACH_COUNT = 0x39;
constexpr uint8_t REG_TARGET_LOW = 0x3C;
constexpr uint8_t REG_TARGET_HIGH = 0x3D;   // writing it applies both bytes
constexpr uint8_t REG_TACH_READING = 0x3E;  // high byte, followed by the low byte in 0x3F

constexpr uint8_t channel_register(uint8_t channel, uint8_t channel_1_address) {
  return static_cast<uint8_t>(channel_1_address + (channel - 1) * 0x10);
}

// Configuration. The chip's own SMBus time-out stays off, as after power-on.
constexpr uint8_t CONFIGURATION_NO_BUS_TIMEOUT = 0x40;
constexpr uint8_t CONFIGURATION_WATCHDOG = 0x20;
constexpr uint8_t CONFIGURATION_MASK = 0xE3;

constexpr uint8_t STATUS_WATCHDOG_EXPIRED = 0x80;

constexpr uint8_t CHANNELS_MASK = 0x1F;

// Fan Configuration 1. In RPM mode the chip adjusts the speed every 400 ms, its default: the usual 100 ms is shorter
// than one measurement of a slow fan.
constexpr uint8_t CONFIGURATION_1_RPM_MODE = 0x80;
constexpr uint8_t CONFIGURATION_1_UPDATE_400_MS = 0x03;

// Fan Configuration 2. The derivative option keeps its power-on value; it only matters in RPM mode.
constexpr uint8_t CONFIGURATION_2_RAMP = 0x40;
constexpr uint8_t CONFIGURATION_2_NOISE_FILTER = 0x20;
constexpr uint8_t CONFIGURATION_2_BASE = 0x08;
constexpr uint8_t CONFIGURATION_2_MASK = 0x7E;

constexpr uint8_t MAX_STEP_DEFAULT = 0x10;
constexpr uint8_t MAX_STEP_MASK = 0x3F;

// The chip's own defaults for RPM mode
constexpr uint8_t GAIN_DEFAULT = 0x2A;
constexpr uint8_t GAIN_MASK = 0x3F;
constexpr uint8_t SPIN_UP_DEFAULT = 0x19;
constexpr uint8_t TARGET_LOW_MASK = 0xF8;

constexpr uint8_t DUTY_FULL = 0xFF;

// The chip's default stall limit. One step of the register is 32 counts.
constexpr uint8_t VALID_TACH_COUNT = 0xF5;
constexpr uint16_t MAX_TURNING_COUNT = VALID_TACH_COUNT * 32;

/// The slowest target. About 10 % faster than the stall limit, where normal jitter would look like a stopped fan.
constexpr uint16_t MAX_TARGET_COUNT = 7040;
constexpr float MAX_TARGET_RPM = 16000.0f;
/// A faster reading is noise. Above the highest target, so that a fan that is a little too fast keeps its target.
constexpr float MAX_PLAUSIBLE_RPM = 17600.0f;

constexpr uint16_t RAMP_PERIOD_MS = 100;

enum class PwmFrequency : uint8_t { HZ_26000 = 0, HZ_19531 = 1, HZ_4882 = 2, HZ_2441 = 3 };

enum class RpmState : uint8_t { NO_READING, STOPPED, TURNING };

struct RpmReading {
  RpmState state{RpmState::NO_READING};
  float rpm{0.0f};  // 0 unless state is TURNING
};

enum class TargetResult : uint8_t {
  ACCEPTED,
  REFUSED,     // too slow for the chip to measure
  FULL_SPEED,  // not a number, or above MAX_TARGET_RPM
};

struct Target {
  TargetResult result{TargetResult::REFUSED};
  uint16_t count{0};  // 0 unless accepted
};

bool is_valid_edge_count(uint8_t edges);

/// Fan Configuration 1 with RPM mode off and a ramp period of 100 ms.
/// @param edges 3, 5, 7 or 9
/// @param multiplier 1, 2, 4 or 8
uint8_t config1_value(uint8_t edges, uint8_t multiplier);

/// The same with RPM mode on.
uint8_t config1_rpm_mode_value(uint8_t edges, uint8_t multiplier);

uint16_t count_from_bytes(uint8_t high, uint8_t low);

/// Speed of a two-pole fan (equation 4-2). A count above the stall limit is a stopped fan or one too slow to measure.
RpmReading rpm_from_count(uint16_t count, uint8_t edges, uint8_t multiplier);

/// The tach count the chip has to hold for a speed.
Target target_from_rpm(float rpm, uint8_t edges, uint8_t multiplier);

uint8_t target_low_byte(uint16_t count);
uint8_t target_high_byte(uint16_t count);

/// Largest change per 100 ms, so that a change from 0 to 255 takes at most ramp_time_ms.
/// @param ramp_time_ms 500 to 25500
uint8_t ramp_step(uint16_t ramp_time_ms);

/// A level that is not a number gives full speed.
uint8_t duty_from_level(float level);

}  // namespace esphome::emc230x
