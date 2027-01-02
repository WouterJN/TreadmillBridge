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
bool treadmillLastStatus(fitshow::Status& s, uint32_t& age) {  // like treadmill.cpp
  s = gStatus;
  if (cfg.fixedIncline()) s.incline = (int8_t)lroundf(cfg.fixedInclinePct());
  return age = gNow - gReportAt, true;
}
int treadmillOwnIncline() { return gStatus.incline; }
bool treadmillLastFtms(ftms::TreadmillData&, uint32_t&) { return false; }
bool treadmillFitshowControl(const uint8_t* p, size_t n) { return gSim.control(p, n); }
bool treadmillFtmsControl(const uint8_t*, size_t) { return false; }
bool treadmillRelayWriteFitshow(const uint8_t* f, size_t n) {  // a whole frame of the FitShow app
  TEST_ASSERT_TRUE(fitshow::isValidFrame(f, n));
  return gSim.control(f + 1, n - 3);
}
bool treadmillRelayWriteFtmsCp(const uint8_t*, size_t) { return true; }
void programUserTarget(float, int, bool, bool) {}
bool programActive() { return false; }
bool dirconConnected() { return false; }
void dirconNotify(uint16_t, const uint8_t*, size_t) {}
bool hrBpm(uint8_t&) { return false; }
static bool gHrOn = false;
bool hrConnected() { return gHrOn; }
bool podConnected() { return false; }
bool podPower(int16_t&) { return false; }
void bleWritten(const uint8_t*, size_t) {}

static NimBLEServer gSrv;
static uint32_t gSteps = 0, gStepsPerS = 0, gDist = 0;
static NimBLEConnInfo conn(uint16_t handle, uint16_t timeout = 200, bool paired = true) {
  NimBLEConnInfo i;
  i.handle = handle;
  i.timeout = timeout;
  i.paired = paired;
  return i;
}
static void connected(bool on, uint16_t handle = 1, uint16_t timeout = 200) {
  NimBLEConnInfo i = conn(handle, timeout);
  if (on) {
    NimBLEServer::peers()[handle] = i;
    NimBLEDevice::getAdvertising()->stop();  // the library stops on a connection
    NimBLEServer::callbacks()->onConnect(&gSrv, i);
  } else {
    NimBLEServer::peers().erase(handle);
    NimBLEServer::callbacks()->onDisconnect(&gSrv, i, 0);
  }
}
static NimBLECharacteristic* footpod() {
  for (auto& c : NimBLEService::all())
    if (c.cb == &gFootpodSubscribe) return &c;
  return nullptr;
}
static void subscribe(uint16_t handle) {
  NimBLEConnInfo i = conn(handle);
  footpod()->cb->onSubscribe(footpod(), i, 1);
}
static void pair(uint16_t handle, bool ok = true) {
  NimBLEConnInfo i = conn(handle, 200, ok);
  NimBLEServer::callbacks()->onAuthenticationComplete(i);
}
static void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 20) {
    gNow += 20;
    if (gNow % 100 == 0) gSim.tick(100);
    if (gNow % 1000 == 0 && gReady) {
      gSteps += gStepsPerS;
      gStatus = fitshow::Status();
      gStatus.state = gSim.state;
      gStatus.hasMetrics = true;
      gStatus.speedRaw = (uint8_t)(gSim.kmh * 10 + 0.5f);
      gStatus.incline = (int8_t)(gSim.incline + 0.5f);
      gStatus.steps = gSteps;
      gStatus.distanceRaw = gDist;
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

// ---- sports watches ----

static void treadmill(bool on) {
  gReady = on;
  relayTreadmillReady(on);
}

void test_watch_stays_when_the_treadmill_drops_out() {
  connected(true, 2);
  subscribe(2);
  gDist = 123;
  run(3000);
  TEST_ASSERT_EQUAL(2, gAppConnections);
  treadmill(false);
  TEST_ASSERT_EQUAL(1, gAppConnections);  // the app is let go, the watch stays
  TEST_ASSERT_EQUAL(1, NimBLEServer::peers().count(2));
  TEST_ASSERT_FALSE(NimBLEDevice::getAdvertising()->isAdvertising());
  const int before = footpod()->sent;
  run(10000);
  TEST_ASSERT_INT_WITHIN(1, 10, footpod()->sent - before);  // something every second
  const std::vector<uint8_t> v = footpod()->getValue().v;
  TEST_ASSERT_EQUAL(8, v.size());
  TEST_ASSERT_EQUAL(0, v[1] | v[2]);                  // no speed
  TEST_ASSERT_EQUAL(1230, v[4] | (v[5] << 8));         // the last distance, in 0.1 m
  treadmill(true);
  run(3000);
  TEST_ASSERT_EQUAL(1, NimBLEServer::peers().count(2));
  treadmill(false);
  run(119000);
  TEST_ASSERT_EQUAL(1, NimBLEServer::peers().count(2));
  run(2000);  // it stays away
  TEST_ASSERT_EQUAL(0, NimBLEServer::peers().count(2));
  TEST_ASSERT_EQUAL(0, gAppConnections);
  treadmill(true);
  connected(true);
  gDist = 0;
}

// The library may report the subscription and the pairing before the connection.
void test_watch_that_subscribes_before_it_is_reported() {
  connected(false);
  subscribe(1);
  connected(true);
  TEST_ASSERT_TRUE(relayAppConnected());
  TEST_ASSERT_FALSE(relayAppInControl());
  connected(false);
  connected(true);
  TEST_ASSERT_TRUE(relayAppInControl());  // nothing left of it
}

void test_paired_watch_that_does_not_subscribe_again() {
  connected(true, 2);
  NimBLECharacteristic* f = footpod();
  f->sentTo.clear();
  run(5000);
  TEST_ASSERT_EQUAL(0, f->sentTo[2]);  // a stranger: nothing without a subscription
  TEST_ASSERT_TRUE(relayAppInControl());
  pair(2, false);
  run(5000);
  TEST_ASSERT_EQUAL(0, f->sentTo[2]);  // pairing failed
  pair(2);
  run(1000);
  TEST_ASSERT_EQUAL(0, f->sentTo[2]);  // it still gets the time to subscribe
  run(7000);
  TEST_ASSERT_INT_WITHIN(1, 6, f->sentTo[2]);
  TEST_ASSERT_EQUAL(0, f->sentTo[1]);
  subscribe(2);
  const int n = f->sentTo[2];
  run(5000);
  TEST_ASSERT_EQUAL(n, f->sentTo[2]);  // from now on the normal way
  connected(false, 2);
}

void test_paired_app_is_an_app_once_it_uses_the_treadmill() {
  pair(1);
  TEST_ASSERT_FALSE(relayAppInControl());
  NimBLEConnInfo i = conn(1);
  gFtmsCp->setValue((const uint8_t*)"\0", 1);
  gFtmsCp->cb->onWrite(gFtmsCp, i);
  TEST_ASSERT_TRUE(relayAppInControl());
  treadmill(false);
  TEST_ASSERT_EQUAL(0, gAppConnections);
  treadmill(true);
  connected(true);
}

void test_slow_advertising_while_connected() {
  NimBLEAdvertising* a = NimBLEDevice::getAdvertising();
  run(6000);
  TEST_ASSERT_TRUE(a->isAdvertising());  // an app can still join
  TEST_ASSERT_EQUAL(1600, a->lo);
  TEST_ASSERT_EQUAL(1600, a->hi);
  connected(false);
  run(100);
  TEST_ASSERT_TRUE(a->isAdvertising());
  TEST_ASSERT_EQUAL(0, a->lo);  // normal again, at once
  TEST_ASSERT_EQUAL(0, a->hi);
  connected(true);
}

void test_watch_is_asked_for_more_time() {
  auto& asked = NimBLEServer::asked();
  asked.clear();
  gNoAnswer = 0;
  run(20000);
  TEST_ASSERT_EQUAL(0, asked.size());  // apps are left alone
  connected(true, 2, 600);
  subscribe(2);
  run(20000);
  TEST_ASSERT_EQUAL(0, asked.size());  // has enough already
  connected(false, 2);
  connected(true, 2);
  subscribe(2);
  run(4000);
  TEST_ASSERT_EQUAL(0, asked.size());
  run(30000);
  TEST_ASSERT_EQUAL(1, asked.size());  // once
  TEST_ASSERT_EQUAL(2, asked[0].handle);
  TEST_ASSERT_EQUAL(600, asked[0].timeout);
  TEST_ASSERT_EQUAL(24, asked[0].lo);
  TEST_ASSERT_EQUAL(80, asked[0].hi);
  NimBLEConnInfo i = conn(2, 600);
  NimBLEServer::callbacks()->onConnParamsUpdate(i);
  connected(false, 2);
  connected(true, 2);  // answered: asked again on the next connection
  subscribe(2);
  run(7000);
  TEST_ASSERT_EQUAL(2, asked.size());
  for (size_t n : {3, 3}) {  // leaves without an answer: one more try, then never again
    connected(false, 2);
    connected(true, 2);
    subscribe(2);
    run(20000);
    TEST_ASSERT_EQUAL(n, asked.size());
  }
  connected(false, 2);
}

void test_cadence_counts_one_leg() {
  String err;
  subscribe(1);
  TEST_ASSERT_TRUE(controlStart("", 5, err));
  gStepsPerS = 2;  // 120 steps/min
  run(30000);
  TEST_ASSERT_INT_WITHIN(1, 60, footpod()->getValue().v[3]);
  gStepsPerS = 0;
  controlStop(false, "test");
}

void test_room_for_a_sensor() {
  TEST_ASSERT_TRUE(relayRoomForSensor());  // treadmill + app
  connected(true, 2);
  subscribe(2);
  TEST_ASSERT_FALSE(relayRoomForSensor());
  connected(false, 1);
  treadmill(false);
  TEST_ASSERT_TRUE(relayRoomForSensor());  // the watch waits, one stays free for the treadmill
  gHrOn = true;
  TEST_ASSERT_FALSE(relayRoomForSensor());
  gHrOn = false;
  treadmill(true);
  connected(false, 2);
  connected(true);
}

void test_manual_incline() {
  cfg.inclineMode = INC_HAND;
  cfg.manualInclinePct = 6.0f;
  cfg.runPower = true;
  cfg.weightKg = 75;
  emuSetupValues();
  // 2ACC: inclination supported (bit 3 = 0x08), inclination target NOT supported (byte 4 bit 1 = 0x02 cleared)
  TEST_ASSERT_TRUE((gReadable[0x2acc]->value.v[0] & 0x08) != 0);
  TEST_ASSERT_TRUE((gReadable[0x2acc]->value.v[4] & 0x02) == 0);
  send({0x00});
  send({0x07});
  run(8000);
  speed(5);
  run(12000);
  incline(12);  // ignored when manual incline is enabled
  run(4000);
  belt(5, 0);
  ftms::TreadmillData t;
  TEST_ASSERT_TRUE(ftms::parseTreadmillData(gFtmsData->value.data(), gFtmsData->value.size(), t));
  TEST_ASSERT_TRUE(t.hasIncline);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6.0f, t.inclinePct);
  // Power at 5 km/h, 75 kg, 6% is roughly double flat (~124 W vs ~62 W)
  TEST_ASSERT_TRUE(estimatedPowerW() > 110);
  cfg.inclineMode = INC_AUTO;
  cfg.manualInclinePct = 0.0f;
  cfg.runPower = false;
  emuSetupValues();
}

// A treadmill with an incline motor and manual incline on: the bridge leaves its incline alone. FitShow's speed command
// always carries an incline.
void test_manual_incline_leaves_the_motor_alone() {
  send({0x00});
  send({0x07});
  run(8000);
  for (int i = 0; i < 4; i++) gSim.button("up");
  run(15000);
  belt(1, 4);
  cfg.inclineMode = INC_HAND;
  cfg.manualInclinePct = 9;
  relaySettingsChanged();
  speed(5);  // an FTMS app
  run(15000);
  belt(5, 4);
  String err;
  connected(false);
  TEST_ASSERT_TRUE(controlSetTarget(6, 0, err));  // the web page
  run(15000);
  belt(6, 4);
  connected(true);
  // The FitShow app reads 9 % and sends it back with a new speed.
  const uint8_t p[] = {fitshow::CMD_CONTROL, 0x02, 70, 9};
  uint8_t f[fitshow::kMaxFrame];
  NimBLEConnInfo i = conn(1);
  gFff2->setValue(f, fitshow::buildFrame(p, sizeof(p), f, sizeof(f)));
  gFff2->cb->onWrite(gFff2, i);
  run(15000);
  belt(7, 4);
  cfg.inclineMode = INC_NONE;  // no incline at all: apps read 0, the motor stays too
  relaySettingsChanged();
  speed(5);
  run(15000);
  belt(5, 4);
  ftms::TreadmillData t;
  TEST_ASSERT_TRUE(ftms::parseTreadmillData(gFtmsData->value.data(), gFtmsData->value.size(), t));
  TEST_ASSERT_EQUAL_FLOAT(0, t.inclinePct);
  cfg.inclineMode = INC_AUTO;
  cfg.manualInclinePct = 0;
  relaySettingsChanged();
}

// Saving a setting during a workout: apps keep the training status.
void test_settings_during_a_workout() {
  send({0x00});
  send({0x07});
  run(8000);
  TEST_ASSERT_EQUAL(0x0D, gFtmsTraining->getValue().v[1]);
  relaySettingsChanged();
  TEST_ASSERT_EQUAL(0x0D, gFtmsTraining->getValue().v[1]);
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
  RUN_TEST(test_watch_stays_when_the_treadmill_drops_out);
  RUN_TEST(test_watch_that_subscribes_before_it_is_reported);
  RUN_TEST(test_paired_watch_that_does_not_subscribe_again);
  RUN_TEST(test_paired_app_is_an_app_once_it_uses_the_treadmill);
  RUN_TEST(test_slow_advertising_while_connected);
  RUN_TEST(test_watch_is_asked_for_more_time);
  RUN_TEST(test_cadence_counts_one_leg);
  RUN_TEST(test_room_for_a_sensor);
  RUN_TEST(test_manual_incline);
  RUN_TEST(test_manual_incline_leaves_the_motor_alone);
  RUN_TEST(test_settings_during_a_workout);
  return UNITY_END();
}
