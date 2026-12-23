#pragma once
// Pure counting logic without ESPHome dependencies, so it can be unit-tested on a host
// (see tests/). Roode feeds every zone reading into PathTracker::update().
#include <cstdint>
#include <cstdio>
#include <vector>
#include <algorithm>

namespace esphome {
namespace roode {

/** Percentage of value relative to idle; 0 if idle is 0 (avoids an integer division by zero, which crashes). */
inline unsigned percent_of(unsigned value, unsigned idle) { return idle ? (value * 100U) / idle : 0U; }

/** Counts raw range status codes, e.g. during calibration. 255 = no status (read failed). */
struct RangeStatusHistogram {
  uint16_t counts[16]{};
  uint16_t other{0};
  void add(uint8_t status) {
    if (status < 16)
      counts[status]++;
    else
      other++;
  }
  uint16_t total() const {
    uint16_t t = other;
    for (auto c : counts)
      t += c;
    return t;
  }
  /** "0:18 6:2 255:0" style, only codes that occurred. */
  size_t format(char *buf, size_t len) const {
    if (len == 0)
      return 0;
    buf[0] = 0;
    int n = 0;
    for (uint8_t i = 0; i < 16 && n >= 0 && (size_t) n < len; i++)
      if (counts[i])
        n += snprintf(buf + n, len - n, n ? " %u:%u" : "%u:%u", i, counts[i]);
    if (other && n >= 0 && (size_t) n < len)
      n += snprintf(buf + n, len - n, n ? " other:%u" : "other:%u", other);
    return n < 0 ? 0 : ((size_t) n >= len ? len - 1 : (size_t) n);
  }
};

/** How a single VL53L1X reading is used. */
enum class ReadingKind : uint8_t {
  Valid,     // distance can be used
  NoTarget,  // sensor saw nothing (signal too weak / beyond range): zone is empty
  Invalid,   // measurement failed (hardware fail, I2C error): ignore it
  Flagged,   // range status other than valid: distance is used as in 1.6.0, but counted separately
};

static const uint16_t FAR_DISTANCE = 0xFFFF;

/**
 * Maps the range status of VL53L1X_GetResult() (ULD, already translated by status_rtn[])
 * to how Roode uses the reading.
 *
 * 1.6.1/1.6.2 treated SignalFail (2) as "no target". On a real door (sensor at 2.28 m, ROI 6x16, Long mode)
 * one zone reported status 2 for almost every reading, the empty floor as well as a person walking through,
 * while the distances were usable; crossings were lost. So only hardware failures are dropped, everything
 * else keeps its distance as in 1.6.0 and is counted as flagged.
 */
inline ReadingKind classify_range_status(uint8_t status) {
  switch (status) {
    case 0:  // RangeValid
    case 6:  // RangeValidNoWrapCheck: first range after StartRanging, which Roode calls for every read
      return ReadingKind::Valid;
    case 5:  // HardwareFail
      return ReadingKind::Invalid;
    default:  // 1 SigmaFail, 2 SignalFail, 3 MinRangeFail, 4 PhaseOutOfLimit, 7 WrapTargetFail, undocumented
      return ReadingKind::Flagged;
  }
}

/**
 * Sample window of one zone. Before, a failed read simply kept the old samples, so a zone could stay
 * "occupied" on stale values. Now:
 *  - Valid/Flagged: the distance is added.
 *  - NoTarget: a far value is added, so the zone reads as empty.
 *  - Invalid: nothing is added (the previous state holds); after max_invalid_in_row invalid reads in a row
 *    the window is cleared, so the zone cannot stay occupied on stale values.
 */
class ZoneSamples {
 public:
  explicit ZoneSamples(uint8_t max_samples = 2, uint8_t max_invalid_in_row = 3)
      : max_samples_(max_samples ? max_samples : 1), max_invalid_in_row_(max_invalid_in_row) {}

  void set_max_samples(uint8_t max) { max_samples_ = max ? max : 1; trim_(); }

  void add(ReadingKind kind, uint16_t distance) {
    switch (kind) {
      case ReadingKind::Valid:
      case ReadingKind::Flagged:
        invalid_in_row_ = 0;
        push_(distance);
        break;
      case ReadingKind::NoTarget:
        invalid_in_row_ = 0;
        push_(FAR_DISTANCE);
        break;
      case ReadingKind::Invalid:
        if (++invalid_in_row_ >= max_invalid_in_row_) {
          samples_.clear();
          push_(FAR_DISTANCE);
          invalid_in_row_ = 0;
        }
        break;
    }
  }

  /** Smallest distance in the window, FAR_DISTANCE when empty. */
  uint16_t min_distance() const {
    if (samples_.empty())
      return FAR_DISTANCE;
    return *std::min_element(samples_.begin(), samples_.end());
  }

  bool occupied(uint16_t min, uint16_t max) const {
    uint16_t d = min_distance();
    return d < max && d > min;
  }

 protected:
  void push_(uint16_t d) {
    samples_.insert(samples_.begin(), d);
    trim_();
  }
  void trim_() {
    while (samples_.size() > max_samples_)
      samples_.pop_back();
  }
  std::vector<uint16_t> samples_;
  uint8_t max_samples_;
  uint8_t max_invalid_in_row_;
  uint8_t invalid_in_row_{0};
};

enum class Crossing : uint8_t {
  None,       // no event finished
  Entry,      // counted +1
  Exit,       // counted -1
  Invalid,    // full sequence, but neither entry nor exit (e.g. turned back)
  Discarded,  // too short to be a crossing (e.g. only one zone, or the door edge)
  Door,       // entry/exit sequence rejected by the door filter (not counted)
  Stalled,    // entry/exit sequence with a timeout (someone stood still), rejected by reject_timed_out
};

/** Why the door filter rejected a crossing (bit flags). */
enum DoorReason : uint8_t {
  DOOR_REASON_NONE = 0,
  DOOR_REASON_SHORT = 1,      // shorter than door_filter.min_duration
  DOOR_REASON_BELOW_MIN = 2,  // a reading at or below min (the door edge) in the event
};

/** Why a crossing counted although the plain rules would not have counted it (1.12.0). */
enum class Rescue : uint8_t {
  None,
  PushedEntry,   // Invalid 1,...,2,3,1 right after the door edge: entering while pushing the door open
  LongBelowMin,  // reading below min, but the crossing lasted at least below_min_max_duration
};

inline const char *rescue_name(Rescue r) {
  switch (r) {
    case Rescue::PushedEntry:
      return "pushed_entry";
    case Rescue::LongBelowMin:
      return "long_below_min";
    default:
      return "none";
  }
}

inline const char *crossing_name(Crossing c) {
  switch (c) {
    case Crossing::Entry:
      return "Entry";
    case Crossing::Exit:
      return "Exit";
    case Crossing::Invalid:
      return "Invalid";
    case Crossing::Discarded:
      return "Discarded";
    case Crossing::Door:
      return "Door";
    case Crossing::Stalled:
      return "Stalled";
    default:
      return "None";
  }
}

/** One reading as seen by the tracker. */
struct ZoneReading {
  ReadingKind kind{ReadingKind::Valid};
  uint16_t distance{FAR_DISTANCE};  // only meaningful for Valid/Flagged
  bool occupied{false};             // zone state after this reading
  uint16_t min{0};                  // current thresholds of the zone, for the below-min count
};

struct ZoneDiag {
  uint16_t reads{0};
  uint16_t valid{0};
  uint16_t no_target{0};
  uint16_t invalid{0};
  uint16_t flagged{0};
  uint16_t below_min{0};
  uint16_t min_distance{FAR_DISTANCE};      // smallest usable distance during the event
  uint16_t pre_min_distance{FAR_DISTANCE};  // smallest usable distance shortly before the event
};

struct EventDiag {
  static const uint8_t MAX_SEQ = 12;
  uint32_t start_ms{0};
  uint32_t end_ms{0};
  uint8_t seq[MAX_SEQ]{};
  uint8_t seq_len{0};
  bool seq_overflow{false};
  bool timed_out{false};
  uint8_t door_reason{DOOR_REASON_NONE};
  Rescue rescue{Rescue::None};
  Crossing result{Crossing::None};
  ZoneDiag zone[2];
};

struct TrackResult {
  Crossing crossing{Crossing::None};  // set when an event finished
  bool timeout{false};                // the timeout was reached during this update (once per event)
  bool event_finished{false};         // last_event() holds the finished event
  bool status_changed{false};         // a zone changed between empty and occupied
  uint8_t all_zones_status{0};        // bit 1: left zone, bit 2: right zone (only valid if status_changed)
};

/**
 * Path tracking as in Roode 1.5/1.6, plus:
 *  - the timeout only reports (TrackResult::timeout) and never resets the running sequence,
 *  - per-event diagnostics (EventDiag).
 * Zone ids: 0 = entry zone, 1 = exit zone. The "left" zone is the entry zone unless inverted.
 */
class PathTracker {
 public:
  static const uint32_t PRE_WINDOW_MS = 1500;

  void set_timeout(uint32_t ms) { timeout_ms_ = ms; }
  uint32_t get_timeout() const { return timeout_ms_; }
  void set_invert(bool invert) { invert_ = invert; }
  /**
   * Door filter: an entry/exit sequence only counts if it lasted at least min_duration_ms and, with
   * reject_below_min, no reading in the event was at or below the zone's min threshold.
   * Measured at the door (2026-12-12): the swinging leaf runs through both zones in 167-206 ms and the edge
   * reads 80-100 mm; people took 333-976 ms and never read below min. Both off by default.
   */
  void set_door_filter(uint32_t min_duration_ms, bool reject_below_min) {
    door_min_duration_ms_ = min_duration_ms;
    door_reject_below_min_ = reject_below_min;
  }
  uint32_t get_door_min_duration() const { return door_min_duration_ms_; }
  bool get_door_reject_below_min() const { return door_reject_below_min_; }
  /**
   * below_min_max_duration (1.12.0): with reject_below_min, a reading at or below min only rejects crossings
   * shorter than this; longer ones count (Rescue::LongBelowMin). 0 = always reject (as before).
   * Seen at the door (2026-12-12 to 12-23): door swings alone with a reading below min took 130-283 ms, once
   * 440 ms (calibration) and 302/572 ms (handling the door during a rebuild); people pulling the door shut while
   * walking out took 1533 and 3374 ms and were lost.
   */
  void set_below_min_max_duration(uint32_t ms) { below_min_max_duration_ms_ = ms; }
  uint32_t get_below_min_max_duration() const { return below_min_max_duration_ms_; }
  /**
   * rescue_pushed_entry (1.12.0): an Invalid sequence that starts in the zone an entry ends in and ends with the
   * entry tail 2,3,1 counts as an entry (Rescue::PushedEntry) if, right before the event, both zones read at or
   * below min (the door edge passed under the sensor, see ZoneDiag::pre_min_distance). The door filter and
   * reject_timed_out still apply. Seen at an inward-opening door (2026-12-14, 12-20, 12-23): someone pushing the
   * door open walks in right behind it; the swinging door shows up in the inner zone first, so the sequence reads
   * 1,3,2,3,1,0 and was dropped as Invalid. All three started at most 0.6 s after the door contact opened, with
   * pre 57-67 mm in both zones; people leaving reached the sensor 1.3-3.6 s after the door swing (pre far).
   * Off by default.
   */
  void set_rescue_pushed_entry(bool rescue) { rescue_pushed_entry_ = rescue; }
  bool get_rescue_pushed_entry() const { return rescue_pushed_entry_; }
  /**
   * reject_timed_out: an entry/exit sequence during which the timeout was reached (no zone change for longer
   * than the timeout, i.e. someone stood still) is not counted but reported as Stalled.
   * Seen at the door (2026-12-16 to 12-18): all 5 entry/exit sequences with a timeout were false (people standing
   * in the hall with the door closed, someone taking a delivery at the open door); every real crossing changed
   * zones at least every 3 s, including a 4.7 s exit with back and forth. Costs: a real crossing with a pause
   * longer than the timeout is not counted either. Off by default; needs a timeout > 0.
   */
  void set_reject_timed_out(bool reject) { reject_timed_out_ = reject; }
  bool get_reject_timed_out() const { return reject_timed_out_; }

  /** True while a sequence is running (at least one zone was occupied since the last reset). */
  bool in_event() const { return filling_ > 1; }
  bool anyone() const { return left_prev_ || right_prev_; }
  const EventDiag &last_event() const { return last_; }

  TrackResult update(uint8_t zone_id, const ZoneReading &r, uint32_t now) {
    TrackResult res;
    const uint8_t z = zone_id ? 1 : 0;

    remember_pre_(z, r, now);
    zone_min_[z] = r.min;

    // Timeout: report once, keep the sequence (resetting here miscounted people who stood still).
    if (filling_ > 1 && timeout_ms_ > 0 && !timeout_reported_ && (now - last_change_) > timeout_ms_) {
      timeout_reported_ = true;
      cur_.timed_out = true;
      res.timeout = true;
    }

    const bool left = (z == (invert_ ? 1 : 0));
    const int current = r.occupied ? 1 : 0;
    int all = 0;
    bool event = false;
    if (left) {
      if (current != left_prev_) {
        event = true;
        if (current)
          all += 1;
        if (right_prev_)
          all += 2;
        left_prev_ = current;
      }
    } else {
      if (current != right_prev_) {
        event = true;
        if (current)
          all += 2;
        if (left_prev_)
          all += 1;
        right_prev_ = current;
      }
    }

    if (event && filling_ == 1) {
      start_event_(now);
    }
    if (filling_ > 1 || event) {
      count_(cur_.zone[z], r);
    }

    if (event) {
      res.status_changed = true;
      res.all_zones_status = all;
      last_change_ = now;
      timeout_reported_ = false;
      push_seq_(all);
      if (filling_ < 4)
        filling_++;

      if (!left_prev_ && !right_prev_) {
        Crossing c = Crossing::Discarded;
        if (filling_ == 4) {
          if (path_[1] == 1 && path_[2] == 3 && path_[3] == 2)
            c = Crossing::Exit;
          else if (path_[1] == 2 && path_[2] == 3 && path_[3] == 1)
            c = Crossing::Entry;
          else
            c = Crossing::Invalid;
        }
        if (c == Crossing::Invalid && rescue_pushed_entry_ && pushed_entry_()) {
          c = Crossing::Entry;
          cur_.rescue = Rescue::PushedEntry;
        }
        if (c == Crossing::Entry || c == Crossing::Exit) {
          const uint32_t duration = now - cur_.start_ms;
          uint8_t reason = DOOR_REASON_NONE;
          if (door_min_duration_ms_ > 0 && duration < door_min_duration_ms_)
            reason |= DOOR_REASON_SHORT;
          if (door_reject_below_min_ && (cur_.zone[0].below_min > 0 || cur_.zone[1].below_min > 0)) {
            if (below_min_max_duration_ms_ == 0 || duration < below_min_max_duration_ms_)
              reason |= DOOR_REASON_BELOW_MIN;
            else if (cur_.rescue == Rescue::None)
              cur_.rescue = Rescue::LongBelowMin;
          }
          if (reason != DOOR_REASON_NONE) {
            cur_.door_reason = reason;
            c = Crossing::Door;
          } else if (reject_timed_out_ && cur_.timed_out) {
            c = Crossing::Stalled;
          }
          if (c != Crossing::Entry && c != Crossing::Exit)
            cur_.rescue = Rescue::None;  // only a counted crossing is a rescue
        }
        cur_.result = c;
        cur_.end_ms = now;
        last_ = cur_;
        res.crossing = c;
        res.event_finished = true;
        reset_();
      } else {
        path_[filling_ - 1] = all;
        tail_[0] = tail_[1];
        tail_[1] = tail_[2];
        tail_[2] = all;
      }
    }
    return res;
  }

  /** Human readable, one line, < 256 chars (Home Assistant state limit). */
  static size_t format(const EventDiag &e, char *buf, size_t len) {
    int n = snprintf(buf, len, "%s %lums seq=", crossing_name(e.result), (unsigned long) (e.end_ms - e.start_ms));
    for (uint8_t i = 0; i < e.seq_len && n > 0 && (size_t) n < len; i++)
      n += snprintf(buf + n, len - n, i ? ",%u" : "%u", e.seq[i]);
    if (e.seq_overflow && n > 0 && (size_t) n < len)
      n += snprintf(buf + n, len - n, ",…");
    if (e.timed_out && n > 0 && (size_t) n < len)
      n += snprintf(buf + n, len - n, " timeout");
    if (e.door_reason && n > 0 && (size_t) n < len)
      n += snprintf(buf + n, len - n, " reason=%s%s%s", (e.door_reason & DOOR_REASON_SHORT) ? "short" : "",
                    (e.door_reason & DOOR_REASON_SHORT) && (e.door_reason & DOOR_REASON_BELOW_MIN) ? "," : "",
                    (e.door_reason & DOOR_REASON_BELOW_MIN) ? "below_min" : "");
    if (e.rescue != Rescue::None && n > 0 && (size_t) n < len)
      n += snprintf(buf + n, len - n, " rescued=%s", rescue_name(e.rescue));
    for (uint8_t z = 0; z < 2 && n > 0 && (size_t) n < len; z++) {
      const ZoneDiag &d = e.zone[z];
      n += snprintf(buf + n, len - n, " | z%u min=", z);
      n += fmt_dist_(buf + n, len - n, d.min_distance);
      n += snprintf(buf + n, len - n, " pre=");
      n += fmt_dist_(buf + n, len - n, d.pre_min_distance);
      n += snprintf(buf + n, len - n, " n=%u lo=%u nt=%u err=%u", d.reads, d.below_min, d.no_target, d.invalid);
      if (d.flagged)
        n += snprintf(buf + n, len - n, " flag=%u", d.flagged);
    }
    return n < 0 ? 0 : ((size_t) n >= len ? len - 1 : (size_t) n);
  }

 protected:
  struct Pre {
    uint32_t ms;
    uint16_t d;
  };
  static const uint8_t PRE_SIZE = 8;

  static int fmt_dist_(char *buf, size_t len, uint16_t d) {
    if (len == 0)
      return 0;
    return d == FAR_DISTANCE ? snprintf(buf, len, "-") : snprintf(buf, len, "%u", d);
  }

  void remember_pre_(uint8_t z, const ZoneReading &r, uint32_t now) {
    if (r.kind != ReadingKind::Valid && r.kind != ReadingKind::Flagged)
      return;
    pre_[z][pre_pos_[z]] = {now, r.distance};
    pre_pos_[z] = (pre_pos_[z] + 1) % PRE_SIZE;
    if (pre_count_[z] < PRE_SIZE)
      pre_count_[z]++;
  }

  void start_event_(uint32_t now) {
    cur_ = EventDiag{};
    cur_.start_ms = now;
    for (uint8_t z = 0; z < 2; z++) {
      for (uint8_t i = 0; i < pre_count_[z]; i++) {
        const Pre &p = pre_[z][i];
        if (now - p.ms <= PRE_WINDOW_MS && p.d < cur_.zone[z].pre_min_distance)
          cur_.zone[z].pre_min_distance = p.d;
      }
    }
  }

  static void count_(ZoneDiag &d, const ZoneReading &r) {
    d.reads++;
    switch (r.kind) {
      case ReadingKind::Valid:
        d.valid++;
        break;
      case ReadingKind::NoTarget:
        d.no_target++;
        break;
      case ReadingKind::Invalid:
        d.invalid++;
        break;
      case ReadingKind::Flagged:
        d.flagged++;
        break;
    }
    if (r.kind == ReadingKind::Valid || r.kind == ReadingKind::Flagged) {
      if (r.distance < d.min_distance)
        d.min_distance = r.distance;
      if (r.distance <= r.min)
        d.below_min++;
    }
  }

  /**
   * Invalid sequence 1,...,2,3,1 (starts in the zone an entry ends in, ends with the entry tail) with the door
   * edge right before the event in both zones. path_[1] is the first state, tail_ the last three states.
   */
  bool pushed_entry_() const {
    if (path_[1] != 1 || tail_[0] != 2 || tail_[1] != 3 || tail_[2] != 1)
      return false;
    for (uint8_t z = 0; z < 2; z++) {
      const uint16_t pre = cur_.zone[z].pre_min_distance;
      if (pre == FAR_DISTANCE || pre > zone_min_[z])
        return false;
    }
    return true;
  }

  void push_seq_(int all) {
    if (cur_.seq_len < EventDiag::MAX_SEQ)
      cur_.seq[cur_.seq_len++] = (uint8_t) all;
    else
      cur_.seq_overflow = true;
  }

  void reset_() {
    path_[0] = path_[1] = path_[2] = path_[3] = 0;
    tail_[0] = tail_[1] = tail_[2] = 0;
    filling_ = 1;
    left_prev_ = 0;
    right_prev_ = 0;
    timeout_reported_ = false;
  }

  bool invert_{false};
  uint32_t timeout_ms_{3000};
  uint32_t door_min_duration_ms_{0};
  bool door_reject_below_min_{false};
  bool reject_timed_out_{false};
  uint32_t below_min_max_duration_ms_{0};
  bool rescue_pushed_entry_{false};
  uint16_t zone_min_[2]{0, 0};
  int path_[4]{0, 0, 0, 0};
  int tail_[3]{0, 0, 0};  // last three non-empty zone states of the running sequence
  int filling_{1};
  int left_prev_{0};
  int right_prev_{0};
  uint32_t last_change_{0};
  bool timeout_reported_{false};
  EventDiag cur_{};
  EventDiag last_{};
  Pre pre_[2][PRE_SIZE]{};
  uint8_t pre_pos_[2]{0, 0};
  uint8_t pre_count_[2]{0, 0};
};

}  // namespace roode
}  // namespace esphome
