#pragma once

#include <cstddef>
#include <cstdint>

namespace esphome::emc230x {

/// Access to the registers of the devices on the bus. True means that the transfer worked.
class RegisterBus {
 public:
  virtual ~RegisterBus() = default;
  /// Reads consecutive registers.
  /// @param device the I2C address
  virtual bool read(uint8_t device, uint8_t address, uint8_t *data, size_t length) = 0;
  virtual bool write(uint8_t device, uint8_t address, uint8_t value) = 0;
};

}  // namespace esphome::emc230x
