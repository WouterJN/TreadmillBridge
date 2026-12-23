// Control of treadmills with a protocol of their own (src/treadmill_brands.cpp, through src/control.cpp).
// Run on the laptop: pio test -e native -f test_brand_control
#include <unity.h>

#include "Arduino.h"
#include "../../src/control.cpp"
#define hex brandHex  // both files have helpers of their own
#include "../../src/treadmill_brands.cpp"
#undef hex

uint32_t gNow = 100000;
Settings cfg;

namespace tmi {  // what treadmill.cpp defines in the firmware
std::string gTargetName = "PITPAT-T01";
float gRangeMaxSpeed = 0, gBrDistM = 0;
int gRangeMaxIncline = -1, gSpStep = 0, gSpIncStep = 0, gBrIncline = 0;
static NimBLEClient theClient;
NimBLEClient* gClient = &theClient;
const NimBLEUUID kMchpService, kMchpWrite, kMchpNotify, kNautilusWrite;
Status gLastStatus;
uint32_t gLastStatusMs = 0, gConnectedAt = 0, gFramesRx = 0, gLastFtmsMs = 0, gKsSpeedAt = 0, gBrRxAt = 0, gHnkReadyAt = 0,
         gEchPollAt = 0, gSpDistAt = 0, gBrLastTx = 0, gBrMs = 0, gBrSecsAt = 0, gBrNextTx = 0;
bool gWarnedSilent = true, gKrFirst = true, gKrRemote = false, gKrFtmsCtl = false, gSpxP3 = false, gBrWithResponse = false,
     gEchS4 = false, gEsang = false, gBrFramed = false, gBrLogged = false;
NimBLERemoteCharacteristic *gFtmsCp = nullptr, *gGfitKeep = nullptr, *gBrWrite = nullptr;
const char* const kBrandNames[] = {"", "PitPat", "Sperax", "Domyos", "Spirit", "Nautilus", "Echelon", "Eslinker", "Merach",
                                   "RZ_TreadMil", "GFit", "LJJ (HNK)", "Sole", "KingSmith", "True", "LifeSpan", "Focus",
                                   "Pafers", "KICKR RUN", "Octane", "Foot sensor", "Bowflex", "iFit Wi-Fi", "Simulator"};
brands::octane::Assembler gOctAsm;
brands::bowflex::Kind gBfKind = brands::bowflex::T216;
brands::truetm::Kind gTrueKind = brands::truetm::TRUE_;
brands::lifespan::Query gLsQuery = brands::lifespan::Q_NONE;
uint8_t gLsPoll = 0, gKsStartTries = 0, gKsSpeedTries = 0, gBrCounter = 0;
brands::sole::Info gSoleInfo;
brands::ks1234::Lines gKsLines;
brands::ks1234::State gKsState;
brands::Reading gBrCur, gBrLast;
brands::spirit::Model gSpiritModel = brands::spirit::XT_OTHER;
Brand gBrand = BR_NONE;
brands::sperax::Assembler gSpxAsm;
brands::domyos::Joiner gDomJoin;
std::deque<brands::Write> gBrQueue;
uint16_t gBrTarget100 = 100;
bool subscribe(NimBLERemoteCharacteristic*, NimBLERemoteCharacteristic::notify_callback) { return true; }
String brandHex(const uint8_t*, size_t) { return ""; }
void onBrand(NimBLERemoteCharacteristic*, uint8_t*, size_t, bool) {}
void onBrandMain(NimBLERemoteCharacteristic*, uint8_t*, size_t, bool) {}
}  // namespace tmi

void logf(const char*, ...) {}
bool treadmillConnected() { return true; }
bool treadmillHasFitshow() { return true; }
bool treadmillHasFtmsControl() { return false; }
const char* treadmillBrand() { return tmi::kBrandNames[tmi::gBrand]; }
bool treadmillRange(float&, int&) { return false; }
bool treadmillLastStatus(fitshow::Status& s, uint32_t& age) {
  return s = tmi::gLastStatus, age = gNow - tmi::gLastStatusMs, true;
}
bool treadmillLastFtms(ftms::TreadmillData&, uint32_t&) { return false; }
bool treadmillFitshowControl(const uint8_t* p, size_t n) { return tmi::brControl(p, n); }
bool treadmillFtmsControl(const uint8_t*, size_t) { return false; }
bool relayAppConnected() { return false; }
bool relayAppInControl() { return false; }
void programUserTarget(float, int, bool, bool) {}

// A PitPat pad: 3 s countdown, then to the speed asked for. framed: 4D 00 <counter> <length> in front of every command.
static bool gFramed = true;
static struct {
  bool on = false;
  uint32_t since = 0;
  float speed = 0, goal = 0, highestGoal = 0;
  int incline = 0, highestIncline = 0, stops = 0;
} gPad;
void bleWritten(const uint8_t* d, size_t n) {
  if (n < 23) return;  // status requests
  TEST_ASSERT_EQUAL_UINT32(gFramed ? 27 : 23, n);
  const uint8_t* p = gFramed ? d + 4 : d;
  if (p[12] == brands::pitpat::CMD_RUN) {
    if (!gPad.on && p[8] == 1) gPad.on = true, gPad.since = gNow;
    if (!gPad.on) return;
    gPad.goal = (p[6] << 8 | p[7]) / 1000.0f;
    gPad.incline = p[9];
    if (gPad.goal > gPad.highestGoal) gPad.highestGoal = gPad.goal;
    if (gPad.incline > gPad.highestIncline) gPad.highestIncline = gPad.incline;
  } else {
    gPad.on = false;
    gPad.stops++;
  }
}
static void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 20) {
    gNow += 20;
    const bool countdown = gPad.on && gNow - gPad.since < 3000;
    if (gNow % 100 == 0) {
      const float goal = gPad.on && !countdown ? gPad.goal : 0;
      gPad.speed = gPad.speed < goal ? fminf(goal, gPad.speed + 0.1f) : fmaxf(goal, gPad.speed - 0.1f);
    }
    if (gNow % 1000 == 0) {
      brands::Reading r;
      r.state = countdown ? 2 : gPad.speed > 0 ? 3 : 0;
      r.speed100 = (uint16_t)(gPad.speed * 100 + 0.5f);
      r.incline = (int8_t)gPad.incline;
      tmi::brReading(r);
    }
    tmi::brLoop(gNow);
    controlLoop();
  }
}

void setUp() {
  gPad = {};
  tmi::setupBrand(tmi::BR_PITPAT);
  TEST_ASSERT_EQUAL_INT(tmi::BR_PITPAT, tmi::gBrand);
  tmi::gBrFramed = gFramed;
}
void tearDown() {}

static void workouts() {
  String err;
  TEST_ASSERT_TRUE(controlStart("", 1, err));
  run(8000);
  TEST_ASSERT_EQUAL_STRING("running", controlPhase());
  TEST_ASSERT_TRUE(controlSetTarget(6, 8, err));
  run(20000);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6, gPad.speed);
  TEST_ASSERT_EQUAL_INT(8, gPad.incline);
  controlStop(false, "test");
  run(1500);
  TEST_ASSERT_GREATER_THAN(0, gPad.stops);  // STOP arrives, and at once
  run(30000);
  TEST_ASSERT_EQUAL_FLOAT(0, gPad.speed);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
  // the next workout begins at its own speed, never at that of the one before
  gPad.highestGoal = 0;
  gPad.highestIncline = 0;
  TEST_ASSERT_TRUE(controlStart("", 1.5f, err));
  run(20000);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 1.5f, gPad.speed);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 1.5f, gPad.highestGoal);
  TEST_ASSERT_EQUAL_INT(0, gPad.highestIncline);
  controlStop(false, "test");
  run(30000);
  TEST_ASSERT_EQUAL_STRING("idle", controlPhase());
}

void test_pitpat_with_frames() { workouts(); }
void test_pitpat_without_frames() { workouts(); }

int main(int, char**) {
  cfg.maxSpeed = 18;
  cfg.maxIncline = 15;
  cfg.startSpeed = 1;
  cfg.autoStop = cfg.requireArm = false;
  cfg.maxRunMin = 0;
  UNITY_BEGIN();
  RUN_TEST(test_pitpat_with_frames);
  gFramed = false;
  RUN_TEST(test_pitpat_without_frames);
  return UNITY_END();
}
