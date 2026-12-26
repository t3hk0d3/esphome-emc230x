#pragma once

#include "esphome/components/output/float_output.h"

#include "../emc230x.h"

namespace esphome::emc230x {

/// Hands its level to the chip component. Never accesses the chip itself.
class EMC230xOutput final : public output::FloatOutput {
 public:
  EMC230xOutput(EMC230xComponent *parent, uint8_t channel) : parent_(parent), channel_(channel) {}

 protected:
  void write_state(float state) override { this->parent_->set_duty(this->channel_, duty_from_level(state)); }

  EMC230xComponent *parent_;
  uint8_t channel_;
};

}  // namespace esphome::emc230x
