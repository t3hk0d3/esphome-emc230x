#include "emc230x_fan.h"

#include "esphome/core/log.h"

namespace esphome::emc230x {

static const char *const TAG = "emc230x.fan";

void EMC230xFan::setup() {
  const optional<fan::FanRestoreState> restored = this->restore_state_();
  this->set_level_(restored.has_value() ? level_at_start(true, restored->state, restored->speed)
                                        : level_at_start(false, false, 0));
}

void EMC230xFan::dump_config() {
  LOG_FAN("", "EMC230x Fan", this);
  ESP_LOGCONFIG(TAG, "  Channel: %u", this->channel_);
}

void EMC230xFan::control(const fan::FanCall &call) {
  this->set_level_(
      level_after_call({this->state, static_cast<uint8_t>(this->speed)}, call.get_state(), call.get_speed()));
}

void EMC230xFan::set_level_(FanLevel level) {
  this->state = level.on;
  this->speed = level.speed;
  this->parent_->set_duty(this->channel_, duty_from_fan(level));
  this->publish_state();
}

}  // namespace esphome::emc230x
