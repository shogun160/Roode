# Changelog

## 1.12.0

### New Features

- **Count people pulling the door shut while walking out** (`door_filter.below_min_max_duration`, default `0s` = off; `number` platform `roode`: `below_min_max_duration`): with `reject_below_min`, a reading at or below min now only rejects crossings shorter than this. Door swings alone took 130–283 ms at a front door (302–572 ms when the door was handled slowly), while two people pulling the door shut as they walked out took 1533 and 3374 ms and were lost as `Door … reason=below_min`. Suggested: 800 ms. Shows up as `rescued=long_below_min` in the event diagnostics.
- **Count people entering behind a door pushed open** (`door_filter.rescue_pushed_entry`, off by default; `switch` platform `roode`: `rescue_pushed_entry`): at an inward-opening door the swinging leaf is seen in the inner zone first, so walking in right behind it reads `1,3,2,3,1,0` and was dropped as `Invalid`. Such a sequence (starts in the zone an entry ends in, ends with the entry tail `2,3,1`) now counts as an entry if both zones read at or below min right before the event (the door edge, `pre` in the diagnostics). The door filter and `reject_timed_out` still apply. Shows up as `rescued=pushed_entry`.

Both rules come from the event diagnostics of 50 door openings over 12 days, checked against the door contact: they would have counted all 5 lost crossings (3 entries, 2 exits) without adding a false count. People entering reached the sensor 0.1–0.6 s after the door swing, people leaving 1.3–3.6 s after it; pulling the door shut from outside (`Invalid 2,3,2,0`), turning back inside and the door alone stay uncounted. Host tests replay the cases (126 checks).

### Changes

- The stored defaults (`save_settings_as_default`) include the two new settings and use a new storage key; defaults saved with 1.10.x/1.11.0 are ignored, so "reset to default" falls back to the YAML values until the defaults are saved again.

## 1.11.0

### Changes

- **VL53L1X driver bundled, runs on the ESPHome I2C bus**: the VL53L1X_ULD library 1.2.3 (BSD 3-Clause, by rneurink, see `components/vl53l1x/LICENSE_VL53L1X_ULD`) is now part of the `vl53l1x` component. Its I2C layer uses the ESPHome I2C bus instead of Arduino `Wire`, and its timing uses the ESPHome HAL. The external `rneurink/VL53L1X_ULD` and `Wire` dependencies are gone: the build no longer depends on the PlatformIO registry, and the component works with the ESP-IDF framework (new CI build `esp32_idf`). Only the include paths, the timing calls and the I2C layer differ from the original library. Idea taken from the fork deltafish32/Roode.
- **I2C errors are now reported**: the original Wire layer returned success for every transfer, so a failed transfer produced garbage values. Now a failed transfer returns `VL53L1_ERROR_CONTROL_INTERFACE`; the reading is dropped (`Invalid`, counted as `err` in the event diagnostics) instead of being used.

## 1.10.1

### Bug Fixes

- **A hung sensor no longer blocks the device for good**: `read_distance()` waited without a limit for the VL53L1X to report data ready while feeding the watchdog, so a sensor that never answered froze the loop without a reboot. The wait now ends after twice the timing budget plus 10 ms (500 ms before a ranging mode is set); the reading is dropped like any other I2C/driver error (counted as `err` in the event diagnostics) and ranging is stopped. Idea taken from the fork deltafish32/Roode.
- The return code of `StartRanging()` is now checked instead of being overwritten.

## 1.10.0

### New Features

- **Do not count crossings with a timeout** (`reject_timed_out`, off by default; `switch` platform `roode`: `reject_timed_out`): an entry/exit sequence during which `path_tracking_timeout` was reached (no zone change for longer than the timeout, i.e. someone stood still) is not counted and appears as `Stalled … timeout` in the event diagnostics and the log. Seen at a front door over three days, checked against the door contact: all 5 entry/exit sequences with a timeout were false (4× people standing in the hall with the door closed, 1× someone taking a delivery at the open door and leaning out), while every real crossing changed zones at least every 3 s, including a 4.7 s exit with back and forth. Cost: a real crossing with a pause longer than the timeout is not counted either.

### Changes

- The stored defaults (`save_settings_as_default`) now include `reject_timed_out` and use a new storage key; defaults saved with 1.9.0 are ignored, so "reset to default" falls back to the YAML values until the defaults are saved again.

## 1.9.0

### New Features

- **Defaults for the settings** (`button` platform `roode`): `save_settings_as_default` stores the current `min`/`max` per zone and the door filter as defaults (flash, only when pressed); `reset_settings_to_default` applies them again through the number/switch entities, or the YAML values if nothing was stored. Handy for trying values and going back to the last good set.

### Changes

- **People counter stored in RTC memory instead of flash**: it changes with every crossing; with `esp8266: restore_from_flash: true` each change ended up as a flash write. RTC memory survives reboots and OTA updates, not a power loss. The stored value moves to a new slot once, so the counter starts at its minimum after updating.

## 1.8.0

### New Features

- **Settings in Home Assistant**: `min`/`max` per zone and the door filter can be changed at runtime, without flashing:
  - `number` platform `roode`: `min_entry`, `max_entry`, `min_exit`, `max_exit` (mm), `door_min_duration` (ms)
  - `switch` platform `roode`: `door_reject_below_min`
  - Values set in Home Assistant are stored on the device and win over the YAML values (`restore_value: true` by default for the numbers, `RESTORE_DEFAULT_OFF` storage for the switch). Without a stored value the YAML value is used and shown. A value set from Home Assistant is absolute and replaces a percentage threshold of that zone.
  - The numbers show the values after calibration and adaptive updates; the threshold sensors are updated as well.

## 1.7.0

### New Features

- **Door filter** (`door_filter`, off by default): an entry/exit sequence only counts if it lasted at least `min_duration` and, with `reject_below_min`, no reading in the event was at or below `min`. Rejected sequences are not counted and appear as `Door … reason=short,below_min` in the event diagnostics and the log. Based on measurements at a door opening inward under the sensor: the leaf ran through both zones in 167–206 ms (5 false counts with `max: 1000mm`), its edge read 80–100 mm; people took 333–976 ms and never read below `min`.

## 1.6.3

### Fixes

- **Crossings lost with 1.6.1/1.6.2**: SignalFail (range status 2) was treated as "no target". On the device one zone reported status 2 for almost every reading, for the empty floor as well as for a person walking through, while the distances were usable (1.6.0 used them and counted correctly). Now only hardware failures (5) and I2C errors are dropped; every other status keeps its distance as in 1.6.0 and is counted as flagged (`flag=` in the event diagnostics).
- The 60 s summary now logs the raw range status codes per zone (`code:count`).

## 1.6.2

### Fixes

- **Boot crash with 1.6.1 (suspected cause)**: the calibration took only readings with a valid range status. Without any valid reading the idle distance stayed 0, and the log lines of the calibration and `dump_config()` divide by it (`min * 100 / idle`), which crashes the ESP8266. The calibration again uses every measured distance as in 1.6.0, and all percentage calculations are guarded against idle 0. Not confirmed on the device (no serial log of the crash).
- **Calibration logs the range status codes** per zone (`code:count`), so it shows which status the sensor actually reports.
- Memory leak in the calibration (array never freed) fixed.

## 1.6.1

### Fixes

- **Path tracking timeout no longer resets the crossing**: in 1.6.0 the timeout set both zones to "empty" while someone was still under the sensor. Standing longer than the timeout and turning back was counted, and a crossing with a pause was lost. The timeout now only publishes "Timeout" (once per crossing); the crossing ends when both zones are empty. Counting without timeout is unchanged (checked against the 1.6.0 algorithm in `tests/`).
- **Range status is evaluated**: readings use `VL53L1X_GetResult()` (distance and range status in one read). No-target readings make the zone empty, failed readings are ignored instead of being taken as a new measurement, and after 3 failed readings in a row the zone is cleared, so it cannot stay occupied on stale values. Counts per zone are logged every 60 s.

### New Features

- **Event diagnostics**: one line per finished event in the log and in the optional `event_diagnostics` text sensor (result, duration, zone sequence, smallest distance per zone during and shortly before the event, readings below `min`, no-target and failed readings).
- **Host tests** for the counting logic (`tests/`, `make -C tests`), also run in CI. The counting logic moved into `path_tracker.h` without ESPHome dependencies.

- **Distance sensors stay `unknown` on ESPHome ≥ 2026.5.0**: `Roode` is a `PollingComponent` but used `cv.COMPONENT_SCHEMA`, so no update interval was ever set. Up to ESPHome 2026.4 the default constructor meant "update on every loop"; since 2026.5.0 ([esphome#15832](https://github.com/esphome/esphome/pull/15832)) it means "never", so `update()` and with it `distance_entry`/`distance_exit` stopped publishing. The `roode` block now uses `cv.polling_component_schema("1s")` and accepts `update_interval` (default `1s`). Counting is unaffected, it runs in `loop()`.

## 1.6.0

### New Features

- **Path Tracking Timeout**: Automatically resets the state machine when someone enters halfway and turns back, preventing stuck states. Configurable via `path_tracking_timeout` (default: 3s).
- **Adaptive Thresholds**: Continuously adjusts idle baseline to handle environmental drift (temperature changes, lighting). Uses Exponential Moving Average for smooth updates. Configurable via `adaptive_threshold` block.
- **Timeout Event**: The `entry_exit_event` text sensor now publishes "Timeout" when an incomplete crossing is detected.

### Improvements

- Moved path tracking state from static variables to class members for better encapsulation and testability
- Added sanity checks for adaptive threshold updates (rejects readings >20% different from current idle)
- Enhanced logging for debugging path tracking and threshold updates
- Added configuration dump for new features in `dump_config()`

### Configuration

New configuration options:

```yaml
roode:
  # Reset state machine if no activity within this period (prevents stuck states)
  path_tracking_timeout: 3s

  # Continuously adjust thresholds for environmental drift
  adaptive_threshold:
    enabled: true
    update_interval: 60s  # How long zones must be empty before updating
    alpha: 0.05           # EMA smoothing factor (0.01-0.5)
```

## 1.5.4

- Fix ESPHome 2026.2+ compatibility by migrating ESP8266 configurations to new platform format
- Update CI configurations and example files to use separate `esp8266:` block instead of deprecated `platform:` key
- Fix Wire library dependency for VL53L1X_ULD to resolve build errors on ESP32
- Fix release workflow to skip creating releases that already exist

## 1.5.0

- Manual ROI configuration fixed
- Sensor initialization fixed
- Fix setup priorities to ensure proper boot up
- Code formatting
- Cleanup

## 1.4.1

- Timing budget test by @Lyr3x in #60
- Restructure configuration by @Lyr3x in #61
- v1.4.0 by @Lyr3x in #55
- Improve roi calibration by @Lyr3x in #64
- Fix presence sensor and wdt crashes by @Lyr3x in #67
- Improve sensor creation, initialization and measurement reads by @Lyr3x in #68
- Use sampling always by @Lyr3x in #71
- Improve error log and fix manual mode by @Lyr3x in #73
- Configure IDE intellisense by @CarsonF in #74
- Fix error handling by @Lyr3x in #75
- Fix manual roi setting by @Lyr3x in #78
