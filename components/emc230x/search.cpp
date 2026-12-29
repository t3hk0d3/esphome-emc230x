#include "search.h"

#include <cstddef>
#include <optional>

namespace esphome::emc230x {

namespace {

bool holds_chip(RegisterBus &bus, uint8_t address, FoundChip &chip) {
  uint8_t ids[2];  // of the product and of the manufacturer
  if (!bus.read(address, REG_PRODUCT_ID, ids, sizeof(ids)))
    return false;
  const std::optional<Model> model = model_from_ids(ids[0], ids[1]);
  if (!model.has_value() || !is_possible_address(*model, address))
    return false;
  chip = {*model, address};
  return true;
}

}  // namespace

SearchReport find_chips(RegisterBus &bus, uint8_t skipped) {
  std::array<FoundChip, POSSIBLE_ADDRESSES.size()> chips{};  // Model::AUTO where there is none
  bool found_any = false;
  // One failed read must not make two chips look like a single one, so the empty addresses get a second look. If there
  // is nothing at all, the bus may hang and every read be slow, and nobody is going to use the result.
  for (int look = 0; look < 2 && (look == 0 || found_any); look++) {
    for (size_t i = 0; i < chips.size(); i++) {
      if (!(skipped & (1 << i)) && chips[i].model == Model::AUTO)
        found_any |= holds_chip(bus, POSSIBLE_ADDRESSES[i], chips[i]);
    }
  }
  SearchReport report;
  for (const FoundChip &chip : chips) {
    if (chip.model != Model::AUTO)
      report.chips[report.count++] = chip;
  }
  return report;
}

}  // namespace esphome::emc230x
