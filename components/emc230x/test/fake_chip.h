#pragma once

// A simulated EMC2305. It has the power-on values of table 6-1 and the behaviour the driver relies on.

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
  FakeChip() { this->reset(); }

  /// Power-on reset. The access list and the test switches stay.
  void reset() {
    this->registers.fill(0x00);
    this->registers[0x20] = 0x40;
    for (uint8_t base = 0x30; base <= 0x70; base += 0x10) {
      const std::array<uint8_t, 16> power_on{0x00, 0x01, 0x2B, 0x28, 0x00, 0x2A, 0x19, 0x10,
                                             0x66, 0xF5, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0xF8};
      std::copy(power_on.begin(), power_on.end(), this->registers.begin() + base);
    }
  }

  bool read(uint8_t address, uint8_t *data, size_t length) override {
    if (!this->transfer_(Access::Kind::READ, address, this->registers[address]))
      return false;
    for (size_t i = 0; i < length; i++) {
      const uint8_t current = address + i;
      data[i] = this->registers[current];
      if (current >= 0x24 && current <= 0x27)
        this->registers[current] = 0x00;  // cleared by reading
    }
    return true;
  }

  bool write(uint8_t address, uint8_t value) override {
    EXPECT_NE(address, 0xEF) << "the software lock must never be written";
    if (!this->transfer_(Access::Kind::WRITE, address, value))
      return false;
    if (address == this->not_stored)
      return true;
    if (is_speed(address)) {
      const bool rpm_mode = this->registers[address + 2] & 0x80;
      const bool ramp = this->registers[address + 3] & 0x40;
      if (rpm_mode || (ramp && this->ramp_is_stuck))
        return true;
    }
    this->registers[address] = value;
    return true;
  }

  static bool is_speed(uint8_t address) { return address >= 0x30 && address <= 0x70 && (address & 0x0F) == 0; }

  /// What the fan gets, whatever the polarity.
  uint8_t effective_duty(uint8_t channel) const {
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
  std::vector<Access> accesses;  // failed ones included
  bool silent{false};            // every transfer fails
  bool ramp_is_stuck{false};     // with the ramp on, the speed never changes
  int not_stored{-1};            // writes to this address are acknowledged and lost

 protected:
  bool transfer_(Access::Kind kind, uint8_t address, uint8_t value) {
    this->accesses.push_back({kind, address, value});
    return this->transfers_++ != this->fail_at_ && !this->silent;
  }

  size_t transfers_{0};
  size_t fail_at_{SIZE_MAX};
};

}  // namespace esphome::emc230x
