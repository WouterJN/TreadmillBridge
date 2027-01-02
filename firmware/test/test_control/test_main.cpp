// The belt control (src/control.cpp, as it is in the firmware) with a simulated treadmill.
// Run on the laptop: pio test -e native -f test_control
#include <array>
#include <vector>
#include <math.h>
#include <unity.h>

#include "Arduino.h"
#include "simulator.h"
#include "../../src/control.cpp"

uint32_t gNow = 100000;
Settings cfg;

// A FitShow treadmill (the simulator; without a pause of its own unless realPause is set), or one with only FTMS: its
// countdown ignores speeds.
static simulator::Treadmill gSim;
static int gPauses = 0, gStops = 0;  // 53 0A and 53 03 sent
static int gDeafPauses = 0;          // so many pause commands are lost on the way
static bool gRollsOn = false;        // the belt says "stopping" but keeps its speed until a real STOP
static bool gFtms = false;
static uint32_t gCountdownMs = 3000;
static bool gNeedsSpeed = false;  // FTMS: the belt only moves once a speed was set
struct {
  bool on = false, speedSet = false;
  uint32_t since = 0;
  float speed = 0, target = 1;
  int stops = 0;  // 08 (stop and pause)
} gFt;
static fitshow::Status gStatus;
static ftms::TreadmillData gData;
static uint32_t gReportAt = 0;
static bool gApp = false;

void logf(const char*, ...) {}
bool treadmillConnected() { return true; }
bool treadmillHasFitshow() { return !gFtms; }
bool treadmillHasFtmsControl() { return gFtms; }
const char* treadmillBrand() { return ""; }
static int gOwnMaxIncline = 15;
bool treadmillRange(float& s, int& i) { return s = 18, i = gOwnMaxIncline, true; }
bool treadmillLastStatus(fitshow::Status& s, uint32_t& age) {
  if (gFtms) return false;
  return s = gStatus, age = gNow - gReportAt, true;
}
int treadmillOwnIncline() { return gStatus.incline; }
bool treadmillLastFtms(ftms::TreadmillData& t, uint32_t& age) {
  if (!gFtms) return false;
  return t = gData, age = gNow - gReportAt, true;
}
bool treadmillFitshowControl(const uint8_t* p, size_t n) {
  if (p[1] == fitshow::CTRL_STOP) gStops++, gRollsOn = false;
  if (p[1] == fitshow::CTRL_PAUSE && (gPauses++, gDeafPauses > 0)) return gDeafPauses--, true;
  return gSim.control(p, n);
}
bool treadmillFtmsControl(const uint8_t* d, size_t n) {
  if (d[0] == 0x07 && !gFt.on) gFt.on = true, gFt.since = gNow, gFt.target = 1, gFt.speedSet = false;
  if (d[0] == 0x08) gFt.on = false, gFt.stops++;
  if (d[0] == 0x02 && n >= 3 && gFt.on && gNow - gFt.since > gCountdownMs)
    gFt.target = (d[1] | d[2] << 8) / 100.0f, gFt.speedSet = true;
  return true;
}
bool relayAppConnected() { return gApp; }
bool relayAppInControl() { return gApp; }
void programUserTarget(float, int, bool, bool) {}

static void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 20) {
    gNow += 20;
    if (gNow % 100 == 0) {
      const float before = gSim.kmh;
      gSim.tick(100);
      if (gRollsOn && gSim.state == 4) gSim.kmh = before;
      const bool moves = gFt.on && gNow - gFt.since > gCountdownMs && (gFt.speedSet || !gNeedsSpeed);
      const float goal = moves ? gFt.target : 0;
      gFt.speed = gFt.speed < goal ? fminf(goal, gFt.speed + 0.1f) : fmaxf(goal, gFt.speed - 0.1f);
    }
    if (gNow % 1000 == 0) {
      gStatus = fitshow::Status();
      gStatus.state = gSim.state;
      gStatus.hasMetrics = true;
      gStatus.speedRaw = (uint8_t)(gSim.kmh * 10 + 0.5f);
      gStatus.incline = (int8_t)(gSim.incline + 0.5f);
      gData = ftms::TreadmillData();
      gData.hasSpeed = gData.hasIncline = true;
      gData.speedKmh = gFt.speed;
      gReportAt = gNow;
    }
    controlLoop();
  }
}

void setUp() {
  cfg.maxSpeed = 18;
  cfg.maxIncline = 15;
  cfg.startSpeed = 1;
  cfg.heartbeatS = 20;
  cfg.autoStop = cfg.requireArm = false;
  cfg.maxRunMin = 0;
  gFtms = gApp = gNeedsSpeed = false;
  gCountdownMs = 3000;
  gPauses = gStops = gDeafPauses = 0;
  gRollsOn = false;
  gFt = {};
  gSim = simulator::Treadmill();
  gReportAt = gNow;
  run(1000);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
}
void tearDown() {  // everything still, whatever the test left
  controlStop(false, "test");
  run(60000);
}

static String err;
static void start(float kmh, uint32_t ms = 20000) {
  TEST_ASSERT_TRUE(controlStart("", kmh, err));
  run(ms);
  TEST_ASSERT_EQUAL_STRING("running", controlPhase());
}

void test_pause_and_resume() {
  start(6);
  TEST_ASSERT_TRUE(controlSetTarget(6, 3, err));
  run(10000);
  controlStop(true, "test");
  run(15000);
  TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
  TEST_ASSERT_TRUE(controlResume(err));
  run(20000);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6, gSim.kmh);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 3, gSim.incline);
}

// The treadmill's own pause: its display keeps the distance. From any speed, at any moment between two of its reports.
void test_real_pause_is_sent_once() {
  gSim.realPause = true;
  for (int k = 0; k < 90; k++) {
    const float v = 1 + k % 18;
    start(v, 40000 + k * 20);
    gPauses = gStops = 0;
    controlStop(true, "tap");
    run(40000);
    TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
    TEST_ASSERT_EQUAL(1, gPauses);
    TEST_ASSERT_EQUAL(0, gStops);
    TEST_ASSERT_EQUAL(fitshow::STATE_PAUSED, gSim.state);
    const float m = gSim.meters;
    TEST_ASSERT_TRUE(m > 5);
    TEST_ASSERT_TRUE_MESSAGE(controlResume(err), err.c_str());
    run(30000);
    TEST_ASSERT_FLOAT_WITHIN(0.06f, v, gSim.kmh);
    TEST_ASSERT_TRUE(gSim.meters > m);
    controlStop(false, "test");
    run(40000);
    TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
    TEST_ASSERT_EQUAL(0, gSim.state);
  }
}

void test_lost_pause_is_sent_again() {
  gSim.realPause = true;
  start(12, 30000);
  gDeafPauses = 1;
  controlStop(true, "tap");
  run(40000);
  TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
  TEST_ASSERT_EQUAL(2, gPauses);
  TEST_ASSERT_EQUAL(0, gStops);
  TEST_ASSERT_EQUAL(fitshow::STATE_PAUSED, gSim.state);
}

void test_pause_that_does_not_stop_the_belt_becomes_a_stop() {
  for (bool deaf : {true, false}) {  // no reaction at all, or "stopping" while the belt rolls on
    gSim.realPause = true;
    start(8, 30000);
    gPauses = gStops = 0;
    gDeafPauses = deaf ? 100 : 0;
    gRollsOn = !deaf;
    controlStop(true, "tap");
    run(7000);
    TEST_ASSERT_EQUAL(0, gStops);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 8, gSim.kmh);
    run(3000);
    TEST_ASSERT_TRUE(gStops > 0);
    run(30000);
    TEST_ASSERT_EQUAL_FLOAT(0, gSim.kmh);
    TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
    gDeafPauses = 0;
  }
}

void test_stop_is_still_repeated() {
  start(12, 30000);
  gStops = 0;
  controlStop(false, "stop");
  run(30000);
  TEST_ASSERT_TRUE(gStops > 4);
}

void test_ftms_pause_is_sent_once() {
  gFtms = true;
  start(8, 30000);
  gFt.stops = 0;
  controlStop(true, "tap");
  run(30000);
  TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
  TEST_ASSERT_EQUAL(1, gFt.stops);
}

void test_second_pause_tap_changes_nothing() {
  for (uint32_t gap : {40u, 200u, 1000u, 5000u}) {
    start(12, 30000);
    controlStop(true, "tap");
    run(gap);
    controlStop(true, "tap");
    run(30000);
    TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
    controlStop(false, "test");
    run(3000);
    TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  }
}

void test_resume_right_after_the_pause() {  // from any speed, the moment the bridge says "paused"
  for (int k = 0; k < 150; k++) {
    const float v = 1 + k % 13;
    start(v, 30000 + k * 20);  // also: at any moment between two reports of the treadmill
    controlStop(true, "tap");
    for (int i = 0; i < 3000 && controlPhaseNow() != Phase::Paused; i++) run(20);
    TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
    TEST_ASSERT_TRUE_MESSAGE(controlResume(err), err.c_str());
    run(30000);
    TEST_ASSERT_FLOAT_WITHIN(0.06f, v, gSim.kmh);
    controlStop(false, "test");
    run(40000);
  }
}

void test_stop_during_a_pause_ends_the_workout() {
  start(12, 30000);
  controlStop(true, "tap");
  run(1000);
  controlStop(false, "stop");
  run(30000);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  TEST_ASSERT_EQUAL_FLOAT(0, gSim.kmh);
}

void test_pause_of_a_workout_from_the_console() {  // the bridge did not start it, and the treadmill has no pause
  gSim.button("start");
  run(6000);
  for (int i = 0; i < 6; i++) gSim.button("faster");  // 4 km/h
  run(8000);
  controlStop(true, "tap");
  run(15000);
  TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
  TEST_ASSERT_TRUE(controlResume(err));
  run(15000);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 4, gSim.kmh);
}

void test_pause_without_a_running_belt() {
  controlStop(true, "tap");
  run(15000);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
}

void test_ftms_start_speed_after_any_countdown() {
  gFtms = true;
  for (uint32_t cd : {0u, 3000u, 5000u, 9000u, 14000u}) {
    gCountdownMs = cd;
    start(6, 40000);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 6, gFt.speed);
    controlStop(false, "test");
    run(20000);
  }
}

void test_ftms_belt_that_waits_for_a_speed() {
  gFtms = gNeedsSpeed = true;
  start(6, 30000);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6, gFt.speed);
}

void test_ftms_resume_with_a_long_countdown() {
  gFtms = true;
  gCountdownMs = 7000;
  start(6, 40000);
  controlStop(true, "tap");
  run(20000);
  TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
  TEST_ASSERT_TRUE(controlResume(err));
  run(30000);
  TEST_ASSERT_EQUAL_STRING("running", controlPhase());
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6, gFt.speed);
}

void test_ftms_belt_that_never_starts_is_stopped() {
  gFtms = true;
  gCountdownMs = 60000;
  TEST_ASSERT_TRUE(controlStart("", 6, err));
  run(30000);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  TEST_ASSERT_GREATER_THAN(0, gFt.stops);
  run(60000);
  TEST_ASSERT_EQUAL_FLOAT(0, gFt.speed);
}

void test_not_a_number_is_refused() {
  start(6);
  TEST_ASSERT_FALSE(controlSetTarget(NAN, 0, err));
  TEST_ASSERT_FALSE(controlSetTarget(INFINITY, 0, err));
  run(5000);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6, gSim.kmh);
}

void test_max_run_time_without_the_pause() {
  cfg.maxRunMin = 1;
  start(5, 23000);  // about 20 s
  controlStop(true, "tap");
  run(100000);
  TEST_ASSERT_TRUE(controlResume(err));
  run(25000);
  TEST_ASSERT_EQUAL_STRING("running", controlPhase());
  run(40000);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  TEST_ASSERT_EQUAL_FLOAT(0, gSim.kmh);
}

void test_auto_stop() {
  cfg.autoStop = true;
  TEST_ASSERT_TRUE(controlStart("", 5, err));
  run(15000);
  TEST_ASSERT_EQUAL_STRING("running", controlPhase());
  run(30000);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  TEST_ASSERT_EQUAL_FLOAT(0, gSim.kmh);
}

// Settings -> Incline: the treadmill's own word, or the user's.
void test_who_sets_the_incline() {
  const int keep = cfg.maxIncline;
  cfg.maxIncline = 10;
  for (auto& c : std::vector<std::array<int, 3>>{{INC_AUTO, 15, 10}, {INC_AUTO, 6, 6}, {INC_AUTO, 0, 0},     // as reported
                                                 {INC_MOTOR, 15, 10}, {INC_MOTOR, 6, 6}, {INC_MOTOR, 0, 10},  // it has one
                                                 {INC_HAND, 15, 0}, {INC_NONE, 15, 0}}) {
    cfg.inclineMode = (uint8_t)c[0];
    gOwnMaxIncline = c[1];
    TEST_ASSERT_EQUAL(c[2], controlMaxIncline());
  }
  cfg.manualInclinePct = 4.5f;
  cfg.inclineMode = INC_HAND;
  TEST_ASSERT_EQUAL_FLOAT(4.5f, cfg.fixedInclinePct());
  cfg.inclineMode = INC_NONE;
  TEST_ASSERT_TRUE(cfg.fixedIncline());
  TEST_ASSERT_EQUAL_FLOAT(0, cfg.fixedInclinePct());
  cfg.inclineMode = INC_AUTO;
  cfg.manualInclinePct = 0;
  gOwnMaxIncline = 15;
  cfg.maxIncline = keep;
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_who_sets_the_incline);
  RUN_TEST(test_pause_and_resume);
  RUN_TEST(test_real_pause_is_sent_once);
  RUN_TEST(test_lost_pause_is_sent_again);
  RUN_TEST(test_pause_that_does_not_stop_the_belt_becomes_a_stop);
  RUN_TEST(test_stop_is_still_repeated);
  RUN_TEST(test_ftms_pause_is_sent_once);
  RUN_TEST(test_second_pause_tap_changes_nothing);
  RUN_TEST(test_resume_right_after_the_pause);
  RUN_TEST(test_stop_during_a_pause_ends_the_workout);
  RUN_TEST(test_pause_of_a_workout_from_the_console);
  RUN_TEST(test_pause_without_a_running_belt);
  RUN_TEST(test_ftms_start_speed_after_any_countdown);
  RUN_TEST(test_ftms_belt_that_waits_for_a_speed);
  RUN_TEST(test_ftms_resume_with_a_long_countdown);
  RUN_TEST(test_ftms_belt_that_never_starts_is_stopped);
  RUN_TEST(test_not_a_number_is_refused);
  RUN_TEST(test_max_run_time_without_the_pause);
  RUN_TEST(test_auto_stop);
  return UNITY_END();
}
