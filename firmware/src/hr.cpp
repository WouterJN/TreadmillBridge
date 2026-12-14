#include "hr.h"
#include "treadmill.h"

#include <NimBLEDevice.h>

#include <mutex>
#include <string>
#include <vector>

#include "log.h"
#include "settings.h"

namespace {

const NimBLEUUID kHrService((uint16_t)0x180d);
const NimBLEUUID kHrMeasurement((uint16_t)0x2a37);

struct Cand {
  std::string addr, name;
  uint8_t addrType;
  int rssi;
  uint32_t seenAt;
};
std::vector<Cand> gCands;
std::mutex gMx;

NimBLEClient* gClient = nullptr;
volatile uint8_t gBpm = 0;
volatile uint32_t gBpmAt = 0;
volatile bool gConnecting = false;
bool gSubscribed = false;
String gName;
uint32_t gNextTry = 0, gNextScan = 0;

void onMeasurement(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) {
  if (n < 2) return;
  uint16_t bpm = (d[0] & 0x01) && n >= 3 ? (uint16_t)(d[1] | (d[2] << 8)) : d[1];  // flags bit 0: 16-bit value
  if (bpm > 0 && bpm < 250) {
    gBpm = (uint8_t)bpm;
    gBpmAt = millis();
  }
}

class Callbacks : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient*) override { gConnecting = false; }
  void onConnectFail(NimBLEClient*, int reason) override {
    gConnecting = false;
    logf("HR: connect failed (%d)", reason);
  }
  void onDisconnect(NimBLEClient*, int reason) override {
    gConnecting = false;
    gSubscribed = false;
    logf("HR: disconnected (%d)", reason);
  }
} gCallbacks;

bool findCandidate(const String& addr, Cand& out) {
  std::lock_guard<std::mutex> lk(gMx);
  for (auto& c : gCands)
    if (addr.equalsIgnoreCase(c.addr.c_str())) { out = c; return true; }
  return false;
}

}  // namespace

void hrNoteAdvert(const NimBLEAdvertisedDevice* dev) {
  if (!cfg.hrEnabled) return;
  if (!dev->isAdvertisingService(kHrService)) return;
  std::string addr = dev->getAddress().toString();
  std::lock_guard<std::mutex> lk(gMx);
  for (auto& c : gCands)
    if (c.addr == addr) {
      c.rssi = dev->getRSSI();
      c.seenAt = millis();
      if (dev->haveName()) c.name = dev->getName();
      return;
    }
  if (gCands.size() < 10)
    gCands.push_back({addr, dev->haveName() ? dev->getName() : "", dev->getAddress().getType(), dev->getRSSI(), millis()});
}

void hrScanNow() {
  if (bleScansPaused()) return;
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (!scan->isScanning()) scan->start(10000, false, true);
}

void hrLoop() {
  if (!cfg.hrEnabled || cfg.hrAddr.length() == 0) {
    if (gClient && gClient->isConnected()) gClient->disconnect();
    gBpmAt = 0;
    return;
  }
  uint32_t now = millis();
  if (!gClient) {
    gClient = NimBLEDevice::createClient();
    gClient->setClientCallbacks(&gCallbacks, false);
    gClient->setConnectTimeout(5000);
  }
  if (gClient->isConnected()) {
    if (!gSubscribed) {  // discover once, right after connecting (short, a few hundred ms)
      gSubscribed = true;
      NimBLERemoteService* svc = gClient->getService(kHrService);
      NimBLERemoteCharacteristic* chr = svc ? svc->getCharacteristic(kHrMeasurement) : nullptr;
      if (chr && chr->canNotify() && chr->subscribe(true, onMeasurement)) {
        logf("HR: connected to %s '%s', heart rate subscribed", cfg.hrAddr.c_str(), gName.c_str());
      } else {
        logf("HR: %s has no usable heart rate characteristic", cfg.hrAddr.c_str());
        gClient->disconnect();
      }
    }
    return;
  }
  if (gConnecting || (int32_t)(now - gNextTry) < 0 || bleScansPaused()) return;
  Cand c;
  if (findCandidate(cfg.hrAddr, c) && now - c.seenAt < 30000) {
    gNextTry = now + 15000;
    gName = c.name.c_str();
    gConnecting = true;
    gClient->connect(NimBLEAddress(c.addr, c.addrType), true, true);  // async: the loop keeps running
    return;
  }
  // not seen recently: search a little (shares the radio with Wi-Fi and the treadmill)
  if ((int32_t)(now - gNextScan) >= 0) {
    gNextScan = now + 30000;
    NimBLEScan* scan = NimBLEDevice::getScan();
    if (!scan->isScanning()) scan->start(4000, false, true);
  }
}

bool hrBpm(uint8_t& bpm) {
  if (!gBpmAt || millis() - gBpmAt > 5000) return false;
  bpm = gBpm;
  return true;
}

bool hrConnected() { return gClient && gClient->isConnected(); }

String hrStateText() {
  if (!cfg.hrEnabled) return "off";
  if (cfg.hrAddr.length() == 0) return "on, no strap chosen";
  if (gClient && gClient->isConnected()) {
    uint8_t b;
    return "connected to '" + gName + "' (" + cfg.hrAddr + ")" + (hrBpm(b) ? ", " + String(b) + " bpm" : ", no data");
  }
  return gConnecting ? "connecting to " + cfg.hrAddr : "searching for " + cfg.hrAddr;
}

String hrCandidatesJson() {
  std::lock_guard<std::mutex> lk(gMx);
  String j = "[";
  for (size_t i = 0; i < gCands.size(); i++) {
    String name;
    for (char ch : gCands[i].name) if (ch != '"' && ch != '\\' && (uint8_t)ch >= 0x20) name += ch;
    if (i) j += ",";
    j += "{\"address\":\"" + String(gCands[i].addr.c_str()) + "\",\"name\":\"" + name + "\",\"rssi\":" +
         String(gCands[i].rssi) + ",\"seen_s_ago\":" + String((millis() - gCands[i].seenAt) / 1000) + "}";
  }
  return j + "]";
}
