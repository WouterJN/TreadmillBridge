// Relay: the bridge as a Bluetooth server that apps take for the treadmill.
//
// - Advertising: the treadmill's own advertisement (captured while scanning, name replaced by the bridge name),
//   plus FTMS / footpod in the scan response when needed. Only while the treadmill is connected; again after an
//   app leaves. Slower while something is connected: the radio is shared with those connections and Wi-Fi.
// - Watches that only read the footpod stay connected for a while when the treadmill drops out; apps are let go.
// - GATT: 180A (values copied from the treadmill), FitShow FFF0 (FFF1 notify / FFF2 write), FTMS 0x1826, and
//   optionally Heart Rate 0x180D (strap), RSC 0x1814 (the bridge as a footpod) and the Wahoo run service (Zwift).
// - Two FTMS modes: passthrough (the treadmill's FTMS 1:1, relayFromTreadmill) or translated (gEmulate: FTMS made
//   from the FitShow status in emuLoop, the app's control point turned into FitShow commands in emuControlPoint) for
//   treadmills without FTMS: FitShow-only, WalkingPad, brands, iFit Wi-Fi.
// - App writes arrive in the BLE host task (callbacks) and are only queued; relayLoop() sends them on in the loop.
// The same FTMS data and control point also serve DIRCON (Wi-Fi) apps through dircon.cpp.

#include "relay.h"

#include <NimBLEDevice.h>
#include <freertos/queue.h>

#include <atomic>
#include <map>

#include "adv_build.h"
#include "config.h"
#include "fitshow.h"
#include "json.h"
#include "log.h"
#include "program.h"
#include "safety.h"
#include "settings.h"
#include "control.h"
#include "dircon.h"
#include "workout.h"
#include "ftms.h"
#include "hr.h"
#include "pod.h"
#include "rsc.h"
#include "treadmill.h"

namespace {

// Where an app write goes (AppWrite.target). Treadmill packet sources: TreadmillSource in treadmill.h.
enum : uint8_t { TO_FITSHOW = 0, TO_FTMS_CP = 1, TO_WAHOO = 2 };

struct AppWrite {
  uint8_t target;
  uint8_t len;
  uint8_t data[64];
};

NimBLEServer* gServer = nullptr;
NimBLECharacteristic* gFff1 = nullptr;  // notify → app
NimBLECharacteristic* gFff2 = nullptr;  // app writes
NimBLECharacteristic* gFtmsData = nullptr;
NimBLECharacteristic* gFtmsMachine = nullptr;
NimBLECharacteristic* gFtmsTraining = nullptr;
NimBLECharacteristic* gFtmsCp = nullptr;
std::map<uint16_t, NimBLECharacteristic*> gReadable;  // 180A + FTMS read-only values, filled from the treadmill
uint8_t gRaw2acc[8] = {};
size_t gRaw2accLen = 0;

QueueHandle_t gAppQueue = nullptr;
volatile int gAppConnections = 0;
bool gTreadmillReady = false;
bool gAdvertising = false;
uint8_t gAdvRaw[62];  // the treadmill's advertisement as scanned, with its scan response
size_t gAdvLen = 0;
uint32_t gAppTx = 0, gAppRx = 0;
volatile uint32_t gLastFitshowWrite = 0;  // when an app last wrote to FFF2
volatile uint16_t gAppMtu = 23;           // smallest MTU of the connected apps
NimBLECharacteristic* gHrMeasure = nullptr;  // own Heart Rate service (setting hr_to_apps)
NimBLECharacteristic* gRscMeasure = nullptr; // own Running Speed and Cadence service = footpod (setting footpod)
bridge::CadenceMeter gCadence;

// The ESP32's Bluetooth controller holds at most 3 connections: the treadmill, the heart-rate strap, the foot sensor,
// apps and watches all share them.
constexpr int kMaxBleConnections = 3;
int bleSlotsUsed() {
  return gAppConnections + (treadmillConnected() ? 1 : 0) + (hrConnected() ? 1 : 0) + (podConnected() ? 1 : 0);
}

// Which connections only read the footpod: sports watches. They do not run the belt, so START and programs stay allowed.
// A watch subscribes to the footpod, or is paired and comes back without subscribing again. Whoever subscribes to the
// treadmill's own data or writes a command is an app. One bit per connection handle; written by the BLE task, read by
// the loop. Only cleared when the connection ends: the library may report a subscription or the pairing before it
// reports the connection itself.
std::atomic<uint32_t> gReadsFootpod{0}, gUsesTreadmill{0}, gPaired{0};
uint32_t bitOf(uint16_t handle) { return handle < 32 ? 1u << handle : 0; }
uint32_t connBit(const NimBLEConnInfo& i) { return bitOf(i.getConnHandle()); }
uint32_t watches() { return (gReadsFootpod.load() | gPaired.load()) & ~gUsesTreadmill.load(); }

// The Bluetooth connection as the other side set it up: for the log.
String linkText(const NimBLEConnInfo& i) {
  return "interval " + String(i.getConnInterval() * 1.25f, 1) + " ms, given up after " + String(i.getConnTimeout() / 100.0f, 1) +
         " s without contact";
}

// Sports watches: asked once per connection for more time without contact before it is given up, and a calm interval.
// Only a request: the watch decides. When it twice leaves instead of answering, it is not asked again until a restart.
constexpr uint16_t kLinkTimeoutWatch = 600;               // 10 ms
constexpr uint32_t kAskAfterMs = 5000, kAskFailMs = 60000;  // after pairing and discovery; the answer takes 40 s at most
std::atomic<uint32_t> gFresh{0}, gAsked{0}, gAnswered{0}, gAskedAt{0};
std::atomic<int> gNoAnswer{0};  // in a row

void askWatch(uint16_t handle) {
  const NimBLEConnInfo i = gServer->getPeerInfoByHandle(handle);
  gAsked |= bitOf(handle);
  if (gNoAnswer >= 2 || i.getConnTimeout() == 0 || i.getConnTimeout() >= 500) return;
  const uint16_t lo = max<uint16_t>(i.getConnInterval(), 24), hi = max<uint16_t>(lo, 80);  // 30-100 ms, or what it has
  gAnswered &= ~bitOf(handle);
  gAskedAt = millis();
  logf("RELAY: asking the watch for %.1f s without contact (now %.1f s)", kLinkTimeoutWatch / 100.0f, i.getConnTimeout() / 100.0f);
  gServer->updateConnParams(handle, lo, hi, i.getConnLatency() <= 4 ? i.getConnLatency() : 0, kLinkTimeoutWatch);
}

// The bridge as a footpod for sports watches (setting footpod): once a second speed and distance from the treadmill,
// cadence from its step counter. While the treadmill is away: speed 0 and the last distance.
void footpodLoop() {
  static uint32_t last = 0;
  if (!gRscMeasure || gAppConnections == 0 || millis() - last < 1000) return;
  last = millis();
  ftms::TreadmillData t;
  fitshow::Status s;
  uint32_t ageT = 0, ageS = 0;
  bool haveT = treadmillLastFtms(t, ageT) && ageT < 3000;
  bool haveS = treadmillLastStatus(s, ageS) && ageS < 3000 && s.hasMetrics;
  float kmh = haveT && t.hasSpeed ? t.speedKmh : (haveS ? s.speedKmh() : 0);
  bool haveDist = (haveT && t.hasDistance) || haveS;
  uint32_t dist = haveT && t.hasDistance ? t.distanceM : (haveS ? s.distanceRaw : 0);
  static bool hadDist = false;
  static uint32_t lastDist = 0;
  if (haveDist) hadDist = true, lastDist = dist;
  uint8_t cadence = haveS ? gCadence.update(s.steps, millis()) : 0;
  if (kmh <= 0) cadence = 0;
  uint8_t m[8];
  size_t n = bridge::rscMeasurement(kmh, bridge::rscCadence(cadence), hadDist, lastDist, m);
  gRscMeasure->setValue(m, n);
  gRscMeasure->notify();  // to those that subscribed

  static uint32_t since[32] = {0};  // when a connection turned out to be a watch
  for (uint16_t h : gServer->getPeerDevices()) {
    const uint32_t bit = bitOf(h);
    if (!bit) continue;
    if (gFresh.fetch_and(~bit) & bit) since[h] = 0;
    if (!(watches() & bit)) continue;
    if (!since[h]) since[h] = last ? last : 1;
    const uint32_t known = last - since[h];
    // A paired watch that came back does not always subscribe again, and leaves when nothing comes.
    if (!(gReadsFootpod & bit) && known >= 2000) gRscMeasure->notify(m, n, h);
    if (!(gAsked & bit) && known >= kAskAfterMs) askWatch(h);
  }
}

bool anyClient() { return gAppConnections > 0 || dirconConnected(); }

// Payload size a Bluetooth app can take in one notification.
size_t bleMax() { return (size_t)gAppMtu - 3; }

// Running power for apps (setting run_power): the foot sensor's measured power when there is one, else the estimate
// from speed, incline and the weight setting. forceN = power / belt speed. False when the setting is off.
bool powerNow(float kmh, float inclinePct, int16_t& forceN, int16_t& powerW) {
  if (!cfg.runPower) return false;
  int16_t measured;
  float p = podPower(measured) ? (float)measured : workout::runningPowerW(kmh, inclinePct, (float)cfg.weightKg);
  float v = kmh / 3.6f;
  powerW = (int16_t)(p + 0.5f);
  forceN = v > 0.1f ? (int16_t)(p / v + 0.5f) : 0;
  return true;
}

// Strap heart rate for the apps: only when the setting is on and the strap sends fresh values.
bool strapForApps(uint8_t& bpm) { return cfg.hrToApps && hrBpm(bpm) && bpm > 0; }

// ---- FTMS made from FitShow (treadmills without FTMS, or ftms_mode = translate) ----
bool gEmulate = false;
struct Emu {
  // Targets that came while the belt stood still: sent once it runs, but only after a START of the app itself. A belt
  // started later on the console must not run off to a speed that an app asked for some time ago.
  float wantSpeed = 0;   // km/h, 0 = none
  int wantIncline = -1;  // -1 = none
  int startStep = 0;  // 0 idle, 1 user data sent, 2 start sent (waiting for RUNNING)
  uint32_t stepAt = 0, lastData = 0;
  bool running = false;
  uint8_t training = 0x01;
} gEmu;

void put16(uint8_t* b, size_t& n, uint16_t v) { b[n++] = v & 0xFF; b[n++] = v >> 8; }

// Forgets a start or a target that was not carried out: the app is gone, stopped, or the belt did not start.
void emuForget() {
  gEmu.startStep = 0;
  gEmu.wantSpeed = 0;
  gEmu.wantIncline = -1;
}

// A target of the app for a running belt: through control.cpp, which keeps the other value as it is (also when it was
// changed on the console, or is still on its way there after the command before this one).
bool emuTarget(bool haveSpeed, float speed, bool haveIncline, int incline) {
  float spd;
  int inc;
  String err;
  controlCurrent(spd, inc);
  if (controlSetTarget(haveSpeed ? speed : spd, haveIncline ? incline : inc, err)) return true;
  logf("RELAY/FTMS: target refused: %s", err.c_str());
  return false;
}

void emuSetValue(NimBLECharacteristic* c, const uint8_t* d, size_t n) { if (c) c->setValue(d, n); }

void emuSetupValues() {  // also after a change of the settings, perhaps during a workout
  // Fitness Machine Feature: total distance, inclination, expended energy, heart rate, elapsed time;
  // target settings: speed (+ inclination unless manual incline is on).
  // (+ force on belt and power output, bit 15, with the running power setting)
  const uint8_t feat[8] = {0x0C, (uint8_t)(0x16 | (cfg.runPower ? 0x80 : 0)), 0x00, 0x00,
                           (uint8_t)(cfg.fixedIncline() ? 0x01 : 0x03), 0x00, 0x00, 0x00};
  emuSetValue(gReadable[0x2acc], feat, sizeof(feat));
  uint8_t b[6];
  size_t n = 0;
  put16(b, n, 100);                                       // min 1.0 km/h (0.01 km/h units)
  put16(b, n, (uint16_t)(controlMaxSpeed() * 100 + 0.5f));
  put16(b, n, 10);                                        // step 0.1 km/h
  emuSetValue(gReadable[0x2ad4], b, n);
  n = 0;
  uint16_t maxInc10 = cfg.fixedIncline() ? (uint16_t)lroundf(cfg.fixedInclinePct() * 10.0f)
                                        : (uint16_t)(controlMaxIncline() * 10);
  put16(b, n, 0);                                         // incline 0 ..
  put16(b, n, maxInc10);                                  // .. max (0.1 % units)
  put16(b, n, cfg.fixedIncline() ? 1 : 10);                // step 0.1 % (manual) or 1 %
  emuSetValue(gReadable[0x2ad5], b, n);
}

void apply2acc() {
  auto it = gReadable.find(0x2acc);
  if (it == gReadable.end() || !gRaw2accLen) return;
  uint8_t f[8];
  memcpy(f, gRaw2acc, gRaw2accLen);
  if (gRaw2accLen >= 2) {
    if (cfg.fixedIncline()) {
      f[0] |= 0x08;  // bit 3: inclination supported
      if (gRaw2accLen >= 5) f[4] &= ~0x02;  // bit 1 of target settings: inclination target not supported
    }
    if (cfg.hrToApps) f[1] |= 0x04;   // bit 10: heart rate measurement supported
    if (cfg.runPower) f[1] |= 0x80;   // bit 15: force on belt and power output supported
  }
  it->second->setValue(f, gRaw2accLen);
}

void cpReply(uint8_t op, uint8_t result) {
  uint8_t r[3] = {0x80, op, result};
  gFtmsCp->setValue(r, 3);
  gFtmsCp->indicate();
  dirconNotify(0x2ad9, r, 3);
}

void machineStatus(std::initializer_list<uint8_t> bytes) {
  uint8_t b[4];
  size_t n = 0;
  for (uint8_t x : bytes) b[n++] = x;
  gFtmsMachine->setValue(b, n);
  gFtmsMachine->notify();
  dirconNotify(0x2ada, b, n);
}

void fsControl(std::initializer_list<uint8_t> bytes) {
  uint8_t b[12];
  size_t n = 0;
  for (uint8_t x : bytes) b[n++] = x;
  treadmillFitshowControl(b, n);
}

// An FTMS control point command from the app, translated to FitShow.
void emuControlPoint(const uint8_t* d, size_t n) {
  if (!n) return;
  uint8_t op = d[0];
  if (!treadmillHasFitshow()) return cpReply(op, 0x05);  // not permitted: no treadmill
  fitshow::Status s;
  uint32_t age;
  bool haveS = treadmillLastStatus(s, age) && age < 3000;
  switch (op) {
    case 0x00:  // request control
    case 0x01:  // reset
      return cpReply(op, 0x01);
    case 0x02: {  // target speed, uint16 0.01 km/h
      if (n < 3) return cpReply(op, 0x03);
      const float sp = (d[1] | (d[2] << 8)) / 100.0f;
      logf("RELAY/FTMS: app target speed %.1f km/h%s", sp, gEmu.running ? "" : " (after start)");
      if (!gEmu.running) {
        gEmu.wantSpeed = sp;
      } else if (sp < 0.5f) {  // "0 km/h": as it is, for the treadmill to deal with (many stop)
        fsControl({fitshow::CMD_CONTROL, 0x02, 0, (uint8_t)(haveS && s.incline > 0 ? s.incline : 0)});
      } else if (!emuTarget(true, sp, false, 0)) {
        return cpReply(op, 0x04);  // operation failed
      }
      return cpReply(op, 0x01);
    }
    case 0x03: {  // target incline, sint16 0.1 %
      if (cfg.fixedIncline()) return cpReply(op, 0x02);  // op code not supported
      if (n < 3) return cpReply(op, 0x03);
      int v = (int16_t)(d[1] | (d[2] << 8));
      int inc = (v + 5) / 10;
      if (inc < 0) inc = 0;
      if (inc > controlMaxIncline()) inc = controlMaxIncline();
      logf("RELAY/FTMS: app target incline %d%s", inc, gEmu.running ? "" : " (after start)");
      if (!gEmu.running) gEmu.wantIncline = inc;
      else if (!emuTarget(false, 0, true, inc)) return cpReply(op, 0x04);
      return cpReply(op, 0x01);
    }
    case 0x07:  // start / resume
      if (!gEmu.running && gEmu.startStep == 0 && haveS && s.state == fitshow::STATE_PAUSED) {
        fsControl({fitshow::CMD_CONTROL, fitshow::CTRL_START, 0, 0, 0, 0, 0, 0, 0, 0});  // resume: no user data
        gEmu.startStep = 2;
        gEmu.stepAt = millis();
        logf("RELAY/FTMS: app RESUME");
      } else if (!gEmu.running && gEmu.startStep == 0) {
        // brand treadmills start at the speed asked for last: that must not be the one of the workout before
        if (*treadmillBrand()) {
          const float sp = gEmu.wantSpeed >= 1.0f ? min(gEmu.wantSpeed, controlMaxSpeed()) : 1.0f;
          fsControl({fitshow::CMD_CONTROL, 0x02, (uint8_t)(sp * 10 + 0.5f), (uint8_t)max(gEmu.wantIncline, 0)});
        }
        fsControl({fitshow::CMD_CONTROL, 0x00, 0x00, 0x00, 110, 30, 75, 170});  // user data, as the FitShow app does
        gEmu.startStep = 1;
        gEmu.stepAt = millis();
        logf("RELAY/FTMS: app START");
      }
      return cpReply(op, 0x01);
    case 0x08: {  // stop (01) / pause (02)
      bool pause = n >= 2 && d[1] == 0x02;
      fsControl({fitshow::CMD_CONTROL, pause ? fitshow::CTRL_PAUSE : fitshow::CTRL_STOP});
      emuForget();
      logf("RELAY/FTMS: app %s", pause ? "PAUSE" : "STOP");
      machineStatus({0x02, (uint8_t)(pause ? 0x02 : 0x01)});
      return cpReply(op, 0x01);
    }
    default:
      return cpReply(op, 0x02);  // op code not supported
  }
}

// Once a second while an app is connected: FTMS treadmill data + status, made from the FitShow status.
void emuLoop() {
  uint32_t now = millis();
  if (gEmu.startStep == 1 && now - gEmu.stepAt > 400) {
    fsControl({fitshow::CMD_CONTROL, 0x01, 0, 0, 0, 0, 0, 0, 0, 0});
    gEmu.startStep = 2;
    gEmu.stepAt = now;
  }
  if (now - gEmu.lastData < 1000) return;
  gEmu.lastData = now;
  fitshow::Status s;
  uint32_t age;
  bool haveS = treadmillLastStatus(s, age) && age < 3000;
  bool running = haveS && s.hasMetrics && (s.state == 3 || s.speedRaw > 0);
  if (running != gEmu.running) {
    gEmu.running = running;
    if (running) {
      machineStatus({0x04});  // started or resumed by the user
      const bool speed = gEmu.wantSpeed >= 0.5f, incline = gEmu.wantIncline >= 0;
      if (gEmu.startStep && (speed || incline)) emuTarget(speed, gEmu.wantSpeed, incline, gEmu.wantIncline);
      emuForget();
    } else {
      machineStatus({0x02, (uint8_t)(haveS && s.state == fitshow::STATE_PAUSED ? 0x02 : 0x01)});  // paused / stopped
    }
  }
  if (gEmu.startStep == 2 && now - gEmu.stepAt > 20000) emuForget();  // never reached RUNNING
  uint8_t training = running ? 0x0D : 0x01;  // manual mode / idle
  if (training != gEmu.training) {
    gEmu.training = training;
    uint8_t ts[2] = {0x00, training};
    gFtmsTraining->setValue(ts, 2);
    gFtmsTraining->notify();
    dirconNotify(0x2ad3, ts, 2);
  }
  // Treadmill Data (2ACD): speed, total distance, inclination + ramp, energy, heart rate, elapsed time
  uint8_t b[24];
  size_t n = 0;
  put16(b, n, 0x058C);
  bool m = haveS && s.hasMetrics;
  put16(b, n, m ? s.speedRaw * 10 : 0);                 // 0.01 km/h
  uint32_t dist = m ? s.distanceRaw : 0;                 // m (same unit the bridge uses everywhere)
  b[n++] = dist & 0xFF; b[n++] = (dist >> 8) & 0xFF; b[n++] = (dist >> 16) & 0xFF;
  const float incPct = cfg.fixedIncline() ? cfg.fixedInclinePct() : (float)(m ? s.incline : 0);
  put16(b, n, (uint16_t)(int16_t)lroundf(incPct * 10.0f));  // 0.1 %
  put16(b, n, cfg.fixedIncline() ? (uint16_t)(int16_t)lroundf(atanf(incPct / 100.0f) * (1800.0f / 3.14159265f)) : 0x7FFF);  // ramp angle
  put16(b, n, m ? s.kcal : 0);
  put16(b, n, 0xFFFF);                                   // kcal per hour: not available
  b[n++] = 0xFF;                                         // kcal per minute: not available
  uint8_t strap = 0;
  b[n++] = strapForApps(strap) ? strap : (m ? s.heartRate : 0);
  put16(b, n, m ? s.seconds : 0);
  int16_t force = 0, power = 0;
  size_t bleN = n;  // Bluetooth apps with the default packet size get it without power
  if (powerNow(m ? s.speedKmh() : 0, incPct, force, power)) {
    b[1] |= 0x10;  // bit 12
    put16(b, n, (uint16_t)force);
    put16(b, n, (uint16_t)power);
    if (n <= bleMax()) bleN = n;
  }
  dirconNotify(0x2acd, b, n);
  if (bleN < n) {
    b[1] &= ~0x10;
  }
  gFtmsData->setValue(b, bleN);
  gFtmsData->notify();
}

String hex(const uint8_t* d, size_t n) {
  char buf[3 * 64 + 1];
  fitshow::toHex(d, n, buf, sizeof(buf));
  return String(buf);
}

// Bluetooth addresses in the log: logs are posted in public, half of it is enough to tell devices apart.
String peer(const NimBLEConnInfo& i) {
  const std::string a = i.getAddress().toString();
  return a.size() == 17 ? String("xx:xx:xx") + a.substr(8).c_str() : String(a.c_str());
}

class SubscribeCallbacks : public NimBLECharacteristicCallbacks {
 public:
  explicit SubscribeCallbacks(std::atomic<uint32_t>& mask) : mask_(mask) {}
  void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) override {
    if (value) mask_ |= connBit(info);
    if (value && &mask_ == &gReadsFootpod) logf("RELAY: footpod in use by %s", peer(info).c_str());
  }

 private:
  std::atomic<uint32_t>& mask_;
};
SubscribeCallbacks gFootpodSubscribe(gReadsFootpod), gTreadmillSubscribe(gUsesTreadmill);

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
    gFresh |= connBit(info);
    gAppConnections++;
    logf("RELAY: app connected (%s): %s", peer(info).c_str(), linkText(info).c_str());
  }
  void onAuthenticationComplete(NimBLEConnInfo& info) override {
    if (info.isEncrypted() && info.isBonded()) gPaired |= connBit(info);
    logf("RELAY: pairing with %s %s%s", peer(info).c_str(), info.isEncrypted() ? "done" : "FAILED",
         info.isBonded() ? ", kept for the next time" : "");
  }
  void onConnParamsUpdate(NimBLEConnInfo& info) override {
    gAnswered |= connBit(info);
    gNoAnswer = 0;
    logf("RELAY: connection of %s is now: %s", peer(info).c_str(), linkText(info).c_str());
  }
  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override {
    gAppMtu = gAppConnections > 1 ? min<uint16_t>((uint16_t)gAppMtu, mtu) : mtu;
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) override {
    if (gAppConnections > 0) gAppConnections--;
    const uint32_t bit = connBit(info);
    const bool watch = watches() & bit;
    if ((gAsked & bit) && !(gAnswered & bit) && gAskedAt && millis() - gAskedAt < kAskFailMs) {
      gAskedAt = 0;
      logf("RELAY: the watch left without an answer%s", ++gNoAnswer >= 2 ? ": not asked again until a restart" : "");
    }
    for (auto* m : {&gReadsFootpod, &gUsesTreadmill, &gPaired, &gAsked, &gAnswered}) *m &= ~bit;
    if (gAppConnections == 0) gAppMtu = 23;
    logf("RELAY: %s disconnected (%s, reason %d)", watch ? "watch" : "app", peer(info).c_str(), reason);
  }
} gServerCallbacks;

// Write callbacks run in the BLE host task: never call the client from here (it could deadlock),
// only queue for relayLoop().
class WriteCallbacks : public NimBLECharacteristicCallbacks {
 public:
  explicit WriteCallbacks(uint8_t target) : target_(target) {}
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) override {
    gUsesTreadmill |= connBit(info);
    NimBLEAttValue v = c->getValue();
    AppWrite w;
    w.target = target_;
    w.len = (uint8_t)(v.size() < sizeof(w.data) ? v.size() : sizeof(w.data));
    memcpy(w.data, v.data(), w.len);
    if (target_ == TO_FITSHOW) gLastFitshowWrite = millis();
    xQueueSend(gAppQueue, &w, 0);
  }

 private:
  uint8_t target_;
};
WriteCallbacks gFitshowWrite(TO_FITSHOW);
WriteCallbacks gFtmsCpWrite(TO_FTMS_CP);
WriteCallbacks gWahooWrite(TO_WAHOO);

// ---------- Zwift hills (beta, setting zwift_incline) ----------
// Zwift sends a running route's gradient to treadmills that offer the Wahoo run service (A026EE0E-…): a write of
// 11 <int16 LE, 0.01 %> on A026E03E. Zwift also sends it as the FTMS "indoor bike simulation" command
// (11 <wind int16> <grade int16, 0.01 %> <crr> <cw>) when the FTMS service has an Indoor Bike Data
// characteristic. Both become an incline target: x hill strength, never below 0, never above the incline limit,
// at most every 2 s. It goes the way an app's incline does (or through control.cpp when the bridge runs the belt);
// a program on the bridge has priority.
int16_t gZwGrade = 0;       // last gradient from Zwift, 0.01 %
bool gZwHave = false;
uint32_t gZwAt = 0, gZwSentAt = 0;
int gZwSent = -1, gZwWant = -1;
bool gZwCtrl = false;        // treadmill FTMS: control requested on this connection
// Treadmill FTMS: replies the treadmill still owes to the bridge's own control point writes. They are not for the
// app; app writes wait meanwhile, so a reply is never taken for the other's.
uint8_t gZwOwed = 0;
uint32_t gZwOwedUntil = 0;
// App control point writes passed to the treadmill whose reply has not come yet (the bridge waits for them).
uint8_t gAppCpOwed = 0;
uint32_t gAppCpAt = 0;

bool zwiftOwed() {
  if (gZwOwed && (int32_t)(millis() - gZwOwedUntil) >= 0) gZwOwed = 0;  // no reply: give up waiting
  return gZwOwed > 0;
}
bool appCpOwed() {
  if (gAppCpOwed && millis() - gAppCpAt > 2000) gAppCpOwed = 0;
  return gAppCpOwed > 0;
}

void zwiftReset() {
  gZwHave = false;
  gZwWant = gZwSent = -1;
  gZwCtrl = false;
}

void zwiftGrade(int16_t g, const char* via) {
  bool first = !gZwHave;
  gZwGrade = g;
  gZwHave = true;
  gZwAt = millis();
  gZwWant = safety::zwiftIncline(g, cfg.zwiftIntensity, controlMaxIncline());
  if (first) logf("ZWIFT: gradient %.1f %% received (%s)", g / 100.0f, via);
}

void zwiftApply() {
  static bool wasReady = false;
  if (!anyClient()) {  // Zwift left: start fresh next time
    if (gZwHave) zwiftReset();
    return;
  }
  if (cfg.fixedIncline()) return;
  if (gTreadmillReady != wasReady) {  // treadmill (re)connected: incline and control are unknown again
    wasReady = gTreadmillReady;
    gZwSent = -1;
    gZwCtrl = false;
  }
  float spd = 0;
  int reportedInc = 0;
  if (!gTreadmillReady || !controlReported(spd, reportedInc) || spd < 0.5f) {
    gZwSent = -1;  // belt stopped: send the incline again once it runs
    return;
  }
  if (gZwWant < 0 || gZwWant == gZwSent) return;
  uint32_t now = millis();
  if (gZwSentAt && now - gZwSentAt < 2000) return;
  if (programActive()) return;  // the program sets the incline
  int inc = gZwWant;
  bool ok = false;
  controlCurrent(spd, reportedInc);  // the speed to keep: what the belt is set to, also while it is still on its way
  if (controlPhaseNow() == Phase::Running || gEmulate) {  // the bridge runs the belt, or translates for the app
    String err;
    ok = controlSetTarget(spd, inc, err, true);
    if (!ok) logf("ZWIFT: incline %d %% refused: %s", inc, err.c_str());
  } else {  // the treadmill's own FTMS: not while it still owes the app (or us) a reply
    if (zwiftOwed() || appCpOwed()) return;
    int16_t v = (int16_t)(inc * 10);
    const uint8_t req[1] = {0x00};
    const uint8_t cp[3] = {0x03, (uint8_t)v, (uint8_t)(v >> 8)};
    gZwOwed = 0;
    if (!gZwCtrl) {  // ask for control once per connection
      if (!treadmillRelayWriteFtmsCp(req, 1)) return;
      gZwOwed++;
      gZwCtrl = true;
    }
    ok = treadmillRelayWriteFtmsCp(cp, 3);
    if (ok) gZwOwed++;
    gZwOwedUntil = now + 1500;
  }
  gZwSentAt = now;
  if (ok) {
    logf("ZWIFT: gradient %.1f %% -> incline %d %%", gZwGrade / 100.0f, inc);
    gZwSent = inc;
  }
}

NimBLECharacteristic* addReadable(NimBLEService* svc, uint16_t uuid) {
  NimBLECharacteristic* c = svc->createCharacteristic(NimBLEUUID(uuid), NIMBLE_PROPERTY::READ);
  gReadable[uuid] = c;
  return c;
}

// Advertises as the treadmill (lib/BridgeUtil/adv_build.h), with the bridge's own name in the scan response. Once a
// second while something is connected (an app still finds it, the connections keep the radio), else at the library's
// normal speed: a watch that looks for its footpod misses a slow one.
constexpr uint16_t kSlowAdv = 1600;  // 0.625 ms
bool gAdvSlow = false;
void startAdvertising() {
  if (!gAdvLen) {
    logf("RELAY: no treadmill advertisement captured yet, not advertising");
    return;
  }
  const bridge::Advert a = bridge::buildAdvert(gAdvRaw, gAdvLen, cfg.footpod);
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData advData, scanData;
  advData.addData(a.main, a.mainLen);
  if (a.scanLen) scanData.addData(a.scan, a.scanLen);
  String name = cfg.bridgeName;
  if (name.length() > a.nameRoom()) name = name.substring(0, a.nameRoom());
  scanData.setName(name.c_str(), name.length() == cfg.bridgeName.length());
  adv->setAdvertisementData(advData);
  adv->setScanResponseData(scanData);
  adv->enableScanResponse(true);
  gAdvSlow = gAppConnections > 0;
  adv->setMinInterval(gAdvSlow ? kSlowAdv : 0);  // 0 = normal
  adv->setMaxInterval(gAdvSlow ? kSlowAdv : 0);
  gAdvertising = adv->start();
  logf("RELAY: advertising as '%s' %s%s%s [%s]", cfg.bridgeName.c_str(), gAdvertising ? "started" : "FAILED", gAdvSlow ? ", slowly" : "",
       !cfg.footpod ? "" : a.footpodInMain ? ", footpod for watches" : ", footpod for watches (scan response only)",
       hex(a.main, a.mainLen).c_str());
}

// How long a watch may wait for a treadmill that dropped out.
constexpr uint32_t kWatchWaitMs = 120000;
uint32_t gTreadmillLostAt = 0;

void dropPeers(uint32_t which) {
  for (uint16_t h : gServer->getPeerDevices())
    if (!bitOf(h) || (which & bitOf(h))) gServer->disconnect(h);
}

void stopAdvertising() {
  NimBLEDevice::getAdvertising()->stop();
  if (gAdvertising) logf("RELAY: advertising stopped");
  gAdvertising = false;
}

}  // namespace

// ---------- public ----------

// Builds the GATT server once at boot (services cannot be added later without a restart, hence the "restart
// needed" settings). Advertising waits for relayTreadmillReady(true).
void relaySetup() {
#if RELAY_ENABLED
  if (!cfg.relayEnabled) {
    logf("RELAY: disabled in settings");
    return;
  }
  gAppQueue = xQueueCreate(16, sizeof(AppWrite));
  gServer = NimBLEDevice::createServer();
  gServer->setCallbacks(&gServerCallbacks, false);
  gServer->advertiseOnDisconnect(false);  // relayLoop() decides when to advertise

  // Device Information: values are copied from the treadmill on every connect.
  NimBLEService* info = gServer->createService(NimBLEUUID((uint16_t)0x180a));
  for (uint16_t u : {0x2a51, 0x2a5d, 0x2a25, 0x2a23, 0x2a46, 0x2a29, 0x2a24, 0x2a27, 0x2a28}) addReadable(info, u);

  // FitShow: FFF1 notify, FFF2 write-without-response (same properties as the treadmill)
  NimBLEService* fs = gServer->createService(NimBLEUUID((uint16_t)0xfff0));
  gFff1 = fs->createCharacteristic(NimBLEUUID((uint16_t)0xfff1), NIMBLE_PROPERTY::NOTIFY);
  gFff2 = fs->createCharacteristic(NimBLEUUID((uint16_t)0xfff2), NIMBLE_PROPERTY::WRITE_NR);
  gFff1->setCallbacks(&gTreadmillSubscribe);
  gFff2->setCallbacks(&gFitshowWrite);

  // FTMS
  NimBLEService* ftms = gServer->createService(NimBLEUUID((uint16_t)0x1826));
  addReadable(ftms, 0x2acc);
  gFtmsData = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2acd), NIMBLE_PROPERTY::NOTIFY);
  gFtmsTraining = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2ad3), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  gReadable[0x2ad3] = gFtmsTraining;
  gFtmsMachine = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2ada), NIMBLE_PROPERTY::NOTIFY);
  gFtmsCp = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2ad9), NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::INDICATE);
  gFtmsData->setCallbacks(&gTreadmillSubscribe);
  gFtmsCp->setCallbacks(&gFtmsCpWrite);
  for (uint16_t u : {0x2ad4, 0x2ad5, 0x2ad6, 0x2ad8, 0x2ad7}) addReadable(ftms, u);

  // Zwift hills (beta): the Wahoo run service and an Indoor Bike Data characteristic, so Zwift sends the gradient.
  NimBLEService* wahoo = nullptr;
  if (cfg.zwiftIncline) {
    NimBLECharacteristic* bike = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2ad2), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
    const uint8_t idle[12] = {0x64, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    bike->setValue(idle, sizeof(idle));
    wahoo = gServer->createService(NimBLEUUID("A026EE0E-0A7D-4AB3-97FA-F1500F9FEB8B"));
    NimBLECharacteristic* wn = wahoo->createCharacteristic(NimBLEUUID("A026E03D-0A7D-4AB3-97FA-F1500F9FEB8B"),
                                                           NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::NOTIFY);
    const uint8_t zero = 0;
    wn->setValue(&zero, 1);
    NimBLECharacteristic* wc = wahoo->createCharacteristic(NimBLEUUID("A026E03E-0A7D-4AB3-97FA-F1500F9FEB8B"),
                                                           NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::INDICATE);
    wc->setCallbacks(&gWahooWrite);
    logf("RELAY: Zwift hills (beta) on: Wahoo run service offered");
  }

  // Heart Rate service: the strap's heart rate for apps that want a separate heart-rate sensor (e.g. Zwift).
  NimBLEService* hrs = nullptr;
  if (cfg.hrToApps) {
    hrs = gServer->createService(NimBLEUUID((uint16_t)0x180d));
    gHrMeasure = hrs->createCharacteristic(NimBLEUUID((uint16_t)0x2a37), NIMBLE_PROPERTY::NOTIFY);
    NimBLECharacteristic* loc = hrs->createCharacteristic(NimBLEUUID((uint16_t)0x2a38), NIMBLE_PROPERTY::READ);
    const uint8_t chest = 1;
    loc->setValue(&chest, 1);
  }

  // Running Speed and Cadence service: the bridge as a footpod for sports watches.
  NimBLEService* rsc = nullptr;
  if (cfg.footpod) {
    rsc = gServer->createService(NimBLEUUID((uint16_t)0x1814));
    gRscMeasure = rsc->createCharacteristic(NimBLEUUID((uint16_t)0x2a53), NIMBLE_PROPERTY::NOTIFY);
    gRscMeasure->setCallbacks(&gFootpodSubscribe);
    // Some watches (Garmin) pair with a footpod and drop the connection when that is refused: allow pairing without a
    // code, and keep it (the keys stay in the flash).
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    NimBLEDevice::setSecurityAuth(true, false, true);
    NimBLECharacteristic* feat = rsc->createCharacteristic(NimBLEUUID((uint16_t)0x2a54), NIMBLE_PROPERTY::READ);
    const uint8_t f[2] = {0x02, 0x00};  // total distance supported
    feat->setValue(f, 2);
  }

  gServer->start();
  logf("RELAY: GATT server ready, will advertise as '%s' once the treadmill is connected", cfg.bridgeName.c_str());
#else
  logf("RELAY: disabled (RELAY_ENABLED 0)");
#endif
}

void relaySetTreadmillAdvertisement(const uint8_t* payload, size_t len) {
  gAdvLen = min(len, sizeof(gAdvRaw));
  memcpy(gAdvRaw, payload, gAdvLen);
}

void relaySetValue(uint16_t uuid16, const uint8_t* data, size_t len) {
  if (gEmulate && uuid16 >= 0x2acc && uuid16 <= 0x2ada) return;  // our own FTMS values
  auto it = gReadable.find(uuid16);
  if (it == gReadable.end()) return;
  if (len > 128) len = 128;  // names, serials, ranges: never this long; keeps a strange device from filling memory
  if (uuid16 == 0x2acc && len <= sizeof(gRaw2acc)) {
    memcpy(gRaw2acc, data, len);
    gRaw2accLen = len;
    apply2acc();
    return;
  }
  it->second->setValue(data, len);
}

void relaySettingsChanged() {
#if RELAY_ENABLED
  if (!gServer) return;
  if (gEmulate) emuSetupValues();
  else if (gRaw2accLen) apply2acc();
#endif
}

// Treadmill connected / lost. Connected: choose passthrough or translated FTMS and advertise. Lost: stop
// advertising and drop the apps, so they do not keep talking to a dead end. A watch on the footpod stays: it would
// have to look for the bridge again after every short dropout. relayLoop() lets it go when the treadmill stays away.
void relayTreadmillReady(bool ready) {
#if RELAY_ENABLED
  if (!gServer) return;
  if (ready == gTreadmillReady) return;
  gTreadmillReady = ready;
  gTreadmillLostAt = millis();
  if (ready) {
    gEmulate = treadmillHasFitshow() && (!treadmillHasFtms() || cfg.ftmsMode == 1);
    gEmu = Emu{};
    if (gEmulate) {
      emuSetupValues();
      const uint8_t ts[2] = {0x00, 0x01};  // training status: idle
      emuSetValue(gFtmsTraining, ts, 2);
      logf("RELAY: FTMS for apps is translated from %s (%s)", treadmillIsWalkingPad() ? "the WalkingPad" : *treadmillBrand() ? treadmillBrand() : "FitShow",
           treadmillHasFtms() ? "setting" : "treadmill has no FTMS");
    }
    startAdvertising();
  } else {
    stopAdvertising();
    gEmulate = false;  // the next treadmill may have FTMS of its own: its values are read before it is ready
    // Without the treadmill the app must not keep talking to a dead end: drop it.
    dropPeers(~watches());
    if (watches()) logf("RELAY: treadmill gone, the watch stays connected for now");
  }
#endif
}

// A treadmill notification for the apps (passthrough): FitShow 1:1; FTMS with the strap heart rate and the power
// estimate added when set up (only if it still fits the app's MTU), also to DIRCON apps.
void relayFromTreadmill(uint8_t src, const uint8_t* data, size_t len) {
#if RELAY_ENABLED
  if (!anyClient()) return;
  if (gEmulate && src != SRC_FITSHOW) return;  // FTMS comes from emuLoop()
  NimBLECharacteristic* c = nullptr;
  bool indicate = false;
  switch (src) {
    case SRC_FITSHOW: c = gFff1; break;
    case SRC_FTMS_DATA: c = gFtmsData; break;
    case SRC_FTMS_MACHINE: c = gFtmsMachine; break;
    case SRC_FTMS_TRAINING: c = gFtmsTraining; break;
    case SRC_FTMS_CONTROL: c = gFtmsCp; indicate = true; break;
  }
  if (!c) return;
  if (src == SRC_FTMS_CONTROL && len >= 3 && data[0] == 0x80) {
    if (zwiftOwed()) {  // the reply to the bridge's own Zwift incline (app writes wait meanwhile)
      gZwOwed--;
      if (data[2] != 0x01) {
        logf("ZWIFT: treadmill refused %s (result %u), will try again", data[1] == 0x00 ? "control" : "the incline", data[2]);
        gZwSent = -1;
        gZwCtrl = false;
      }
      return;
    }
    if (gAppCpOwed) gAppCpOwed--;
  }
  uint8_t bpm = 0, buf[64];
  if (len <= sizeof(buf) && (src == SRC_FITSHOW || src == SRC_FTMS_DATA)) {
    if (src == SRC_FITSHOW) {  // complete status frame with metrics: heart-rate / incline byte replaced
      const bool doHr = strapForApps(bpm);
      if (doHr || cfg.fixedIncline()) {
        memcpy(buf, data, len);
        bool mod = false;
        if (doHr) mod |= fitshow::setStatusHeartRate(buf, len, bpm);
        if (cfg.fixedIncline()) mod |= fitshow::setStatusIncline(buf, len, (int8_t)lroundf(cfg.fixedInclinePct()));
        if (mod) data = buf;
      }
    } else if (strapForApps(bpm)) {  // FTMS treadmill data: heart-rate field replaced or added (if it still fits)
      size_t n = ftms::withHeartRate(data, len, bpm, buf, min<size_t>(sizeof(buf), bleMax()));
      if (n) { data = buf; len = n; }
    }
  }
  if (src != SRC_FITSHOW) {
    static const uint16_t kUuid[] = {0, 0x2acd, 0x2ada, 0x2ad3, 0x2ad9};
    uint8_t ibuf[72];
    size_t in = 0;
    if (src == SRC_FTMS_DATA && cfg.fixedIncline())
      in = ftms::withIncline(data, len, cfg.fixedInclinePct(), ibuf, sizeof(ibuf));
    const uint8_t* d2 = in ? ibuf : data;
    size_t len2 = in ? in : len;
    // Treadmill data without power: the estimate added (Wi-Fi apps always, Bluetooth apps if it fits)
    uint8_t pbuf[72];
    ftms::TreadmillData t;
    int16_t force, power;
    size_t pn = 0;
    if (src == SRC_FTMS_DATA && ftms::parseTreadmillData(d2, len2, t) && !t.hasForcePower &&
        powerNow(t.hasSpeed ? t.speedKmh : 0, t.hasIncline ? t.inclinePct : 0, force, power))
      pn = ftms::withPower(d2, len2, force, power, pbuf, sizeof(pbuf));
    if (src < 5) dirconNotify(kUuid[src], pn ? pbuf : d2, pn ? pn : len2);
    if (pn && pn <= bleMax()) { data = pbuf; len = pn; }
    else if (in && in <= bleMax()) { data = ibuf; len = in; }
  }
  if (gAppConnections == 0) return;
  c->setValue(data, len);
  if (indicate) c->indicate();
  else c->notify();
  gAppRx++;
#endif
}

// Every loop: app writes to the treadmill (or the translation), Zwift incline, translated FTMS, strap heart rate,
// footpod, and advertising again once an app has gone.
void relayLoop() {
#if RELAY_ENABLED
  if (!gServer) return;
  AppWrite w;
  while (xQueuePeek(gAppQueue, &w, 0) == pdTRUE) {
    bool cpPass = w.target == TO_FTMS_CP && !gEmulate && !(cfg.zwiftIncline && w.len >= 5 && w.data[0] == 0x11);
    if (cpPass && zwiftOwed()) break;  // after the treadmill answered the bridge (at most 1.5 s)
    xQueueReceive(gAppQueue, &w, 0);
    if (w.target == TO_WAHOO) {
      if (w.len >= 3 && w.data[0] == 0x11) zwiftGrade((int16_t)(w.data[1] | (w.data[2] << 8)), "Wahoo run service");
      else logf("APP->Wahoo %s (ignored)", hex(w.data, w.len).c_str());
      continue;
    }
    if (cfg.zwiftIncline && w.target == TO_FTMS_CP && w.len >= 5 && w.data[0] == 0x11) {  // indoor bike simulation
      zwiftGrade((int16_t)(w.data[3] | (w.data[4] << 8)), "FTMS simulation");
      cpReply(0x11, 0x01);
      continue;
    }
    if (w.target == TO_FTMS_CP && gEmulate) {
      logf("APP->FTMS-CP %s (translated)", hex(w.data, w.len).c_str());
      emuControlPoint(w.data, w.len);
      gAppTx++;
      continue;
    }
    if (w.target == TO_FTMS_CP && !gEmulate && cfg.fixedIncline() && w.len >= 1 && w.data[0] == 0x03) {
      cpReply(0x03, 0x02);
      gAppTx++;
      continue;
    }
    // The FitShow app reads the incline set by hand and sends it back with every new speed: not for an incline motor.
    if (w.target == TO_FITSHOW && cfg.fixedIncline()) fitshow::setTargetIncline(w.data, w.len, (int8_t)treadmillOwnIncline());
    bool ok = w.target == TO_FITSHOW ? treadmillRelayWriteFitshow(w.data, w.len) : treadmillRelayWriteFtmsCp(w.data, w.len);
    if (ok && w.target == TO_FTMS_CP) {
      gAppCpOwed++;
      gAppCpAt = millis();
    }
    gAppTx++;
    // Status polls (02 51 51 03) come every second: log only the first one.
    static bool pollLogged = false;
    bool isPoll = w.target == TO_FITSHOW && w.len == 4 && w.data[1] == fitshow::CMD_STATUS;
    if (!isPoll || !pollLogged) {
      logf("APP->%s %s%s", w.target == TO_FITSHOW ? "FitShow" : "FTMS-CP", hex(w.data, w.len).c_str(),
           ok ? "" : " (NOT delivered: treadmill not connected)");
      if (isPoll) {
        pollLogged = true;
        logf("(further app status polls are not logged)");
      }
    }
  }
  if (cfg.zwiftIncline) zwiftApply();
  if (!anyClient()) emuForget();  // an app that is gone starts nothing any more
  else if (gEmulate && gTreadmillReady) emuLoop();
  static uint32_t lastHr = 0;
  uint8_t bpm = 0;
  if (gHrMeasure && gAppConnections > 0 && millis() - lastHr > 1000 && strapForApps(bpm)) {
    lastHr = millis();
    const uint8_t m[2] = {0x00, bpm};  // flags: 8-bit heart rate
    gHrMeasure->setValue(m, 2);
    gHrMeasure->notify();
  }
  footpodLoop();
  // Re-start advertising after an app disconnects (NimBLE stops it on connect). Retry at most every 5 s.
  // With the footpod on, also while a Bluetooth slot is free: a watch and an app can be connected together.
  if (!gTreadmillReady && gAppConnections > 0 && gTreadmillLostAt && millis() - gTreadmillLostAt > kWatchWaitMs) {
    gTreadmillLostAt = 0;
    logf("RELAY: the treadmill stays away: the watch is let go");
    dropPeers(~0u);
  }
  static uint32_t lastTry = 0;
  bool wantAdv = gAppConnections == 0 || (cfg.footpod && bleSlotsUsed() < kMaxBleConnections);
  const bool on = NimBLEDevice::getAdvertising()->isAdvertising();
  if (gTreadmillReady && on && gAdvSlow && gAppConnections == 0) {  // the last one left: fast again, it may look for us
    NimBLEDevice::getAdvertising()->stop();
    startAdvertising();
  } else if (gTreadmillReady && wantAdv && !on && millis() - lastTry > 5000) {
    lastTry = millis();
    startAdvertising();
  }
#endif
}

bool relayAppConnected() { return gAppConnections > 0; }
bool relayAppInControl() {
  return gAppConnections > __builtin_popcount(watches());
}
// Room for a strap or foot sensor: one connection stays free for the treadmill, also while a watch waits for it.
bool relayRoomForSensor() { return bleSlotsUsed() + (treadmillConnected() ? 0 : 1) < kMaxBleConnections; }

int estimatedPowerW() {
  int16_t measured;
  if (podPower(measured)) return measured;  // a foot sensor's measured power (also with the estimate off)
  if (!cfg.runPower) return -1;
  ftms::TreadmillData t;
  uint32_t age;
  if (treadmillLastFtms(t, age) && age < 3000 && t.hasForcePower) return -1;  // the treadmill's own
  float kmh = 0;
  int inc = 0;
  if (!controlReported(kmh, inc)) return 0;
  float grade = cfg.fixedIncline() ? cfg.fixedInclinePct() : (float)inc;
  return (int)(workout::runningPowerW(kmh, grade, (float)cfg.weightKg) + 0.5f);
}

bool relayReadValue(uint16_t uuid16, std::string& out) {
#if RELAY_ENABLED
  NimBLECharacteristic* c = nullptr;
  if (uuid16 == 0x2ad3) c = gFtmsTraining;
  else {
    auto it = gReadable.find(uuid16);
    if (it != gReadable.end()) c = it->second;
  }
  if (!c) return false;
  NimBLEAttValue v = c->getValue();
  out.assign((const char*)v.data(), v.size());
  return true;
#else
  return false;
#endif
}

void relayDirconWrite(const uint8_t* data, size_t len) {
#if RELAY_ENABLED
  if (!gAppQueue) return;
  AppWrite w;
  w.target = TO_FTMS_CP;
  w.len = (uint8_t)(len < sizeof(w.data) ? len : sizeof(w.data));
  memcpy(w.data, data, w.len);
  xQueueSend(gAppQueue, &w, 0);
#endif
}
bool relayFitshowAppActive() { return gAppConnections > 0 && gLastFitshowWrite && millis() - gLastFitshowWrite < 5000; }
bool relayFtmsTranslated() { return gEmulate; }
void relayZwiftJson(String& j) {
#if RELAY_ENABLED
  if (cfg.zwiftIncline) {
    if (!gZwHave) return put(j, "{\"grade\":null}");
    return put(j, "{\"grade\":%,\"incline\":%,\"age_s\":%}",
               {{gZwGrade / 100.0f, 1}, gZwSent >= 0 ? Arg(gZwSent) : Arg(nullptr), (millis() - gZwAt) / 1000});
  }
#endif
  put(j, "null");
}

String relayStateText() {
#if RELAY_ENABLED
  if (!gServer) return "disabled";
  String s = gAppConnections > 1 ? String(gAppConnections) + " devices connected"
             : gAppConnections > 0 ? "app connected" : (gAdvertising ? "advertising" : "idle");
  s += " as '" + cfg.bridgeName + "', FTMS " + (gEmulate ? "translated from FitShow" : "passed through") +
       (cfg.hrToApps ? ", strap heart rate to apps" : "") + (cfg.footpod ? ", footpod for watches" : "") + ", app->treadmill " + String(gAppTx) + ", treadmill->app " + String(gAppRx);
  if (cfg.zwiftIncline) s += gZwHave ? ", Zwift gradient " + String(gZwGrade / 100.0f, 1) + " %" + (gZwSent >= 0 ? " -> incline " + String(gZwSent) + " %" : String("")) : ", Zwift hills on (no gradient yet)";
  return s;
#else
  return "disabled";
#endif
}
