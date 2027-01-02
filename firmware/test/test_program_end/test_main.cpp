// The end of a program (setting prog_end) with the firmware's own program, control and statistics on the simulated
// treadmill: pause, stop or run on, and what is left of the workout. Run on the laptop: pio test -e native -f test_program_end
#include <math.h>
#include <unity.h>

#include "Arduino.h"
#include "control.h"
#include "fitshow.h"
#include "ftms.h"
#include "hr.h"
#include "program.h"
#include "settings.h"
#include "simulator.h"
#include "stats.h"
#include "web.h"

uint32_t gNow = 100000;
Settings cfg;
static simulator::Treadmill gSim;
static fitshow::Status gStatus;
static uint32_t gReportAt = 0;
static int gUploads = 0;
static double gBeltM = 0;  // what the belt really did
static String err;

int workoutsKept();
bool startProgram(const char* text, String& err);

void logf(const char*, ...) {}
bool treadmillConnected() { return true; }
bool treadmillSimulated() { return false; }  // counts like a real one
bool treadmillHasFitshow() { return true; }
bool treadmillHasFtmsControl() { return false; }
const char* treadmillBrand() { return ""; }
bool treadmillRange(float& s, int& i) { return s = 18, i = 15, true; }
bool treadmillLastStatus(fitshow::Status& s, uint32_t& age) { return s = gStatus, age = gNow - gReportAt, true; }
int treadmillOwnIncline() { return gStatus.incline; }
bool treadmillLastFtms(ftms::TreadmillData&, uint32_t&) { return false; }
bool treadmillFitshowControl(const uint8_t* p, size_t n) { return gSim.control(p, n); }
bool treadmillFtmsControl(const uint8_t*, size_t) { return false; }
bool relayAppConnected() { return false; }
bool relayAppInControl() { return false; }
bool hrBpm(uint8_t&) { return false; }
void stravaWorkoutFinished(uint32_t, uint32_t) { gUploads++; }
void stravaForget(uint32_t) {}
String stravaHistoryField(uint32_t) { return ""; }
bool jsonValue(const String&, const char*, String&) { return false; }
Web server;
void Web::handleClient() {}
size_t Web::push(const char*, size_t n) { return n; }
Reply::~Reply() {}
void Reply::write(const char*, size_t) {}
bool requireAuth() { return false; }
void sendJson(int, const String&) {}
void sendOk() {}
void sendErr(int, const String&) {}

static void run(uint32_t seconds) {
  for (uint32_t t = 0; t < seconds * 1000; t += 20) {
    gNow += 20;
    if (gNow % 100 == 0) gSim.tick(100), gBeltM += gSim.kmh / 36.0;
    if (gNow % 1000 == 0) {
      gStatus = fitshow::Status();
      gStatus.state = gSim.state;
      gStatus.hasMetrics = true;
      gStatus.speedRaw = (uint8_t)(gSim.kmh * 10 + 0.5f);
      gStatus.incline = (int8_t)(gSim.incline + 0.5f);
      gStatus.seconds = (uint16_t)gSim.seconds;
      gStatus.distanceRaw = (uint16_t)gSim.meters;
      gStatus.kcal = (uint16_t)gSim.kcal;
      gStatus.steps = (uint16_t)gSim.steps;
      gReportAt = gNow;
    }
    controlLoop();
    programLoop();
    statsLoop();
  }
}
static bool pausedAtEnd() {
  String j;
  programJson(j);
  return j.indexOf("\"paused_at_end\":true") >= 0;
}
static uint32_t nowM() { return statsCurrentWorkout() ? statsCurrentWorkout()->distanceM : 0; }

// 2 minutes: easy, then a fast climb. Runs it to the end and until the belt stands still.
static uint32_t gProgramM = 0;
static void program() {
  TEST_ASSERT_TRUE_MESSAGE(startProgram("name: Test\n1:00 6 2\n1:00 12 4\n", err), err.c_str());
  run(100);
  TEST_ASSERT_TRUE(programActive());
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 12, gSim.kmh);
  run(60);
  TEST_ASSERT_FALSE(programActive());
  gProgramM = nowM();
}

void setUp() {
  cfg = Settings();
  cfg.maxSpeed = 18;
  cfg.maxIncline = 15;
  cfg.startSpeed = 1;
  cfg.heartbeatS = 20;
  cfg.thresholdKmh = 10;
  cfg.inclineScale = 100;
  cfg.progEnd = PROG_PAUSE;
  cfg.progEndKmh = 5;
  gSim = simulator::Treadmill();
  run(70);
  statsReset();
  gUploads = 0;
  gBeltM = 0;
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  TEST_ASSERT_EQUAL(0, workoutsKept());
}
void tearDown() {
  controlStop(false, "test");
  run(70);
}

void test_pause_keeps_the_workout() {
  for (bool own : {false, true}) {  // a treadmill that resets its counters, or with a pause of its own
    setUp();
    gSim.realPause = own;
    program();
    TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
    TEST_ASSERT_TRUE(pausedAtEnd());
    TEST_ASSERT_EQUAL_FLOAT(0, gSim.kmh);
    TEST_ASSERT_UINT32_WITHIN(5, (uint32_t)gBeltM, gProgramM);
    if (!own) TEST_ASSERT_EQUAL_FLOAT(0, gSim.meters);  // only the bridge still knows the distance
    run(300);
    TEST_ASSERT_EQUAL(gProgramM, nowM());
    TEST_ASSERT_TRUE_MESSAGE(controlResume(err), err.c_str());
    run(80);
    TEST_ASSERT_FALSE(pausedAtEnd());
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 5, gSim.kmh);  // not the 12 km/h and the climb of the last step
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 0, gSim.incline);
    TEST_ASSERT_UINT32_WITHIN(8, (uint32_t)gBeltM, nowM());
    controlStop(false, "stop");
    run(70);
    TEST_ASSERT_EQUAL(1, workoutsKept());
    TEST_ASSERT_EQUAL(1, gUploads);
    TEST_ASSERT_UINT32_WITHIN(8, (uint32_t)gBeltM, statsLastWorkout().distanceM);
    tearDown();
  }
}

void test_nobody_comes_back() {
  program();
  run(9 * 60);
  TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
  TEST_ASSERT_EQUAL(0, gUploads);
  run(65);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  TEST_ASSERT_FALSE(pausedAtEnd());
  TEST_ASSERT_EQUAL(1, gUploads);
  TEST_ASSERT_EQUAL(gProgramM, statsLastWorkout().distanceM);
  TEST_ASSERT_FALSE(controlResume(err));
}

void test_stop_in_the_pause_and_start_again() {
  for (bool own : {false, true}) {
    setUp();
    gSim.realPause = own;
    program();
    controlStop(false, "stop");
    run(4);
    TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
    TEST_ASSERT_EQUAL(1, workoutsKept());  // at once
    TEST_ASSERT_EQUAL(gProgramM, statsLastWorkout().distanceM);
    TEST_ASSERT_TRUE(controlStart("", 6, err));
    run(60);
    TEST_ASSERT_UINT32_WITHIN(15, 90, nowM());  // begins at 0
    controlStop(false, "stop");
    run(70);
    TEST_ASSERT_EQUAL(2, workoutsKept());
    tearDown();
  }
}

void test_stop() {
  cfg.progEnd = PROG_STOP;
  program();
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  TEST_ASSERT_FALSE(pausedAtEnd());
  TEST_ASSERT_EQUAL(1, workoutsKept());
  TEST_ASSERT_UINT32_WITHIN(5, (uint32_t)gBeltM, statsLastWorkout().distanceM);
}

void test_run_on() {
  cfg.progEnd = PROG_RUN;
  program();
  TEST_ASSERT_EQUAL_STRING("running", controlPhase());
  TEST_ASSERT_FALSE(pausedAtEnd());
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 5, gSim.kmh);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 0, gSim.incline);
}

void test_resume_stays_under_the_limit() {
  cfg.maxSpeed = 12;
  cfg.progEndKmh = 15;
  program();
  TEST_ASSERT_TRUE(controlResume(err));
  run(60);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 12, gSim.kmh);
}

void test_other_pauses_stay_as_they_were() {
  program();
  TEST_ASSERT_TRUE(controlResume(err));
  run(30);
  for (int k = 0; k < 2; k++) {  // after a pause at the end of a program, and in the middle of one
    if (k) {
      TEST_ASSERT_TRUE(startProgram("1:00 6 2\n10:00 8 3\n", err));
      run(100);
    }
    controlStop(true, "tap");
    run(25 * 60);
    TEST_ASSERT_EQUAL_STRING("paused", controlPhase());
    TEST_ASSERT_FALSE(pausedAtEnd());
    TEST_ASSERT_EQUAL(k, programActive());
    TEST_ASSERT_TRUE(controlResume(err));
    run(30);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, k ? 8 : 5, gSim.kmh);
    if (k) TEST_ASSERT_FLOAT_WITHIN(0.05f, 3, gSim.incline);
    controlStop(false, "stop");
    run(70);
  }
}

int main(int, char**) {
  cfg = Settings();
  statsSetup();
  UNITY_BEGIN();
  RUN_TEST(test_pause_keeps_the_workout);
  RUN_TEST(test_nobody_comes_back);
  RUN_TEST(test_stop_in_the_pause_and_start_again);
  RUN_TEST(test_stop);
  RUN_TEST(test_run_on);
  RUN_TEST(test_resume_stays_under_the_limit);
  RUN_TEST(test_other_pauses_stay_as_they_were);
  return UNITY_END();
}
