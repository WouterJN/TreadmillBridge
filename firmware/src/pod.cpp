#include "pod.h"

#include <NimBLEDevice.h>

#include <mutex>
#include <string>
#include <vector>

#include "brands.h"
#include "log.h"
#include "settings.h"
#include "treadmill.h"

// Same pattern as hr.cpp: candidates noted from the scan (podNoteAdvert), one extra BLE client that connects
// asynchronously to the chosen sensor, values written by the BLE task and counted as fresh for 5 s.

namespace {

const NimBLEUUID kRsc((uint16_t)0x1814), kRscMeasure((uint16_t)0x2a53);
const NimBLEUUID kPower((uint16_t)0x1818), kPowerMeasure((uint16_t)0x2a63);

struct Seen {
  std::string addr, name;
  uint8_t type;
  int rssi;
  uint32_t at;
};
std::vector<Seen> gSeen;  // sensors seen while scanning (picker); BLE task writes, guarded by gMx
std::mutex gMx;

NimBLEClient* gPod = nullptr;
volatile bool gBusy = false;  // connect in progress
bool gSetUp = false;
String gPodName;
uint32_t gRetryAt = 0, gSearchAt = 0;
volatile uint8_t gCad = 0;
volatile uint16_t gStride = 0;
volatile int16_t gWatts = 0;
volatile uint32_t gCadAt = 0, gStrideAt = 0, gWattsAt = 0;

// RSC measurement 2A53 (BLE task): cadence, optional stride length.
void onRsc(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) {
  brands::rsc::Data r;
  if (!brands::rsc::parse(d, n, r)) return;
  uint32_t now = millis();
  gCad = r.cadence;
  gCadAt = now;
  if (r.hasStride) gStride = r.strideCm, gStrideAt = now;
}

// Cycling Power measurement 2A63 (Stryd sends running power here).
void onPower(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) {
  int16_t w;
  if (!brands::rsc::parsePower(d, n, w)) return;
  gWatts = w;
  gWattsAt = millis();
}

class PodCallbacks : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient*) override { gBusy = false; }
  void onConnectFail(NimBLEClient*, int reason) override {
    gBusy = false;
    logf("Foot sensor: connect failed (%d)", reason);
  }
  void onDisconnect(NimBLEClient*, int reason) override {
    gBusy = false;
    gSetUp = false;
    logf("Foot sensor: disconnected (%d)", reason);
  }
} gPodCallbacks;

bool fresh(uint32_t at) { return at && millis() - at < 5000; }

}  // namespace

void podNoteAdvert(const NimBLEAdvertisedDevice* dev) {
  if (!cfg.podEnabled || !dev->isAdvertisingService(kRsc)) return;
  std::string addr = dev->getAddress().toString();
  std::lock_guard<std::mutex> lk(gMx);
  for (auto& s : gSeen)
    if (s.addr == addr) {
      s.rssi = dev->getRSSI();
      s.at = millis();
      if (dev->haveName()) s.name = dev->getName();
      return;
    }
  if (gSeen.size() < 10)
    gSeen.push_back({addr, dev->haveName() ? dev->getName() : "", dev->getAddress().getType(), dev->getRSSI(), millis()});
}

void podScanNow() {
  if (bleScansPaused()) return;
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (!scan->isScanning()) scan->start(10000, false, true);
}

void podLoop() {
  if (!cfg.podEnabled || cfg.podAddr.length() == 0) {
    if (gPod && gPod->isConnected()) gPod->disconnect();
    gCadAt = gStrideAt = gWattsAt = 0;
    return;
  }
  uint32_t now = millis();
  if (!gPod) {
    gPod = NimBLEDevice::createClient();
    gPod->setClientCallbacks(&gPodCallbacks, false);
    gPod->setConnectTimeout(5000);
  }
  if (gPod->isConnected()) {
    if (gSetUp) return;
    gSetUp = true;
    NimBLERemoteService* rs = gPod->getService(kRsc);
    NimBLERemoteCharacteristic* m = rs ? rs->getCharacteristic(kRscMeasure) : nullptr;
    if (!m || !m->canNotify() || !m->subscribe(true, onRsc)) {
      logf("Foot sensor: %s has no usable running speed and cadence data", cfg.podAddr.c_str());
      gPod->disconnect();
      return;
    }
    NimBLERemoteService* ps = gPod->getService(kPower);
    NimBLERemoteCharacteristic* p = ps ? ps->getCharacteristic(kPowerMeasure) : nullptr;
    bool power = p && p->canNotify() && p->subscribe(true, onPower);
    logf("Foot sensor: connected to %s '%s' (cadence%s)", cfg.podAddr.c_str(), gPodName.c_str(), power ? ", power" : "");
    return;
  }
  if (gBusy || (int32_t)(now - gRetryAt) < 0 || bleScansPaused()) return;
  Seen s;
  bool found = false;
  {
    std::lock_guard<std::mutex> lk(gMx);
    for (auto& x : gSeen)
      if (cfg.podAddr.equalsIgnoreCase(x.addr.c_str())) s = x, found = true;
  }
  if (found && now - s.at < 30000) {
    gRetryAt = now + 15000;
    gPodName = s.name.c_str();
    gBusy = true;
    gPod->connect(NimBLEAddress(s.addr, s.type), true, true);  // async
    return;
  }
  if ((int32_t)(now - gSearchAt) >= 0) {  // not seen lately: look for it a little
    gSearchAt = now + 30000;
    NimBLEScan* scan = NimBLEDevice::getScan();
    if (!scan->isScanning()) scan->start(4000, false, true);
  }
}

bool podConnected() { return gPod && gPod->isConnected(); }

bool podCadence(uint8_t& spm) {
  if (!fresh(gCadAt)) return false;
  spm = gCad;
  return true;
}

bool podPower(int16_t& watts) {
  if (!fresh(gWattsAt)) return false;
  watts = gWatts;
  return true;
}

bool podStride(uint16_t& cm) {
  if (!fresh(gStrideAt)) return false;
  cm = gStride;
  return true;
}

String podStateText() {
  if (!cfg.podEnabled) return "off";
  if (cfg.podAddr.length() == 0) return "on, no foot sensor chosen";
  if (podConnected()) {
    uint8_t c;
    int16_t w;
    String t = "connected to '" + gPodName + "' (" + cfg.podAddr + ")";
    if (podCadence(c)) t += ", cadence " + String(c);
    if (podPower(w)) t += ", " + String(w) + " W";
    return t;
  }
  return gBusy ? "connecting to " + cfg.podAddr : "searching for " + cfg.podAddr;
}

String podCandidatesJson() {
  std::lock_guard<std::mutex> lk(gMx);
  String j = "[";
  for (size_t i = 0; i < gSeen.size(); i++) {
    String name;
    for (char ch : gSeen[i].name)
      if (ch != '"' && ch != '\\' && (uint8_t)ch >= 0x20) name += ch;
    if (i) j += ",";
    j += "{\"address\":\"" + String(gSeen[i].addr.c_str()) + "\",\"name\":\"" + name + "\",\"rssi\":" +
         String(gSeen[i].rssi) + ",\"seen_s_ago\":" + String((millis() - gSeen[i].at) / 1000) + "}";
  }
  return j + "]";
}
