#pragma once
#include <math.h>

#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/core/optional.h"
#include "../vl53l1x/vl53l1x.h"
#include "orientation.h"
#include "path_tracker.h"

using TofSensor = esphome::vl53l1x::VL53L1X;
using esphome::vl53l1x::ROI;

static const char *const TAG = "Zone";
static const char *const CALIBRATION = "Zone calibration";
namespace esphome {
namespace roode {
struct Threshold {
  /** Automatically determined idling distance (average of several measurements) */
  uint16_t idle{0};
  uint16_t min;
  optional<uint8_t> min_percentage{};
  uint16_t max;
  optional<uint8_t> max_percentage{};
  void set_min(uint16_t min) { this->min = min; }
  void set_min_percentage(uint8_t min) { this->min_percentage = min; }
  void set_max(uint16_t max) { this->max = max; }
  void set_max_percentage(uint8_t max) { this->max_percentage = max; }
};

class Zone {
 public:
  explicit Zone(uint8_t id) : id{id} {};
  void dump_config() const;
  /** Reads one distance and classifies it (see classify_range_status). */
  ReadingKind readDistance(TofSensor *distanceSensor);
  uint8_t getLastRangeStatus() const { return last_range_status; }
  void reset_roi(uint8_t default_center);
  void calibrateThreshold(TofSensor *distanceSensor, int number_attempts);
  void roi_calibration(uint16_t entry_threshold, uint16_t exit_threshold, Orientation orientation);
  const uint8_t id;
  uint16_t getDistance() const;
  uint16_t getMinDistance() const;
  ROI *roi = new ROI();
  ROI *roi_override = new ROI();
  Threshold *threshold = new Threshold();
  void set_max_samples(uint8_t max) { sample_window.set_max_samples(max); };

  // Adaptive threshold methods
  void updateAdaptiveThreshold(float alpha);
  bool isOccupied() const;

 protected:
  int getOptimizedValues(int *values, int sum, int size);
  VL53L1_Error last_sensor_status = VL53L1_ERROR_NONE;
  VL53L1_Error sensor_status = VL53L1_ERROR_NONE;
  uint16_t last_distance{0};
  /** Distance of the last successful read, whatever its range status (used for calibration, as in 1.6.0) */
  uint16_t last_raw_distance{0};
  uint8_t last_range_status{255};
  ZoneSamples sample_window;
};
}  // namespace roode
}  // namespace esphome
