#pragma once
#include <math.h>
#include <functional>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/number/number.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/core/application.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/core/log.h"
#include "../vl53l1x/vl53l1x.h"
#include "orientation.h"
#include "zone.h"
#include "path_tracker.h"

using namespace esphome::vl53l1x;
using TofSensor = esphome::vl53l1x::VL53L1X;

namespace esphome {
namespace roode {
#define NOBODY 0
#define SOMEONE 1
#define VERSION "1.12.0"
static const char *const TAG = "Roode";

/** Settings that can be changed at runtime from Home Assistant (number entities, see number.py). */
enum class Setting : uint8_t { MinEntry = 0, MaxEntry, MinExit, MaxExit, DoorMinDuration, BelowMinMaxDuration, COUNT };
static const char *const SETUP = "Setup";
static const char *const CALIBRATION = "Sensor Calibration";

/*
Use the VL53L1X_SetTimingBudget function to set the TB in milliseconds. The TB
values available are [15, 20, 33, 50, 100, 200, 500]. This function must be
called after VL53L1X_SetDistanceMode. Note: 15 ms only works with Short distance
mode. 100 ms is the default value. The TB can be adjusted to improve the
standard deviation (SD) of the measurement. Increasing the TB, decreases the SD
but increases the power consumption.
*/

static int delay_between_measurements = 0;
static int time_budget_in_ms = 0;

/*
Parameters which define the time between two different measurements in various
modes (https://www.st.com/resource/en/datasheet/vl53l1x.pdf) The timing budget
and inter-measurement period should not be called when the sensor is ranging.
The user has to stop the ranging, change these parameters, and restart ranging
The minimum inter-measurement period must be longer than the timing budget + 4
ms.
// Lowest possible is 15ms with the ULD API
(https://www.st.com/resource/en/user_manual/um2510-a-guide-to-using-the-vl53l1x-ultra-lite-driver-stmicroelectronics.pdf)
Valid values: [15,20,33,50,100,200,500]
*/
static int time_budget_in_ms_short = 15;  // max range: 1.3m
static int time_budget_in_ms_medium = 33;
static int time_budget_in_ms_medium_long = 50;
static int time_budget_in_ms_long = 100;
static int time_budget_in_ms_max = 200;  // max range: 4m

class Roode : public PollingComponent {
 public:
  void setup() override;
  void update() override;
  void loop() override;
  void dump_config() override;
  /** Roode uses data from sensors */
  float get_setup_priority() const override { return setup_priority::PROCESSOR; };

  TofSensor *get_tof_sensor() { return this->distanceSensor; }
  void set_tof_sensor(TofSensor *sensor) { this->distanceSensor = sensor; }
  void set_invert_direction(bool dir) {
    invert_direction_ = dir;
    tracker_.set_invert(dir);
  }
  void set_orientation(Orientation val) { orientation_ = val; }
  void set_sampling_size(uint8_t size) {
    samples = size;
    entry->set_max_samples(size);
    exit->set_max_samples(size);
  }
  void set_distance_entry(sensor::Sensor *distance_entry_) { distance_entry = distance_entry_; }
  void set_distance_exit(sensor::Sensor *distance_exit_) { distance_exit = distance_exit_; }
  void set_people_counter(number::Number *counter) { this->people_counter = counter; }
  void set_max_threshold_entry_sensor(sensor::Sensor *max_threshold_entry_sensor_) {
    max_threshold_entry_sensor = max_threshold_entry_sensor_;
  }
  void set_max_threshold_exit_sensor(sensor::Sensor *max_threshold_exit_sensor_) {
    max_threshold_exit_sensor = max_threshold_exit_sensor_;
  }
  void set_min_threshold_entry_sensor(sensor::Sensor *min_threshold_entry_sensor_) {
    min_threshold_entry_sensor = min_threshold_entry_sensor_;
  }
  void set_min_threshold_exit_sensor(sensor::Sensor *min_threshold_exit_sensor_) {
    min_threshold_exit_sensor = min_threshold_exit_sensor_;
  }
  void set_entry_roi_height_sensor(sensor::Sensor *roi_height_sensor_) { entry_roi_height_sensor = roi_height_sensor_; }
  void set_entry_roi_width_sensor(sensor::Sensor *roi_width_sensor_) { entry_roi_width_sensor = roi_width_sensor_; }
  void set_exit_roi_height_sensor(sensor::Sensor *roi_height_sensor_) { exit_roi_height_sensor = roi_height_sensor_; }
  void set_exit_roi_width_sensor(sensor::Sensor *roi_width_sensor_) { exit_roi_width_sensor = roi_width_sensor_; }
  void set_sensor_status_sensor(sensor::Sensor *status_sensor_) { status_sensor = status_sensor_; }
  void set_presence_sensor_binary_sensor(binary_sensor::BinarySensor *presence_sensor_) {
    presence_sensor = presence_sensor_;
  }
  void set_version_text_sensor(text_sensor::TextSensor *version_sensor_) { version_sensor = version_sensor_; }
  void set_entry_exit_event_text_sensor(text_sensor::TextSensor *entry_exit_event_sensor_) {
    entry_exit_event_sensor = entry_exit_event_sensor_;
  }
  void set_event_diagnostics_text_sensor(text_sensor::TextSensor *sensor) { event_diagnostics_sensor = sensor; }
  void recalibration();
  Zone *entry = new Zone(0);
  Zone *exit = new Zone(1);

  // Configuration setters for new features
  void set_path_tracking_timeout(uint32_t timeout_ms) { tracker_.set_timeout(timeout_ms); }
  void set_door_filter(uint32_t min_duration_ms, bool reject_below_min) {
    tracker_.set_door_filter(min_duration_ms, reject_below_min);
  }
  void set_reject_timed_out_config(bool reject) { tracker_.set_reject_timed_out(reject); }
  void set_below_min_max_duration_config(uint32_t ms) { tracker_.set_below_min_max_duration(ms); }
  void set_rescue_pushed_entry_config(bool rescue) { tracker_.set_rescue_pushed_entry(rescue); }

  // Runtime settings (Home Assistant)
  float get_setting(Setting s) const;
  void apply_setting(Setting s, float value);
  bool get_door_reject_below_min() const { return tracker_.get_door_reject_below_min(); }
  void set_door_reject_below_min(bool reject);
  bool get_reject_timed_out() const { return tracker_.get_reject_timed_out(); }
  void set_reject_timed_out(bool reject);
  bool get_rescue_pushed_entry() const { return tracker_.get_rescue_pushed_entry(); }
  void set_rescue_pushed_entry(bool rescue);
  void register_setting_number(Setting s, number::Number *n) { setting_numbers_[(uint8_t) s] = n; }
  /** Called by the door filter switch so a reset can drive it (keeps its stored state in sync). */
  void register_door_switch_setter(std::function<void(bool)> f) { door_switch_setter_ = std::move(f); }
  /** Same for the reject_timed_out switch. */
  void register_timeout_switch_setter(std::function<void(bool)> f) { timeout_switch_setter_ = std::move(f); }
  /** Same for the rescue_pushed_entry switch. */
  void register_rescue_switch_setter(std::function<void(bool)> f) { rescue_switch_setter_ = std::move(f); }

  /** Stores the current thresholds and door filter as defaults (flash, only when pressed). */
  void save_settings_as_default();
  /** Applies the stored defaults, or the YAML values if nothing was stored. */
  void reset_settings_to_default();
  void set_adaptive_threshold_enabled(bool enabled) { adaptive_threshold_enabled_ = enabled; }
  void set_adaptive_threshold_update_interval(uint32_t interval_ms) { adaptive_threshold_interval_ms_ = interval_ms; }
  void set_adaptive_threshold_alpha(float alpha) { adaptive_threshold_alpha_ = alpha; }

 protected:
  TofSensor *distanceSensor;
  Zone *current_zone = entry;
  sensor::Sensor *distance_entry;
  sensor::Sensor *distance_exit;
  number::Number *people_counter;
  sensor::Sensor *max_threshold_entry_sensor;
  sensor::Sensor *max_threshold_exit_sensor;
  sensor::Sensor *min_threshold_entry_sensor;
  sensor::Sensor *min_threshold_exit_sensor;
  sensor::Sensor *exit_roi_height_sensor;
  sensor::Sensor *exit_roi_width_sensor;
  sensor::Sensor *entry_roi_height_sensor;
  sensor::Sensor *entry_roi_width_sensor;
  sensor::Sensor *status_sensor;
  binary_sensor::BinarySensor *presence_sensor;
  text_sensor::TextSensor *version_sensor;
  text_sensor::TextSensor *entry_exit_event_sensor{nullptr};
  text_sensor::TextSensor *event_diagnostics_sensor{nullptr};

  VL53L1_Error last_sensor_status = VL53L1_ERROR_NONE;
  VL53L1_Error sensor_status = VL53L1_ERROR_NONE;
  void path_tracking(Zone *zone, ReadingKind kind);
  bool handle_sensor_status();
  void calibrateDistance();
  void calibrate_zones();
  const RangingMode *determine_raning_mode(uint16_t average_entry_zone_distance, uint16_t average_exit_zone_distance);
  void publish_sensor_configuration(Zone *entry, Zone *exit, bool isMax);
  void updateCounter(int delta);
  Orientation orientation_{Parallel};
  uint8_t samples{2};
  bool invert_direction_{false};
  int number_attempts = 20;  // TO DO: make this configurable
  int short_distance_threshold = 1300;
  int medium_distance_threshold = 2000;
  int medium_long_distance_threshold = 2700;
  int long_distance_threshold = 3400;

  // Path tracking: pure logic in path_tracker.h (unit-tested on the host, see tests/).
  // The timeout only reports "Timeout"; it no longer resets the running sequence.
  PathTracker tracker_;
  number::Number *setting_numbers_[(uint8_t) Setting::COUNT]{};
  std::function<void(bool)> door_switch_setter_{};
  std::function<void(bool)> timeout_switch_setter_{};
  std::function<void(bool)> rescue_switch_setter_{};

  struct SettingsSnapshot {
    uint32_t magic;
    float values[(uint8_t) Setting::COUNT];
    uint8_t reject_below_min;
    uint8_t reject_timed_out;
    uint8_t rescue_pushed_entry;
  };
  // "RDF3" since 1.12.0 (below_min_max_duration, rescue_pushed_entry added); defaults stored by older versions
  // live under another key and are ignored
  static const uint32_t SETTINGS_MAGIC = 0x52444633;
  SettingsSnapshot yaml_defaults_{};
  ESPPreferenceObject defaults_pref_;
  SettingsSnapshot current_settings_() const;
  void apply_settings_(const SettingsSnapshot &s);
  /** Publishes the current values to the setting numbers (after calibration and adaptive updates). */
  void publish_settings_();

  // Raw range status codes per zone since the last summary (logged every 60 s)
  RangeStatusHistogram status_counts_[2];
  uint32_t last_status_summary_ms_{0};
  void count_reading_(uint8_t zone_id, uint8_t range_status);
  void log_status_summary_(uint32_t now);

  // Adaptive threshold configuration: continuously adjusts idle baseline
  // to handle environmental drift (temperature, lighting changes)
  bool adaptive_threshold_enabled_ = true;
  uint32_t adaptive_threshold_interval_ms_ = 60000;  // Update every 60 seconds
  float adaptive_threshold_alpha_ = 0.05f;  // EMA smoothing factor (0.0-1.0)
  uint32_t last_adaptive_update_time_ = 0;
  uint32_t zones_empty_since_ = 0;
  bool zones_were_occupied_ = false;

  void updateAdaptiveThresholds();
};

}  // namespace roode
}  // namespace esphome
