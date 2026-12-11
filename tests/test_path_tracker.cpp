// Host tests for the counting logic (components/roode/path_tracker.h).
// Build and run: make -C tests
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <string>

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
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
