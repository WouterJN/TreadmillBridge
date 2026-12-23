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
  uint16_t handle = 0;
  uint16_t getConnHandle() const { return handle; }
  NimBLEAddress getAddress() const { return {}; }
  bool isEncrypted() const { return true; }
  bool isBonded() const { return true; }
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
  bool notify() { return true; }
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
  std::vector<uint16_t> getPeerDevices() { return {}; }
  void disconnect(uint16_t) {}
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
  void enableScanResponse(bool) {}
  bool start() { return true; }
  void stop() {}
  bool isAdvertising() { return true; }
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
struct EspStandIn {
  uint64_t getEfuseMac() { return 1; }
};
static EspStandIn ESP;
inline uint32_t esp_random() { return 4; }
