#include "search.h"

#include <cstddef>
#include <optional>

namespace esphome::emc230x {

SearchReport find_chips(RegisterBus &bus, uint8_t skipped) {
  SearchReport report;
  for (size_t i = 0; i < POSSIBLE_ADDRESSES.size(); i++) {
    if (skipped & (1 << i))
      continue;
    const uint8_t address = POSSIBLE_ADDRESSES[i];
    uint8_t ids[2];  // of the product and of the manufacturer
    if (!bus.read(address, REG_PRODUCT_ID, ids, sizeof(ids)))
      continue;
    const std::optional<Model> model = model_from_ids(ids[0], ids[1]);
    if (model.has_value() && is_possible_address(*model, address))
      report.chips[report.count++] = {*model, address};
  }
  return report;
}

}  // namespace esphome::emc230x
