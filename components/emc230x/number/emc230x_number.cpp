#include "emc230x_number.h"

#include "esphome/core/log.h"

namespace esphome::emc230x {

static const char *const TAG = "emc230x.number";

void EMC230xNumber::setup() {
  float value = this->initial_value_;
  if (this->restore_value_) {
    this->saved_value_ = this->make_entity_preference<float>();
    float saved;
    // The limits may have changed since it was saved.
    if (this->saved_value_.load(&saved) && saved >= this->traits.get_min_value() &&
        saved <= this->traits.get_max_value())
      value = saved;
  }
  if (std::isnan(value))
    return;  // no target: the fan stays at full speed until something sets one
  this->parent_->set_target_rpm(this->channel_, value);
  this->publish_state(value);
}

void EMC230xNumber::control(float value) {
  this->parent_->set_target_rpm(this->channel_, value);
  this->publish_state(value);
  if (this->restore_value_)
    this->saved_value_.save(&value);
}

void EMC230xNumber::dump_config() {
  LOG_NUMBER("", "EMC230x Target Speed", this);
  ESP_LOGCONFIG(TAG, "  Channel: %u", this->channel_);
}

}  // namespace esphome::emc230x
