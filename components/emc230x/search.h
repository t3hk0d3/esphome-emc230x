#pragma once

// Which chips of the family are on the bus. No ESPHome includes, so that it can be tested on the PC.

#include <array>
#include <cstdint>

#include "register_bus.h"
#include "registers.h"

namespace esphome::emc230x {

struct FoundChip {
  Model model{Model::AUTO};
  uint8_t address{0};

  bool operator==(const FoundChip &) const = default;
};

struct SearchReport {
  std::array<FoundChip, POSSIBLE_ADDRESSES.size()> chips{};  // the first `count` are valid
  uint8_t count{0};

  bool operator==(const SearchReport &) const = default;
};

/// Reads the IDs at every address the family can have, and writes nothing. An address where the read fails counts as
/// empty; if there is a chip elsewhere, only after a second try. Every read restarts the watchdog of the chip it
/// reaches.
/// @param skipped bit n is POSSIBLE_ADDRESSES[n], which is then not accessed
SearchReport find_chips(RegisterBus &bus, uint8_t skipped);

}  // namespace esphome::emc230x
