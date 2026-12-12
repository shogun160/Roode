#include "persisted_number.h"
#include "esphome/core/log.h"

namespace esphome {
namespace number {

auto PersistedNumber::control(float newValue) -> void {
  this->publish_state(newValue);
  if (this->restore_value_) {
    this->pref_.save(&newValue);
  }
}

auto PersistedNumber::setup() -> void {
  float value;
  if (!this->restore_value_) {
    value = this->traits.get_min_value();
  } else {
    // RTC memory, not flash: the counter changes with every crossing, and on the ESP8266 with
    // restore_from_flash every change would end up as a flash write. RTC survives reboots and OTA updates,
    // not a power loss (after one the count is not reliable anyway).
    this->pref_ = this->make_entity_preference<float>(0, false);
    if (this->pref_.load(&value)) {
      ESP_LOGI("number", "Restored state %f", value);
    } else {
      ESP_LOGI("number", "No previous state found");
      value = this->traits.get_min_value();
    }
  }
  this->publish_state(value);
}

}  // namespace number
}  // namespace esphome
