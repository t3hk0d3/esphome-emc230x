#pragma once

#include <cmath>

#include "esphome/components/number/number.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include "../emc230x.h"

namespace esphome::emc230x {

/// Hands a target speed to the chip component. Never accesses the chip itself, also not in setup().
class EMC230xNumber final : public number::Number, public Component {
 public:
  EMC230xNumber(EMC230xComponent *parent, uint8_t channel) : parent_(parent), channel_(channel) {}

  void setup() override;
  void dump_config() override;

  void set_initial_value(float value) { this->initial_value_ = value; }
  void set_restore_value(bool restore) { this->restore_value_ = restore; }

 protected:
  void control(float value) override;

  EMC230xComponent *parent_;
  ESPPreferenceObject saved_value_;
  float initial_value_{NAN};
  uint8_t channel_;
  bool restore_value_{false};
};

}  // namespace esphome::emc230x
