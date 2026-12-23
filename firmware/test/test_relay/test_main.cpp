// Apps on a treadmill without FTMS (src/relay.cpp translates, through src/control.cpp) with the simulated treadmill.
// Run on the laptop: pio test -e native -f test_relay
#include <math.h>
#include <unity.h>

#include "Arduino.h"
#include "rsc.h"
#include "simulator.h"
#include "../../src/control.cpp"
#define hex relayHex  // both files have helpers of their own
#include "../../src/relay.cpp"
#undef hex

uint32_t gNow = 100000;
Settings cfg;
static simulator::Treadmill gSim;
static fitshow::Status gStatus;
static uint32_t gReportAt = 0;
static bool gReady = true;

void logf(const char*, ...) {}
bool treadmillConnected() { return gReady; }
bool treadmillHasFitshow() { return gReady; }
bool treadmillHasFtmsControl() { return false; }
bool treadmillHasFtms() { return false; }
bool treadmillIsWalkingPad() { return false; }
const char* treadmillBrand() { return ""; }
bool treadmillRange(float& s, int& i) { return s = 18, i = 15, true; }
bool treadmillLastStatus(fitshow::Status& s, uint32_t& age) { return s = gStatus, age = gNow - gReportAt, true; }
bool treadmillLastFtms(ftms::TreadmillData&, uint32_t&) { return false; }
bool treadmillFitshowControl(const uint8_t* p, size_t n) { return gSim.control(p, n); }
bool treadmillFtmsControl(const uint8_t*, size_t) { return false; }
bool treadmillRelayWriteFitshow(const uint8_t*, size_t) { return true; }
bool treadmillRelayWriteFtmsCp(const uint8_t*, size_t) { return true; }
void programUserTarget(float, int, bool, bool) {}
bool programActive() { return false; }
bool dirconConnected() { return false; }
void dirconNotify(uint16_t, const uint8_t*, size_t) {}
bool hrBpm(uint8_t&) { return false; }
bool hrConnected() { return false; }
bool podConnected() { return false; }
bool podPower(int16_t&) { return false; }
void bleWritten(const uint8_t*, size_t) {}

static NimBLEServer gSrv;
static void connected(bool on, uint16_t handle = 1) {
  NimBLEConnInfo i;
  i.handle = handle;
  if (on) NimBLEServer::callbacks()->onConnect(&gSrv, i);
  else NimBLEServer::callbacks()->onDisconnect(&gSrv, i, 0);
}
static void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 20) {
    gNow += 20;
    if (gNow % 100 == 0) gSim.tick(100);
    if (gNow % 1000 == 0) {
      gStatus = fitshow::Status();
      gStatus.state = gSim.state;
      gStatus.hasMetrics = true;
      gStatus.speedRaw = (uint8_t)(gSim.kmh * 10 + 0.5f);
      gStatus.incline = (int8_t)(gSim.incline + 0.5f);
      gReportAt = gNow;
    }
    relayLoop();
    controlLoop();
  }
}
static void send(std::initializer_list<uint8_t> b) {  // the app writes to the FTMS control point
  std::vector<uint8_t> v(b);
  relayDirconWrite(v.data(), v.size());
}
static void speed(float kmh) {
  const uint16_t v = (uint16_t)(kmh * 100 + 0.5f);
  send({0x02, (uint8_t)v, (uint8_t)(v >> 8)});
}
static void incline(int pct) {
  const int16_t v = (int16_t)(pct * 10);
  send({0x03, (uint8_t)v, (uint8_t)((uint16_t)v >> 8)});
}
static void belt(float kmh, float pct) {
  TEST_ASSERT_FLOAT_WITHIN(0.06f, kmh, gSim.kmh);
  TEST_ASSERT_FLOAT_WITHIN(0.06f, pct, gSim.incline);
}

void setUp() {
  connected(true);
  run(2000);
  belt(0, 0);
}
void tearDown() {
  send({0x08, 0x01});
  run(60000);
  connected(false);
  run(1000);
}

void test_speed_and_incline_right_after_each_other() {
  for (uint32_t gap : {20u, 300u, 1500u, 4000u}) {
    send({0x00});
    send({0x07});
    run(8000);
    speed(10);
    run(gap);
    incline(2);
    run(20000);
    belt(10, 2);
    incline(4);
    run(gap);
    speed(6);
    run(20000);
    belt(6, 4);
    send({0x08, 0x01});
    run(40000);
  }
}

void test_targets_before_the_start() {
  speed(7);
  incline(3);
  run(1000);
  send({0x07});
  run(20000);
  belt(7, 3);
}

void test_changes_on_the_console_are_kept() {
  send({0x07});
  run(8000);
  speed(5);
  run(12000);
  for (int i = 0; i < 4; i++) gSim.button("up");
  run(15000);
  speed(9);
  run(15000);
  belt(9, 4);
  for (int i = 0; i < 4; i++) gSim.button("slower");  // 7 km/h
  run(15000);
  incline(1);
  run(15000);
  belt(7, 1);
}

void test_start_of_an_app_that_has_gone() {
  send({0x07});
  run(40);
  connected(false);
  run(600000);
  belt(0, 0);
  connected(true, 2);  // later, a watch or another app
  run(20000);
  belt(0, 0);
  connected(false, 2);
  connected(true);
}

void test_old_target_does_not_count_for_a_start_on_the_console() {
  speed(12);
  incline(5);
  run(1800000);
  gSim.button("start");
  run(25000);
  belt(1, 0);
}

void test_start_that_the_treadmill_ignored() {  // the belt starts much later on the console
  gSim.state = 5;                               // fault: takes no start
  speed(12);
  send({0x07});
  run(60000);
  gSim.state = 0;
  gSim.button("start");
  run(25000);
  belt(1, 0);
}

// A watch on the footpod does not run the belt: the bridge may. An app does, also one that reads the footpod too.
void test_watch_is_no_app() {
  NimBLECharacteristic* rsc = nullptr;
  for (auto& c : NimBLEService::all())
    if (c.cb == &gFootpodSubscribe) rsc = &c;
  TEST_ASSERT_NOT_NULL(rsc);
  NimBLEConnInfo i;
  i.handle = 1;
  String err;
  TEST_ASSERT_TRUE(relayAppInControl());
  TEST_ASSERT_FALSE(controlStart("", 5, err));
  rsc->cb->onSubscribe(rsc, i, 1);
  TEST_ASSERT_TRUE(relayAppConnected());
  TEST_ASSERT_FALSE(relayAppInControl());
  TEST_ASSERT_TRUE(controlStart("", 5, err));
  run(20000);
  belt(5, 0);
  gFtmsData->cb->onSubscribe(gFtmsData, i, 1);  // it reads the treadmill's data too: an app after all
  TEST_ASSERT_TRUE(relayAppInControl());
  controlStop(false, "test");
  run(20000);
  connected(false);
  connected(true);  // the same number for somebody else
  TEST_ASSERT_TRUE(relayAppInControl());
}

int main(int, char**) {
  cfg.maxSpeed = 18;
  cfg.maxIncline = 15;
  cfg.startSpeed = 1;
  cfg.relayEnabled = true;
  cfg.bridgeName = "Bridge";
  cfg.autoStop = cfg.requireArm = cfg.runPower = cfg.zwiftIncline = cfg.hrToApps = false;
  cfg.maxRunMin = 0;
  cfg.footpod = true;
  relaySetup();
  const uint8_t adv[] = {0x02, 0x01, 0x06};
  relaySetTreadmillAdvertisement(adv, sizeof(adv));
  relayTreadmillReady(true);
  UNITY_BEGIN();
  RUN_TEST(test_speed_and_incline_right_after_each_other);
  RUN_TEST(test_targets_before_the_start);
  RUN_TEST(test_changes_on_the_console_are_kept);
  RUN_TEST(test_start_of_an_app_that_has_gone);
  RUN_TEST(test_old_target_does_not_count_for_a_start_on_the_console);
  RUN_TEST(test_start_that_the_treadmill_ignored);
  RUN_TEST(test_watch_is_no_app);
  return UNITY_END();
}
