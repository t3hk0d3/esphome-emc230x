#pragma once

// A simulated chip. It has the power-on values of table 6-1 and the behaviour the driver relies on.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include "driver.h"

namespace esphome::emc230x {

struct Access {
  enum class Kind : uint8_t { READ, WRITE } kind;
  uint8_t address;
  uint8_t value;  // the first byte read, or the byte written
};

class FakeChip : public RegisterBus {
 public:
  /// @param has_spare_registers whether the registers and bits of the fans that a smaller model lacks exist all the
  /// same. The data sheet does not say. If not, they read as 0 and ignore writes (6.1).
  explicit FakeChip(Model model = Model::EMC2305, bool has_spare_registers = false)
      : model_(model), has_spare_registers_(has_spare_registers) {
    this->reset();
  }

  uint8_t fan_count() const {
    switch (this->model_) {
      case Model::EMC2301:
        return 1;
      case Model::EMC2302:
        return 2;
      case Model::EMC2303:
        return 3;
      default:
        return 5;
    }
  }

  /// Belongs only to fans that the model lacks.
  bool is_spare(uint8_t address) const {
    if (address == 0x2C)
      return this->fan_count() <= 3;
    return address >= 0x30 && address < 0x80 && (address >> 4) - 2 > this->fan_count();
  }

  /// Power-on reset. The access list and the test switches stay.
  void reset() {
    this->registers.fill(0x00);
    this->registers[0x20] = 0x40;
    for (uint8_t base = 0x30; base <= 0x70; base += 0x10) {
      const std::array<uint8_t, 16> power_on{0x00, 0x01, 0x2B, 0x28, 0x00, 0x2A, 0x19, 0x10,
                                             0x66, 0xF5, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0xF8};
      std::copy(power_on.begin(), power_on.end(), this->registers.begin() + base);
    }
    for (int address = 0; address < 0x80; address++) {
      if (!this->has_spare_registers_ && this->is_spare(address))
        this->registers[address] = 0x00;
    }
    this->registers[0xFD] = static_cast<uint8_t>(this->model_);
    this->registers[0xFE] = 0x5D;
    this->applied_targets.fill(0x1FFF);
    this->watchdog_speed_.fill(false);
  }

  bool read(uint8_t /*device*/, uint8_t address, uint8_t *data, size_t length) override {
    if (!this->transfer_(Access::Kind::READ, address, this->registers[address]))
      return false;
    if (address == 0x24)
      this->ramping_.fill(false);  // the next update: every ramp has ended
    for (size_t i = 0; i < length; i++) {
      const uint8_t current = address + i;
      data[i] = is_speed(current) ? this->present_speed_(current) : this->registers[current];
      if (current >= 0x24 && current <= 0x27)
        this->registers[current] = 0x00;  // cleared by reading
    }
    return true;
  }

  bool write(uint8_t /*device*/, uint8_t address, uint8_t value) override {
    EXPECT_NE(address, 0xEF) << "the software lock must never be written";
    const bool ok = this->transfer_(Access::Kind::WRITE, address, value);
    if (ok || this->failed_writes_arrive)
      this->store_(address, value);
    return ok;
  }

  static bool is_speed(uint8_t address) { return address >= 0x30 && address <= 0x70 && (address & 0x0F) == 0; }

  bool is_in_rpm_mode(uint8_t channel) const { return this->registers[0x22 + channel * 0x10] & 0x80; }

  /// The chip's watchdog expires: full speed until the next order for a channel, and RPM mode ends (4.11).
  /// @param clears_rpm_mode whether the RPM mode bit also reads as 0 then, which the data sheet leaves open
  void expire_watchdog(bool clears_rpm_mode) {
    this->registers[0x24] |= 0x80;
    this->watchdog_speed_.fill(true);
    if (clears_rpm_mode) {
      for (uint8_t base = 0x30; base <= 0x70; base += 0x10)
        this->registers[base + 2] &= 0x7F;
    }
  }

  /// What the fan gets, whatever the polarity. In RPM mode that is some reduced speed, or nothing without a target; the
  /// speed register is ignored, and applies again afterwards.
  uint8_t effective_duty(uint8_t channel) const {
    if (this->watchdog_speed_[channel - 1])
      return 255;
    if (this->is_in_rpm_mode(channel))
      return this->applied_targets[channel - 1] >> 5 == 0xFF ? 0 : 102;
    const uint8_t setting = this->registers[0x20 + channel * 0x10];
    const bool inverted = this->registers[0x2A] & (1 << (channel - 1));
    return inverted ? 255 - setting : setting;
  }

  void set_count(uint8_t channel, uint16_t count) {
    this->registers[0x2E + channel * 0x10] = count >> 5;
    this->registers[0x2F + channel * 0x10] = count << 3;
  }

  /// The given transfer fails, counted from 0 at the next one.
  void fail_transfer(size_t index) { this->fail_at_ = this->transfers_ + index; }

  std::vector<uint8_t> written_addresses() const {
    std::vector<uint8_t> result;
    for (const Access &access : this->accesses) {
      if (access.kind == Access::Kind::WRITE)
        result.push_back(access.address);
    }
    return result;
  }

  std::array<uint8_t, 256> registers{};
  std::array<uint16_t, 5> applied_targets{};  // index 0 is channel 1; applied by writing the high byte
  std::vector<Access> accesses;               // failed ones included
  bool silent{false};                         // every transfer fails
  bool ramp_is_stuck{false};                  // with the ramp on, the speed never changes
  bool failed_writes_arrive{false};           // a failed write is stored all the same
  bool slow_ramp{false};                      // with the ramp on, a new speed is only read in the next update
  bool watchdog_is_hidden{false};             // after the watchdog, the speed registers read as last written, and the
                                              // first new speed ends its full speed on all channels
  int not_stored{-1};                         // writes to this address are acknowledged and lost

 protected:
  void store_(uint8_t address, uint8_t value) {
    if (address == this->not_stored || address >= 0xFC)
      return;
    if (!this->has_spare_registers_) {
      if (this->is_spare(address))
        return;
      value &= this->existing_bits_(address);
    }
    if (is_speed(address)) {
      const bool rpm_mode = this->registers[address + 2] & 0x80;
      const bool ramp = this->registers[address + 3] & 0x40;
      if (rpm_mode || (ramp && this->ramp_is_stuck))
        return;
    }
    if (is_speed(address) && this->watchdog_is_hidden)
      this->watchdog_speed_.fill(false);
    if (is_speed(address) && this->slow_ramp && (this->registers[address + 3] & 0x40) &&
        value != this->registers[address]) {
      this->ramping_[(address >> 4) - 3] = true;
      this->ramp_start_[(address >> 4) - 3] = this->registers[address];
    }
    if (is_speed(address))
      this->watchdog_speed_[(address >> 4) - 3] = false;
    if (address >= 0x30 && address < 0x80) {
      const uint8_t index = (address >> 4) - 3;
      if ((address & 0x0F) == 0x02 && (value & 0x80))
        this->watchdog_speed_[index] = false;
      if ((address & 0x0F) == 0x0D)
        this->applied_targets[index] = value << 5 | this->registers[address - 1] >> 3;
    }
    this->registers[address] = value;
  }

  /// In the registers that several fans share
  uint8_t existing_bits_(uint8_t address) const {
    if (address == 0x2D)
      return (1 << 2 * std::min<int>(this->fan_count(), 3)) - 1;
    if (address >= 0x25 && address <= 0x2B)
      return (1 << this->fan_count()) - 1;
    return 0xFF;
  }

  /// The speed register always gives the present speed, not what was last written (6.12).
  uint8_t present_speed_(uint8_t address) const {
    const uint8_t channel = (address >> 4) - 2;
    if (this->ramping_[channel - 1])
      return this->ramp_start_[channel - 1];
    if (this->watchdog_is_hidden && this->watchdog_speed_[channel - 1])
      return this->registers[address];
    return this->watchdog_speed_[channel - 1] || this->is_in_rpm_mode(channel) ? this->effective_duty(channel)
                                                                               : this->registers[address];
  }

  bool transfer_(Access::Kind kind, uint8_t address, uint8_t value) {
    this->accesses.push_back({kind, address, value});
    return this->transfers_++ != this->fail_at_ && !this->silent;
  }

  Model model_;
  bool has_spare_registers_;
  std::array<bool, 5> watchdog_speed_{};  // full speed set by the watchdog
  std::array<bool, 5> ramping_{};
  std::array<uint8_t, 5> ramp_start_{};
  size_t transfers_{0};
  size_t fail_at_{SIZE_MAX};
};

}  // namespace esphome::emc230x
