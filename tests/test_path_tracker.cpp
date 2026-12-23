// Host tests for the counting logic (components/roode/path_tracker.h).
// Build and run: make -C tests
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "../components/roode/path_tracker.h"

using namespace esphome::roode;

static int failures = 0;
static int checks = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    checks++;                                                           \
    if (!(cond)) {                                                      \
      failures++;                                                       \
      std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                                   \
  } while (0)

// ---------------------------------------------------------------------------------------------
// Simulator: like Roode::loop(), the sensor reads zone 0 and zone 1 alternately.
// A scenario returns, per zone and time, what the sensor measures.
// ---------------------------------------------------------------------------------------------
struct Measure {
  ReadingKind kind;
  uint16_t distance;
};
static Measure floor_(uint16_t d = 2300) { return {ReadingKind::Valid, d}; }
static Measure at(uint16_t d) { return {ReadingKind::Valid, d}; }

using Scenario = std::function<Measure(int zone, uint32_t t)>;

struct Outcome {
  int entries = 0;
  int exits = 0;
  int invalid = 0;
  int discarded = 0;
  int timeouts = 0;
  int count = 0;  // entries - exits
  EventDiag last{};
  std::string last_text;
};

static Outcome run(const Scenario &s, uint32_t duration_ms, uint32_t timeout_ms = 3000, uint8_t sampling = 2,
                   uint32_t read_ms = 55, bool invert = false) {
  const uint16_t MIN = 250, MAX = 750;
  PathTracker tr;
  tr.set_timeout(timeout_ms);
  tr.set_invert(invert);
  ZoneSamples zs[2] = {ZoneSamples(sampling), ZoneSamples(sampling)};
  Outcome o;
  int zone = 0;
  for (uint32_t t = 1000; t < 1000 + duration_ms; t += read_ms) {
    Measure m = s(zone, t - 1000);
    zs[zone].add(m.kind, m.distance);
    ZoneReading r;
    r.kind = m.kind;
    r.distance = m.distance;
    r.occupied = zs[zone].occupied(MIN, MAX);
    r.min = MIN;
    TrackResult res = tr.update(zone, r, t);
    if (res.timeout)
      o.timeouts++;
    if (res.event_finished) {
      switch (res.crossing) {
        case Crossing::Entry:
          o.entries++;
          o.count++;
          break;
        case Crossing::Exit:
          o.exits++;
          o.count--;
          break;
        case Crossing::Invalid:
          o.invalid++;
          break;
        case Crossing::Discarded:
          o.discarded++;
          break;
        default:
          break;
      }
      o.last = tr.last_event();
      char buf[256];
      PathTracker::format(o.last, buf, sizeof(buf));
      o.last_text = buf;
    }
    zone ^= 1;
  }
  return o;
}

// Head of a 1.80 m person under a sensor at 2.28 m: about 480 mm.
static const uint16_t HEAD = 480;

// A person is in zone `z` between `from` and `to` (ms).
static bool in(uint32_t t, uint32_t from, uint32_t to) { return t >= from && t < to; }

static void test_entry_and_exit() {
  std::puts("entry / exit, different speeds");
  for (uint32_t step : {150u, 300u, 600u}) {  // fast .. slow walking
    // Entry: outside zone (1) first, then inside zone (0)
    Outcome e = run([&](int z, uint32_t t) {
      if (z == 1 && in(t, 0, 2 * step)) return at(HEAD);
      if (z == 0 && in(t, step, 3 * step)) return at(HEAD);
      return floor_();
    }, 4 * step + 1000);
    CHECK(e.entries == 1 && e.exits == 0 && e.count == 1);

    Outcome x = run([&](int z, uint32_t t) {
      if (z == 0 && in(t, 0, 2 * step)) return at(HEAD);
      if (z == 1 && in(t, step, 3 * step)) return at(HEAD);
      return floor_();
    }, 4 * step + 1000);
    CHECK(x.exits == 1 && x.entries == 0 && x.count == -1);
  }
}

static void test_inverted() {
  std::puts("invert swaps entry and exit");
  Outcome e = run([](int z, uint32_t t) {
    if (z == 1 && in(t, 0, 600)) return at(HEAD);
    if (z == 0 && in(t, 300, 900)) return at(HEAD);
    return floor_();
  }, 2000, 3000, 2, 55, true);
  CHECK(e.exits == 1 && e.entries == 0);
}

static void test_turn_back() {
  std::puts("turning back without pause: no count");
  Outcome o = run([](int z, uint32_t t) {
    if (z == 1 && in(t, 0, 900)) return at(HEAD);
    if (z == 0 && in(t, 300, 600)) return at(HEAD);
    return floor_();
  }, 2500);
  CHECK(o.count == 0 && o.entries == 0 && o.exits == 0);
  CHECK(o.invalid + o.discarded == 1);

  std::puts("turning back after standing 5-10 s: no count (old timeout counted here)");
  for (uint32_t stand : {5000u, 10000u}) {
    Outcome s = run([&](int z, uint32_t t) {
      if (z == 1 && in(t, 0, stand + 600)) return at(HEAD);
      if (z == 0 && in(t, 300, stand + 300)) return at(HEAD);
      return floor_();
    }, stand + 2000);
    CHECK(s.count == 0);
    CHECK(s.timeouts == 1);  // reported once, sequence kept
    CHECK(s.last.timed_out);
  }
}

static void test_pause_while_crossing() {
  std::puts("crossing with 5-10 s pause: counted (old timeout lost it)");
  for (uint32_t pause : {5000u, 10000u}) {
    // stands in both zones
    Outcome both = run([&](int z, uint32_t t) {
      if (z == 1 && in(t, 0, pause + 300)) return at(HEAD);
      if (z == 0 && in(t, 300, pause + 900)) return at(HEAD);
      return floor_();
    }, pause + 2500);
    CHECK(both.entries == 1 && both.count == 1);
    CHECK(both.timeouts == 1);

    // stands in the outer zone only, then walks through
    Outcome outer = run([&](int z, uint32_t t) {
      if (z == 1 && in(t, 0, pause + 600)) return at(HEAD);
      if (z == 0 && in(t, pause + 300, pause + 900)) return at(HEAD);
      return floor_();
    }, pause + 2500);
    CHECK(outer.entries == 1 && outer.count == 1);
  }
}

static void test_timeout_zero_and_reporting() {
  std::puts("timeout 0: never reports");
  Outcome o = run([](int z, uint32_t t) {
    if (z == 1 && in(t, 0, 8000)) return at(HEAD);
    if (z == 0 && in(t, 300, 8600)) return at(HEAD);
    return floor_();
  }, 10000, 0);
  CHECK(o.timeouts == 0 && o.entries == 1);
}

static void test_door_edge() {
  std::puts("door edge: below min or one zone only, no count");
  // Opening: the top edge passes zone 0 at ~96 mm (below min), zone 1 sees the leaf briefly at 1383 mm
  Outcome open = run([](int z, uint32_t t) {
    if (z == 0 && in(t, 0, 200)) return at(96);
    if (z == 1 && in(t, 0, 200)) return at(1383);
    return floor_();
  }, 1500);
  CHECK(open.count == 0 && open.entries == 0 && open.exits == 0);

  // Closing: the leaf is briefly in the window of zone 0 only
  Outcome close = run([](int z, uint32_t t) {
    if (z == 0 && in(t, 0, 150)) return at(600);
    return floor_();
  }, 1500);
  CHECK(close.count == 0 && close.discarded == 1);
  CHECK(close.last.result == Crossing::Discarded);
}

static void test_covered_zone() {
  std::puts("zone covered by the door (below min) during a crossing: documented limitation");
  // Person walks in while the door top edge (60 mm) covers zone 0. The reading is below min, so zone 0 never
  // counts as occupied: the crossing is lost (Befund 3, step 4 of the project).
  Outcome o = run([](int z, uint32_t t) {
    if (z == 1 && in(t, 0, 600)) return at(HEAD);
    if (z == 0 && in(t, 0, 1200)) return at(60);  // the sensor returns the nearest target: the door edge
    return floor_();
  }, 2500);
  CHECK(o.entries == 0);
  CHECK(o.last.zone[0].below_min > 0);  // the diagnostics show why
}

static void test_invalid_readings() {
  std::puts("invalid readings");
  // classify
  CHECK(classify_range_status(0) == ReadingKind::Valid);
  CHECK(classify_range_status(6) == ReadingKind::Valid);
  CHECK(classify_range_status(5) == ReadingKind::Invalid);  // hardware fail only
  for (uint8_t st : {1, 2, 3, 4, 7})  // distance used as in 1.6.0, counted as flagged
    CHECK(classify_range_status(st) == ReadingKind::Flagged);
  CHECK(classify_range_status(9) == ReadingKind::Flagged);
  CHECK(classify_range_status(255) == ReadingKind::Flagged);

  // A zone must not stay occupied on stale values
  ZoneSamples zs(2, 3);
  zs.add(ReadingKind::Valid, HEAD);
  CHECK(zs.occupied(250, 750));
  zs.add(ReadingKind::Invalid, 0);
  zs.add(ReadingKind::Invalid, 0);
  CHECK(zs.occupied(250, 750));  // short dropouts hold the state
  zs.add(ReadingKind::Invalid, 0);
  CHECK(!zs.occupied(250, 750));  // the third in a row clears it

  // No target clears at once (the garbage distance of such a reading is not used)
  ZoneSamples nt(1, 3);
  nt.add(ReadingKind::Valid, HEAD);
  nt.add(ReadingKind::NoTarget, 500);
  CHECK(!nt.occupied(250, 750));

  // Single failed reads during a crossing do not lose it
  Outcome o = run([](int z, uint32_t t) {
    if (t == 330 || t == 440) return Measure{ReadingKind::Invalid, 0};
    if (z == 1 && in(t, 0, 600)) return at(HEAD);
    if (z == 0 && in(t, 300, 900)) return at(HEAD);
    return floor_();
  }, 2000);
  CHECK(o.entries == 1);

  // A hardware-fail value inside the window is not taken as a person
  Outcome g = run([](int z, uint32_t t) {
    if (z == 0 && in(t, 0, 2000)) return Measure{ReadingKind::Invalid, 500};
    return floor_();
  }, 3000);
  CHECK(g.count == 0 && g.entries == 0 && g.exits == 0);

  // 2026-12-12 00:48, device with 1.6.2: zone 0 reported SignalFail (2) for nearly every reading, floor and
  // person alike, and 1.6.2 lost both crossings. Flagged readings must keep their distance.
  Outcome sf = run([](int z, uint32_t t) {
    if (z == 0 && in(t, 0, 600)) return Measure{ReadingKind::Flagged, HEAD};  // going out: inner zone first
    if (z == 1 && in(t, 300, 900)) return at(HEAD);
    if (z == 0) return Measure{ReadingKind::Flagged, 2340};  // noisy floor, status 2
    return floor_();
  }, 2000);
  CHECK(sf.exits == 1 && sf.count == -1);
  CHECK(sf.last.zone[0].flagged > 0);

  // Idle floor reported as "no target": empty, no events
  Outcome n = run([](int, uint32_t) { return Measure{ReadingKind::NoTarget, 0}; }, 3000);
  CHECK(n.entries + n.exits + n.invalid + n.discarded == 0);
}

static void test_two_people() {
  std::puts("two people in quick succession: +2");
  Outcome o = run([](int z, uint32_t t) {
    for (uint32_t s : {0u, 1300u}) {
      if (z == 1 && in(t, s, s + 600)) return at(HEAD);
      if (z == 0 && in(t, s + 300, s + 900)) return at(HEAD);
    }
    return floor_();
  }, 3500);
  CHECK(o.entries == 2 && o.count == 2);
}

static void test_missed_exit_from_log() {
  std::puts("2026-12-11 23:53:08: missed exit (only zone 1, ~0.1 s) -> discarded with diagnostics");
  Outcome o = run([](int z, uint32_t t) {
    if (z == 0 && in(t, 0, 400)) return at(1935);  // zone 0 sees something, but outside the window
    if (z == 1 && in(t, 300, 420)) return at(HEAD);
    return floor_();
  }, 1500);
  CHECK(o.exits == 0 && o.discarded == 1);
  CHECK(o.last.zone[0].min_distance == 1935 || o.last.zone[0].pre_min_distance == 1935);
  std::printf("    diag: %s\n", o.last_text.c_str());
}

static void test_format() {
  std::puts("diagnostics text");
  Outcome o = run([](int z, uint32_t t) {
    if (z == 1 && in(t, 0, 600)) return at(HEAD);
    if (z == 0 && in(t, 300, 900)) return at(450);
    return floor_();
  }, 2000);
  std::printf("    diag: %s\n", o.last_text.c_str());
  CHECK(o.last_text.rfind("Entry ", 0) == 0);
  CHECK(o.last_text.find("seq=2,3,1,0") != std::string::npos);
  CHECK(o.last_text.find("z0 min=450") != std::string::npos);
  CHECK(o.last_text.find("z1 min=480") != std::string::npos);
  CHECK(o.last_text.size() < 255);

  // Worst case length stays below the Home Assistant limit
  EventDiag e{};
  e.result = Crossing::Discarded;
  e.end_ms = 4000000000u;
  e.seq_len = EventDiag::MAX_SEQ;
  e.seq_overflow = true;
  e.timed_out = true;
  e.door_reason = DOOR_REASON_SHORT | DOOR_REASON_BELOW_MIN;
  for (auto &z : e.zone)
    z = ZoneDiag{65535, 65535, 65535, 65535, 65535, 65535, 65534, 65534};
  char buf[256];
  size_t n = PathTracker::format(e, buf, sizeof(buf));
  std::printf("    worst case %zu chars\n", n);
  CHECK(n < 255);
}


// ---------------------------------------------------------------------------------------------
// Differential test: the old Roode::path_tracking() (1.6.0, without timeout), copied literally,
// must count exactly like PathTracker for any occupancy sequence.
// ---------------------------------------------------------------------------------------------
struct Legacy {
  int path_track_[4] = {0, 0, 0, 0};
  int path_track_filling_size_ = 1;
  int left_previous_status_ = 0;
  int right_previous_status_ = 0;
  bool invert_direction_ = false;
  // returns +1 entry, -1 exit, 0 nothing
  int step(int zone_id, bool someone) {
    int CurrentZoneStatus = someone ? 1 : 0;
    int AllZonesCurrentStatus = 0;
    int AnEventHasOccured = 0;
    int result = 0;
    if (zone_id == (invert_direction_ ? 1 : 0)) {
      if (CurrentZoneStatus != left_previous_status_) {
        AnEventHasOccured = 1;
        if (CurrentZoneStatus == 1) AllZonesCurrentStatus += 1;
        if (right_previous_status_ == 1) AllZonesCurrentStatus += 2;
        left_previous_status_ = CurrentZoneStatus;
      }
    } else {
      if (CurrentZoneStatus != right_previous_status_) {
        AnEventHasOccured = 1;
        if (CurrentZoneStatus == 1) AllZonesCurrentStatus += 2;
        if (left_previous_status_ == 1) AllZonesCurrentStatus += 1;
        right_previous_status_ = CurrentZoneStatus;
      }
    }
    if (AnEventHasOccured) {
      if (path_track_filling_size_ < 4) path_track_filling_size_++;
      if ((left_previous_status_ == 0) && (right_previous_status_ == 0)) {
        if (path_track_filling_size_ == 4) {
          if ((path_track_[1] == 1) && (path_track_[2] == 3) && (path_track_[3] == 2)) result = -1;
          else if ((path_track_[1] == 2) && (path_track_[2] == 3) && (path_track_[3] == 1)) result = 1;
        }
        path_track_[0] = path_track_[1] = path_track_[2] = path_track_[3] = 0;
        path_track_filling_size_ = 1;
        left_previous_status_ = right_previous_status_ = 0;
      } else {
        path_track_[path_track_filling_size_ - 1] = AllZonesCurrentStatus;
      }
    }
    return result;
  }
};

static void test_differential() {
  std::puts("differential: same counts as the 1.6.0 algorithm (timeout off), 2000 random runs");
  std::mt19937 rng(42);
  int mismatches = 0, counted = 0;
  for (int run_i = 0; run_i < 2000; run_i++) {
    bool invert = run_i % 2;
    Legacy old;
    old.invert_direction_ = invert;
    PathTracker tr;
    tr.set_timeout(0);
    tr.set_invert(invert);
    bool occ[2] = {false, false};
    int zone = 0;
    for (int i = 0; i < 400; i++) {
      if (rng() % 4 == 0) occ[zone] = !occ[zone];
      int a = old.step(zone, occ[zone]);
      ZoneReading r;
      r.occupied = occ[zone];
      TrackResult res = tr.update(zone, r, 1000 + i * 55);
      int b = res.crossing == Crossing::Entry ? 1 : res.crossing == Crossing::Exit ? -1 : 0;
      if (a != b) mismatches++;
      if (a) counted++;
      zone ^= 1;
    }
  }
  std::printf("    %d counted crossings compared, %d mismatches\n", counted, mismatches);
  CHECK(counted > 100);
  CHECK(mismatches == 0);
}

static void test_calibration_helpers() {
  std::puts("calibration: no division by zero, status histogram");
  CHECK(percent_of(250, 0) == 0);  // idle 0 must not crash (1.6.1 boot crash suspect)
  CHECK(percent_of(250, 2288) == 10);
  CHECK(percent_of(750, 2288) == 32);
  RangeStatusHistogram h;
  char buf[96];
  h.format(buf, sizeof(buf));
  CHECK(std::string(buf).empty());
  for (int i = 0; i < 18; i++) h.add(0);
  h.add(6);
  h.add(6);
  h.add(255);
  h.format(buf, sizeof(buf));
  std::printf("    hist: %s\n", buf);
  CHECK(std::string(buf) == "0:18 6:2 other:1");
  CHECK(h.total() == 21);
}


// ---------------------------------------------------------------------------------------------
// Door filter, replayed from the device log of 2026-12-12 01:19-01:21 (max 1000 mm, sampling 2,
// zones read alternately every ~55 ms). Each step: {zone, distance}; every reading is 55 ms after the last.
// ---------------------------------------------------------------------------------------------
struct Step {
  int zone;
  uint16_t d;
};

static Outcome replay(const std::vector<Step> &steps, uint32_t door_min_ms, bool door_below_min,
                      uint16_t max = 1000, bool reject_timed_out = false, uint32_t below_min_max_ms = 0,
                      bool rescue_pushed_entry = false) {
  const uint16_t MIN = 250;
  PathTracker tr;
  tr.set_timeout(3000);
  tr.set_door_filter(door_min_ms, door_below_min);
  tr.set_reject_timed_out(reject_timed_out);
  tr.set_below_min_max_duration(below_min_max_ms);
  tr.set_rescue_pushed_entry(rescue_pushed_entry);
  ZoneSamples zs[2] = {ZoneSamples(2), ZoneSamples(2)};
  Outcome o;
  uint32_t t = 1000;
  auto feed = [&](int zone, uint16_t d) {
    zs[zone].add(ReadingKind::Valid, d);
    ZoneReading r;
    r.kind = ReadingKind::Valid;
    r.distance = d;
    r.occupied = zs[zone].occupied(MIN, max);
    r.min = MIN;
    TrackResult res = tr.update(zone, r, t);
    t += 55;
    if (res.event_finished) {
      if (res.crossing == Crossing::Entry) { o.entries++; o.count++; }
      if (res.crossing == Crossing::Exit) { o.exits++; o.count--; }
      if (res.crossing == Crossing::Door) o.invalid++;  // reuse: door rejections
      o.last = tr.last_event();
      char buf[256];
      PathTracker::format(o.last, buf, sizeof(buf));
      o.last_text = buf;
    }
  };
  for (int i = 0; i < 4; i++) feed(i % 2, 2300);  // idle floor
  for (const Step &st : steps) feed(st.zone, st.d);
  for (int i = 0; i < 6; i++) feed(i % 2, 2300);  // idle floor
  return o;
}

static void test_door_filter() {
  std::puts("door filter (replayed from the device log)");
  // 01:19:56 "Exit 199ms seq=1,3,2,0 | z0 min=95 pre=655 | z1 min=94": the leaf swings inward through zone 0,
  // then zone 1, the top edge passes both zones at ~95 mm.
  const std::vector<Step> door_swing = {{0, 655}, {1, 600}, {0, 95}, {1, 94}};
  Outcome off = replay(door_swing, 0, false);
  CHECK(off.exits == 1);  // without the filter the door counts (what happened on the device)
  Outcome on = replay(door_swing, 300, true);
  CHECK(on.count == 0 && on.exits == 0 && on.invalid == 1);
  CHECK(on.last.result == Crossing::Door);
  CHECK(on.last.door_reason == (DOOR_REASON_SHORT | DOOR_REASON_BELOW_MIN));
  std::printf("    diag: %s\n", on.last_text.c_str());
  CHECK(on.last_text.find("reason=short,below_min") != std::string::npos);

  // each criterion alone catches it
  CHECK(replay(door_swing, 300, false).count == 0);
  CHECK(replay(door_swing, 0, true).count == 0);

  // 01:20:30 "Entry 167ms seq=2,3,1,0": short, no reading below min in the event -> only the duration catches it
  const std::vector<Step> door_short = {{1, 900}, {0, 800}, {1, 2277}, {0, 2194}, {1, 2280}};
  Outcome s1 = replay(door_short, 0, true);
  CHECK(s1.entries == 1);  // below-min rule alone is not enough here
  Outcome s2 = replay(door_short, 300, true);
  CHECK(s2.count == 0 && s2.last.door_reason == DOOR_REASON_SHORT);
  std::printf("    diag: %s\n", s2.last_text.c_str());

  // People from the same test: exit 976 ms (min 820/792), entry 746 ms (741/668), exit 638 ms, entry 507 ms.
  // Approximated as walking through with 5-9 readings per zone, no value below min.
  std::vector<Step> exit_slow, entry_mid, exit_fast;
  for (int i = 0; i < 9; i++) exit_slow.push_back({i % 2, (uint16_t) (i % 2 ? (i < 2 ? 2300 : 792) : (i < 7 ? 820 : 2300))});
  for (int i = 0; i < 7; i++) entry_mid.push_back({i % 2, (uint16_t) (i % 2 ? (i < 5 ? 668 : 2300) : (i < 2 ? 2300 : 741))});
  // the fastest real crossing seen so far: 333 ms (2026-12-11 23:53)
  exit_fast = {{0, 700}, {1, 2300}, {0, 700}, {1, 650}, {0, 2300}, {1, 650}, {0, 2300}};
  Outcome p1 = replay(exit_slow, 300, true);
  Outcome p2 = replay(entry_mid, 300, true);
  Outcome p3 = replay(exit_fast, 300, true);
  std::printf("    person: %s\n", p1.last_text.c_str());
  std::printf("    person: %s\n", p2.last_text.c_str());
  std::printf("    person: %s\n", p3.last_text.c_str());
  CHECK(p1.exits == 1 && p1.count == -1);
  CHECK(p2.entries == 1 && p2.count == 1);
  CHECK(p3.exits == 1 && p3.count == -1);
  CHECK(p3.last.end_ms - p3.last.start_ms >= 300);

  // Known limitation: a person and the door edge in the same event -> rejected (missed count, never a false one)
  std::vector<Step> mixed = exit_slow;
  mixed[3].d = 90;  // door edge in zone 1 while walking out
  Outcome m = replay(mixed, 300, true);
  CHECK(m.count == 0 && m.last.result == Crossing::Door && (m.last.door_reason & DOOR_REASON_BELOW_MIN));

  // Turning back is still Invalid, not Door (the filter only looks at entry/exit sequences)
  Outcome tb = replay({{1, 700}, {0, 700}, {1, 700}, {0, 2300}, {1, 2300}, {0, 2300}}, 300, true);
  CHECK(tb.count == 0 && tb.last.result != Crossing::Door);
}

// Holds a zone state for `ms`: readings alternate zones every 55 ms, like the device.
static void hold(std::vector<Step> &v, uint16_t d0, uint16_t d1, uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 55) v.push_back({(int) (v.size() % 2), (uint16_t) (v.size() % 2 ? d1 : d0)});
}

static void test_reject_timed_out() {
  std::puts("reject_timed_out (cases from the device, 2026-12-16 to 12-18, checked against the door contact)");
  const uint16_t F = 2300, P = 650;  // floor, person

  // 2026-12-18 21:30 "Exit 4474ms seq=1,3,2,0 timeout": taking a pizza at the open door. Inner zone, both,
  // then standing in the outer zone for > 3 s, leaning out (zone empty) -> counted as exit, the way back was not seen.
  std::vector<Step> pizza;
  hold(pizza, P, F, 400);
  hold(pizza, P, P, 400);
  hold(pizza, F, P, 3600);
  Outcome off = replay(pizza, 300, true);
  CHECK(off.exits == 1);  // what happened on the device
  CHECK(off.last.timed_out);
  Outcome on = replay(pizza, 300, true, 1000, true);
  CHECK(on.count == 0 && on.exits == 0);
  CHECK(on.last.result == Crossing::Stalled);
  std::printf("    diag: %s\n", on.last_text.c_str());
  CHECK(on.last_text.find("Stalled") == 0 && on.last_text.find(" timeout") != std::string::npos);

  // 2026-12-16 22:11 "Exit 15297ms seq=1,3,2,3,2,0 timeout", door closed: people standing in the hall.
  std::vector<Step> hall;
  hold(hall, P, F, 2000);
  hold(hall, P, P, 6000);
  hold(hall, F, P, 1000);
  hold(hall, P, P, 3000);
  hold(hall, F, P, 3000);
  CHECK(replay(hall, 300, true).exits == 1);
  Outcome h = replay(hall, 300, true, 1000, true);
  CHECK(h.count == 0 && h.last.result == Crossing::Stalled);

  // 2026-12-17 07:53 "Exit 4697ms seq=1,3,2,3,2,0", door open: a real exit with back and forth, longer than 3 s
  // but no state held for 3 s -> still counted.
  std::vector<Step> slow;
  hold(slow, P, F, 900);
  hold(slow, P, P, 1200);
  hold(slow, F, P, 900);
  hold(slow, P, P, 900);
  hold(slow, F, P, 800);
  Outcome sl = replay(slow, 300, true, 1000, true);
  CHECK(sl.exits == 1 && sl.count == -1 && !sl.last.timed_out);
  CHECK(sl.last.end_ms - sl.last.start_ms > 4000);

  // Normal crossings are unaffected
  std::vector<Step> normal;
  hold(normal, P, F, 300);
  hold(normal, P, P, 300);
  hold(normal, F, P, 300);
  CHECK(replay(normal, 300, true, 1000, true).exits == 1);

  // The door filter still wins over Stalled
  std::vector<Step> door_long = pizza;
  door_long[20].d = 90;  // door edge in the (empty) inner zone while standing in the outer one
  CHECK(replay(door_long, 300, true, 1000, true).last.result == Crossing::Door);

  // Known cost: a real crossing with a pause longer than the timeout is not counted any more
  std::vector<Step> pause;
  hold(pause, F, P, 400);
  hold(pause, P, P, 5000);
  hold(pause, P, F, 400);
  CHECK(replay(pause, 300, true).entries == 1);
  Outcome pz = replay(pause, 300, true, 1000, true);
  CHECK(pz.entries == 0 && pz.last.result == Crossing::Stalled);

  // Timeout 0: nothing times out, nothing is rejected
  PathTracker t0;
  t0.set_timeout(0);
  t0.set_reject_timed_out(true);
  CHECK(t0.get_reject_timed_out() && t0.get_timeout() == 0);
}

// ---------------------------------------------------------------------------------------------
// 1.12.0: door context. Cases from the event diagnostics of 2026-12-12 to 12-23, checked against the door
// contact (inward-opening door, zone 0 inside, sensor 8 cm inside the door plane, door edge 6 cm below it).
// Settings as on the device: min 250, max 1000, door filter 300 ms + reject below min, reject_timed_out.
// ---------------------------------------------------------------------------------------------
static Outcome device(const std::vector<Step> &steps, uint32_t below_min_max_ms, bool rescue) {
  return replay(steps, 300, true, 1000, true, below_min_max_ms, rescue);
}

static void test_pushed_entry() {
  std::puts("rescue_pushed_entry (2026-12-14 17:35, 12-20 17:59, 12-23 21:31)");
  const uint16_t F = 2300, P = 600, E0 = 67, E1 = 57;  // floor, person, door edge per zone

  // "Invalid 1394ms seq=1,3,2,3,1,0 | z0 min=636 pre=67 | z1 min=602 pre=57": door contact opens, the door edge
  // passes under the sensor, the inner zone sees the swinging door / the arm first, then the person walks in.
  std::vector<Step> pushed;
  hold(pushed, E0, E1, 220);
  hold(pushed, P, F, 300);
  hold(pushed, P, P, 300);
  hold(pushed, F, P, 300);
  hold(pushed, P, P, 250);
  hold(pushed, P, F, 250);
  Outcome off = device(pushed, 800, false);
  CHECK(off.count == 0);  // what happened on the device
  std::printf("    off: %s\n", off.last_text.c_str());
  CHECK(off.last_text.find("Invalid") == 0 && off.last_text.find("seq=1,3,2,3,1,0") != std::string::npos);
  Outcome on = device(pushed, 800, true);
  std::printf("    on:  %s\n", on.last_text.c_str());
  CHECK(on.entries == 1 && on.count == 1);
  CHECK(on.last.result == Crossing::Entry && on.last.rescue == Rescue::PushedEntry);
  CHECK(on.last_text.find("Entry") == 0 && on.last_text.find(" rescued=pushed_entry") != std::string::npos);

  // Turning back inside without the door edge (someone opens, steps out, comes back): stays Invalid.
  std::vector<Step> turn(pushed.begin() + 4, pushed.end());
  std::vector<Step> turn_far;
  hold(turn_far, F, F, 220);
  turn_far.insert(turn_far.end(), turn.begin(), turn.end());
  Outcome t = device(turn_far, 800, true);
  CHECK(t.count == 0 && t.last.result == Crossing::Invalid && t.last.rescue == Rescue::None);

  // The door edge only in one zone: not enough.
  std::vector<Step> one = pushed;
  for (size_t i = 0; i < 4; i++)
    if (one[i].zone == 1) one[i].d = F;
  CHECK(device(one, 800, true).count == 0);

  // Door edge long before (more than the pre window): stays Invalid.
  std::vector<Step> early;
  hold(early, E0, E1, 220);
  hold(early, F, F, 1700);
  early.insert(early.end(), pushed.begin() + 4, pushed.end());
  CHECK(device(early, 800, true).count == 0);

  // Pulling the door shut from outside after leaving: "Invalid 2,3,2,0" right after the door edge. Not an entry.
  std::vector<Step> shut;
  hold(shut, E0, E1, 220);
  hold(shut, F, P, 250);
  hold(shut, P, P, 250);
  hold(shut, F, P, 250);
  Outcome sh = device(shut, 800, true);
  CHECK(sh.count == 0 && sh.last.result == Crossing::Invalid);

  // 1,3,1,0 (inner zone, both, back): no entry tail, stays Invalid.
  std::vector<Step> short_back;
  hold(short_back, E0, E1, 220);
  hold(short_back, P, F, 300);
  hold(short_back, P, P, 300);
  hold(short_back, P, F, 300);
  CHECK(device(short_back, 800, true).count == 0);

  // A normal entry right after the door edge stays a normal entry (no rescue marker).
  std::vector<Step> normal;
  hold(normal, E0, E1, 220);
  hold(normal, F, P, 300);
  hold(normal, P, P, 300);
  hold(normal, P, F, 300);
  Outcome n = device(normal, 800, true);
  CHECK(n.entries == 1 && n.last.rescue == Rescue::None);
  CHECK(n.last_text.find("rescued") == std::string::npos);

  // The rescued entry still has to pass reject_timed_out: standing still for more than 3 s -> Stalled.
  std::vector<Step> stall;
  hold(stall, E0, E1, 220);
  hold(stall, P, F, 300);
  hold(stall, P, P, 300);
  hold(stall, F, P, 3600);
  hold(stall, P, P, 250);
  hold(stall, P, F, 250);
  Outcome st = device(stall, 800, true);
  CHECK(st.count == 0 && st.last.result == Crossing::Stalled && st.last.rescue == Rescue::None);

  // ... and the door filter: a short sequence (< 300 ms) is a door, rescued or not.
  std::vector<Step> quick = {{0, E0}, {1, E1}, {0, P}, {1, P}, {0, 2300}, {1, P}, {0, P}, {1, 2300}, {0, P}};
  Outcome q = device(quick, 800, true);
  CHECK(q.count == 0);
}

static void test_long_below_min() {
  std::puts("below_min_max_duration (2026-12-18 09:34, 12-23 21:21; door alone 2026-12-12 and 12-21)");
  const uint16_t F = 2300, P = 650, EDGE = 90;

  // "Door 1533ms seq=1,3,2,3,2,0 reason=below_min | z0 min=97 | z1 min=90": walking out and pulling the door
  // shut, the door edge passes under the sensor while the person is still in the zones.
  std::vector<Step> out;
  hold(out, P, F, 300);
  hold(out, P, P, 300);
  hold(out, F, P, 300);
  hold(out, P, P, 300);
  hold(out, F, P, 300);
  // A reading below min frees the zone (sampling 2): the edge in zone 0 while both are occupied gives 3 -> 2,
  // the edge in zone 1 on its last reading ends the event, as in the device sequence 1,3,2,3,2,0.
  out[8].d = EDGE;               // zone 0
  out[out.size() - 1].d = EDGE;  // zone 1
  CHECK(out[8].zone == 0 && out.back().zone == 1);
  Outcome off = device(out, 0, false);
  std::printf("    off: %s\n", off.last_text.c_str());
  CHECK(off.count == 0 && off.last.result == Crossing::Door && off.last.door_reason == DOOR_REASON_BELOW_MIN);
  Outcome on = device(out, 800, false);
  std::printf("    on:  %s\n", on.last_text.c_str());
  CHECK(on.exits == 1 && on.count == -1 && on.last.rescue == Rescue::LongBelowMin);
  CHECK(on.last_text.find("Exit") == 0 && on.last_text.find(" rescued=long_below_min") != std::string::npos);

  // "Door 3374ms seq=1,3,1,3,1,3,2,0 reason=below_min | z1 min=210 lo=2": second person leaving.
  std::vector<Step> second;
  hold(second, P, F, 500);
  hold(second, P, P, 500);
  hold(second, P, F, 400);
  hold(second, P, P, 500);
  hold(second, P, F, 400);
  hold(second, P, P, 500);
  hold(second, F, P, 500);
  second.back().d = 210;  // zone 1, last reading
  CHECK(second.back().zone == 1);
  CHECK(device(second, 0, false).count == 0);
  Outcome s2 = device(second, 800, false);
  CHECK(s2.exits == 1 && s2.last.rescue == Rescue::LongBelowMin);

  // Door alone: 195 ms swing (short + below min), and the longer door events with a reading below min
  // (440 ms during calibration 2026-12-12, 302 and 572 ms while handling the door on 2026-12-21).
  const std::vector<Step> swing = {{0, 655}, {1, 600}, {0, 95}, {1, 94}};
  CHECK(device(swing, 800, false).last.result == Crossing::Door);
  for (uint32_t ms : {302u, 440u, 572u}) {
    std::vector<Step> d;
    uint32_t third = ms / 3;
    hold(d, 700, F, third);
    hold(d, 700, 700, third);
    hold(d, F, 700, third);
    if (d.back().zone != 1) d.push_back({1, 700});
    d.back().d = 100;  // the door edge on the last reading of zone 1
    Outcome o = device(d, 800, false);
    std::printf("    door %ums: %s\n", ms, o.last_text.c_str());
    // never counted; at 302 ms the short replay does not even form an entry/exit sequence (Invalid)
    CHECK(o.count == 0 && o.last.result != Crossing::Entry && o.last.result != Crossing::Exit);
    CHECK(o.last.rescue == Rescue::None);
    if (ms >= 400) CHECK(o.last.result == Crossing::Door && o.last.door_reason == DOOR_REASON_BELOW_MIN);
  }

  // A long crossing with a reading below min still has to pass reject_timed_out
  std::vector<Step> stall;
  hold(stall, P, F, 300);
  hold(stall, P, P, 300);
  hold(stall, F, P, 3600);
  hold(stall, P, P, 300);
  hold(stall, F, P, 300);
  stall[8].d = EDGE;
  Outcome st = device(stall, 800, false);
  CHECK(st.count == 0 && st.last.result == Crossing::Stalled && st.last.rescue == Rescue::None);

  // Without reject_below_min the setting changes nothing (no marker either)
  Outcome nb = replay(out, 300, false, 1000, true, 800, false);
  CHECK(nb.exits == 1 && nb.last.rescue == Rescue::None);

  // Getters
  PathTracker t;
  CHECK(t.get_below_min_max_duration() == 0 && !t.get_rescue_pushed_entry());
  t.set_below_min_max_duration(800);
  t.set_rescue_pushed_entry(true);
  CHECK(t.get_below_min_max_duration() == 800 && t.get_rescue_pushed_entry());
}

int main() {
  test_entry_and_exit();
  test_inverted();
  test_turn_back();
  test_pause_while_crossing();
  test_timeout_zero_and_reporting();
  test_door_edge();
  test_covered_zone();
  test_invalid_readings();
  test_two_people();
  test_missed_exit_from_log();
  test_format();
  test_differential();
  test_calibration_helpers();
  test_door_filter();
  test_reject_timed_out();
  test_pushed_entry();
  test_long_below_min();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
