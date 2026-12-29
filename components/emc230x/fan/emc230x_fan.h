#pragma once

#include "esphome/components/fan/fan.h"
#include "esphome/core/component.h"

#include "../emc230x.h"
#include "../fan_level.h"

namespace esphome::emc230x {

/// Hands its speed to the chip component. Never accesses the chip itself. Shows what was asked for, also while the fan
/// waits for its turn to start or the watchdog has it at full speed.
class EMC230xFan final : public fan::Fan, public Component {
 public:
  EMC230xFan(EMC230xComponent *parent, uint8_t channel) : parent_(parent), channel_(channel) {}

  void setup() override;
  void dump_config() override;
  fan::FanTraits get_traits() override { return fan::FanTraits(false, true, false, FAN_SPEED_COUNT); }

 protected:
  void control(const fan::FanCall &call) override;
  void set_level_(FanLevel level);

  EMC230xComponent *parent_;
  uint8_t channel_;
};

}  // namespace esphome::emc230x
