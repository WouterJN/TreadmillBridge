#include "relay.h"

#include <NimBLEDevice.h>
#include <freertos/queue.h>

#include <map>

#include "config.h"
#include "fitshow.h"
#include "log.h"
#include "settings.h"
#include "treadmill.h"

namespace {

// Must match treadmill.cpp's Source enum.
enum : uint8_t { SRC_FITSHOW = 0, SRC_FTMS_DATA = 1, SRC_FTMS_MACHINE = 2, SRC_FTMS_TRAINING = 3, SRC_FTMS_CONTROL = 4 };
enum : uint8_t { TO_FITSHOW = 0, TO_FTMS_CP = 1 };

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

QueueHandle_t gAppQueue = nullptr;
volatile int gAppConnections = 0;
bool gTreadmillReady = false;
bool gAdvertising = false;
bool gHaveAdv = false;
uint8_t gAdvRaw[31];
size_t gAdvLen = 0;
uint32_t gAppTx = 0, gAppRx = 0;

String hex(const uint8_t* d, size_t n) {
  char buf[3 * 64 + 1];
  fitshow::toHex(d, n, buf, sizeof(buf));
  return String(buf);
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
    gAppConnections++;
    logf("RELAY: app connected (%s)", info.getAddress().toString().c_str());
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) override {
    if (gAppConnections > 0) gAppConnections--;
    logf("RELAY: app disconnected (%s, reason %d)", info.getAddress().toString().c_str(), reason);
  }
} gServerCallbacks;

// Write callbacks run in the BLE host task: never call the client from here (it could deadlock),
// only queue for relayLoop().
class WriteCallbacks : public NimBLECharacteristicCallbacks {
 public:
  explicit WriteCallbacks(uint8_t target) : target_(target) {}
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    NimBLEAttValue v = c->getValue();
    AppWrite w;
    w.target = target_;
    w.len = (uint8_t)(v.size() < sizeof(w.data) ? v.size() : sizeof(w.data));
    memcpy(w.data, v.data(), w.len);
    xQueueSend(gAppQueue, &w, 0);
  }

 private:
  uint8_t target_;
};
WriteCallbacks gFitshowWrite(TO_FITSHOW);
WriteCallbacks gFtmsCpWrite(TO_FTMS_CP);

NimBLECharacteristic* addReadable(NimBLEService* svc, uint16_t uuid) {
  NimBLECharacteristic* c = svc->createCharacteristic(NimBLEUUID(uuid), NIMBLE_PROPERTY::READ);
  gReadable[uuid] = c;
  return c;
}

// Splits the scanned payload: name AD structures (0x08/0x09) are dropped, the rest is the advertisement.
void buildAdvertisement(const uint8_t* p, size_t len) {
  gAdvLen = 0;
  for (size_t i = 0; i < len;) {
    uint8_t l = p[i];
    if (l == 0 || i + 1 + l > len) break;
    uint8_t type = p[i + 1];
    if (type != 0x08 && type != 0x09) {
      if (gAdvLen + 1 + l > sizeof(gAdvRaw)) break;  // keep within 31 bytes
      memcpy(gAdvRaw + gAdvLen, p + i, 1 + l);
      gAdvLen += 1 + l;
    }
    i += 1 + l;
  }
  gHaveAdv = gAdvLen > 0;
}

void startAdvertising() {
  if (!gHaveAdv) {
    logf("RELAY: no treadmill advertisement captured yet, not advertising");
    return;
  }
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData advData;
  advData.addData(gAdvRaw, gAdvLen);
  NimBLEAdvertisementData scanData;
  scanData.setName(cfg.bridgeName.c_str());
  adv->setAdvertisementData(advData);
  adv->setScanResponseData(scanData);
  adv->enableScanResponse(true);
  gAdvertising = adv->start();
  logf("RELAY: advertising as '%s' %s [%s]", cfg.bridgeName.c_str(), gAdvertising ? "started" : "FAILED",
       hex(gAdvRaw, gAdvLen).c_str());
}

void stopAdvertising() {
  NimBLEDevice::getAdvertising()->stop();
  if (gAdvertising) logf("RELAY: advertising stopped");
  gAdvertising = false;
}

}  // namespace

// ---------- public ----------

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
  gFff2->setCallbacks(&gFitshowWrite);

  // FTMS
  NimBLEService* ftms = gServer->createService(NimBLEUUID((uint16_t)0x1826));
  addReadable(ftms, 0x2acc);
  gFtmsData = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2acd), NIMBLE_PROPERTY::NOTIFY);
  gFtmsTraining = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2ad3), NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  gReadable[0x2ad3] = gFtmsTraining;
  gFtmsMachine = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2ada), NIMBLE_PROPERTY::NOTIFY);
  gFtmsCp = ftms->createCharacteristic(NimBLEUUID((uint16_t)0x2ad9), NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::INDICATE);
  gFtmsCp->setCallbacks(&gFtmsCpWrite);
  for (uint16_t u : {0x2ad4, 0x2ad5, 0x2ad6, 0x2ad8, 0x2ad7}) addReadable(ftms, u);

  info->start();
  fs->start();
  ftms->start();
  gServer->start();
  logf("RELAY: GATT server ready, will advertise as '%s' once the treadmill is connected", cfg.bridgeName.c_str());
#else
  logf("RELAY: disabled (RELAY_ENABLED 0)");
#endif
}

void relaySetTreadmillAdvertisement(const uint8_t* payload, size_t len) { buildAdvertisement(payload, len); }

void relaySetValue(uint16_t uuid16, const uint8_t* data, size_t len) {
  auto it = gReadable.find(uuid16);
  if (it != gReadable.end()) it->second->setValue(data, len);
}

void relayTreadmillReady(bool ready) {
#if RELAY_ENABLED
  if (!gServer) return;
  if (ready == gTreadmillReady) return;
  gTreadmillReady = ready;
  if (ready) {
    startAdvertising();
  } else {
    stopAdvertising();
    // Without the treadmill the app must not keep talking to a dead end: drop it.
    if (gServer) {
      for (uint16_t h : gServer->getPeerDevices()) gServer->disconnect(h);
    }
  }
#endif
}

void relayFromTreadmill(uint8_t src, const uint8_t* data, size_t len) {
#if RELAY_ENABLED
  if (gAppConnections == 0) return;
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
  c->setValue(data, len);
  if (indicate) c->indicate();
  else c->notify();
  gAppRx++;
#endif
}

void relayLoop() {
#if RELAY_ENABLED
  if (!gServer) return;
  AppWrite w;
  while (xQueueReceive(gAppQueue, &w, 0) == pdTRUE) {
    bool ok = w.target == TO_FITSHOW ? treadmillRelayWriteFitshow(w.data, w.len) : treadmillRelayWriteFtmsCp(w.data, w.len);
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
  // Re-start advertising after an app disconnects (NimBLE stops it on connect). Retry at most every 5 s.
  static uint32_t lastTry = 0;
  if (gTreadmillReady && gAppConnections == 0 && !NimBLEDevice::getAdvertising()->isAdvertising() &&
      millis() - lastTry > 5000) {
    lastTry = millis();
    startAdvertising();
  }
#endif
}

bool relayAppConnected() { return gAppConnections > 0; }

String relayStateText() {
#if RELAY_ENABLED
  if (!gServer) return "disabled";
  String s = gAppConnections > 0 ? "app connected" : (gAdvertising ? "advertising" : "idle");
  s += " as '" + cfg.bridgeName + "', app->treadmill " + String(gAppTx) + ", treadmill->app " + String(gAppRx);
  return s;
#else
  return "disabled";
#endif
}
