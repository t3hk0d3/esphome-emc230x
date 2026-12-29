#pragma once

// A simulated I2C bus with several devices.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "driver.h"
#include "fake_chip.h"

namespace esphome::emc230x {

/// Some other kind of device: every register reads as the same value.
class ForeignDevice : public RegisterBus {
 public:
  explicit ForeignDevice(uint8_t value) : value_(value) {}
  bool read(uint8_t /*device*/, uint8_t /*address*/, uint8_t *data, size_t length) override {
    std::fill_n(data, length, this->value_);
    return true;
  }
  bool write(uint8_t /*device*/, uint8_t /*address*/, uint8_t /*value*/) override { return true; }

 protected:
  uint8_t value_;
};

struct BusAccess {
  uint8_t device;
  Access access;
};

class FakeBus : public RegisterBus {
 public:
  bool read(uint8_t device, uint8_t address, uint8_t *data, size_t length) override {
    RegisterBus *target = this->transfer_(device, {Access::Kind::READ, address, static_cast<uint8_t>(length)});
    return target != nullptr && target->read(device, address, data, length);
  }
  bool write(uint8_t device, uint8_t address, uint8_t value) override {
    RegisterBus *target = this->transfer_(device, {Access::Kind::WRITE, address, value});
    return target != nullptr && target->write(device, address, value);
  }

  /// The given transfer fails and reaches no device, counted from 0 at the next one.
  void fail_transfer(size_t index) { this->fail_at_ = this->transfers_ + index; }

  std::vector<BusAccess> writes() const {
    std::vector<BusAccess> result;
    std::copy_if(this->accesses.begin(), this->accesses.end(), std::back_inserter(result),
                 [](const BusAccess &it) { return it.access.kind == Access::Kind::WRITE; });
    return result;
  }
  size_t count_accesses_to(uint8_t device) const {
    return std::count_if(this->accesses.begin(), this->accesses.end(),
                         [device](const BusAccess &it) { return it.device == device; });
  }

  std::map<uint8_t, RegisterBus *> devices;  // by address; nobody answers at the others
  std::vector<BusAccess> accesses;           // failed ones and those without an answer included

 protected:
  RegisterBus *transfer_(uint8_t device, Access access) {
    this->accesses.push_back({device, access});
    const auto found = this->devices.find(device);
    return this->transfers_++ == this->fail_at_ || found == this->devices.end() ? nullptr : found->second;
  }

  size_t transfers_{0};
  size_t fail_at_{SIZE_MAX};
};

}  // namespace esphome::emc230x
