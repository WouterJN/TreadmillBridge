// Workouts, totals and history (src/stats.cpp) with whole simulated walks, one status per second.
// Run on the laptop: pio test -e native -f test_stats
#include <unity.h>

#include "Arduino.h"
#include "fit.h"
#include "tcx.h"
#include "text.h"
#include "../../src/stats.cpp"

uint32_t gNow = 5000;
Settings cfg;
static fitshow::Status gStatus;
static ftms::TreadmillData gData;
static uint32_t gStatusAt = 0, gDataAt = 0;
static bool gHaveStatus = false, gHaveData = false, gConn = true;
static int gUploads = 0;

void logf(const char*, ...) {}
bool treadmillConnected() { return gConn; }
bool treadmillSimulated() { return false; }
bool treadmillLastStatus(fitshow::Status& s, uint32_t& age) { return s = gStatus, age = gNow - gStatusAt, gHaveStatus; }
bool treadmillLastFtms(ftms::TreadmillData& t, uint32_t& age) { return t = gData, age = gNow - gDataAt, gHaveData; }
bool controlInPause() { return false; }
bool controlPauseEnded() { return false; }
bool hrBpm(uint8_t&) { return false; }
void stravaWorkoutFinished(uint32_t, uint32_t) { gUploads++; }
void stravaForget(uint32_t) {}
String stravaHistoryField(uint32_t) { return ""; }
bool jsonValue(const String&, const char*, String&) { return false; }

static void frame(const uint8_t* f, size_t n, void*) {
  fitshow::Status s;
  if (fitshow::parseStatus(f, n, s)) gStatus = s, gStatusAt = gNow, gHaveStatus = true;
}
static fitshow::FrameAssembler gFrames;

struct Walk {
  int speed10 = 50, incline = 0, seconds = 1800;
  bool ftms = false, elapsed = true, distance = true;
  int lostAt = 0, lostFor = 0;  // seconds without a connection
};
static void walk(const Walk& w) {
  double m = 0;
  for (int t = 1; t <= w.seconds; t++) {
    m += w.speed10 / 36.0;
    const unsigned d = (unsigned)m, k = t * w.speed10 / 500;
    gConn = !(w.lostAt && t >= w.lostAt && t < w.lostAt + w.lostFor);
    if (gConn && w.ftms) {
      gData = ftms::TreadmillData();
      gData.hasSpeed = true;
      gData.speedKmh = w.speed10 / 10.0f;
      if (w.distance) gData.hasDistance = true, gData.distanceM = d;
      if (w.elapsed) gData.hasElapsed = true, gData.elapsedS = t;
      gDataAt = gNow, gHaveData = true;
    } else if (gConn) {
      const uint8_t p[] = {0x51, 3, (uint8_t)w.speed10, (uint8_t)w.incline, (uint8_t)t, (uint8_t)(t >> 8), (uint8_t)d,
                           (uint8_t)(d >> 8), (uint8_t)k, (uint8_t)(k >> 8), 0, 0, 0, 0};
      uint8_t f[fitshow::kMaxFrame];
      const size_t n = fitshow::buildFrame(p, sizeof(p), f, sizeof(f));
      gFrames.feed(f, n, frame, nullptr);
    }
    gNow += 1000;
    statsLoop();
  }
}
static void still(int seconds) {
  gConn = true;
  for (int t = 0; t < seconds; t++) {
    gData = ftms::TreadmillData();
    gData.hasSpeed = true;
    gStatus = fitshow::Status();
    gStatusAt = gDataAt = gNow;
    gNow += 1000;
    statsLoop();
  }
}
static void one(uint32_t meters, uint32_t seconds) {
  TEST_ASSERT_EQUAL_INT(1, gHistCount);
  TEST_ASSERT_UINT32_WITHIN(15, meters, gHist[0].distanceM);
  TEST_ASSERT_UINT32_WITHIN(5, seconds, gHist[0].timeS);
  TEST_ASSERT_EQUAL_UINT32(1, statsTotals().workouts);
}

void setUp() {
  still(200);
  gHaveData = gHaveStatus = false;
  gUploads = 0;
  statsReset();
}
void tearDown() {}

void test_long_walks_stay_one_workout() {
  const int combos[][2] = {{50, 0}, {50, 2}, {55, 0}, {80, 0}, {80, 2}, {82, 0}, {82, 3}, {90, 8}, {120, 1}};
  for (auto& c : combos) {
    Walk w;
    w.speed10 = c[0], w.incline = c[1], w.seconds = 4000;
    walk(w);
    still(5);
    one((uint32_t)(w.speed10 / 36.0 * w.seconds), w.seconds);
    TEST_ASSERT_EQUAL_INT(1, gUploads);
    setUp();
  }
}

void test_short_loss_of_the_connection() {
  for (bool ftms : {false, true})
    for (int lost : {3, 20, 55}) {
      Walk w;
      w.ftms = ftms, w.speed10 = 120, w.lostAt = 900, w.lostFor = lost;
      walk(w);
      still(5);
      one(6000, 1800);  // nothing missing: the treadmill counted on
      setUp();
    }
}

void test_long_loss_ends_the_workout() {
  Walk w;
  w.ftms = true, w.lostAt = 900, w.lostFor = 120;
  walk(w);
  still(70);
  TEST_ASSERT_EQUAL_INT(2, gHistCount);
}

void test_treadmill_switched_off_after_a_stop() {
  Walk w;
  w.seconds = 600;
  walk(w);
  gStatus.speedRaw = 0;  // still, with its counters
  gStatusAt = gNow;
  gNow += 1000;
  statsLoop();
  gConn = false;
  gNow += 1000;
  statsLoop();
  one(833, 600);
}

void test_ftms_without_time_or_distance() {
  for (int k = 0; k < 3; k++) {
    Walk w;
    w.ftms = true, w.speed10 = 60, w.seconds = 1200;
    w.elapsed = k == 1, w.distance = k == 0;
    walk(w);
    still(70);
    one(2000, 1200);
    setUp();
  }
}

void test_reset_during_a_short_workout() {
  Walk w;
  w.seconds = 10;
  walk(w);
  statsReset();
  still(70);
  TEST_ASSERT_EQUAL_UINT32(0, statsTotals().workouts);
}

void test_manual_incline_elevation() {
  cfg.inclineMode = INC_HAND;
  cfg.manualInclinePct = 6.0f;
  Walk w;
  w.speed10 = 60;
  w.seconds = 1200;  // 2000 m at 6% -> ~120 m climb
  walk(w);
  TEST_ASSERT_FLOAT_WITHIN(3.0f, 120.0f, statsCurrentElevationM());
  still(70);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, statsCurrentElevationM());
  cfg.inclineMode = INC_AUTO;
  cfg.manualInclinePct = 0.0f;
}

int main(int, char**) {
  cfg.maintKm = cfg.maintDays = 0;
  statsSetup();
  UNITY_BEGIN();
  RUN_TEST(test_long_walks_stay_one_workout);
  RUN_TEST(test_short_loss_of_the_connection);
  RUN_TEST(test_long_loss_ends_the_workout);
  RUN_TEST(test_treadmill_switched_off_after_a_stop);
  RUN_TEST(test_ftms_without_time_or_distance);
  RUN_TEST(test_reset_during_a_short_workout);
  RUN_TEST(test_manual_incline_elevation);
  return UNITY_END();
}
