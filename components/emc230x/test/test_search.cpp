#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "fake_bus.h"
#include "fake_chip.h"
#include "search.h"

using namespace esphome::emc230x;

namespace {

std::vector<FoundChip> found(const SearchReport &report) {
  return {report.chips.begin(), report.chips.begin() + report.count};
}

using Found = std::vector<FoundChip>;

}  // namespace

TEST(Search_find_chips, one_chip_of_any_model_at_any_of_its_addresses__is_found) {
  for (Model model : {Model::EMC2301, Model::EMC2302, Model::EMC2303, Model::EMC2305}) {
    for (uint8_t address : POSSIBLE_ADDRESSES) {
      if (!is_possible_address(model, address))
        continue;
      SCOPED_TRACE(std::string(model_name(model)) + " at " + std::to_string(address));
      FakeBus bus;
      FakeChip chip(model);
      bus.devices[address] = &chip;
      EXPECT_EQ(found(find_chips(bus, 0)), (Found{{model, address}}));
    }
  }
}

TEST(Search_find_chips, no_device__finds_none) {
  FakeBus bus;
  EXPECT_EQ(find_chips(bus, 0).count, 0);
}

TEST(Search_find_chips, chips_at_all_addresses__finds_all_in_order) {
  FakeBus bus;
  std::vector<std::unique_ptr<FakeChip>> chips;
  Found expected;
  for (uint8_t address : POSSIBLE_ADDRESSES) {
    const Model model = address == 0x2F ? Model::EMC2301 : address == 0x2E ? Model::EMC2302 : Model::EMC2305;
    chips.push_back(std::make_unique<FakeChip>(model));
    bus.devices[address] = chips.back().get();
    expected.push_back({model, address});
  }
  EXPECT_EQ(found(find_chips(bus, 0)), expected);
}

TEST(Search_find_chips, foreign_device__is_not_found) {
  FakeBus bus;
  ForeignDevice zeros(0x00), product_id(0x34), manufacturer_id(0x5D), ones(0xFF);
  FakeChip chip;
  bus.devices = {{0x2C, &zeros}, {0x2D, &product_id}, {0x2E, &manufacturer_id}, {0x2F, &ones}, {0x4C, &chip}};
  EXPECT_EQ(found(find_chips(bus, 0)), (Found{{Model::EMC2305, 0x4C}}));
}

TEST(Search_find_chips, chip_at_an_address_its_model_cannot_have__is_not_found) {
  FakeBus bus;
  FakeChip emc2301(Model::EMC2301), emc2302(Model::EMC2302);
  bus.devices = {{0x2C, &emc2301}, {0x4D, &emc2302}};
  EXPECT_EQ(find_chips(bus, 0).count, 0);
}

TEST(Search_find_chips, skipped_addresses__are_not_accessed) {
  for (size_t skipped = 0; skipped < POSSIBLE_ADDRESSES.size(); skipped++) {
    FakeBus bus;
    FakeChip chip;
    bus.devices[POSSIBLE_ADDRESSES[skipped]] = &chip;
    EXPECT_EQ(find_chips(bus, 1 << skipped).count, 0);
    for (size_t i = 0; i < POSSIBLE_ADDRESSES.size(); i++)
      EXPECT_EQ(bus.count_accesses_to(POSSIBLE_ADDRESSES[i]), i == skipped ? 0u : 1u);
  }
}

TEST(Search_find_chips, any_search__only_reads_the_two_ids_at_the_possible_addresses) {
  FakeBus bus;
  FakeChip chip;
  bus.devices[0x4D] = &chip;
  find_chips(bus, 0);
  for (const BusAccess &it : bus.accesses) {
    EXPECT_TRUE(is_possible_address(Model::AUTO, it.device)) << int(it.device);
    EXPECT_EQ(it.access.kind, Access::Kind::READ);
    EXPECT_EQ(it.access.address, 0xFD);
    EXPECT_EQ(it.access.value, 2) << "registers read at once";
  }
}

TEST(Search_find_chips, any_single_read_fails__all_chips_are_found) {
  for (size_t k = 0; k < 2 * POSSIBLE_ADDRESSES.size(); k++) {
    SCOPED_TRACE(k);
    FakeBus bus;
    FakeChip first, second;
    bus.devices = {{0x2C, &first}, {0x4D, &second}};
    bus.fail_transfer(k);
    EXPECT_EQ(found(find_chips(bus, 0)), (Found{{Model::EMC2305, 0x2C}, {Model::EMC2305, 0x4D}}));
  }
}

TEST(Search_find_chips, a_chip_is_found__empty_addresses_are_read_a_second_time) {
  FakeBus bus;
  FakeChip chip;
  bus.devices[0x2E] = &chip;
  find_chips(bus, 0b000001);
  EXPECT_EQ(bus.count_accesses_to(0x2C), 0u) << "skipped";
  EXPECT_EQ(bus.count_accesses_to(0x2D), 2u);
  EXPECT_EQ(bus.count_accesses_to(0x2E), 1u);
  EXPECT_EQ(bus.count_accesses_to(0x4D), 2u);
}

TEST(Search_find_chips, no_chip_is_found__every_address_is_read_once) {
  // A bus that hangs makes every read slow.
  FakeBus bus;
  find_chips(bus, 0);
  EXPECT_EQ(bus.accesses.size(), POSSIBLE_ADDRESSES.size());
}
