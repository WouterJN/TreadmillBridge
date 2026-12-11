#include "treadmill.h"

#include <NimBLEDevice.h>
#include <freertos/queue.h>

#include <algorithm>
#include <deque>
#include <mutex>

#include <string>
#include <vector>

#include "ftms.h"
#include "log.h"
#include "config.h"
#include "hr.h"
#include "relay.h"
#include "settings.h"
#include "walkingpad.h"

using namespace fitshow;

#ifndef TREADMILL_NAME_PREFIX
#define TREADMILL_NAME_PREFIX "FS-"
#endif

namespace {

// Treadmills seen while scanning (for the picker in the web settings). Written by the BLE task.
struct Candidate {
  std::string addr, name;
  int rssi;
  bool fitshow, ftms, walkingpad;
  uint32_t seenAt;
};
std::vector<Candidate> gCandidates;
std::mutex gCandMx;

// Every Bluetooth device seen while scanning, for the treadmill report (so an unknown treadmill can be added).
struct Nearby {
  std::string addr, name, svcs, msd;
  int rssi;
  uint8_t type;
  bool conn;
  uint32_t seenAt;
};
std::vector<Nearby> gNearby;  // guarded by gCandMx
const size_t kMaxNearby = 30;

// "Look inside" one device (report): connect, list its services, listen to its notifications for a few seconds.
enum InspState : uint8_t { INSP_NONE, INSP_WAITING, INSP_LISTENING, INSP_DONE, INSP_FAILED };
volatile uint8_t gInsp = INSP_NONE;
std::string gInspAddr, gInspName;
uint8_t gInspType = 0;
uint32_t gInspUntil = 0;
NimBLEClient* gInspClient = nullptr;
String gInspText;
struct InspPkt { std::string chr; uint8_t len; uint8_t data[24]; };
std::vector<InspPkt> gInspPkts;  // guarded by gCandMx
String gFtmsMachine = "";   // last FTMS machine status event (2ADA)
String gFtmsTraining = "";  // last FTMS training status (2AD3)
float gRangeMaxSpeed = 0;  // 0 = unknown (read from FTMS 2AD4/2AD5 at connect)
int gRangeMaxIncline = -1;

enum class State { Scanning, Connecting, Connected, Backoff };

// FitShow variants seen in qdomyos-zwift: {service, write, notify, notify-alt}
struct UuidSet {
  NimBLEUUID service, write, notify, notifyAlt;
};
const UuidSet kUuidSets[] = {
    {NimBLEUUID((uint16_t)0xfff0), NimBLEUUID((uint16_t)0xfff2), NimBLEUUID((uint16_t)0xfff1), NimBLEUUID((uint16_t)0xfff1)},
    {NimBLEUUID((uint16_t)0xffe0), NimBLEUUID((uint16_t)0xffe1), NimBLEUUID((uint16_t)0xffe4), NimBLEUUID((uint16_t)0xffe1)},
    {NimBLEUUID("0000ae00-0000-1000-8000-00805f9b34fb"), NimBLEUUID("0000ae01-0000-1000-8000-00805f9b34fb"),
     NimBLEUUID("0000ae02-0000-1000-8000-00805f9b34fb"), NimBLEUUID("0000ae02-0000-1000-8000-00805f9b34fb")},
};
const NimBLEUUID kFtms((uint16_t)0x1826);
const NimBLEUUID kWalkingPad((uint16_t)walkingpad::kService);

// Where a notification came from.
enum Source : uint8_t { SRC_FITSHOW, SRC_FTMS_DATA, SRC_FTMS_MACHINE, SRC_FTMS_TRAINING, SRC_FTMS_CONTROL, SRC_WALKINGPAD };

struct Packet {
  uint8_t src;
  uint8_t len;
  uint8_t data[64];
};

State gState = State::Scanning;
uint32_t gStateSince = 0;
NimBLEClient* gClient = nullptr;
NimBLERemoteCharacteristic* gWriteChr = nullptr;
QueueHandle_t gRxQueue = nullptr;
FrameAssembler gAssembler;

// Written by the BLE task (scan / disconnect callbacks), read by loop().
volatile bool gFound = false;
volatile bool gDisconnected = false;
NimBLEAddress gTargetAddr;
std::string gTargetName;

String gServices = "(not connected yet)";
Status gLastStatus;
uint32_t gLastStatusMs = 0;
uint8_t gLastStatusFrame[kMaxFrame];
size_t gLastStatusLen = 0;
uint8_t gLastRaw[64];
size_t gLastRawLen = 0;

// Start-up sequence after connecting: ask for info, then poll status.
const uint8_t kInfoRequests[][2] = {{CMD_INFO, INFO_MODEL}, {CMD_INFO, INFO_SPEED}, {CMD_INFO, INFO_INCLINE}};
size_t gInfoSent = 0;
uint32_t gLastTx = 0;
uint32_t gConnectedAt = 0;
uint32_t gFramesRx = 0;
bool gWarnedSilent = false;

// FTMS (standard protocol) test state
bool gHasFtms = false;
NimBLERemoteCharacteristic* gFtmsCp = nullptr;  // control point, used only by control.cpp
uint8_t gFtmsRespOp = 0, gFtmsRespResult = 0;
uint32_t gFtmsRespMs = 0;
ftms::TreadmillData gLastFtms;
uint32_t gLastFtmsMs = 0;
uint32_t gFtmsRx = 0;
uint32_t gLastFtmsLog = 0;
float gLoggedSpeed = -1, gLoggedIncline = -1000;
bool gWarnedFtmsSilent = false;

// WalkingPad (KingSmith, older models): its status is turned into a FitShow status and FitShow control commands
// are translated, so statistics, Home Assistant, control (with all safety limits) and FTMS for apps work unchanged.
NimBLERemoteCharacteristic* gWpWrite = nullptr;
struct WpCmd { uint8_t cmd, value; };
std::deque<WpCmd> gWpQueue;
uint32_t gWpLastTx = 0;
walkingpad::Status gWpLast;
bool gWpLogged = false;

void setState(State s) {
  gState = s;
  gStateSince = millis();
}

String hex(const uint8_t* d, size_t n) {
  char buf[3 * 64 + 1];
  toHex(d, n, buf, sizeof(buf));
  return String(buf);
}

// ---------- scanning ----------

void noteNearby(const NimBLEAdvertisedDevice* dev) {
  std::string msd = dev->getManufacturerData();
  if (!dev->haveName() && dev->getServiceUUIDCount() == 0 && msd.empty()) return;
  std::string addr = dev->getAddress().toString();
  std::string svcs;
  for (int i = 0; i < dev->getServiceUUIDCount() && i < 6; i++) {
    if (i) svcs += " ";
    svcs += dev->getServiceUUID(i).toString();
  }
  for (int i = 0; i < dev->getServiceDataCount() && i < 3; i++) svcs += " data:" + dev->getServiceDataUUID(i).toString();
  char m[2 * 20 + 1] = "";
  if (!msd.empty()) toHex((const uint8_t*)msd.data(), msd.size() < 20 ? msd.size() : 20, m, sizeof(m));
  std::lock_guard<std::mutex> lk(gCandMx);
  Nearby* e = nullptr;
  for (auto& n : gNearby)
    if (n.addr == addr) e = &n;
  if (!e) {
    if (gNearby.size() < kMaxNearby) {
      gNearby.push_back({});
      e = &gNearby.back();
    } else {  // full: replace the one not seen for the longest time (if over a minute), else the weakest
      Nearby* old = &gNearby[0];
      for (auto& n : gNearby)
        if (n.seenAt < old->seenAt) old = &n;
      if (millis() - old->seenAt < 60000) {
        old = &gNearby[0];
        for (auto& n : gNearby)
          if (n.rssi < old->rssi) old = &n;
        if (old->rssi >= dev->getRSSI()) return;
      }
      e = old;
      e->name.clear();
    }
    e->addr = addr;
  }
  if (dev->haveName()) e->name = dev->getName().substr(0, 30);
  if (!svcs.empty()) e->svcs = svcs;
  if (m[0]) e->msd = m;
  e->rssi = dev->getRSSI();
  e->type = dev->getAddress().getType();
  e->conn = dev->isConnectable();
  e->seenAt = millis();
}

class ScanCallbacks : public NimBLEScanCallbacks {
  std::vector<std::string> seen_;

  void onResult(const NimBLEAdvertisedDevice* dev) override {
    hrNoteAdvert(dev);  // heart-rate straps (also while connected to the treadmill)
    noteNearby(dev);
    if (gFound || gInsp == INSP_WAITING || gInsp == INSP_LISTENING) return;
    std::string addr = dev->getAddress().toString();
    std::string name = dev->haveName() ? dev->getName() : "";
    bool fitshowSvc = dev->isAdvertisingService(kUuidSets[0].service) ||
                      dev->isAdvertisingService(kUuidSets[1].service);
    bool ftms = dev->isAdvertisingService(kFtms);
    bool wp = walkingpad::isWalkingPadName(name.c_str()) || dev->isAdvertisingService(kWalkingPad);

    if (fitshowSvc || ftms || wp) {
      std::lock_guard<std::mutex> lk(gCandMx);
      bool upd = false;
      for (auto& c : gCandidates)
        if (c.addr == addr) { c.rssi = dev->getRSSI(); c.seenAt = millis(); if (!name.empty()) c.name = name; upd = true; }
      if (!upd && gCandidates.size() < 12) gCandidates.push_back({addr, name, dev->getRSSI(), fitshowSvc, ftms, wp, millis()});
    }

    // Log each named device once, so the treadmill can be identified
    // even if its name does not start with "FS-".
    if ((!name.empty() || fitshowSvc || ftms || wp) && seen_.size() < 60) {
      bool known = false;
      for (auto& s : seen_) known |= (s == addr);
      if (!known) {
        seen_.push_back(addr);
        logf("seen %s '%s' rssi=%d%s%s%s", addr.c_str(), name.c_str(), dev->getRSSI(),
             fitshowSvc ? " [FFF0/FFE0]" : "", ftms ? " [FTMS]" : "", wp ? " [WalkingPad]" : "");
      }
    }

    bool match;
    match = cfg.treadmillAddr.length() > 0 ? (addr == std::string(cfg.treadmillAddr.c_str()))
                                           : (name.rfind(TREADMILL_NAME_PREFIX, 0) == 0 || fitshowSvc || ftms || wp);
    if (match) {
      // Log the complete advertisement: needed to impersonate the treadmill for the FitShow app (stage 2).
      std::vector<uint8_t> payload = dev->getPayload();
      std::string msd = dev->getManufacturerData();
      logf("ADV %s type=%d connectable=%d name='%s'", addr.c_str(), (int)dev->getAddress().getType(),
           (int)dev->isConnectable(), name.c_str());
      logf("ADV payload %s", hex(payload.data(), payload.size()).c_str());
      logf("ADV manufacturer data %s", msd.empty() ? "(none)" : hex((const uint8_t*)msd.data(), msd.size()).c_str());
      for (int i = 0; i < dev->getServiceUUIDCount(); i++)
        logf("ADV service %s", dev->getServiceUUID(i).toString().c_str());
      if (wp && !fitshowSvc && !ftms) {
        // Not the pad's own advertisement: the WalkingPad app would take the bridge for the pad. Plain FTMS instead.
        const uint8_t own[] = {0x02, 0x01, 0x06, 0x03, 0x03, 0x26, 0x18, 0x06, 0x16, 0x26, 0x18, 0x01, 0x01, 0x00};
        relaySetTreadmillAdvertisement(own, sizeof(own));
      } else {
        relaySetTreadmillAdvertisement(payload.data(), payload.size());
      }
      gTargetAddr = dev->getAddress();
      gTargetName = name;
      gFound = true;
      NimBLEDevice::getScan()->stop();
    }
  }
} gScanCallbacks;

void startScan() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (!scan->isScanning()) scan->start(5000, false, true);  // 5 s windows, restarted by loop
}

// ---------- connection ----------

class ClientCallbacks : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient*, int reason) override {
    logf("BLE disconnected (reason %d)", reason);
    gDisconnected = true;
  }
} gClientCallbacks;

// Notification callbacks run in the BLE task: only copy into the queue.
void queuePacket(uint8_t src, const uint8_t* data, size_t len) {
  Packet p;
  p.src = src;
  p.len = (uint8_t)(len < sizeof(p.data) ? len : sizeof(p.data));
  memcpy(p.data, data, p.len);
  xQueueSend(gRxQueue, &p, 0);  // never block the BLE task
}
void onFitshowNotify(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_FITSHOW, d, n); }
void onFtmsData(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_FTMS_DATA, d, n); }
void onFtmsMachine(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_FTMS_MACHINE, d, n); }
void onFtmsTraining(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_FTMS_TRAINING, d, n); }
void onFtmsCp(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_FTMS_CONTROL, d, n); }
void onWalkingPad(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_WALKINGPAD, d, n); }

void dumpServices() {
  gServices = "";
  logf("GATT services:");
  for (auto* svc : gClient->getServices(true)) {
    String line = "service " + String(svc->getUUID().toString().c_str());
    logf("  %s", line.c_str());
    gServices += line + "\n";
    for (auto* chr : svc->getCharacteristics(true)) {
      String props;
      if (chr->canRead()) props += " read";
      if (chr->canWrite()) props += " write";
      if (chr->canWriteNoResponse()) props += " write-no-resp";
      if (chr->canNotify()) props += " notify";
      if (chr->canIndicate()) props += " indicate";
      line = "  char " + String(chr->getUUID().toString().c_str()) + props;
      logf("  %s", line.c_str());
      gServices += line + "\n";
      // Read the GAP / Device Information values (name, model, serial, firmware...): the app may use them
      // to identify the treadmill, so the bridge must be able to copy them.
      bool infoSvc = svc->getUUID() == NimBLEUUID((uint16_t)0x1800) || svc->getUUID() == NimBLEUUID((uint16_t)0x180a);
      if (infoSvc && chr->canRead()) {
        NimBLEAttValue v = chr->readValue();
        String ascii;
        for (size_t i = 0; i < v.size(); i++) ascii += (v.data()[i] >= 32 && v.data()[i] < 127) ? (char)v.data()[i] : '.';
        String val = "      = '" + ascii + "' [" + hex(v.data(), v.size()) + "]";
        if (chr->getUUID().bitSize() == 16) relaySetValue(reinterpret_cast<const ble_uuid16_t*>(chr->getUUID().getBase())->value, v.data(), v.size());
        logf("%s", val.c_str());
        gServices += val + "\n";
      }
    }
  }
}

bool subscribe(NimBLERemoteCharacteristic* c, NimBLERemoteCharacteristic::notify_callback cb) {
  if (!c) return false;
  if (c->canNotify()) return c->subscribe(true, cb);
  if (c->canIndicate()) return c->subscribe(false, cb);
  return false;
}

// Reads a characteristic and logs it raw; returns its bytes in out/outLen.
bool readChr(NimBLERemoteService* svc, uint16_t uuid, uint8_t* out, size_t cap, size_t& outLen) {
  NimBLERemoteCharacteristic* c = svc->getCharacteristic(NimBLEUUID(uuid));
  if (!c || !c->canRead()) return false;
  NimBLEAttValue v = c->readValue();
  outLen = v.size() < cap ? v.size() : cap;
  memcpy(out, v.data(), outLen);
  logf("FTMS read %04x: %s", uuid, hex(out, outLen).c_str());
  relaySetValue(uuid, out, outLen);
  return true;
}

// Standard FTMS: read capabilities and subscribe to data + status.
// Nothing is written to the control point (0x2AD9), so it cannot move the belt.
bool setupFtms() {
  NimBLERemoteService* svc = gClient->getService(kFtms);
  if (!svc) {
    logf("FTMS: not offered by this treadmill");
    return false;
  }
  logf("FTMS: service found, testing it");
  uint8_t buf[32];
  size_t n = 0;
  if (readChr(svc, ftms::UUID_FEATURE, buf, sizeof(buf), n)) {
    ftms::Features f;
    if (ftms::parseFeatures(buf, n, f))
      logf("FTMS features: machine 0x%08x, targets 0x%08x -> set speed %s, set incline %s", (unsigned)f.machine,
           (unsigned)f.targets, f.canSetSpeed() ? "yes" : "no", f.canSetIncline() ? "yes" : "no");
  }
  float lo, hi, step;
  if (readChr(svc, ftms::UUID_SPEED_RANGE, buf, sizeof(buf), n) && ftms::parseSpeedRange(buf, n, lo, hi, step))
  {
    logf("FTMS speed range %.2f - %.2f km/h, step %.2f", lo, hi, step);
    if (hi >= 1 && hi <= 40) gRangeMaxSpeed = hi;
  }
  if (readChr(svc, ftms::UUID_INCLINE_RANGE, buf, sizeof(buf), n) && ftms::parseInclineRange(buf, n, lo, hi, step))
  {
    logf("FTMS incline range %.1f - %.1f %%, step %.1f", lo, hi, step);
    if (hi >= 0 && hi <= 40) gRangeMaxIncline = (int)(hi + 0.5f);
  }
  for (uint16_t u : {0x2ad6, 0x2ad7, 0x2ad8}) readChr(svc, u, buf, sizeof(buf), n);  // copied for the relay
  if (readChr(svc, ftms::UUID_TRAINING_STATUS, buf, sizeof(buf), n) && n >= 2)
  {
    logf("FTMS training status: %s", ftms::trainingStatusName(buf[1]));
    gFtmsTraining = ftms::trainingStatusName(buf[1]);
  }

  bool data = subscribe(svc->getCharacteristic(NimBLEUUID(ftms::UUID_TREADMILL_DATA)), onFtmsData);
  bool machine = subscribe(svc->getCharacteristic(NimBLEUUID(ftms::UUID_MACHINE_STATUS)), onFtmsMachine);
  bool training = subscribe(svc->getCharacteristic(NimBLEUUID(ftms::UUID_TRAINING_STATUS)), onFtmsTraining);
  // Subscribing to the control point only enables its replies; nothing is written here.
  gFtmsCp = svc->getCharacteristic(NimBLEUUID(ftms::UUID_CONTROL_POINT));
  if (gFtmsCp && !subscribe(gFtmsCp, onFtmsCp)) gFtmsCp = nullptr;
  logf("FTMS control point: %s", gFtmsCp ? "available" : "not available");
  logf("FTMS subscribed: treadmill data %s, machine status %s, training status %s", data ? "yes" : "NO",
       machine ? "yes" : "no", training ? "yes" : "no");
  return data;
}

void connect() {
  logf("connecting to '%s' %s ...", gTargetName.c_str(), gTargetAddr.toString().c_str());
  if (!gClient->connect(gTargetAddr)) {
    logf("connect failed");
    setState(State::Backoff);
    return;
  }
  dumpServices();

  gWriteChr = nullptr;
  for (const auto& set : kUuidSets) {
    NimBLERemoteService* svc = gClient->getService(set.service);
    if (!svc) continue;
    NimBLERemoteCharacteristic* w = svc->getCharacteristic(set.write);
    NimBLERemoteCharacteristic* n = svc->getCharacteristic(set.notify);
    if (!n) n = svc->getCharacteristic(set.notifyAlt);
    if (w && subscribe(n, onFitshowNotify)) {
      gWriteChr = w;
      logf("using service %s: write %s, notify %s", set.service.toString().c_str(),
           w->getUUID().toString().c_str(), n->getUUID().toString().c_str());
      break;
    }
  }
  if (!gWriteChr) logf("FitShow: no FFF0/FFE0/AE00 service with usable characteristics");

  gWpWrite = nullptr;
  gWpQueue.clear();
  gWpLogged = false;
  if (!gWriteChr) {
    NimBLERemoteService* svc = gClient->getService(kWalkingPad);
    if (svc) {
      NimBLERemoteCharacteristic* w = svc->getCharacteristic(NimBLEUUID((uint16_t)walkingpad::kWrite));
      NimBLERemoteCharacteristic* n = svc->getCharacteristic(NimBLEUUID((uint16_t)walkingpad::kNotify));
      if (w && subscribe(n, onWalkingPad)) {
        gWpWrite = w;
        logf("WalkingPad: using service FE00 (notify FE01, write FE02)");
      }
    }
  }

  gHasFtms = setupFtms();
  if (!gWriteChr && !gHasFtms && !gWpWrite) {
    logf("neither FitShow nor FTMS usable - see /services");
    gClient->disconnect();
    setState(State::Backoff);
    return;
  }
  logf("protocols: FitShow %s, FTMS %s%s", gWriteChr ? "yes" : "no", gHasFtms ? "yes" : "no", gWpWrite ? ", WalkingPad yes" : "");
  gFtmsRx = 0;
  gLastFtmsLog = 0;
  gLoggedSpeed = -1;
  gLoggedIncline = -1000;
  gWarnedFtmsSilent = false;

  gAssembler.reset();
  gInfoSent = 0;
  gLastTx = 0;
  gFramesRx = 0;
  gWarnedSilent = false;
  gConnectedAt = millis();
  setState(State::Connected);
  relayTreadmillReady(true);
}

bool sendFrame(const uint8_t* payload, size_t len) {
  if (!gWriteChr || !gClient->isConnected()) return false;
  uint8_t frame[kMaxFrame];
  size_t n = buildFrame(payload, len, frame, sizeof(frame));
  if (!n) return false;
  bool withResponse = !gWriteChr->canWriteNoResponse();
  bool ok = gWriteChr->writeValue(frame, n, withResponse);
  gLastTx = millis();
  // Status polls are logged only once, to keep the log readable.
  static bool pollLogged = false;
  if (payload[0] != CMD_STATUS || !pollLogged) {
    logf("TX %s%s", hex(frame, n).c_str(), ok ? "" : " (write failed)");
    if (payload[0] == CMD_STATUS) {
      pollLogged = true;
      logf("(further status polls every 1 s are not logged)");
    }
  }
  return ok;
}

// ---------- incoming frames ----------

void handleInfo(const uint8_t* f, size_t n) {
  if (n < 5) return;
  switch (f[2]) {
    case INFO_SPEED:
      if (n >= 7) logf("info: speed max %.1f min %.1f km/h", f[3] / 10.0, f[4] / 10.0);
      break;
    case INFO_INCLINE:
      if (n >= 7) logf("info: incline max %d min %d", (int8_t)f[3], (int8_t)f[4]);
      break;
    case INFO_MODEL:
      logf("info: model bytes %s", hex(f + 3, n - 5).c_str());
      break;
    default:
      break;
  }
}

void onFrame(const uint8_t* f, size_t n, void*) {
  gFramesRx++;
  if (f[1] == CMD_STATUS) {
    Status s;
    if (!parseStatus(f, n, s)) return;
    gLastStatus = s;
    gLastStatusMs = millis();
    bool changed = n != gLastStatusLen || memcmp(f, gLastStatusFrame, n) != 0;
    memcpy(gLastStatusFrame, f, n);
    gLastStatusLen = n;
    if (!changed) return;
    if (s.hasMetrics) {
      logf("status %s: %.1f km/h, incline %d, %us, dist %u, %u kcal, %u steps, HR %u", stateName(s.state),
           s.speedKmh(), s.incline, s.seconds, s.distanceRaw, s.kcal, s.steps, s.heartRate);
    } else {
      logf("status %s (%u) [%s]", stateName(s.state), s.state, hex(f, n).c_str());
    }
  } else if (f[1] == CMD_INFO) {
    logf("RX %s", hex(f, n).c_str());
    handleInfo(f, n);
  } else {
    logf("RX %s", hex(f, n).c_str());
  }
}

void handleFtms(const Packet& p) {
  uint32_t now = millis();
  if (p.src == SRC_FTMS_MACHINE) {
    logf("FTMS machine status: %s [%s]", p.len ? ftms::machineStatusName(p.data[0]) : "?", hex(p.data, p.len).c_str());
    if (p.len) gFtmsMachine = ftms::machineStatusName(p.data[0]);
    return;
  }
  if (p.src == SRC_FTMS_CONTROL) {
    // Response: 80 <request opcode> <result> (1 = success)
    if (p.len >= 3 && p.data[0] == 0x80) {
      gFtmsRespOp = p.data[1];
      gFtmsRespResult = p.data[2];
      gFtmsRespMs = now;
      static const char* kResults[] = {"?", "success", "not supported", "invalid parameter", "failed", "control not permitted"};
      logf("FTMS control response: op %02X -> %s", p.data[1], p.data[2] <= 5 ? kResults[p.data[2]] : "?");
    } else {
      logf("FTMS control point: %s", hex(p.data, p.len).c_str());
    }
    return;
  }
  if (p.src == SRC_FTMS_TRAINING) {
    logf("FTMS training status: %s [%s]", p.len >= 2 ? ftms::trainingStatusName(p.data[1]) : "?",
         hex(p.data, p.len).c_str());
    if (p.len >= 2) gFtmsTraining = ftms::trainingStatusName(p.data[1]);
    return;
  }
  gFtmsRx++;
  ftms::TreadmillData t;
  bool ok = ftms::parseTreadmillData(p.data, p.len, t);
  if (!ok) {
    logf("FTMS data (could not decode, flags vs length mismatch): %s", hex(p.data, p.len).c_str());
    return;
  }
  // Some treadmills split their data over several packets ("more data" bit):
  // keep speed/incline from the packet that has them.
  if (t.hasSpeed || t.hasIncline || !gLastFtmsMs) gLastFtms = t;
  gLastFtmsMs = now;
  // Log the first packets, changes in speed/incline, and otherwise every 10 s.
  bool changed = (t.hasSpeed && t.speedKmh != gLoggedSpeed) || (t.hasIncline && t.inclinePct != gLoggedIncline);
  if (gFtmsRx <= 3 || changed || now - gLastFtmsLog > 10000) {
    char s[160];
    ftms::formatTreadmillData(t, s, sizeof(s));
    logf("FTMS data: %s [%s]", s, hex(p.data, p.len).c_str());
    gLastFtmsLog = now;
    if (t.hasSpeed) gLoggedSpeed = t.speedKmh;
    if (t.hasIncline) gLoggedIncline = t.inclinePct;
  }
}

// ---------- WalkingPad ----------

void wpHandle(const Packet& p) {
  walkingpad::Status w;
  if (!walkingpad::parseStatus(p.data, p.len, w)) return;
  Status s;  // the same status a FitShow treadmill gives
  s.state = w.starting() ? 2 : w.running() ? 3 : 0;
  s.hasMetrics = true;
  s.speedRaw = w.speed10;
  s.seconds = (uint16_t)(w.seconds > 65535 ? 65535 : w.seconds);
  s.distanceRaw = (uint16_t)(w.distanceM > 65535 ? 65535 : w.distanceM);
  s.steps = (uint16_t)(w.steps > 65535 ? 65535 : w.steps);
  gLastStatus = s;
  gLastStatusMs = millis();
  gFramesRx++;
  if (!gWpLogged || w.belt != gWpLast.belt || w.speed10 != gWpLast.speed10 || w.mode != gWpLast.mode) {
    logf("WalkingPad: belt %u, mode %u, %.1f km/h, %lus, %lu m, %lu steps", w.belt, w.mode, w.speed10 / 10.0,
         (unsigned long)w.seconds, (unsigned long)w.distanceM, (unsigned long)w.steps);
    gWpLogged = true;
  }
  gWpLast = w;
}

void wpQueue(uint8_t cmd, uint8_t value) {
  if (gWpQueue.size() < 8) gWpQueue.push_back({cmd, value});
}

bool wpWrite(uint8_t cmd, uint8_t value) {
  if (!gWpWrite || !gClient->isConnected()) return false;
  uint8_t b[6];
  size_t n = walkingpad::buildCommand(cmd, value, b);
  bool ok = gWpWrite->writeValue(b, n, !gWpWrite->canWriteNoResponse());
  gWpLastTx = millis();
  if (cmd != walkingpad::CMD_STATUS) logf("WalkingPad TX %s%s", hex(b, n).c_str(), ok ? "" : " (write failed)");
  return ok;
}

// The pad ignores commands that come too fast: one write per kCommandGapMs, status polls in between.
void wpLoop(uint32_t now) {
  if (now - gWpLastTx < walkingpad::kCommandGapMs) return;
  if (!gWpQueue.empty()) {
    WpCmd c = gWpQueue.front();
    gWpQueue.pop_front();
    wpWrite(c.cmd, c.value);
  } else if (now - gWpLastTx >= 1000) {
    wpWrite(walkingpad::CMD_STATUS, 0);
  }
}

// FitShow control payloads (from control.cpp and the FTMS translation) for a WalkingPad.
bool wpControl(const uint8_t* p, size_t len) {
  if (len < 2 || p[0] != CMD_CONTROL) return false;
  switch (p[1]) {
    case 0x00:  // user data before a start: the pad does not need it
      return true;
    case 0x01:  // start: manual mode, then start the belt
      wpQueue(walkingpad::CMD_MODE, walkingpad::MODE_MANUAL);
      wpQueue(walkingpad::CMD_START, 1);
      return true;
    case 0x02:  // speed (km/h x10) and incline (a WalkingPad has none)
      if (len < 3) return false;
      wpQueue(walkingpad::CMD_SPEED, p[2]);
      return true;
    case 0x03:  // stop
    case 0x06:  // pause (older bridges)
    case 0x0A:  // pause, as the FitShow app sends it
      gWpQueue.clear();  // a stop goes first, and twice in case the pad ignored one
      wpQueue(walkingpad::CMD_SPEED, 0);
      wpQueue(walkingpad::CMD_SPEED, 0);
      return true;
    default:
      return false;
  }
}

void drainRx() {
  Packet p;
  while (xQueueReceive(gRxQueue, &p, 0) == pdTRUE) {
    if (p.src == SRC_WALKINGPAD) {  // not passed to apps as-is: they get FTMS made from it
      wpHandle(p);
      continue;
    }
    relayFromTreadmill(p.src, p.data, p.len);  // 1:1 to the FitShow app, if connected
    if (p.src != SRC_FITSHOW) {
      handleFtms(p);
      continue;
    }
    // Raw chunks are logged when they differ from the previous one, so
    // unexpected formats still show up even if no valid frame is found.
    if (p.len != gLastRawLen || memcmp(p.data, gLastRaw, p.len) != 0) {
      logf("raw %s", hex(p.data, p.len).c_str());
      memcpy(gLastRaw, p.data, p.len);
      gLastRawLen = p.len;
    }
    gAssembler.feed(p.data, p.len, onFrame, nullptr);
  }
}

// ---------- report: look inside one device ----------

String maskAddr(const std::string& a) {  // the first half is enough to tell devices apart in a public report
  return a.size() == 17 ? String("xx:xx:xx") + a.substr(8).c_str() : String(a.c_str());
}

void inspectFinish(bool ok, const String& why) {
  if (gInspClient) {
    if (gInspClient->isConnected()) gInspClient->disconnect();
    NimBLEDevice::deleteClient(gInspClient);
    gInspClient = nullptr;
  }
  {
    std::lock_guard<std::mutex> lk(gCandMx);
    if (!gInspPkts.empty()) {
      gInspText += "Notifications received:\n";
      for (auto& p : gInspPkts) gInspText += "  " + String(p.chr.c_str()) + ": " + hex(p.data, p.len) + "\n";
    } else if (ok) {
      gInspText += "No notifications in 6 s.\n";
    }
    gInspPkts.clear();
  }
  if (why.length()) gInspText += why + "\n";
  logf("inspect %s: %s", gInspAddr.c_str(), ok ? "done" : why.c_str());
  gInsp = ok ? INSP_DONE : INSP_FAILED;
}

void inspectStart() {
  NimBLEDevice::getScan()->stop();
  gInsp = INSP_LISTENING;
  gInspText = "Device '" + String(gInspName.c_str()) + "' " + maskAddr(gInspAddr) + "\n";
  logf("inspect %s: connecting", gInspAddr.c_str());
  gInspClient = NimBLEDevice::createClient();
  if (!gInspClient) return inspectFinish(false, "No free Bluetooth connection.");
  gInspClient->setConnectTimeout(8000);
  if (!gInspClient->connect(NimBLEAddress(gInspAddr, gInspType))) return inspectFinish(false, "Could not connect.");
  int subscribed = 0;
  for (auto* svc : gInspClient->getServices(true)) {
    gInspText += "service " + String(svc->getUUID().toString().c_str()) + "\n";
    bool infoSvc = svc->getUUID() == NimBLEUUID((uint16_t)0x1800) || svc->getUUID() == NimBLEUUID((uint16_t)0x180a);
    for (auto* chr : svc->getCharacteristics(true)) {
      String props;
      if (chr->canRead()) props += " read";
      if (chr->canWrite()) props += " write";
      if (chr->canWriteNoResponse()) props += " write-no-resp";
      if (chr->canNotify()) props += " notify";
      if (chr->canIndicate()) props += " indicate";
      gInspText += "  char " + String(chr->getUUID().toString().c_str()) + props + "\n";
      if (infoSvc && chr->canRead()) {
        NimBLEAttValue v = chr->readValue();
        String ascii;
        for (size_t i = 0; i < v.size(); i++) ascii += (v.data()[i] >= 32 && v.data()[i] < 127) ? (char)v.data()[i] : '.';
        gInspText += "      = '" + ascii + "' [" + hex(v.data(), v.size() < 24 ? v.size() : 24) + "]\n";
      }
      // Listen (never write): many treadmills send their status without being asked.
      if (!infoSvc && (chr->canNotify() || chr->canIndicate()) && subscribed < 8) {
        std::string id = chr->getUUID().toString();
        auto cb = [id](NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) {
          std::lock_guard<std::mutex> lk(gCandMx);
          int same = 0;
          for (auto& p : gInspPkts) same += p.chr == id;
          if (same >= 4 || gInspPkts.size() >= 24) return;
          InspPkt p;
          p.chr = id;
          p.len = n < sizeof(p.data) ? n : sizeof(p.data);
          memcpy(p.data, d, p.len);
          gInspPkts.push_back(p);
        };
        if (chr->subscribe(chr->canNotify(), cb)) subscribed++;
      }
    }
  }
  gInspUntil = millis() + 6000;
}

void inspectLoop() {
  if (gInsp == INSP_WAITING && gState == State::Scanning && !gFound) inspectStart();
  else if (gInsp == INSP_LISTENING && gInspClient && (int32_t)(millis() - gInspUntil) > 0) inspectFinish(true, "");
  else if (gInsp == INSP_LISTENING && gInspClient && !gInspClient->isConnected()) inspectFinish(true, "The device disconnected.");
}

}  // namespace

// ---------- public API ----------

void treadmillSetup() {
  gRxQueue = xQueueCreate(32, sizeof(Packet));
  NimBLEDevice::init(cfg.bridgeName.c_str());  // GAP device name the FitShow app sees for the relay
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&gScanCallbacks, false);
  scan->setActiveScan(true);  // ask for scan responses: that is where names usually are
  scan->setInterval(100);
  scan->setWindow(40);  // leave the shared radio time for Wi-Fi
  gClient = NimBLEDevice::createClient();
  gClient->setClientCallbacks(&gClientCallbacks, false);
  gClient->setConnectTimeout(10000);
  logf("BLE ready, scanning for '%s*' or a FitShow/FTMS service", TREADMILL_NAME_PREFIX);
  setState(State::Scanning);
}

void treadmillLoop() {
  uint32_t now = millis();
  inspectLoop();
  if (gInsp == INSP_LISTENING) return;  // the radio is busy with the inspected device

  if (gDisconnected) {
    gDisconnected = false;
    gWriteChr = nullptr;
    gFtmsCp = nullptr;
    gHasFtms = false;
    gWpWrite = nullptr;
    gWpQueue.clear();
    relayTreadmillReady(false);
    if (gState == State::Connected) setState(State::Backoff);
  }

  switch (gState) {
    case State::Scanning:
      if (gFound) {
        setState(State::Connecting);
        connect();
      } else {
        startScan();
      }
      break;

    case State::Connecting:
      break;  // connect() is blocking and sets the next state

    case State::Backoff:
      if (now - gStateSince > 3000) {
        gFound = false;
        setState(State::Scanning);
      }
      break;

    case State::Connected:
      drainRx();
      if (gWpWrite) wpLoop(now);
      if (gWriteChr && !relayFitshowAppActive()) {  // while the FitShow app talks to it, the app polls; we only listen
        if (gInfoSent < sizeof(kInfoRequests) / sizeof(kInfoRequests[0])) {
          if (now - gLastTx > 300) sendFrame(kInfoRequests[gInfoSent++], 2);
        } else if (now - gLastTx > 1000) {
          const uint8_t poll[] = {CMD_STATUS};
          sendFrame(poll, 1);
        }
        if (!gWarnedSilent && gFramesRx == 0 && now - gConnectedAt > 6000) {
          gWarnedSilent = true;
          logf("FitShow: no valid frames received yet - check 'raw' lines and /services");
        }
      }
      if (gHasFtms && !gWarnedFtmsSilent && gFtmsRx == 0 && now - gConnectedAt > 10000) {
        gWarnedFtmsSilent = true;
        logf("FTMS: no treadmill data yet. Some treadmills only send it while the belt runs: "
             "start it from the console (not from the bridge) to test.");
      }
      break;
  }
}

bool treadmillSendPayload(const uint8_t* payload, size_t len, String& error) {
  if (len == 0) {
    error = "empty payload";
    return false;
  }
  if (!isReadOnlyCommand(payload[0])) {
    error = "refused: only read commands (50, 51, 52) are allowed in this test firmware";
    return false;
  }
  if (gState != State::Connected) {
    error = "not connected to the treadmill";
    return false;
  }
  if (!gWriteChr) {
    error = "treadmill has no FitShow service (FTMS only)";
    return false;
  }
  if (!sendFrame(payload, len)) {
    error = "write failed";
    return false;
  }
  return true;
}

String treadmillStateText() {
  switch (gState) {
    case State::Scanning: return "scanning";
    case State::Connecting: return "connecting";
    case State::Backoff: return "waiting to retry";
    case State::Connected:
      return String("connected to '") + gTargetName.c_str() + "' " + gTargetAddr.toString().c_str() +
             " (FitShow " + (gWriteChr ? "yes" : "no") + ", FTMS " + (gHasFtms ? "yes" : "no") +
             (gWpWrite ? ", WalkingPad yes" : "") + ")";
  }
  return "?";
}

String treadmillServices() { return gServices; }

bool treadmillLastStatus(Status& out, uint32_t& ageMs) {
  if (!gLastStatusMs) return false;
  out = gLastStatus;
  ageMs = millis() - gLastStatusMs;
  return true;
}

bool treadmillLastFtms(ftms::TreadmillData& out, uint32_t& ageMs) {
  if (!gLastFtmsMs) return false;
  out = gLastFtms;
  ageMs = millis() - gLastFtmsMs;
  return true;
}

// ---------- control (used only by control.cpp, which enforces the safety limits) ----------

bool treadmillConnected() { return gState == State::Connected && gClient && gClient->isConnected(); }
// A WalkingPad counts as FitShow here: its status and control are translated (see wpControl).
bool treadmillHasFitshow() { return treadmillConnected() && (gWriteChr || gWpWrite); }
bool treadmillIsWalkingPad() { return treadmillConnected() && gWpWrite && !gWriteChr; }
bool treadmillHasFtmsControl() { return treadmillConnected() && gFtmsCp; }
bool treadmillHasFtms() { return treadmillConnected() && gHasFtms; }

bool treadmillFitshowControl(const uint8_t* payload, size_t len) {
  if (!treadmillHasFitshow()) return false;
  if (!gWriteChr) return wpControl(payload, len);
  return sendFrame(payload, len);
}

bool treadmillFtmsControl(const uint8_t* data, size_t len) {
  if (!treadmillHasFtmsControl()) return false;
  bool ok = gFtmsCp->writeValue(data, len, true);
  logf("FTMS TX control %s%s", hex(data, len).c_str(), ok ? "" : " (write failed)");
  return ok;
}

bool treadmillFtmsLastResponse(uint8_t& op, uint8_t& result, uint32_t& ageMs) {
  if (!gFtmsRespMs) return false;
  op = gFtmsRespOp;
  result = gFtmsRespResult;
  ageMs = millis() - gFtmsRespMs;
  return true;
}

// ---------- relay writes (app -> treadmill), raw and unchanged ----------

bool treadmillRelayWriteFitshow(const uint8_t* data, size_t len) {
  if (!treadmillConnected() || !gWriteChr) return false;  // not for a WalkingPad: the FitShow app cannot drive it
  gLastTx = millis();
  return gWriteChr->writeValue(data, len, !gWriteChr->canWriteNoResponse());
}

bool treadmillRelayWriteFtmsCp(const uint8_t* data, size_t len) {
  if (!treadmillHasFtmsControl()) return false;
  return gFtmsCp->writeValue(data, len, true);
}

// ---------- treadmill picker + range ----------

String treadmillCandidatesJson() {
  std::lock_guard<std::mutex> lk(gCandMx);
  String j = "[";
  for (size_t i = 0; i < gCandidates.size(); i++) {
    const Candidate& c = gCandidates[i];
    if (i) j += ",";
    String name;
    for (char ch : c.name) if (ch != '"' && ch != '\\' && (uint8_t)ch >= 0x20) name += ch;
    j += "{\"address\":\"" + String(c.addr.c_str()) + "\",\"name\":\"" + name + "\",\"rssi\":" + String(c.rssi) +
         ",\"fitshow\":" + (c.fitshow ? "true" : "false") + ",\"ftms\":" + (c.ftms ? "true" : "false") + ",\"walkingpad\":" + (c.walkingpad ? "true" : "false") +
         ",\"seen_s_ago\":" + String((millis() - c.seenAt) / 1000) + "}";
  }
  return j + "]";
}

bool treadmillInspect(const String& addr, String& error) {
  if (gInsp == INSP_WAITING || gInsp == INSP_LISTENING) {
    error = "busy with another device";
    return false;
  }
  if (gState == State::Connected) {
    error = "the bridge is connected to a treadmill; its services are already in the report";
    return false;
  }
  std::lock_guard<std::mutex> lk(gCandMx);
  for (auto& n : gNearby)
    if (n.addr == addr.c_str()) {
      if (!n.conn) {
        error = "this device does not accept connections";
        return false;
      }
      gInspAddr = n.addr;
      gInspName = n.name;
      gInspType = n.type;
      gInspText = "";
      gInsp = INSP_WAITING;
      return true;
    }
  error = "device not seen";
  return false;
}

String treadmillNearbyJson() {
  std::lock_guard<std::mutex> lk(gCandMx);
  std::vector<const Nearby*> v;
  for (auto& n : gNearby) v.push_back(&n);
  std::sort(v.begin(), v.end(), [](const Nearby* a, const Nearby* b) { return a->rssi > b->rssi; });
  String j = "{\"inspect\":\"";
  j += gInsp == INSP_NONE ? "none" : gInsp == INSP_DONE ? "done" : gInsp == INSP_FAILED ? "failed" : "busy";
  j += "\",\"inspect_address\":\"" + String(gInspAddr.c_str()) + "\",\"connected\":";
  j += gState == State::Connected ? "true" : "false";
  j += ",\"devices\":[";
  for (size_t i = 0; i < v.size(); i++) {
    String name;
    for (char ch : v[i]->name) if (ch != '"' && ch != '\\' && (uint8_t)ch >= 0x20) name += ch;
    if (i) j += ",";
    j += "{\"address\":\"" + String(v[i]->addr.c_str()) + "\",\"name\":\"" + name + "\",\"rssi\":" + String(v[i]->rssi) +
         ",\"connectable\":" + (v[i]->conn ? "true" : "false") + ",\"services\":\"" + v[i]->svcs.c_str() + "\"}";
  }
  return j + "]}";
}

String treadmillReport() {
  String r = "Treadmill: " + treadmillStateText() + "\n";
  if (gState == State::Connected) r.replace(gTargetAddr.toString().c_str(), maskAddr(gTargetAddr.toString()));
  if (gRangeMaxSpeed > 0) r += "FTMS range: max " + String(gRangeMaxSpeed, 1) + " km/h, incline " + String(gRangeMaxIncline) + "\n";
  if (gLastStatusLen) r += "Last FitShow status: " + hex(gLastStatusFrame, gLastStatusLen) + "\n";
  if (gLastRawLen) r += "Last raw data: " + hex(gLastRaw, gLastRawLen) + "\n";
  if (gFtmsMachine.length() || gFtmsTraining.length()) r += "FTMS status: " + gFtmsMachine + " / " + gFtmsTraining + "\n";
  String svc = gServices;
  if (gTargetAddr.toString() != "00:00:00:00:00:00") svc.replace(gTargetAddr.toString().c_str(), maskAddr(gTargetAddr.toString()));
  r += "\nServices of the last treadmill the bridge connected to:\n" + svc + "\n";
  {
    std::lock_guard<std::mutex> lk(gCandMx);
    std::vector<const Nearby*> v;
    for (auto& n : gNearby) v.push_back(&n);
    std::sort(v.begin(), v.end(), [](const Nearby* a, const Nearby* b) { return a->rssi > b->rssi; });
    r += "Bluetooth devices nearby (strongest first):\n";
    size_t shown = 0;
    for (auto* n : v) {
      if (n->name.empty() && n->svcs.empty()) continue;  // phones, watches etc. without a name: not a treadmill
      if (++shown > 15) break;
      r += "  " + String(n->rssi) + " dBm '" + n->name.c_str() + "' " + maskAddr(n->addr) + (n->conn ? "" : " (no connect)");
      if (!n->svcs.empty()) r += " services: " + String(n->svcs.c_str());
      if (!n->msd.empty()) r += " mfr: " + String(n->msd.c_str());
      r += "\n";
    }
    if (!shown) r += "  (none yet)\n";
  }
  if (gInsp == INSP_DONE || gInsp == INSP_FAILED) r += "\nInspected:\n" + gInspText;
  return r;
}

bool treadmillRange(float& maxSpeedKmh, int& maxIncline) {
  if (gRangeMaxSpeed <= 0) return false;
  maxSpeedKmh = gRangeMaxSpeed;
  maxIncline = gRangeMaxIncline >= 0 ? gRangeMaxIncline : 0;
  return true;
}

bool treadmillFtmsStatus(String& machine, String& training) {
  machine = gFtmsMachine;
  training = gFtmsTraining;
  return machine.length() || training.length();
}
