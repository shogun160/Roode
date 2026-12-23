#pragma once
// Home Assistant entities to change thresholds and the door filter at runtime.
#include "esphome/components/number/number.h"
#include "esphome/core/defines.h"
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif
#include "esphome/core/component.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"
#include "roode.h"

namespace esphome {
namespace roode {

/**
 * Number entity bound to one Roode setting. With restore_value a value set in Home Assistant is kept
 * across reboots and wins over the YAML value; without a stored value the YAML value is shown.
 */
class RoodeSettingNumber : public number::Number, public Component {
 public:
  void set_roode(Roode *roode) { roode_ = roode; }
  void set_setting(Setting s) { setting_ = s; }
  void set_restore_value(bool restore) { restore_value_ = restore; }
  // after Roode (PROCESSOR) so the thresholds from the YAML and the calibration are in place
  float get_setup_priority() const override { return setup_priority::PROCESSOR - 1.0f; }

  void setup() override {
    roode_->register_setting_number(setting_, this);
    float value;
    if (restore_value_) {
      pref_ = this->make_entity_preference<float>();
      if (pref_.load(&value) && !std::isnan(value)) {
        ESP_LOGI("roode.number", "Setting %u restored from flash: %.0f", (unsigned) setting_, value);
        roode_->apply_setting(setting_, value);
        this->publish_state(value);
        return;
      }
    }
    this->publish_state(roode_->get_setting(setting_));
  }

 protected:
  void control(float value) override {
    roode_->apply_setting(setting_, value);
    this->publish_state(value);
    if (restore_value_)
      pref_.save(&value);
  }

  Roode *roode_{nullptr};
  Setting setting_{Setting::MinEntry};
  bool restore_value_{true};
  ESPPreferenceObject pref_;
};

#ifdef USE_SWITCH
/** Switch for door_filter.reject_below_min. A state stored on the device wins over the YAML value. */
class RoodeDoorBelowMinSwitch : public switch_::Switch, public Component {
 public:
  void set_roode(Roode *roode) { roode_ = roode; }
  float get_setup_priority() const override { return setup_priority::PROCESSOR - 1.0f; }

  void setup() override {
    roode_->register_door_switch_setter([this](bool state) {
      if (state)
        this->turn_on();
      else
        this->turn_off();
    });
    optional<bool> stored = this->get_initial_state();
    if (stored.has_value()) {
      roode_->set_door_reject_below_min(*stored);
      this->publish_state(*stored);
    } else {
      this->publish_state(roode_->get_door_reject_below_min());
    }
  }

 protected:
  void write_state(bool state) override {
    roode_->set_door_reject_below_min(state);
    this->publish_state(state);
  }

  Roode *roode_{nullptr};
};

/** Switch for reject_timed_out. A state stored on the device wins over the YAML value. */
class RoodeRejectTimedOutSwitch : public switch_::Switch, public Component {
 public:
  void set_roode(Roode *roode) { roode_ = roode; }
  float get_setup_priority() const override { return setup_priority::PROCESSOR - 1.0f; }

  void setup() override {
    roode_->register_timeout_switch_setter([this](bool state) {
      if (state)
        this->turn_on();
      else
        this->turn_off();
    });
    optional<bool> stored = this->get_initial_state();
    if (stored.has_value()) {
      roode_->set_reject_timed_out(*stored);
      this->publish_state(*stored);
    } else {
      this->publish_state(roode_->get_reject_timed_out());
    }
  }

 protected:
  void write_state(bool state) override {
    roode_->set_reject_timed_out(state);
    this->publish_state(state);
  }

  Roode *roode_{nullptr};
};

/** Switch for door_filter.rescue_pushed_entry. A state stored on the device wins over the YAML value. */
class RoodeRescuePushedEntrySwitch : public switch_::Switch, public Component {
 public:
  void set_roode(Roode *roode) { roode_ = roode; }
  float get_setup_priority() const override { return setup_priority::PROCESSOR - 1.0f; }

  void setup() override {
    roode_->register_rescue_switch_setter([this](bool state) {
      if (state)
        this->turn_on();
      else
        this->turn_off();
    });
    optional<bool> stored = this->get_initial_state();
    if (stored.has_value()) {
      roode_->set_rescue_pushed_entry(*stored);
      this->publish_state(*stored);
    } else {
      this->publish_state(roode_->get_rescue_pushed_entry());
    }
  }

 protected:
  void write_state(bool state) override {
    roode_->set_rescue_pushed_entry(state);
    this->publish_state(state);
  }

  Roode *roode_{nullptr};
};
#endif  // USE_SWITCH

#ifdef USE_BUTTON
/** Button: store the current settings as defaults. */
class RoodeSaveDefaultsButton : public button::Button {
 public:
  void set_roode(Roode *roode) { roode_ = roode; }

 protected:
  void press_action() override { roode_->save_settings_as_default(); }
  Roode *roode_{nullptr};
};

/** Button: reset all settings to the stored defaults (or the YAML values). */
class RoodeResetDefaultsButton : public button::Button {
 public:
  void set_roode(Roode *roode) { roode_ = roode; }

 protected:
  void press_action() override { roode_->reset_settings_to_default(); }
  Roode *roode_{nullptr};
};
#endif  // USE_BUTTON

}  // namespace roode
}  // namespace esphome
