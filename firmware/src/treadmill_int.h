#pragma once
// Inside the treadmill module only: what treadmill.cpp (connection, protocols, public API), treadmill_scan.cpp
// (scanning, choice, report) and treadmill_brands.cpp (own-protocol treadmills) share. The overview of the whole
// module is at the top of treadmill.cpp. Everything here lives in namespace tmi; the rest of the firmware uses
// treadmill.h.

#include "treadmill.h"

#include <NimBLEDevice.h>
#include <freertos/queue.h>

#include <algorithm>
#include <deque>
#include <mutex>
#include <strings.h>

#include <string>
#include <vector>

#include "ftms.h"
#include "ble_adv.h"
#include "json.h"
#include "log.h"
#include "config.h"
#include "hr.h"
#include "pod.h"
#include "simulator.h"
#include "wifitm.h"
#include "relay.h"
#include "settings.h"
#include "walkingpad.h"
#include "brands.h"

#ifndef TREADMILL_NAME_PREFIX
#define TREADMILL_NAME_PREFIX "FS-"
#endif

namespace tmi {

using namespace fitshow;

// Treadmills seen while scanning (for the picker in the web settings). Written by the BLE task.
struct Candidate {
  std::string addr, name;
  int rssi;
  bool fitshow, ftms, walkingpad;
  uint32_t seenAt;
  const char* brand;  // own-protocol brand recognised by name (static string), or nullptr
};

// Every Bluetooth device seen while scanning, for the treadmill report (so an unknown treadmill can be added).
struct Nearby {  // the advertisement as it came: what is in it is only worked out when somebody asks
  NimBLEAddress addr;
  int8_t rssi = 0;
  bool conn = false;
  uint8_t len = 0;
  uint8_t adv[62];  // advertisement + scan response
  uint32_t seenAt = 0;
};

// "Look inside" one device (report): connect, list its services, listen to its notifications for a few seconds.
enum InspState : uint8_t { INSP_NONE, INSP_WAITING, INSP_LISTENING, INSP_DONE, INSP_FAILED };
struct InspPkt { std::string chr; uint8_t len; uint8_t data[96]; };

// Connection state machine, see the overview at the top of this file.
enum class State { Scanning, Connecting, Connected, Backoff };

// ---------- treadmill choice (automatic mode: no address picked in the settings) ----------
// The scan callback offers every treadmill-like advertisement; the loop takes the best after kChooseMs, so a
// neighbour's treadmill that happens to advertise first does not win over the strong one next to the bridge.
struct Pick {
  bool valid = false;
  NimBLEAddress addr;
  std::string name;
  std::vector<uint8_t> payload;  // the full advertisement: copied by the relay so apps recognise the treadmill
  bool ownAdv = false;           // advertise plain FTMS instead (WalkingPad / brands: their own ADV would fool their app)
  int rssi = -127;
  bool now = false;              // picked address or the previous treadmill: no need to wait for others
  uint32_t firstAt = 0;          // first offer in this round
};

// Addresses that failed (could not connect, nothing usable, silent): left out of the automatic choice for a while,
// so one bad device cannot block the scan for a working treadmill. Not used for a picked address.
struct Skip { std::string addr; uint32_t until; };

// FitShow variants: {service, write, notify, notify-alt}
struct UuidSet {
  NimBLEUUID service, write, notify, notifyAlt;
};

// One notification, copied out of the BLE task (gRxQueue). src: TreadmillSource (treadmill.h).
struct Packet {
  uint8_t src;
  uint8_t len;
  uint8_t data[96];  // the longest known: PitPat's 65-byte status
};
struct WpCmd { uint8_t cmd, value; };

// Treadmills with their own protocol (lib/Brands). Like the WalkingPad, their status becomes a FitShow status and the
// FitShow control from control.cpp (with all its limits, STOP always) is translated into their commands (brControl).
enum Brand : uint8_t {
  BR_NONE, BR_PITPAT, BR_SPERAX, BR_DOMYOS, BR_SPIRIT, BR_NAUTILUS, BR_ECHELON, BR_ESLINKER,
  BR_MERACH, BR_RZ, BR_GFIT, BR_HNK, BR_SOLE, BR_KS1234, BR_TRUE, BR_LIFESPAN, BR_FOCUS, BR_PAFERS, BR_KICKRUN, BR_OCTANE,
  BR_FOOTPOD, BR_BOWFLEX, BR_IFIT, BR_SIM
};

struct NearbyInfo {
  String name, services, maker;
};

// ---------- shared state (defined in treadmill.cpp) ----------
extern std::vector<Candidate> gCandidates;
extern std::mutex gCandMx;
extern char gPickedAddr[18], gPodAddr[18];
extern std::vector<Nearby> gNearby;
extern const size_t kMaxNearby;
extern volatile uint8_t gInsp;
extern std::string gInspAddr, gInspName;
extern uint8_t gInspType;
extern uint32_t gInspUntil;
extern NimBLEClient* gInspClient;
extern String gInspText;
extern std::vector<InspPkt> gInspPkts;
extern String gFtmsMachine;
extern String gFtmsTraining;
extern float gRangeMaxSpeed;
extern int gRangeMaxIncline;
extern Pick gPick;
extern const uint32_t kChooseMs;
extern std::vector<Skip> gSkip;
extern std::string gLastGood;
extern uint8_t gFails;
extern const UuidSet kUuidSets[];
extern const NimBLEUUID kFtms;
extern const NimBLEUUID kMchpService;
extern const NimBLEUUID kMchpWrite;
extern const NimBLEUUID kMchpNotify;
extern const NimBLEUUID kNautilusWrite;
extern const NimBLEUUID kWalkingPad;
extern State gState;
extern uint32_t gStateSince;
extern NimBLEClient* gClient;
extern NimBLERemoteCharacteristic* gWriteChr;
extern QueueHandle_t gRxQueue;
extern FrameAssembler gAssembler;
extern volatile bool gFound;
extern volatile bool gDisconnected;
extern NimBLEAddress gTargetAddr;
extern std::string gTargetName;
extern String gServices;
extern Status gLastStatus;
extern uint32_t gLastStatusMs;
extern uint8_t gLastStatusFrame[kMaxFrame];
extern size_t gLastStatusLen;
extern uint8_t gLastRaw[sizeof(Packet::data)];
extern size_t gLastRawLen;
extern const uint8_t kInfoRequests[][2];
extern size_t gInfoSent;
extern uint32_t gLastTx;
extern uint32_t gConnectedAt;
extern uint32_t gFramesRx;
extern bool gWarnedSilent;
extern bool gHasFtms;
extern bool gTechnogym;
extern NimBLERemoteCharacteristic* gFtmsCp;
extern uint8_t gFtmsRespOp, gFtmsRespResult;
extern uint32_t gFtmsRespMs;
extern ftms::TreadmillData gLastFtms;
extern uint32_t gLastFtmsMs;
extern uint32_t gFtmsRx;
extern uint32_t gLastFtmsLog;
extern float gLoggedSpeed, gLoggedIncline;
extern bool gWarnedFtmsSilent;
extern NimBLERemoteCharacteristic* gWpWrite;
extern std::deque<WpCmd> gWpQueue;
extern uint32_t gWpLastTx;
extern walkingpad::Status gWpLast;
extern bool gWpLogged;
extern const char* const kBrandNames[];
extern bool gSimMode;
extern bool gWifiMode;
extern brands::octane::Assembler gOctAsm;
extern brands::bowflex::Kind gBfKind;
extern bool gKrFirst;
extern bool gKrRemote;
extern bool gKrFtmsCtl;
extern brands::truetm::Kind gTrueKind;
extern brands::lifespan::Query gLsQuery;
extern uint8_t gLsPoll;
extern bool gSpxP3;
extern bool gBrWithResponse;
extern NimBLERemoteCharacteristic* gGfitKeep;
extern brands::sole::Info gSoleInfo;
extern brands::ks1234::Lines gKsLines;
extern brands::ks1234::State gKsState;
extern uint8_t gKsStartTries;
extern uint8_t gKsSpeedTries;
extern uint32_t gKsSpeedAt;
extern uint32_t gBrRxAt;
extern uint32_t gHnkReadyAt;
extern bool gEchS4;
extern bool gEsang;
extern brands::Reading gBrCur;
extern uint32_t gEchPollAt;
extern brands::spirit::Model gSpiritModel;
extern int gSpStep;
extern int gSpIncStep;
extern uint32_t gSpDistAt;
extern float gBrDistM;
extern Brand gBrand;
extern NimBLERemoteCharacteristic* gBrWrite;
extern uint32_t gBrLastTx;
extern uint8_t gBrCounter;
extern bool gBrFramed;
extern brands::sperax::Assembler gSpxAsm;
extern brands::domyos::Joiner gDomJoin;
extern brands::Reading gBrLast;
extern bool gBrLogged;
extern uint32_t gBrMs, gBrSecsAt;
extern std::deque<brands::Write> gBrQueue;
extern uint32_t gBrNextTx;
extern uint16_t gBrTarget100;
extern int gBrIncline;

// ---------- functions ----------
bool isSkipped(const std::string& addr);
void skipAddr(const std::string& addr, uint32_t ms);
void setLastGood(const std::string& addr);
uint32_t backoffMs();
Brand brandForName(const std::string& n);
void setState(State s);
String hex(const uint8_t* d, size_t n);
NearbyInfo about(const Nearby& n);
bool hasName(const Nearby& n);
std::vector<const Nearby*> nearbyByStrength();
void noteNearby(const NimBLEAdvertisedDevice* dev);
bool ftmsNotTreadmill(const NimBLEAdvertisedDevice* dev, const NimBLEUUID& ftmsUuid);
void freeScanResults();
NimBLEScanCallbacks* scanCallbacks();  // the scan callback (treadmill_scan.cpp), set once in treadmillSetup
bool takePick();
void attemptFailed(uint32_t skipMs);
void startScan();
void queuePacket(uint8_t src, const uint8_t* data, size_t len);
void onFitshowNotify(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
void onFtmsData(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
void onFtmsMachine(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
void onFtmsTraining(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
void onFtmsCp(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
void onWalkingPad(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
void onBrand(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
void onBrandMain(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool);
String chrProps(NimBLERemoteCharacteristic* chr);
String valueLine(const NimBLEAttValue& v, size_t maxHex);
bool isInfoService(NimBLERemoteService* svc);
void dumpServices();
bool subscribe(NimBLERemoteCharacteristic* c, NimBLERemoteCharacteristic::notify_callback cb);
bool readChr(NimBLERemoteService* svc, uint16_t uuid, uint8_t* out, size_t cap, size_t& outLen);
bool setupFtms();
void brQueueAll(const brands::Write* w, size_t k);
bool brandTry(Brand b, const NimBLEUUID& svcId, const NimBLEUUID& wId, const NimBLEUUID& nId);
void ksSend(const char* line, uint16_t gapMs = 300);
void ksConnect();
void setupBrand(Brand byName);
void connect();
bool sendFrame(const uint8_t* payload, size_t len);
void handleInfo(const uint8_t* f, size_t n);
void onFrame(const uint8_t* f, size_t n, void*);
void handleFtms(const Packet& p);
void wpHandle(const Packet& p);
void wpQueue(uint8_t cmd, uint8_t value);
bool wpWrite(uint8_t cmd, uint8_t value);
void wpLoop(uint32_t now);
bool wpControl(const uint8_t* p, size_t len);
bool brandCounts(Brand b);
void brReading(const brands::Reading& r);
void brHandle(const Packet& p);
bool brWrite(const uint8_t* b, size_t n);
void brQueue(const uint8_t* d, size_t n, uint16_t gapMs);
void krSpeed(uint16_t speed100);
void krIncline(int incline);
bool brControl(const uint8_t* p, size_t len);
void brLoop(uint32_t now);
void drainRx();
String maskAddr(const std::string& a);
void inspectFinish(bool ok, const String& why);
void inspectStart();
void inspectLoop();

}  // namespace tmi
