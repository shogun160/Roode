#include "roode.h"

namespace esphome {
namespace roode {
void Roode::dump_config() {
  ESP_LOGCONFIG(TAG, "Roode:");
  ESP_LOGCONFIG(TAG, "  Sample size: %d", samples);
  ESP_LOGCONFIG(TAG, "  Path tracking timeout: %lu ms (reports only, does not reset)", (unsigned long) tracker_.get_timeout());
  if (tracker_.get_door_min_duration() > 0 || tracker_.get_door_reject_below_min()) {
    ESP_LOGCONFIG(TAG, "  Door filter: min duration %lu ms, reject below min: %s",
                  (unsigned long) tracker_.get_door_min_duration(), tracker_.get_door_reject_below_min() ? "yes" : "no");
  } else {
    ESP_LOGCONFIG(TAG, "  Door filter: off");
  }
  ESP_LOGCONFIG(TAG, "  Reject crossings with a timeout: %s", tracker_.get_reject_timed_out() ? "yes" : "no");
  if (tracker_.get_below_min_max_duration() > 0) {
    ESP_LOGCONFIG(TAG, "  Readings below min only reject crossings shorter than %lu ms",
                  (unsigned long) tracker_.get_below_min_max_duration());
  }
  ESP_LOGCONFIG(TAG, "  Rescue entries behind a pushed door: %s", tracker_.get_rescue_pushed_entry() ? "yes" : "no");
  ESP_LOGCONFIG(TAG, "  Adaptive thresholds: %s", adaptive_threshold_enabled_ ? "enabled" : "disabled");
  if (adaptive_threshold_enabled_) {
    ESP_LOGCONFIG(TAG, "    Update interval: %lu ms", adaptive_threshold_interval_ms_);
    ESP_LOGCONFIG(TAG, "    Smoothing alpha: %.2f", adaptive_threshold_alpha_);
  }
  LOG_UPDATE_INTERVAL(this);
  entry->dump_config();
  exit->dump_config();
}

void Roode::setup() {
  ESP_LOGI(SETUP, "Booting Roode %s", VERSION);
  if (version_sensor != nullptr) {
    version_sensor->publish_state(VERSION);
  }
  ESP_LOGI(SETUP, "Using sampling with sampling size: %d", samples);

  if (this->distanceSensor->is_failed()) {
    this->mark_failed();
    ESP_LOGE(TAG, "Roode cannot be setup without a valid VL53L1X sensor");
    return;
  }

  // Initialize timestamps for new features
  uint32_t now = millis();
  last_adaptive_update_time_ = now;
  last_status_summary_ms_ = now;
  zones_empty_since_ = now;

  calibrate_zones();

  // YAML values (after calibration, so percentage thresholds are resolved) as fallback for "reset to default"
  yaml_defaults_ = current_settings_();
  defaults_pref_ = global_preferences->make_preference<SettingsSnapshot>(fnv1_hash("roode_settings_defaults_v3"), true);

  if (adaptive_threshold_enabled_) {
    ESP_LOGI(SETUP, "Adaptive thresholds enabled (interval: %lu ms, alpha: %.2f)",
             adaptive_threshold_interval_ms_, adaptive_threshold_alpha_);
  }
  ESP_LOGI(SETUP, "Path tracking timeout: %lu ms (reports only)", (unsigned long) tracker_.get_timeout());
}

void Roode::update() {
  if (distance_entry != nullptr) {
    distance_entry->publish_state(entry->getDistance());
  }
  if (distance_exit != nullptr) {
    distance_exit->publish_state(exit->getDistance());
  }
}

void Roode::loop() {
  ReadingKind kind = this->current_zone->readDistance(distanceSensor);
  count_reading_(this->current_zone->id, this->current_zone->getLastRangeStatus());
  path_tracking(this->current_zone, kind);
  handle_sensor_status();
  log_status_summary_(millis());

  // Adaptive threshold update when both zones are empty
  if (adaptive_threshold_enabled_) {
    updateAdaptiveThresholds();
  }

  this->current_zone = this->current_zone == this->entry ? this->exit : this->entry;
}

bool Roode::handle_sensor_status() {
  bool check_status = false;
  if (last_sensor_status != sensor_status && sensor_status == VL53L1_ERROR_NONE) {
    if (status_sensor != nullptr) {
      status_sensor->publish_state(sensor_status);
    }
    check_status = true;
  }
  if (sensor_status < 28 && sensor_status != VL53L1_ERROR_NONE) {
    ESP_LOGE(TAG, "Ranging failed with an error. status: %d", sensor_status);
    status_sensor->publish_state(sensor_status);
    check_status = false;
  }

  last_sensor_status = sensor_status;
  sensor_status = VL53L1_ERROR_NONE;
  return check_status;
}

void Roode::count_reading_(uint8_t zone_id, uint8_t range_status) {
  status_counts_[zone_id ? 1 : 0].add(range_status);
}

void Roode::log_status_summary_(uint32_t now) {
  if (now - last_status_summary_ms_ < 60000)
    return;
  last_status_summary_ms_ = now;
  for (uint8_t z = 0; z < 2; z++) {
    RangeStatusHistogram &h = status_counts_[z];
    // INFO if any code other than 0/6 (valid) occurred, otherwise DEBUG
    bool only_valid = (h.counts[0] + h.counts[6]) == h.total();
    char buf[96];
    h.format(buf, sizeof(buf));
    if (only_valid) {
      ESP_LOGD(TAG, "Range status last 60 s zone %u (code:count): %s", z, buf);
    } else {
      ESP_LOGI(TAG, "Range status last 60 s zone %u (code:count): %s", z, buf);
    }
    h = RangeStatusHistogram{};
  }
}

void Roode::path_tracking(Zone *zone, ReadingKind kind) {
  ZoneReading reading;
  reading.kind = kind;
  reading.distance = zone->getDistance();
  reading.occupied = zone->isOccupied();
  reading.min = zone->threshold->min;

  TrackResult r = tracker_.update(zone->id, reading, millis());

  if (r.timeout) {
    ESP_LOGW(TAG, "No zone change for %lu ms during a crossing (sequence kept)", (unsigned long) tracker_.get_timeout());
    if (entry_exit_event_sensor != nullptr) {
      entry_exit_event_sensor->publish_state("Timeout");
    }
  }

  if (reading.occupied && presence_sensor != nullptr) {
    presence_sensor->publish_state(true);
  }

  if (r.status_changed) {
    ESP_LOGD(TAG, "Event has occured, AllZonesCurrentStatus: %d", r.all_zones_status);
  }

  if (r.event_finished) {
    if (r.crossing == Crossing::Exit) {
      ESP_LOGI("Roode pathTracking", "Exit detected.");
      this->updateCounter(-1);
      if (entry_exit_event_sensor != nullptr) {
        entry_exit_event_sensor->publish_state("Exit");
      }
    } else if (r.crossing == Crossing::Entry) {
      ESP_LOGI("Roode pathTracking", "Entry detected.");
      this->updateCounter(1);
      if (entry_exit_event_sensor != nullptr) {
        entry_exit_event_sensor->publish_state("Entry");
      }
    } else if (r.crossing == Crossing::Door) {
      ESP_LOGI("Roode pathTracking", "Door detected, not counted.");
    } else if (r.crossing == Crossing::Stalled) {
      ESP_LOGI("Roode pathTracking", "Crossing with timeout (someone stood still), not counted.");
    }
    char buf[256];
    PathTracker::format(tracker_.last_event(), buf, sizeof(buf));
    ESP_LOGI(TAG, "Event: %s", buf);
    if (event_diagnostics_sensor != nullptr) {
      event_diagnostics_sensor->publish_state(buf);
    }
  }

  if (presence_sensor != nullptr && !reading.occupied && !tracker_.anyone()) {
    presence_sensor->publish_state(false);
  }
}

void Roode::updateCounter(int delta) {
  if (this->people_counter == nullptr) {
    return;
  }
  auto next = this->people_counter->state + (float) delta;
  ESP_LOGI(TAG, "Updating people count: %d", (int) next);
  auto call = this->people_counter->make_call();
  call.set_value(next);
  call.perform();
}
void Roode::recalibration() { calibrate_zones(); }

void Roode::updateAdaptiveThresholds() {
  uint32_t now = millis();
  bool both_zones_empty = !entry->isOccupied() && !exit->isOccupied();

  if (both_zones_empty) {
    // Track when zones became empty
    if (zones_were_occupied_) {
      zones_empty_since_ = now;
      zones_were_occupied_ = false;
    }

    // Only update if zones have been empty for at least the update interval
    // This ensures we're capturing true idle readings, not brief gaps during crossings
    uint32_t empty_duration = now - zones_empty_since_;
    if (empty_duration >= adaptive_threshold_interval_ms_) {
      // Check if enough time has passed since last update
      if ((now - last_adaptive_update_time_) >= adaptive_threshold_interval_ms_) {
        ESP_LOGD(TAG, "Updating adaptive thresholds (zones empty for %lu ms)", empty_duration);

        entry->updateAdaptiveThreshold(adaptive_threshold_alpha_);
        exit->updateAdaptiveThreshold(adaptive_threshold_alpha_);

        last_adaptive_update_time_ = now;

        publish_settings_();
        // Publish updated threshold values if sensors are configured
        if (max_threshold_entry_sensor != nullptr) {
          max_threshold_entry_sensor->publish_state(entry->threshold->max);
        }
        if (max_threshold_exit_sensor != nullptr) {
          max_threshold_exit_sensor->publish_state(exit->threshold->max);
        }
        if (min_threshold_entry_sensor != nullptr) {
          min_threshold_entry_sensor->publish_state(entry->threshold->min);
        }
        if (min_threshold_exit_sensor != nullptr) {
          min_threshold_exit_sensor->publish_state(exit->threshold->min);
        }
      }
    }
  } else {
    zones_were_occupied_ = true;
  }
}

const RangingMode *Roode::determine_raning_mode(uint16_t average_entry_zone_distance,
                                                uint16_t average_exit_zone_distance) {
  uint16_t min = average_entry_zone_distance < average_exit_zone_distance ? average_entry_zone_distance
                                                                          : average_exit_zone_distance;
  uint16_t max = average_entry_zone_distance > average_exit_zone_distance ? average_entry_zone_distance
                                                                          : average_exit_zone_distance;
  if (min <= short_distance_threshold) {
    return Ranging::Short;
  }
  if (max > short_distance_threshold && min <= medium_distance_threshold) {
    return Ranging::Medium;
  }
  if (max > medium_distance_threshold && min <= medium_long_distance_threshold) {
    return Ranging::Long;
  }
  if (max > medium_long_distance_threshold && min <= long_distance_threshold) {
    return Ranging::Longer;
  }
  return Ranging::Longest;
}

void Roode::calibrate_zones() {
  ESP_LOGI(SETUP, "Calibrating sensor zones");

  entry->reset_roi(orientation_ == Parallel ? 167 : 195);
  exit->reset_roi(orientation_ == Parallel ? 231 : 60);

  calibrateDistance();

  entry->roi_calibration(entry->threshold->idle, exit->threshold->idle, orientation_);
  entry->calibrateThreshold(distanceSensor, number_attempts);
  exit->roi_calibration(entry->threshold->idle, exit->threshold->idle, orientation_);
  exit->calibrateThreshold(distanceSensor, number_attempts);

  publish_sensor_configuration(entry, exit, true);
  App.feed_wdt();
  publish_sensor_configuration(entry, exit, false);
  publish_settings_();
  ESP_LOGI(SETUP, "Finished calibrating sensor zones");
}

void Roode::calibrateDistance() {
  auto *const initial = distanceSensor->get_ranging_mode_override().value_or(Ranging::Longest);
  distanceSensor->set_ranging_mode(initial);

  entry->calibrateThreshold(distanceSensor, number_attempts);
  exit->calibrateThreshold(distanceSensor, number_attempts);

  if (distanceSensor->get_ranging_mode_override().has_value()) {
    return;
  }
  auto *mode = determine_raning_mode(entry->threshold->idle, exit->threshold->idle);
  if (mode != initial) {
    distanceSensor->set_ranging_mode(mode);
  }
}

void Roode::publish_sensor_configuration(Zone *entry, Zone *exit, bool isMax) {
  if (isMax) {
    if (max_threshold_entry_sensor != nullptr) {
      max_threshold_entry_sensor->publish_state(entry->threshold->max);
    }

    if (max_threshold_exit_sensor != nullptr) {
      max_threshold_exit_sensor->publish_state(exit->threshold->max);
    }
  } else {
    if (min_threshold_entry_sensor != nullptr) {
      min_threshold_entry_sensor->publish_state(entry->threshold->min);
    }
    if (min_threshold_exit_sensor != nullptr) {
      min_threshold_exit_sensor->publish_state(exit->threshold->min);
    }
  }

  if (entry_roi_height_sensor != nullptr) {
    entry_roi_height_sensor->publish_state(entry->roi->height);
  }
  if (entry_roi_width_sensor != nullptr) {
    entry_roi_width_sensor->publish_state(entry->roi->width);
  }

  if (exit_roi_height_sensor != nullptr) {
    exit_roi_height_sensor->publish_state(exit->roi->height);
  }
  if (exit_roi_width_sensor != nullptr) {
    exit_roi_width_sensor->publish_state(exit->roi->width);
  }
}
float Roode::get_setting(Setting s) const {
  switch (s) {
    case Setting::MinEntry:
      return entry->threshold->min;
    case Setting::MaxEntry:
      return entry->threshold->max;
    case Setting::MinExit:
      return exit->threshold->min;
    case Setting::MaxExit:
      return exit->threshold->max;
    case Setting::DoorMinDuration:
      return tracker_.get_door_min_duration();
    case Setting::BelowMinMaxDuration:
      return tracker_.get_below_min_max_duration();
    default:
      return NAN;
  }
}

void Roode::apply_setting(Setting s, float value) {
  if (std::isnan(value) || value < 0)
    return;
  const uint16_t v = value > 65535.0f ? 65535 : (uint16_t) value;
  switch (s) {
    case Setting::MinEntry:
      entry->threshold->set_min(v);
      entry->threshold->min_percentage.reset();  // an absolute value from HA wins over a percentage
      break;
    case Setting::MaxEntry:
      entry->threshold->set_max(v);
      entry->threshold->max_percentage.reset();
      break;
    case Setting::MinExit:
      exit->threshold->set_min(v);
      exit->threshold->min_percentage.reset();
      break;
    case Setting::MaxExit:
      exit->threshold->set_max(v);
      exit->threshold->max_percentage.reset();
      break;
    case Setting::DoorMinDuration:
      tracker_.set_door_filter((uint32_t) value, tracker_.get_door_reject_below_min());
      ESP_LOGI(TAG, "Door filter min duration set to %lu ms", (unsigned long) tracker_.get_door_min_duration());
      return;
    case Setting::BelowMinMaxDuration:
      tracker_.set_below_min_max_duration((uint32_t) value);
      ESP_LOGI(TAG, "Readings below min reject crossings shorter than %lu ms (0 = always)",
               (unsigned long) tracker_.get_below_min_max_duration());
      return;
    default:
      return;
  }
  ESP_LOGI(TAG, "Thresholds set: entry %u-%u mm, exit %u-%u mm", entry->threshold->min, entry->threshold->max,
           exit->threshold->min, exit->threshold->max);
  if (entry->threshold->min >= entry->threshold->max || exit->threshold->min >= exit->threshold->max) {
    ESP_LOGW(TAG, "min >= max in a zone: that zone can never be occupied, nothing will be counted");
  }
  publish_sensor_configuration(entry, exit, true);
  publish_sensor_configuration(entry, exit, false);
}

void Roode::set_door_reject_below_min(bool reject) {
  tracker_.set_door_filter(tracker_.get_door_min_duration(), reject);
  ESP_LOGI(TAG, "Door filter reject below min: %s", reject ? "on" : "off");
}

void Roode::set_reject_timed_out(bool reject) {
  tracker_.set_reject_timed_out(reject);
  ESP_LOGI(TAG, "Reject crossings with a timeout: %s", reject ? "on" : "off");
  if (reject && tracker_.get_timeout() == 0) {
    ESP_LOGW(TAG, "path_tracking_timeout is 0: no crossing ever times out, so nothing is rejected");
  }
}

void Roode::set_rescue_pushed_entry(bool rescue) {
  tracker_.set_rescue_pushed_entry(rescue);
  ESP_LOGI(TAG, "Rescue entries behind a pushed door: %s", rescue ? "on" : "off");
}

void Roode::publish_settings_() {
  for (uint8_t i = 0; i < (uint8_t) Setting::COUNT; i++) {
    number::Number *n = setting_numbers_[i];
    if (n != nullptr) {
      float v = get_setting((Setting) i);
      if (!n->has_state() || n->state != v)
        n->publish_state(v);
    }
  }
}

Roode::SettingsSnapshot Roode::current_settings_() const {
  SettingsSnapshot s{};
  s.magic = SETTINGS_MAGIC;
  for (uint8_t i = 0; i < (uint8_t) Setting::COUNT; i++)
    s.values[i] = get_setting((Setting) i);
  s.reject_below_min = tracker_.get_door_reject_below_min() ? 1 : 0;
  s.reject_timed_out = tracker_.get_reject_timed_out() ? 1 : 0;
  s.rescue_pushed_entry = tracker_.get_rescue_pushed_entry() ? 1 : 0;
  return s;
}

void Roode::apply_settings_(const SettingsSnapshot &s) {
  for (uint8_t i = 0; i < (uint8_t) Setting::COUNT; i++) {
    number::Number *n = setting_numbers_[i];
    if (n != nullptr) {
      // through the entity, so its stored value and Home Assistant follow
      auto call = n->make_call();
      call.set_value(s.values[i]);
      call.perform();
    } else {
      apply_setting((Setting) i, s.values[i]);
    }
  }
  if (door_switch_setter_) {
    door_switch_setter_(s.reject_below_min != 0);
  } else {
    set_door_reject_below_min(s.reject_below_min != 0);
  }
  if (timeout_switch_setter_) {
    timeout_switch_setter_(s.reject_timed_out != 0);
  } else {
    set_reject_timed_out(s.reject_timed_out != 0);
  }
  if (rescue_switch_setter_) {
    rescue_switch_setter_(s.rescue_pushed_entry != 0);
  } else {
    set_rescue_pushed_entry(s.rescue_pushed_entry != 0);
  }
}

void Roode::save_settings_as_default() {
  SettingsSnapshot s = current_settings_();
  if (defaults_pref_.save(&s) && global_preferences->sync()) {
    ESP_LOGI(TAG,
             "Saved as default: entry %.0f-%.0f mm, exit %.0f-%.0f mm, door filter %.0f ms, below min %s "
             "(only below %.0f ms), reject timeout %s, rescue pushed entry %s",
             s.values[0], s.values[1], s.values[2], s.values[3], s.values[4], s.reject_below_min ? "on" : "off",
             s.values[5], s.reject_timed_out ? "on" : "off", s.rescue_pushed_entry ? "on" : "off");
  } else {
    ESP_LOGW(TAG, "Could not store the defaults (ESP8266: needs restore_from_flash: true)");
  }
}

void Roode::reset_settings_to_default() {
  SettingsSnapshot s{};
  if (defaults_pref_.load(&s) && s.magic == SETTINGS_MAGIC) {
    ESP_LOGI(TAG, "Resetting settings to the saved defaults");
  } else {
    s = yaml_defaults_;
    ESP_LOGI(TAG, "No saved defaults, resetting settings to the YAML values");
  }
  apply_settings_(s);
}

}  // namespace roode
}  // namespace esphome