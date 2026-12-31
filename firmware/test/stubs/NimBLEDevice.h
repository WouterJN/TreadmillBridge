#pragma once
// Stand-in for NimBLE, just enough to build relay.cpp and treadmill_brands.cpp on the computer.
#include <deque>
#include <map>
#include <vector>

#include "Arduino.h"
using std::max;
using std::min;

enum NIMBLE_PROPERTY { READ = 1, WRITE = 2, WRITE_NR = 4, NOTIFY = 8, INDICATE = 16 };
#define BLE_HS_IO_NO_INPUT_OUTPUT 3
struct NimBLEUUID {
  NimBLEUUID() {}
  NimBLEUUID(uint16_t) {}
  NimBLEUUID(const char*) {}
  NimBLEUUID(const uint8_t*, size_t) {}
  std::string toString() const { return "uuid"; }
  bool operator==(const NimBLEUUID&) const { return false; }
};
struct NimBLEAttValue {
  std::vector<uint8_t> v;
  size_t size() const { return v.size(); }
  const uint8_t* data() const { return v.data(); }
};
struct NimBLEAddress {
  std::string toString() const { return "00:00:00:00:00:00"; }
  bool operator==(const NimBLEAddress&) const { return false; }
};
struct NimBLEAdvertisedDevice {};
struct NimBLEScanCallbacks {};

// ---- server ----
struct NimBLEConnInfo {
  uint16_t handle = 0, interval = 24, timeout = 200;  // 30 ms, 2 s
  bool paired = true;
  uint16_t getConnHandle() const { return handle; }
  uint16_t getConnInterval() const { return interval; }
  uint16_t getConnTimeout() const { return timeout; }
  uint16_t getConnLatency() const { return 0; }
  NimBLEAddress getAddress() const { return {}; }
  bool isEncrypted() const { return paired; }
  bool isBonded() const { return paired; }
};
struct NimBLECharacteristic;
struct NimBLEServer;
struct NimBLECharacteristicCallbacks {
  virtual void onWrite(NimBLECharacteristic*, NimBLEConnInfo&) {}
  virtual void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo&, uint16_t) {}
};
struct NimBLECharacteristic {
  NimBLEAttValue value;
  NimBLECharacteristicCallbacks* cb = nullptr;
  void setValue(const uint8_t* d, size_t n) { value.v.assign(d, d + n); }
  int sent = 0;                          // to everybody that subscribed
  std::map<uint16_t, int> sentTo;        // to one connection, also without a subscription
  bool notify() { return ++sent; }
  bool notify(const uint8_t*, size_t, uint16_t handle) { return ++sentTo[handle]; }
  bool indicate() { return true; }
  NimBLEAttValue getValue() { return value; }
  void setCallbacks(NimBLECharacteristicCallbacks* c) { cb = c; }
};
struct NimBLEService {
  static std::deque<NimBLECharacteristic>& all() {  // every characteristic, in the order they were made
    static std::deque<NimBLECharacteristic> v;
    return v;
  }
  NimBLECharacteristic* createCharacteristic(NimBLEUUID, int) {
    all().emplace_back();
    return &all().back();
  }
};
struct NimBLEServerCallbacks {
  virtual void onConnect(NimBLEServer*, NimBLEConnInfo&) {}
  virtual void onMTUChange(uint16_t, NimBLEConnInfo&) {}
  virtual void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) {}
  virtual void onAuthenticationComplete(NimBLEConnInfo&) {}
  virtual void onConnParamsUpdate(NimBLEConnInfo&) {}
};
struct NimBLEServer {
  static NimBLEServerCallbacks*& callbacks() {
    static NimBLEServerCallbacks* c = nullptr;
    return c;
  }
  void setCallbacks(NimBLEServerCallbacks* c, bool) { callbacks() = c; }
  void advertiseOnDisconnect(bool) {}
  NimBLEService* createService(NimBLEUUID) {
    static NimBLEService one;
    return &one;
  }
  void start() {}
  static std::map<uint16_t, NimBLEConnInfo>& peers() {  // filled by the test
    static std::map<uint16_t, NimBLEConnInfo> p;
    return p;
  }
  std::vector<uint16_t> getPeerDevices() {
    std::vector<uint16_t> v;
    for (auto& p : peers()) v.push_back(p.first);
    return v;
  }
  NimBLEConnInfo getPeerInfoByHandle(uint16_t h) { return peers().count(h) ? peers()[h] : NimBLEConnInfo(); }
  void disconnect(uint16_t h) {
    if (!peers().count(h)) return;
    NimBLEConnInfo i = peers()[h];
    peers().erase(h);
    if (callbacks()) callbacks()->onDisconnect(this, i, 534);
  }
  struct Asked { uint16_t handle, lo, hi, latency, timeout; };
  static std::vector<Asked>& asked() {
    static std::vector<Asked> a;
    return a;
  }
  void updateConnParams(uint16_t h, uint16_t lo, uint16_t hi, uint16_t latency, uint16_t timeout) {
    asked().push_back({h, lo, hi, latency, timeout});
  }
};
struct NimBLEAdvertisementData {
  std::vector<uint8_t> raw;
  std::string name;
  void addData(const uint8_t* d, size_t n) { raw.insert(raw.end(), d, d + n); }
  void setName(const char* n, bool) { name = n; }
};
struct NimBLEAdvertising {
  NimBLEAdvertisementData adv, scan;
  void setAdvertisementData(NimBLEAdvertisementData& d) { adv = d; }
  void setScanResponseData(NimBLEAdvertisementData& d) { scan = d; }
  uint16_t lo = 0, hi = 0;
  bool on = false;
  void enableScanResponse(bool) {}
  void setMinInterval(uint16_t v) { lo = v; }
  void setMaxInterval(uint16_t v) { hi = v; }
  bool start() { return on = true; }
  void stop() { on = false; }
  bool isAdvertising() { return on; }
};
struct NimBLEDevice {
  static NimBLEServer* createServer() {
    static NimBLEServer one;
    return &one;
  }
  static NimBLEAdvertising* getAdvertising() {
    static NimBLEAdvertising a;
    return &a;
  }
  static void setSecurityAuth(bool, bool, bool) {}
  static void setSecurityIOCap(uint8_t) {}
};

// ---- client: writes go to bleWritten(), defined by the test ----
void bleWritten(const uint8_t* d, size_t n);
struct NimBLERemoteCharacteristic {
  using notify_callback = std::function<void(NimBLERemoteCharacteristic*, uint8_t*, size_t, bool)>;
  bool writeValue(const uint8_t* d, size_t n, bool) {
    bleWritten(d, n);
    return true;
  }
  bool canWriteNoResponse() { return true; }
};
struct NimBLERemoteService {
  NimBLERemoteCharacteristic* getCharacteristic(NimBLEUUID) {
    static NimBLERemoteCharacteristic c;
    return &c;
  }
  NimBLEUUID getUUID() { return {}; }
};
struct NimBLEClient {
  bool isConnected() { return true; }
  NimBLERemoteService* getService(NimBLEUUID) {
    static NimBLERemoteService s;
    return &s;
  }
  std::vector<NimBLERemoteService*> getServices(bool) { return {}; }
};
inline uint32_t esp_random() { return 4; }
