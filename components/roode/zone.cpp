#include "zone.h"

#include <algorithm>

namespace esphome {
namespace roode {

void Zone::dump_config() const {
  ESP_LOGCONFIG(TAG, "   %s", id == 0U ? "Entry" : "Exit");
  ESP_LOGCONFIG(TAG, "     ROI: { width: %d, height: %d, center: %d }", roi->width, roi->height, roi->center);
  ESP_LOGCONFIG(TAG, "     Threshold: { min: %dmm (%d%%), max: %dmm (%d%%), idle: %dmm }", threshold->min,
                threshold->min_percentage.value_or(percent_of(threshold->min, threshold->idle)), threshold->max,
                threshold->max_percentage.value_or(percent_of(threshold->max, threshold->idle)), threshold->idle);
}

ReadingKind Zone::readDistance(TofSensor *distanceSensor) {
  last_sensor_status = sensor_status;

  uint8_t range_status = 255;
  auto result = distanceSensor->read_distance(roi, sensor_status, range_status);
  last_range_status = range_status;
  if (!result.has_value()) {
    // I2C/driver error: do not reuse the old samples as a new measurement
    sample_window.add(ReadingKind::Invalid, 0);
    return ReadingKind::Invalid;
  }

  last_raw_distance = result.value();
  ReadingKind kind = classify_range_status(range_status);
  if (kind == ReadingKind::Valid || kind == ReadingKind::Flagged) {
    last_distance = result.value();
  }
  sample_window.add(kind, result.value());
  return kind;
}

/**
 * This sets the ROI for the zone to the given overrides or the standard default.
 * This is needed to do initial calibration of thresholds & ROI.
 */
void Zone::reset_roi(uint8_t default_center) {
  roi->width = roi_override->width ?: 6;
  roi->height = roi_override->height ?: 16;
  roi->center = roi_override->center ?: default_center;
  ESP_LOGD(TAG, "%s ROI reset: { width: %d, height: %d, center: %d }", id == 0U ? "Entry" : "Exit", roi->width,
           roi->height, roi->center);
}

void Zone::calibrateThreshold(TofSensor *distanceSensor, int number_attempts) {
  ESP_LOGD(CALIBRATION, "Beginning. zoneId: %d", id);
  int *zone_distances = new int[number_attempts];
  int sum = 0;
  RangeStatusHistogram statuses;
  for (int i = 0; i < number_attempts; i++) {
    this->readDistance(distanceSensor);
    statuses.add(this->last_range_status);
    // As in 1.6.0: every measured distance counts, whatever its range status. Filtering here can leave
    // idle at 0 when the sensor reports no valid status at all.
    zone_distances[i] = this->last_raw_distance;
    sum += zone_distances[i];
  };
  threshold->idle = this->getOptimizedValues(zone_distances, sum, number_attempts);
  delete[] zone_distances;
  char hist[96];
  statuses.format(hist, sizeof(hist));
  ESP_LOGI(CALIBRATION, "Range status codes during calibration, zone %d (code:count): %s", id, hist);

  if (threshold->max_percentage.has_value()) {
    threshold->max = (threshold->idle * threshold->max_percentage.value()) / 100;
  }
  if (threshold->min_percentage.has_value()) {
    threshold->min = (threshold->idle * threshold->min_percentage.value()) / 100;
  }
  ESP_LOGI(CALIBRATION, "Calibrated threshold for zone. zoneId: %d, idle: %d, min: %d (%d%%), max: %d (%d%%)", id,
           threshold->idle, threshold->min,
           threshold->min_percentage.value_or(percent_of(threshold->min, threshold->idle)), threshold->max,
           threshold->max_percentage.value_or(percent_of(threshold->max, threshold->idle)));
}

void Zone::roi_calibration(uint16_t entry_threshold, uint16_t exit_threshold, Orientation orientation) {
  // the value of the average distance is used for computing the optimal size of the ROI and consequently also the
  // center of the two zones
  int function_of_the_distance = 16 * (1 - (0.15 * 2) / (0.34 * (std::min(entry_threshold, exit_threshold) / 1000)));
  int ROI_size = std::min(8, std::max(4, function_of_the_distance));
  this->roi->width = this->roi_override->width ?: ROI_size;
  this->roi->height = this->roi_override->height ?: ROI_size * 2;
  if (this->roi_override->center) {
    this->roi->center = this->roi_override->center;
  } else {
    // now we set the position of the center of the two zones
    if (orientation == Parallel) {
      switch (this->roi->width) {
        case 4:
          this->roi->center = this->id == 0U ? 150 : 247;
          break;
        case 5:
        case 6:
          this->roi->center = this->id == 0U ? 159 : 239;
          break;
        case 7:
        case 8:
          this->roi->center = this->id == 0U ? 167 : 231;
          break;
      }
    } else {
      switch (this->roi->width) {
        case 4:
          this->roi->center = this->id == 0U ? 193 : 58;
          break;
        case 5:
        case 6:
          this->roi->center = this->id == 0U ? 194 : 59;
          break;
        case 7:
        case 8:
          this->roi->center = this->id == 0U ? 195 : 60;
          break;
      }
    }
  }
  ESP_LOGI(CALIBRATION, "Calibrated ROI for zone. zoneId: %d, width: %d, height: %d, center: %d", id, roi->width,
           roi->height, roi->center);
}

int Zone::getOptimizedValues(int *values, int sum, int size) {
  int sum_squared = 0;
  int variance = 0;
  int sd = 0;
  int avg = sum / size;

  for (int i = 0; i < size; i++) {
    sum_squared = sum_squared + (values[i] * values[i]);
    App.feed_wdt();
  }
  variance = sum_squared / size - (avg * avg);
  sd = sqrt(variance);
  ESP_LOGD(CALIBRATION, "Zone AVG: %d", avg);
  ESP_LOGD(CALIBRATION, "Zone SD: %d", sd);
  return avg - sd;
}

uint16_t Zone::getDistance() const { return this->last_distance; }
uint16_t Zone::getMinDistance() const { return this->sample_window.min_distance(); }

bool Zone::isOccupied() const { return sample_window.occupied(threshold->min, threshold->max); }

void Zone::updateAdaptiveThreshold(float alpha) {
  // Only update if we have a valid distance reading above our max threshold
  // (meaning the zone is definitely empty - reading is near idle distance)
  if (last_distance <= threshold->max || last_distance == 0) {
    return;
  }

  // Sanity check: don't update if the reading is unreasonably different
  // from current idle (more than 20% change would be suspicious)
  uint16_t max_reasonable_change = threshold->idle / 5;  // 20%
  if (abs((int)last_distance - (int)threshold->idle) > max_reasonable_change) {
    ESP_LOGD(CALIBRATION, "Skipping adaptive update: reading %d too far from idle %d",
             last_distance, threshold->idle);
    return;
  }

  // Exponential Moving Average update
  uint16_t old_idle = threshold->idle;
  threshold->idle = (uint16_t)((1.0f - alpha) * threshold->idle + alpha * last_distance);

  // Recalculate dependent thresholds
  if (threshold->max_percentage.has_value()) {
    threshold->max = (threshold->idle * threshold->max_percentage.value()) / 100;
  }
  if (threshold->min_percentage.has_value()) {
    threshold->min = (threshold->idle * threshold->min_percentage.value()) / 100;
  }

  if (old_idle != threshold->idle) {
    ESP_LOGD(CALIBRATION, "Adaptive threshold update zone %d: idle %d -> %d, max: %d, min: %d",
             id, old_idle, threshold->idle, threshold->max, threshold->min);
  }
}
}  // namespace roode
}  // namespace esphome