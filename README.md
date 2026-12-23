# RooDe

[![GitHub release](https://img.shields.io/github/v/tag/Lyr3x/Roode?style=flat-square)](https://GitHub.com/Lyr3x/Roode/releases/)
[![Build](https://img.shields.io/github/workflow/status/Lyr3x/Roode/CI?style=flat-square)](https://github.com/Lyr3x/Roode/blob/master/.github/workflows/ci.yml)
[![Maintenance](https://img.shields.io/maintenance/yes/2026?style=flat-square)](https://GitHub.com/Lyr3x/Roode/graphs/commit-activity)

[![Roode community](https://img.shields.io/discord/879407995837087804.svg?label=Discord&logo=Discord&colorB=7289da&style=for-the-badge)](https://discord.gg/hU9SvSXMHs)

People counter working with any smart home system which supports ESPHome/MQTT like Home Assistant. All necessary entities are created automatically.

- [Hardware Recommendation](#hardware-recommendation)
- [Wiring](#wiring)
  - [ESP32](#esp32)
  - [ESP8266](#esp8266)
- [Configuration](#configuration)
  - [Platform Setup](#platform-setup)
  - [Sensors](#sensors)
  - [Threshold distance](#threshold-distance)
  - [Robustness Features](#robustness-features)
- [Algorithm](#algorithm)
- [FAQ/Troubleshoot](#faqtroubleshoot)

## Hardware Recommendation

- ESP8266 or ESP32
  - **Wemos D1 Mini ESP32** <-- Recommended
  - Wemos D1 mini (ESP8266)
  - NodeMCU V2
- 1x VL53L1X
  - **Pololu** <-- Recommended
  - GY-53
  - Black PCB chinese sensor
  - Pimoroni
- 1A Power Supply **Do not use an USB port of your computer!**
- Encolsure (see .stl files) - will be updated soon!
  Pins:
  SDA_PIN 4 (ESP8266) or 21 (ESP32)
  SCL_PIN 5 (ESP8266) or 22 (ESP32)

## Wiring

The sensors from Pololu, Adafruit and the GY-53 can also be connected to the 5v pin (VIN) as they have an voltage regulator.

If you use a GY-53 you need to connect GND the PS (Ps=0) pin.

Ps=1 (default): Serial port UART mode, Pin3 is TX, Pin4 is RX, TTL level, PWM output works.
Ps=0 (when connected to GND): In the IIC mode, the user can operate the chip by himself. The module owns the MCU and does not operate the chip. The PWM output does not work.

### ESP32

```
                    ESP32   VL53L1X board
-------------------------   -------------
                      3V3 - VIN
                      GND - GND
     SDA (pin 42, GPIO21) - SDA
     SCL (pin 39, GPIO22) - SCL
```

### ESP8266

```
                  ESP8266   VL53L1X board
-------------------------   -------------
                      3V3 - VIN
                      GND - GND
              D2 (GPIO 4) - SDA
              D1 (GPIO 5) - SCL
```

## Configuration

## Platform Setup

Roode is provided as an external_component which means it is easy to setup in any ESPHome sensor configuration file.

Other than base ESPHome configuration the only config that's needed for Roode is

```yaml
external_components:
  - source: github://Lyr3x/Roode@master
    refresh: always
vl53l1x:
roode:
```

This uses the recommended default configuration.

However, we offer a lot of flexibility. Here's the full configuration spelled out.

```yml
external_components:
  - source: github://Lyr3x/Roode
    refresh: always
    ref: master

# VL53L1X sensor configuration is separate from Roode people counting algorithm
vl53l1x:
  # A non-standard I2C address
  address:

  # Sensor calibration options
  calibration:
    # The ranging mode is different based on how long the distance is that the sensor need to measure.
    # The longer the distance, the more time the sensor needs to take a measurement.
    # Available options are: auto, shortest, short, medium, long, longer, longest
    ranging: auto
    # The offset correction distance. See calibration section (WIP) for more details.
    offset: 8mm
    # The corrected photon count in counts per second. See calibration section (WIP) for more details.
    crosstalk: 53406cps

  # Hardware pins
  pins:
    # Shutdown/Enable pin, which is needed to change the I2C address. Required with multiple sensors.
    xshut: GPIO3
    # Interrupt pin. Use to notify us when a measurement is ready. This feature is WIP.
    # This needs to be an internal pin.
    interrupt: GPIO1

# Roode people counting algorithm
roode:
  # How often the distance sensors (distance_entry/distance_exit) are published.
  # Counting is not affected, it runs on every loop. Default: 1s
  update_interval: 1s

  # Smooth out measurements by using the minimum distance from this number of readings
  sampling: 2

  # The orientation of the two sensor pads in relation to the entryway being tracked.
  # The advised orientation is parallel, but if needed this can be changed to perpendicular.
  orientation: parallel

  # This controls the size of the Region of Interest the sensor should take readings in.
  # The current default is
  roi: { height: 16, width: 6 }
  # We have an experiential automatic mode that can be enabled with
  # roi: auto
  # or only automatic for one dimension
  # roi: { height: 16, width: auto }

  # The detection thresholds for determining whether a measurement should count as a person crossing.
  # A reading must be greater than the minimum and less than the maximum to count as a crossing.
  # These can be given as absolute distances or as percentages.
  # Percentages are based on the automatically determined idle or resting distance.
  detection_thresholds:
    min: 0% # default minimum is any distance
    max: 85% # default maximum is 85%
    # an example of absolute units
    # min: 50mm
    # max: 234cm

  # Path tracking timeout: publishes "Timeout" to entry_exit_event if a crossing shows no zone change
  # for this long. Since 1.6.1 it only reports; the running crossing is kept. Set to 0s to disable.
  path_tracking_timeout: 3s

  # Adaptive threshold: continuously adjusts idle baseline to handle environmental drift
  # (temperature changes, lighting variations, etc.). Uses Exponential Moving Average.
  adaptive_threshold:
    enabled: true           # Enable/disable adaptive updates
    update_interval: 60s    # How long zones must be empty before updating
    alpha: 0.05             # EMA smoothing factor (0.01-0.5, lower = slower adaptation)

  # The people counting algorithm works by splitting the sensor's capability reading area into two zones.
  # This allows for detecting whether a crossing is an entry or exit based on which zones was crossed first.
  zones:
    # Flip the entry/exit zones. If Roode seems to be counting backwards, set this to true.
    invert: false

    # Entry/Exit zones can set overrides for individual ROI & detection thresholds here.
    # If omitted, they use the options configured above.
    entry:
      # Entry zone will automatically configure ROI, regardless of ROI above.
      roi: auto
    exit:
      roi:
        # Exit zone will have a height of 8 and a width of number set above or default or auto
        height: 8
        # Additionally, zones can manually set their center point.
        # Usually though, this is left for Roode to automatically determine.
        center: 124

      detection_thresholds:
        # Exit zone's min detection threshold will be 5% of idle/resting distance, regardless of setting above.
        min: 5%
        # Exit zone's max detection threshold will be 70% of idle/resting distance, regardless of setting above.
        max: 70%
```

Also feel free to check out running examples for:
- [Wemos D1 mini with ESP32](peopleCounter32.yaml)
- [Wemos D1 mini with ESP8266](peopleCounter8266.yaml)

### Sensors

#### People Counter

The most important one is the people counter.

```yaml
number:
  - platform: roode
    people_counter:
      name: People Count
```

Regardless of how close we can get, people counting will never be perfect.
This allows the current people count to be adjusted easily via Home Assistant.

#### Other sensors available

```yaml
binary_sensor:
  - platform: roode
    presence_sensor:
      name: $friendly_name presence

sensor:
  - platform: roode
    id: hallway
    distance_sensor:
      name: $friendly_name distance
      filters:
        - delta: 100.0
    threshold_entry:
      name: $friendly_name Zone 0
    threshold_exit:
      name: $friendly_name Zone 1
    roi_height:
      name: $friendly_name ROI height
    roi_width:
      name: $friendly_name ROI width

text_sensor:
  - platform: roode
    version:
      name: $friendly_name version
  - platform: roode
    entry_exit_event:
      name: $friendly_name last direction
  - platform: roode
    # Optional: one line per finished event, for tuning (see "Event diagnostics")
    event_diagnostics:
      name: $friendly_name event diagnostics
```

### Threshold distance

Another crucial choice is the one corresponding to the threshold. Indeed a movement is detected whenever the distance read by the sensor is below this value. The code contains a vector as threshold, as one (as myself) might need a different threshold for each zone.

The threshold is automatically calculated by the sensor. To do so it is necessary to position the sensor and, after turning it on, wait for 10 seconds without passing under it. After this time, the average of the measures for each zone will be computed and the thereshold for each ROI will correspond to 80% of the average value. Also the value of 80% can be modified in the code, by editing the variable `max_threshold_percentage` and `min_threshold_percentage`.

If you install the sensor e.g 20cm over a door you dont want to count the door open and closing. In this case you should set the `min_threshold_percentage` to about `10`.

Example:

```
Mounting height:    2200mm
Door height:        2000mm
Person height:      1800mm
max_threshold_percentage: 80% = 1760
min_threshold_percentage: 10% = 200

All distances smaller then 200mm and greater then 1760mm will be ignored.
```

### Robustness Features

Roode v1.6.0 introduces two features to improve counting reliability:

#### Path Tracking Timeout

**Problem:** If someone enters the detection area but turns back without completing a crossing, the state machine could get stuck waiting for the crossing to complete.

**Since 1.6.1 the timeout only reports.** In 1.6.0 it reset both zones to "empty" while someone was still standing under the sensor. A person who stopped for longer than the timeout and then turned back was counted, and a person who paused while walking through was not. The crossing now ends only when both zones are really empty.

```yaml
roode:
  path_tracking_timeout: 3s  # report "Timeout" after 3 s without a zone change, 0s = off
```

When the timeout is reached:
- A "Timeout" event is published to the `entry_exit_event` sensor (once per crossing)
- The running crossing is kept and counted normally when it completes

With `reject_timed_out: true` a crossing during which the timeout was reached is not counted at all and shows up as `Stalled` in the event diagnostics. Use it when people tend to stand in the doorway (hall, deliveries): standing still and then stepping out of the zones on the other side looks like a crossing. A real crossing with a pause longer than the timeout is not counted either. Off by default; it needs a timeout above 0.

```yaml
roode:
  path_tracking_timeout: 3s
  reject_timed_out: true
```

#### Range status

Every reading is taken together with the sensor's range status (`VL53L1X_GetResult`):
- valid (0, 6): the distance is used
- hardware fail (5) and I2C errors: the reading is ignored and the zone keeps its state; after 3 failed readings in a row the zone counts as empty, so it cannot stay "occupied" on stale values
- every other code (1 sigma, 2 signal, 3 min range, 4 phase, 7 wrap, undocumented): the distance is used as in 1.6.0 and counted as flagged. In practice a zone can report signal fail (2) for nearly every reading, including people, while the distances are fine.

Every 60 s the log shows the range status codes per zone (`code:count`, INFO if anything else than 0/6 occurred).

#### Door filter

A door that swings under the sensor can run through both zones in the order of a crossing. Its values overlap with people (e.g. leaf 335–870 mm, people 594–1117 mm), so `min`/`max` alone cannot separate them. The door filter looks at the whole event instead:

```yaml
roode:
  door_filter:
    min_duration: 300ms     # an entry/exit must last at least this long (0s = off)
    reject_below_min: true  # reject it if any reading in the event was at or below min (the door edge)
```

Rejected sequences are not counted and show up as `Door` in the event diagnostics (`reason=short`, `below_min` or both). A person walking through in the very same event as the door edge is rejected too: the filter can miss a crossing, but does not add one. Both options are off by default.

Two more options (1.12.0) win back crossings that the door filter or the path rules lose at an inward-opening door:

```yaml
roode:
  door_filter:
    below_min_max_duration: 800ms  # a reading below min only rejects crossings shorter than this (0s = always)
    rescue_pushed_entry: true      # entering behind a door pushed open (see below)
```

- `below_min_max_duration`: someone pulling the door shut while walking out has the door edge under the sensor in the middle of the crossing. Door swings alone are short (130–283 ms at the reference door, 302–572 ms when the door is handled slowly), people pulling the door took 1.5–3.4 s. A crossing at least this long counts despite a reading below min.
- `rescue_pushed_entry`: someone pushing the door open walks in right behind it. The swinging door shows up in the inner zone first, so the sequence reads `1,3,2,3,1,0` and was dropped as `Invalid`. With this option such a sequence (starts in the zone an entry ends in, ends with `2,3,1`) counts as an entry if both zones read at or below min right before the event (`pre` in the diagnostics: the door edge). Turning back inside without the door edge stays `Invalid`; the door filter and `reject_timed_out` still apply.

A crossing counted by one of these rules shows `rescued=long_below_min` or `rescued=pushed_entry` in the event diagnostics. Both are off by default and were derived from one door (sensor 8 cm inside the door plane, door edge 6 cm below the sensor): check the diagnostics before relying on them elsewhere.

#### Settings in Home Assistant

Thresholds and the door filter can be changed from Home Assistant without flashing (all optional):

```yaml
number:
  - platform: roode
    min_entry:
      name: min zone 0
    max_entry:
      name: max zone 0
    min_exit:
      name: min zone 1
    max_exit:
      name: max zone 1
    door_min_duration:
      name: door filter min duration
    below_min_max_duration:
      name: door filter below min only under

switch:
  - platform: roode
    door_reject_below_min:
      name: door filter reject below min
    reject_timed_out:
      name: reject crossings with timeout
    rescue_pushed_entry:
      name: rescue entry behind pushed door
```

The YAML values (`detection_thresholds`, `door_filter`) are the defaults. A value changed in Home Assistant is stored on the device and kept across reboots; it then wins over the YAML until it is changed again (set `restore_value: false` on a number to always start from the YAML). A value set in Home Assistant is absolute and replaces a percentage threshold. If `min` >= `max` in a zone, the log warns that nothing can be counted.

#### Defaults for the settings

```yaml
button:
  - platform: roode
    save_settings_as_default:
      name: save settings as default
    reset_settings_to_default:
      name: reset settings to default
```

"Save" stores the current thresholds and door filter as defaults (in flash, only when pressed; on the ESP8266 this needs `esp8266: restore_from_flash: true`). "Reset" applies them again; without stored defaults it goes back to the YAML values.

The people counter itself is stored in RTC memory: it survives reboots and OTA updates, but not a power loss, so counting never wears the flash.

#### Event diagnostics

With the optional `event_diagnostics` text sensor (and always in the log) Roode publishes one line per finished event, e.g.

```
Entry 1045ms seq=2,3,1,0 | z0 min=450 pre=2300 n=10 lo=0 nt=0 err=0 | z1 min=480 pre=480 n=10 lo=0 nt=0 err=0
```

- result: `Entry`, `Exit`, `Invalid` (complete, but e.g. turned back), `Discarded` (too short, e.g. only one zone) or `Door` (rejected by the door filter, with `reason=`)
- duration and the zone sequence (1 = zone 0, 2 = zone 1, 3 = both, 0 = empty), `timeout` if it was reached
- per zone: smallest distance during the event, smallest distance in the 1.5 s before it (`pre`), readings (`n`), readings at or below `min` (`lo`), no-target (`nt`), failed (`err`) and flagged readings (`flag`, only shown if > 0)

This shows why a crossing was missed, for example a head outside the detection window or a door covering a zone.

#### Adaptive Thresholds

**Problem:** Environmental changes (temperature drift, lighting variations) can cause the idle distance to shift over time, degrading detection accuracy.

**Solution:** The `adaptive_threshold` feature continuously updates the idle baseline using an Exponential Moving Average (EMA) when both zones are empty.

```yaml
roode:
  adaptive_threshold:
    enabled: true        # Default: enabled
    update_interval: 60s # Update after zones empty for 60s
    alpha: 0.05          # Smoothing factor (lower = slower adaptation)
```

How it works:
1. When both zones are empty for the configured interval, the current distance is sampled
2. The idle baseline is updated: `new_idle = (1 - alpha) × old_idle + alpha × reading`
3. Min/max thresholds are recalculated based on the new idle value
4. A sanity check rejects readings that differ more than 20% from current idle

The threshold sensors will reflect the updated values in Home Assistant.

## Algorithm

The implemented Algorithm is an improved version of my own implementation which checks the direction of a movement through two defined zones. ST implemented a nice and efficient way to track the path from one to the other direction. I migrated the algorigthm with some changes into the Roode project.
The concept of path tracking is the detecion of a human:

- In the first zone only
- In both zones
- In the second zone only
- In no zone

That way we can ensure the direction of movement.

The algorithm includes timeout handling: if the sequence doesn't complete within the configured timeout (default 3s), the state machine resets. This handles cases where someone enters the detection area but turns back without completing a crossing.

The sensor creates a 16x16 grid and the final distance is computed by taking the average of the distance of the values of the grid.
We are defining two different Region of Interest (ROI) inside this grid. Then the sensor will measure the two distances in the two zones and will detect any presence and tracks the path to receive the direction.

However, the algorithm is very sensitive to the slightest modification of the ROI, regarding both its size and its positioning inside the grid.

ST Microelectronics define the values for the parameters as default like this:

The center of the ROI you set is based on the table below and the optical center has to be set as the pad above and to the right of your exact center:

Set the center SPAD of the region of interest (ROI)
based on VL53L1X_SetROICenter() from STSW-IMG009 Ultra Lite Driver

ST user manual UM2555 explains ROI selection in detail, so we recommend
reading that document carefully. Here is a table of SPAD locations from
UM2555 (199 is the default/center):

```
128,136,144,152,160,168,176,184,  192,200,208,216,224,232,240,248
129,137,145,153,161,169,177,185,  193,201,209,217,225,233,241,249
130,138,146,154,162,170,178,186,  194,202,210,218,226,234,242,250
131,139,147,155,163,171,179,187,  195,203,211,219,227,235,243,251
132,140,148,156,164,172,180,188,  196,204,212,220,228,236,244,252
133,141,149,157,165,173,181,189,  197,205,213,221,229,237,245,253
134,142,150,158,166,174,182,190,  198,206,214,222,230,238,246,254
135,143,151,159,167,175,183,191,  199,207,215,223,231,239,247,255

127,119,111,103, 95, 87, 79, 71,   63, 55, 47, 39, 31, 23, 15,  7
126,118,110,102, 94, 86, 78, 70,   62, 54, 46, 38, 30, 22, 14,  6
125,117,109,101, 93, 85, 77, 69,   61, 53, 45, 37, 29, 21, 13,  5
124,116,108,100, 92, 84, 76, 68,   60, 52, 44, 36, 28, 20, 12,  4
123,115,107, 99, 91, 83, 75, 67,   59, 51, 43, 35, 27, 19, 11,  3
122,114,106, 98, 90, 82, 74, 66,   58, 50, 42, 34, 26, 18, 10,  2
121,113,105, 97, 89, 81, 73, 65,   57, 49, 41, 33, 25, 17,  9,  1
120,112,104, 96, 88, 80, 72, 64,   56, 48, 40, 32, 24, 16,  8,  0 <- Pin 1
```

This table is oriented as if looking into the front of the sensor (or top of
the chip). SPAD 0 is closest to pin 1 of the VL53L1X, which is the corner
closest to the VDD pin on the Pololu VL53L1X carrier board:

```
  +--------------+
  |             O| GPIO1
  |              |
  |             O|
  | 128    248   |
  |+----------+ O|
  ||+--+  +--+|  |
  |||  |  |  || O|
  ||+--+  +--+|  |
  |+----------+ O|
  | 120      0   |
  |             O|
  |              |
  |             O| VDD
  +--------------+
```

However, note that the lens inside the VL53L1X inverts the image it sees
(like the way a camera works). So for example, to shift the sensor's FOV to
sense objects toward the upper left, you should pick a center SPAD in the
lower right.

## FAQ/Troubleshoot

**Question:** Why is the Sensor not measuring the correct distances?

**Answer:** This can happen in various scenarios. I try to list causes sorted by likelyhood

1. You did not remove the protection film (most times its yellow)
2. You did not connect the Sensor properly
3. Light interference (You will see a lot of noise)
4. Bad connections

---

**Question:** The counter seems to get stuck or miss counts after some time?

**Answer:** This could be environmental drift affecting the thresholds. Check if:

1. **Adaptive thresholds are enabled** (default). If disabled, enable them:
   ```yaml
   roode:
     adaptive_threshold:
       enabled: true
   ```
2. **Check the threshold sensors** in Home Assistant - if they're drifting significantly from initial calibration, adaptive thresholds should help.
3. **Recalibrate manually** if the environment has changed dramatically (e.g., new flooring, moved sensor).

---

**Question:** I see many "Timeout" events in the entry_exit_event sensor?

**Answer:** Timeout events occur when a crossing shows no zone change for `path_tracking_timeout` (someone standing still, or a zone stuck as occupied). Since 1.6.1 they are only reported and do not change counting. Frequent timeouts might indicate:

1. **Timeout too short**: Increase `path_tracking_timeout` if people often stand in the doorway
2. **Threshold issues**: The detection thresholds might be triggering on objects that aren't people (pets, swinging doors)
3. **Sensor placement**: The sensor might be detecting movement outside the intended area

---

**Question:** The count seems to drift over long periods?

**Answer:** People counting will never be 100% accurate. To minimize drift:

1. Ensure adaptive thresholds are enabled
2. Adjust the detection thresholds based on your mounting height
3. Use the people_counter number entity to manually correct the count when needed
4. Consider automations that reset the count when the room is known to be empty (e.g., at night)

## Sponsors

Thank you very much for you sponsorship!

- sunshine-hass
