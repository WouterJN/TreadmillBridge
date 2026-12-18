// Treadmill side of the bridge: find a treadmill, connect to it, work out which protocol it speaks, and turn
// whatever it sends into one common status (a FitShow status, gLastStatus) for the rest of the firmware.
//
// Flow (all of it driven from treadmillLoop(), which runs in the Arduino loop task):
//
//   Scanning ──match seen──> (short choice window) ──best pick──> Connecting ──ok──> Connected
//      ^                                                               │                  │
//      └───────────── Backoff (3 s, longer after repeated failures) <──┴── fail / lost ───┘
//
// 1. CHOICE (ScanCallbacks::onResult, BLE task): every advertisement is noted for the report (noteNearby) and the
//    sensors (heart-rate strap, foot sensor). A device that looks like a treadmill becomes a candidate for the
//    picker in the web settings. If the user picked an address, only that one matches and is taken at once.
//    Otherwise (automatic) every match is offered to offerPick(); after a short window the loop takes the best:
//    the treadmill we were connected to before, else the strongest signal. Addresses that failed recently, and
//    FTMS machines that say they are not a treadmill (bikes, rowers), are left out of the automatic choice.
// 2. CONNECT (connect(), loop task, blocking): read all GATT services, then try the protocols in this order:
//    FitShow (FFF0/FFE0/AE00) → WalkingPad (FE00) → FTMS (0x1826, always looked at) → own-protocol brands
//    (lib/Brands, setupBrand) → a foot sensor picked as the treadmill. Nothing usable = disconnect + Backoff.
// 3. CONNECTED: notifications arrive in the BLE task and are only copied into gRxQueue (queuePacket); the loop
//    drains the queue (drainRx) and decodes them. FitShow / FTMS packets also go 1:1 to the relayed app.
//    WalkingPad and brand treadmills are translated into a FitShow status, and the FitShow control from
//    control.cpp is translated into their commands (wpControl / brControl), so the safety rules stay in one place.
//
// The iFit Wi-Fi console (setting wifi_treadmill) skips all of this: wifiModeLoop() talks to it over a WebSocket.

#include "treadmill.h"

#include <NimBLEDevice.h>
#ifdef USING_NIMBLE_ARDUINO_HEADERS  // as NimBLEScan.cpp does: the event queue of the BLE task
#include "nimble/porting/nimble/include/nimble/nimble_port.h"
#else
#include "nimble/nimble_port.h"
#endif
#include <freertos/queue.h>

#include <algorithm>
#include <deque>
#include <mutex>

#include <string>
#include <vector>

#include "ftms.h"
#include "adv.h"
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
  const char* brand;  // own-protocol brand recognised by name (static string), or nullptr
};
std::vector<Candidate> gCandidates;
std::mutex gCandMx;

// Every Bluetooth device seen while scanning, for the treadmill report (so an unknown treadmill can be added).
struct Nearby {  // the advertisement as it came: what is in it is only worked out when somebody asks
  NimBLEAddress addr;
  int8_t rssi = 0;
  bool conn = false;
  uint8_t len = 0;
  uint8_t adv[62];  // advertisement + scan response
  uint32_t seenAt = 0;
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
Pick gPick;                      // guarded by gCandMx
const uint32_t kChooseMs = 2500;

// Addresses that failed (could not connect, nothing usable, silent): left out of the automatic choice for a while,
// so one bad device cannot block the scan for a working treadmill. Not used for a picked address.
struct Skip { std::string addr; uint32_t until; };
std::vector<Skip> gSkip;         // guarded by gCandMx
std::string gLastGood;           // last treadmill that worked (since boot): preferred in the automatic choice; gCandMx
uint8_t gFails = 0;              // failed attempts in a row: the backoff grows (3, 6, 12, 24, 30 s)

bool isSkipped(const std::string& addr) {  // caller holds gCandMx
  uint32_t now = millis();
  for (auto& s : gSkip)
    if (s.addr == addr && (int32_t)(s.until - now) > 0) return true;
  return false;
}

void skipAddr(const std::string& addr, uint32_t ms) {
  if (addr.empty()) return;
  std::lock_guard<std::mutex> lk(gCandMx);
  uint32_t now = millis();
  gSkip.erase(std::remove_if(gSkip.begin(), gSkip.end(),
                             [&](const Skip& s) { return s.addr == addr || (int32_t)(s.until - now) <= 0; }),
              gSkip.end());
  if (gSkip.size() < 8) gSkip.push_back({addr, now + ms});
}

void setLastGood(const std::string& addr) {
  std::lock_guard<std::mutex> lk(gCandMx);
  gLastGood = addr;
}

uint32_t backoffMs() { return gFails <= 1 ? 3000 : std::min<uint32_t>(3000u << (gFails - 1), 30000); }

// FitShow variants: {service, write, notify, notify-alt}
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
// Microchip "transparent UART" service: Domyos, Spirit and Sole all use it (told apart by their name).
const NimBLEUUID kMchpService("49535343-fe7d-4ae5-8fa9-9fafd205e455");
const NimBLEUUID kMchpWrite("49535343-8841-43f4-a8d4-ecbe34729bb3");
const NimBLEUUID kMchpNotify("49535343-1e4d-4bd9-ba61-23c647249616");
// Nautilus / Schwinn / Bowflex: the same write characteristic in every module version.
const NimBLEUUID kNautilusWrite("1717b3c0-9803-11e3-90e1-0002a5d5c51b");
const NimBLEUUID kWalkingPad((uint16_t)walkingpad::kService);

// One notification, copied out of the BLE task (gRxQueue). src: TreadmillSource (treadmill.h).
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

// FTMS (the standard fitness-machine protocol)
bool gHasFtms = false;    // the treadmill's FTMS data could be subscribed to
bool gTechnogym = false;  // Technogym MyRun: FTMS with a coded "request control"
// The treadmill's FTMS control point. Written by control.cpp (the bridge's own control), by the relay for apps
// (their writes passed on unchanged), and for KICKR RUN's incline.
NimBLERemoteCharacteristic* gFtmsCp = nullptr;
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

// Treadmills with their own protocol (lib/Brands). Like the WalkingPad, their status becomes a FitShow status and the
// FitShow control from control.cpp (with all its limits, STOP always) is translated into their commands (brControl).
enum Brand : uint8_t {
  BR_NONE, BR_PITPAT, BR_SPERAX, BR_DOMYOS, BR_SPIRIT, BR_NAUTILUS, BR_ECHELON, BR_ESLINKER,
  BR_MERACH, BR_RZ, BR_GFIT, BR_HNK, BR_SOLE, BR_KS1234, BR_TRUE, BR_LIFESPAN, BR_FOCUS, BR_PAFERS, BR_KICKRUN, BR_OCTANE,
  BR_FOOTPOD, BR_BOWFLEX, BR_IFIT, BR_SIM
};
const char* const kBrandNames[] = {"", "PitPat", "Sperax", "Domyos", "Spirit", "Nautilus", "Echelon", "Eslinker",
                                   "Merach", "RZ_TreadMil", "GFit", "LJJ (HNK)", "Sole", "KingSmith",
                                   "True", "LifeSpan", "Focus", "Pafers", "KICKR RUN", "Octane", "Foot sensor", "Bowflex", "iFit Wi-Fi", "Simulator"};
bool gSimMode = false;   // no treadmill at all: a simulated one (setting simulator)
bool gWifiMode = false;  // the treadmill is an iFit Wi-Fi console (setting wifi_treadmill)
brands::octane::Assembler gOctAsm;
brands::bowflex::Kind gBfKind = brands::bowflex::T216;
bool gKrFirst = true;      // KICKR RUN: the first speed command has its own flag
bool gKrRemote = false;    // ... and remote control is switched on once
bool gKrFtmsCtl = false;   // ... its FTMS control point (incline) taken once
brands::truetm::Kind gTrueKind = brands::truetm::TRUE_;
brands::lifespan::Query gLsQuery = brands::lifespan::Q_NONE;  // the answer that comes next
uint8_t gLsPoll = 0;
bool gSpxP3 = false;                 // Sperax P3 Max (incline, its own status layout)
bool gBrWithResponse = false;        // Merach: its control needs write-with-response
NimBLERemoteCharacteristic* gGfitKeep = nullptr;  // GFit: 88 written here keeps the link
brands::sole::Info gSoleInfo;
brands::ks1234::Lines gKsLines;
brands::ks1234::State gKsState;
uint8_t gKsStartTries = 0;           // KingSmith: a refused start is sent again (max 3)
uint8_t gKsSpeedTries = 0;           // ... and a speed that did not take
uint32_t gKsSpeedAt = 0;
uint32_t gBrRxAt = 0;                // last status from the treadmill itself (the reading is refreshed for 30 s)
uint32_t gHnkReadyAt = 0;
bool gEchS4 = false;   // Echelon Stride 4 (a different connect/start sequence)
bool gEsang = false;   // Eslinker "ESANGLINKER" (pairing + control); other Eslinker pads: status only
// The reading being built up, for brands that send their values in separate messages or only when they change
// (most of them); brands that send a whole status each time use a local Reading instead.
brands::Reading gBrCur;
uint32_t gEchPollAt = 0;
brands::spirit::Model gSpiritModel = brands::spirit::XT_OTHER;
// Spirit and Sole change speed (Spirit also incline) only by "button" steps: direction of the last step (+1/-1),
// 2 = new target, direction not chosen yet, 0 = target reached.
int gSpStep = 0;
int gSpIncStep = 0;
uint32_t gSpDistAt = 0;   // distance integrated from the speed (treadmills that do not send it)
float gBrDistM = 0;
Brand gBrand = BR_NONE;   // the brand in use (BR_NONE: FitShow, WalkingPad or plain FTMS)
NimBLERemoteCharacteristic* gBrWrite = nullptr;  // where its commands go; nullptr = status only (True, foot sensor)
uint32_t gBrLastTx = 0;
uint8_t gBrCounter = 0;   // message counter some protocols carry (PitPat, Echelon)
bool gBrFramed = false;  // PitPat: requests wrapped as 4D 00 <counter> <len>
brands::sperax::Assembler gSpxAsm;
brands::domyos::Joiner gDomJoin;
brands::Reading gBrLast;  // the previous reading: changes are logged, a new run is noticed
bool gBrLogged = false;
uint32_t gBrMs = 0, gBrSecsAt = 0;  // workout time counted by the bridge (brands that send none) and its last tick
std::deque<brands::Write> gBrQueue;  // commands, written one by one with their gaps
uint32_t gBrNextTx = 0;
uint16_t gBrTarget100 = 100;  // last speed asked for (km/h x100): a start (or resume) runs at it
int gBrIncline = 0;           // last incline asked for: sent with the start and with speed changes

// Own-protocol brand from the advertised name (BR_NONE if the name tells nothing). Order matters: Bowflex before
// Nautilus (Bowflex T-series also match the Nautilus names), Spirit first (its names are the most specific).
Brand brandForName(const std::string& n) {
  if (n.empty()) return BR_NONE;
  brands::spirit::Model m;
  if (brands::spirit::isName(n.c_str(), m)) return BR_SPIRIT;
  if (brands::bowflex::isName(n.c_str())) return BR_BOWFLEX;
  if (brands::nautilus::isName(n.c_str())) return BR_NAUTILUS;
  if (brands::pitpat::isName(n.c_str())) return BR_PITPAT;
  if (brands::sperax::isName(n.c_str()) || brands::sperax::isP3Name(n.c_str())) return BR_SPERAX;
  if (brands::rz::isName(n.c_str())) return BR_RZ;
  if (brands::fitime::isHnkName(n.c_str())) return BR_HNK;
  if (brands::sole::isName(n.c_str())) return BR_SOLE;
  int kst;
  if (brands::ks1234::isName(n.c_str(), kst)) return BR_KS1234;
  if (brands::lifespan::isName(n.c_str())) return BR_LIFESPAN;
  if (brands::focus::isName(n.c_str())) return BR_FOCUS;
  if (brands::pafers::isName(n.c_str())) return BR_PAFERS;
  if (brands::octane::isName(n.c_str())) return BR_OCTANE;
  brands::truetm::Kind tk;
  if (brands::truetm::isName(n.c_str(), tk)) return BR_TRUE;
  if (brands::domyos::isName(n.c_str())) return BR_DOMYOS;
  bool b;
  if (brands::echelon::isName(n.c_str(), b)) return BR_ECHELON;
  if (brands::eslinker::isName(n.c_str(), b)) return BR_ESLINKER;
  return BR_NONE;
}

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

// What a device nearby says about itself.
struct NearbyInfo {
  String name, services, maker;
};
NearbyInfo about(const Nearby& n) {
  NearbyInfo i;
  bridge::AdvReader r(n.adv, n.len);
  bridge::AdvField f;
  String data;
  int uuids = 0, datas = 0;
  while (r.next(f)) {
    if (bridge::advIsName(f.type) && (i.name.isEmpty() || f.type == 0x09)) i.name = "", i.name.concat((const char*)f.data, min(f.len, (size_t)30));
    if (size_t k = bridge::advUuidSize(f.type))
      for (size_t at = 0; at + k <= f.len && uuids < 6; at += k, uuids++)
        put(i.services, "%%", {uuids ? " " : "", NimBLEUUID(f.data + at, k).toString()});
    size_t k = bridge::advServiceDataSize(f.type);
    if (k && k <= f.len && datas < 3) put(data, " data:%", {NimBLEUUID(f.data, k).toString()}), datas++;
    if (f.type == 0xFF && i.maker.isEmpty()) {
      char m[2 * 20 + 1] = "";
      toHex(f.data, min(f.len, (size_t)20), m, sizeof(m));
      i.maker = m;
    }
  }
  i.services += data;
  return i;
}

bool hasName(const Nearby& n) {
  bridge::AdvReader r(n.adv, n.len);
  bridge::AdvField f;
  while (r.next(f))
    if (bridge::advIsName(f.type)) return true;
  return false;
}

// The devices nearby, strongest first. Caller holds gCandMx.
std::vector<const Nearby*> nearbyByStrength() {
  std::vector<const Nearby*> v;
  v.reserve(gNearby.size());
  for (auto& n : gNearby) v.push_back(&n);
  std::sort(v.begin(), v.end(), [](const Nearby* a, const Nearby* b) { return a->rssi > b->rssi; });
  return v;
}

void noteNearby(const NimBLEAdvertisedDevice* dev) {
  const bool named = dev->haveName();
  if (!named && !dev->haveServiceUUID() && !dev->haveManufacturerData()) return;
  const NimBLEAddress& addr = dev->getAddress();
  const int8_t rssi = dev->getRSSI();
  const uint32_t now = millis();
  std::lock_guard<std::mutex> lk(gCandMx);
  Nearby *e = nullptr, *oldest = nullptr, *weakest = nullptr;
  for (auto& n : gNearby) {
    if (n.addr == addr) e = &n;
    if (!oldest || n.seenAt < oldest->seenAt) oldest = &n;
    if (!weakest || n.rssi < weakest->rssi) weakest = &n;
  }
  const bool known = e;
  if (!e) {
    if (gNearby.size() < kMaxNearby) {
      gNearby.push_back({});
      e = &gNearby.back();
    } else if (now - oldest->seenAt >= 60000) {  // full: replace the one not seen for the longest time, else the weakest
      e = oldest;
    } else if (weakest->rssi < rssi) {
      e = weakest;
    } else {
      return;
    }
    e->addr = addr;
    e->len = 0;
  }
  if (named || !known || !hasName(*e)) {  // without its scan response a device may have no name: keep what we had
    const std::vector<uint8_t>& p = dev->getPayload();
    e->len = (uint8_t)min(p.size(), sizeof(e->adv));
    memcpy(e->adv, p.data(), e->len);
  }
  e->rssi = rssi;
  e->conn = dev->isConnectable();
  e->seenAt = now;
}

// The FTMS service data (flags, machine type) says what kind of machine it is. A bike, rower or cross trainer
// advertises the same 0x1826 service: it must not be taken as the treadmill. No service data = maybe a treadmill.
bool ftmsNotTreadmill(const NimBLEAdvertisedDevice* dev, const NimBLEUUID& ftmsUuid) {
  std::string sd = dev->getServiceData(ftmsUuid);
  if (sd.size() < 3) return false;
  uint16_t type = (uint8_t)sd[1] | ((uint8_t)sd[2] << 8);  // bit 0 treadmill, 1 cross trainer, ... 5 indoor bike
  return type != 0 && !(type & 0x0001);
}

// Frees the scan results in the BLE task (see ScanCallbacks::onScanEnd for why not in the loop task) after a scan
// stopped from the loop, which does not end in onScanEnd. The event runs after whatever scan event that task is
// still busy with; put in again while it waits, it runs once. Only after NimBLEDevice::init().
ble_npl_event gClearScanEv;
bool gClearScanInit = false;
void clearScanEvent(ble_npl_event*) { NimBLEDevice::getScan()->clearResults(); }  // does nothing while a scan runs
void freeScanResults() {
  if (!gClearScanInit) {
    ble_npl_event_init(&gClearScanEv, clearScanEvent, nullptr);
    gClearScanInit = true;
  }
  ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &gClearScanEv);
}

class ScanCallbacks : public NimBLEScanCallbacks {
  // The found devices are only freed here, in the BLE task itself: freeing them from the loop (a scan started with
  // "clear the results") can hit a device this task is still handing to onResult, and crash.
  void onScanEnd(const NimBLEScanResults&, int) override { NimBLEDevice::getScan()->clearResults(); }

  std::vector<uint64_t> seen_;  // addresses already logged once ("seen ..." lines)

  // Runs in the BLE task for every advertisement (and scan response): keep it short, no blocking calls.
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    hrNoteAdvert(dev);  // heart-rate straps (also while connected to the treadmill)
    podNoteAdvert(dev);  // foot sensors
    noteNearby(dev);
    if (gWifiMode || gSimMode) return;  // the treadmill is reached over Wi-Fi, or simulated
    if (gFound || gInsp == INSP_WAITING || gInsp == INSP_LISTENING) return;
    // Built once: these are compared against every advertisement.
    static const NimBLEUUID kKs1234((uint16_t)brands::ks1234::kService), kHnk((uint16_t)0xffb0),
        kMerach(brands::merach::kService), kRsc((uint16_t)0x1814);
    std::string addr = dev->getAddress().toString();
    std::string name = dev->haveName() ? dev->getName() : "";
    bool fitshowSvc = dev->isAdvertisingService(kUuidSets[0].service) ||
                      dev->isAdvertisingService(kUuidSets[1].service);
    bool ftms = dev->isAdvertisingService(kFtms);
    bool notTreadmill = ftms && ftmsNotTreadmill(dev, kFtms);  // an FTMS bike / rower / cross trainer
    bool wp = walkingpad::isWalkingPadName(name.c_str()) || dev->isAdvertisingService(kWalkingPad);
    Brand br = brandForName(name);
    if (br == BR_NONE) {  // a few are known by the service they advertise
      if (dev->isAdvertisingService(kKs1234)) br = BR_KS1234;
      else if (dev->isAdvertisingService(kHnk)) br = BR_HNK;
      else if (dev->isAdvertisingService(kMerach)) br = BR_MERACH;
      else if (!ftms && !fitshowSvc && !wp && dev->isAdvertisingService(kRsc) &&
               !cfg.podAddr.equalsIgnoreCase(addr.c_str()))
        br = BR_FOOTPOD;  // a foot sensor as the treadmill (one without Bluetooth): only when picked
    }
    const char* brandName = br != BR_NONE ? kBrandNames[br] : brands::unsupportedBrand(name.c_str());
    bool looksLikeTreadmill = fitshowSvc || (ftms && !notTreadmill) || wp || brandName;

    // Candidates for the picker in the web settings (max 12; the oldest is replaced after 2 minutes unseen).
    if (looksLikeTreadmill) {
      std::lock_guard<std::mutex> lk(gCandMx);
      Candidate* c = nullptr;
      for (auto& e : gCandidates)
        if (e.addr == addr) c = &e;
      if (!c && gCandidates.size() < 12) {
        gCandidates.push_back({addr, name, 0, fitshowSvc, ftms, wp, 0, brandName});
        c = &gCandidates.back();
      } else if (!c) {
        Candidate* old = &gCandidates[0];
        for (auto& e : gCandidates)
          if (e.seenAt < old->seenAt) old = &e;
        if (millis() - old->seenAt > 120000) *old = {addr, name, 0, fitshowSvc, ftms, wp, 0, brandName}, c = old;
      }
      if (c) {
        c->rssi = dev->getRSSI();
        c->seenAt = millis();
        if (!name.empty()) c->name = name;
        if (brandName) c->brand = brandName;
        c->fitshow |= fitshowSvc;
        c->ftms |= ftms;
        c->walkingpad |= wp;
      }
    }

    // Log each named device once, so the treadmill can be identified
    // even if its name does not start with "FS-".
    if ((!name.empty() || looksLikeTreadmill) && seen_.size() < 60) {
      const uint64_t id = dev->getAddress();
      if (std::find(seen_.begin(), seen_.end(), id) == seen_.end()) {
        seen_.push_back(id);
        logf("seen %s '%s' rssi=%d%s%s%s%s%s%s%s", addr.c_str(), name.c_str(), dev->getRSSI(),
             fitshowSvc ? " [FFF0/FFE0]" : "", ftms ? " [FTMS]" : "", notTreadmill ? " (not a treadmill)" : "",
             wp ? " [WalkingPad]" : "", brandName ? " [" : "", brandName ? brandName : "",
             brandName ? (br != BR_NONE ? "]" : ", own protocol: not supported yet]") : "");
      }
    }

    // Is it the treadmill? A picked address: only that one. Automatic: anything we can talk to, except
    // FTMS machines of another kind, Pafers (its bikes share the name) and foot sensors (only when picked).
    bool picked = cfg.treadmillAddr.length() > 0;
    bool match = picked ? (addr == std::string(cfg.treadmillAddr.c_str()))
                        : (name.rfind(TREADMILL_NAME_PREFIX, 0) == 0 || fitshowSvc || (ftms && !notTreadmill) || wp ||
                           (br != BR_NONE && br != BR_PAFERS && br != BR_FOOTPOD));
    if (!match) return;
    std::lock_guard<std::mutex> lk(gCandMx);
    if (!picked && isSkipped(addr)) return;  // failed a moment ago: give the others a chance
    bool now = picked || addr == gLastGood;
    // Keep the best offer: one that needs no waiting, else the strongest signal. The same device updates its own.
    bool same = gPick.valid && gPick.addr == dev->getAddress();
    bool better = !gPick.valid || same || (now && !gPick.now) || (now == gPick.now && dev->getRSSI() > gPick.rssi + 3);
    if (!better) return;
    if (!gPick.valid) gPick.firstAt = millis();
    gPick.valid = true;
    gPick.addr = dev->getAddress();
    if (!name.empty() || !same) gPick.name = name;
    gPick.payload = dev->getPayload();
    // Not the treadmill's own advertisement for WalkingPads and brands: their own app would take the bridge for
    // the treadmill and talk its protocol to it. Plain FTMS instead.
    gPick.ownAdv = ((wp && !fitshowSvc) || br != BR_NONE) && !ftms;
    gPick.rssi = dev->getRSSI();
    gPick.now = now;
  }
} gScanCallbacks;

bool gScansPaused = false;  // bleScansPause(): uploads that need the radio's memory

// Takes the chosen treadmill (automatic mode: after the choice window) and starts connecting. Loop task.
bool takePick() {
  Pick p;
  {
    std::lock_guard<std::mutex> lk(gCandMx);
    if (!gPick.valid || (!gPick.now && millis() - gPick.firstAt < kChooseMs)) return false;
    p = gPick;
    gPick = Pick();
    p.now = p.now && !cfg.treadmillAddr.length();  // reused below: true = "the treadmill from before"
  }
  NimBLEDevice::getScan()->stop();
  freeScanResults();
  std::string addr = p.addr.toString();
  // The complete advertisement is logged: the relay copies it, so apps take the bridge for the treadmill.
  logf("chosen %s '%s' rssi=%d%s", addr.c_str(), p.name.c_str(), p.rssi,
       cfg.treadmillAddr.length() ? " (picked in the settings)" : p.now ? " (the treadmill from before)" : "");
  logf("ADV %s type=%d payload %s", addr.c_str(), (int)p.addr.getType(), hex(p.payload.data(), p.payload.size()).c_str());
  if (p.ownAdv) {
    const uint8_t own[] = {0x02, 0x01, 0x06, 0x03, 0x03, 0x26, 0x18, 0x06, 0x16, 0x26, 0x18, 0x01, 0x01, 0x00};
    relaySetTreadmillAdvertisement(own, sizeof(own));
  } else {
    relaySetTreadmillAdvertisement(p.payload.data(), p.payload.size());
  }
  gTargetAddr = p.addr;
  gTargetName = p.name;
  gFound = true;
  return true;
}

// A connection attempt failed or gave nothing usable: wait longer each time, and in automatic mode leave this
// address out of the choice for a while so another treadmill nearby gets its turn.
void attemptFailed(uint32_t skipMs) {
  if (gFails < 10) gFails++;
  if (!cfg.treadmillAddr.length()) skipAddr(gTargetAddr.toString(), skipMs);
  setState(State::Backoff);
}

void startScan() {
  if (gScansPaused) return;
  bleScanStart(5000);  // 5 s windows, restarted by loop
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
void onIgnore(NimBLERemoteCharacteristic*, uint8_t*, size_t, bool) {}  // indications that must be enabled only
void onWalkingPad(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_WALKINGPAD, d, n); }
void onBrand(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_BRAND, d, n); }
void onBrandMain(NimBLERemoteCharacteristic*, uint8_t* d, size_t n, bool) { queuePacket(SRC_BRAND_MAIN, d, n); }

// " read write notify ..." for the service lists (log, /services, report).
String chrProps(NimBLERemoteCharacteristic* chr) {
  String props;
  if (chr->canRead()) props += " read";
  if (chr->canWrite()) props += " write";
  if (chr->canWriteNoResponse()) props += " write-no-resp";
  if (chr->canNotify()) props += " notify";
  if (chr->canIndicate()) props += " indicate";
  return props;
}

// A read value as "      = 'text' [hex]" (non-printable bytes as dots), at most maxHex bytes in hex.
String valueLine(const NimBLEAttValue& v, size_t maxHex) {
  String ascii;
  for (size_t i = 0; i < v.size(); i++) ascii += (v.data()[i] >= 32 && v.data()[i] < 127) ? (char)v.data()[i] : '.';
  return "      = '" + ascii + "' [" + hex(v.data(), v.size() < maxHex ? v.size() : maxHex) + "]";
}

bool isInfoService(NimBLERemoteService* svc) {  // GAP 1800 / Device Information 180A
  static const NimBLEUUID kGap((uint16_t)0x1800), kDis((uint16_t)0x180a);
  return svc->getUUID() == kGap || svc->getUUID() == kDis;
}

// Reads the whole GATT table of the treadmill (one discovery; later lookups use the cache), logs it and keeps it
// for /services and the report. The 1800 / 180A values are also given to the relay, which shows them to apps.
void dumpServices() {
  gServices = "";
  // At most 3000 characters are kept: a device with a huge table (or one that pretends to be a treadmill) cannot
  // fill the memory this way. Every line still goes to the log.
  auto keep = [](const String& line) {
    constexpr size_t kMaxText = 3000;
    if (gServices.length() < kMaxText) gServices += line + "\n";
    else if (!gServices.endsWith("…\n")) gServices += "(more services: see the log)\n…\n";
  };
  logf("GATT services:");
  for (auto* svc : gClient->getServices(true)) {
    String line = "service " + String(svc->getUUID().toString().c_str());
    logf("  %s", line.c_str());
    keep(line);
    bool infoSvc = isInfoService(svc);
    for (auto* chr : svc->getCharacteristics(true)) {
      line = "  char " + String(chr->getUUID().toString().c_str()) + chrProps(chr);
      logf("  %s", line.c_str());
      keep(line);
      // Read the GAP / Device Information values (name, model, serial, firmware...): the app may use them
      // to identify the treadmill, so the bridge must be able to copy them.
      if (infoSvc && chr->canRead()) {
        NimBLEAttValue v = chr->readValue();
        String val = valueLine(v, 64);
        if (chr->getUUID().bitSize() == 16) relaySetValue(reinterpret_cast<const ble_uuid16_t*>(chr->getUUID().getBase())->value, v.data(), v.size());
        logf("%s", val.c_str());
        keep(val);
      }
    }
  }
}

// Notifications if the characteristic has them, else indications. False if neither (or the write to its CCCD failed).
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

// Standard FTMS: read capabilities and ranges, subscribe to data + status. Nothing here moves the belt: the only
// writes are the unlocks some brands need before their control point listens (Merach, Ypoo, Technogym).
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
  // Subscribing to the control point only enables its replies.
  gFtmsCp = svc->getCharacteristic(NimBLEUUID(ftms::UUID_CONTROL_POINT));
  if (gFtmsCp && !subscribe(gFtmsCp, onFtmsCp)) gFtmsCp = nullptr;
  logf("FTMS control point: %s", gFtmsCp ? "available" : "not available");
  // Merach MRK-T: its control point needs an unlock on its own characteristic (in a service of its own).
  for (auto* s2 : gClient->getServices(false)) {
    NimBLERemoteCharacteristic* c = s2->getCharacteristic(NimBLEUUID(brands::merachunlock::kChr));
    if (!c) continue;
    subscribe(c, onIgnore);  // its answer comes as an indication; not an FTMS control point reply
    bool ok = c->writeValue(brands::merachunlock::kUnlock, sizeof(brands::merachunlock::kUnlock), false);
    logf("FTMS: Merach unlock %s", ok ? "sent" : "failed");
    break;
  }
  // Technogym MyRun: settings as text on its own characteristic, one byte per write.
  gTechnogym = false;
  for (auto* s2 : gClient->getServices(false)) {
    NimBLERemoteCharacteristic* c = s2->getCharacteristic(NimBLEUUID(brands::technogym::kCustom));
    if (!c) continue;
    gTechnogym = true;
    if (gFtmsCp) gFtmsCp->writeValue(brands::technogym::kRequestControl, sizeof(brands::technogym::kRequestControl), true);
    for (const char* line : brands::technogym::kSettings)
      for (const char* p = line; *p; p++) c->writeValue((const uint8_t*)p, 1, false);
    logf("FTMS: Technogym MyRun settings sent (control point with its code)");
    break;
  }
  // Ypoo: the control point only listens after an unlock on its own characteristic in the FTMS service.
  if (NimBLERemoteCharacteristic* u = svc->getCharacteristic(NimBLEUUID(brands::ypoo::kUnlockChr))) {
    bool ok = u->writeValue(brands::ypoo::kUnlock, sizeof(brands::ypoo::kUnlock), !u->canWriteNoResponse());
    logf("FTMS: Ypoo unlock %s", ok ? "sent" : "failed");
  }
  logf("FTMS subscribed: treadmill data %s, machine status %s, training status %s", data ? "yes" : "NO",
       machine ? "yes" : "no", training ? "yes" : "no");
  return data;
}

void brQueue(const uint8_t* d, size_t n, uint16_t gapMs);
// Queues a whole sequence (connect / start / stop) as lib/Brands returns it: each write with its own gap after it.
void brQueueAll(const brands::Write* w, size_t k) {
  for (size_t i = 0; i < k; i++) brQueue(w[i].data, w[i].len, w[i].gapMs);
}
void brReading(const brands::Reading& r);
bool brWrite(const uint8_t* b, size_t n);

// Uses service svcId with write wId and notify nId for brand b, if the treadmill has all three and the subscribe works.
bool brandTry(Brand b, const NimBLEUUID& svcId, const NimBLEUUID& wId, const NimBLEUUID& nId) {
  NimBLERemoteService* svc = gClient->getService(svcId);
  if (!svc) return false;
  NimBLERemoteCharacteristic* w = svc->getCharacteristic(wId);
  NimBLERemoteCharacteristic* n = svc->getCharacteristic(nId);
  if (!w || !subscribe(n, onBrand)) return false;
  gBrand = b;
  gBrWrite = w;
  logf("%s: using service %s (write %s, notify %s); control translated from FitShow",
       kBrandNames[b], svcId.toString().c_str(), wId.toString().c_str(), nId.toString().c_str());
  return true;
}

// KingSmith: one text line, base64 + \\r, in 20-byte writes.
void ksSend(const char* line, uint16_t gapMs = 300) {
  uint8_t w[160];
  size_t n = brands::ks1234::encode(line, w, sizeof(w), gKsLines.table());
  for (size_t i = 0; i < n; i += 20) brQueue(w + i, n - i < 20 ? n - i : 20, i + 20 >= n ? gapMs : 20);
  logf("KingSmith TX '%s'", line);
}

uint32_t gKsHelloAt = 0;  // last handshake; no answer at all = the next alphabet
uint8_t gKsTries = 0;
bool gKsHeard = false;

void ksConnect() {
  char b[80];
  gKsHelloAt = millis();
  ksSend("shake");
  snprintf(b, sizeof(b), "time_posix %lu", (unsigned long)time(nullptr));
  ksSend(b);
  ksSend("version");
  ksSend("servers getProp 1 3 7 8 9 16 17 18 19 21 22 23 24 13 15");
  snprintf(b, sizeof(b), "props user_id %lu", (unsigned long)(ESP.getEfuseMac() & 0x7FFFFFFF));  // any stable number
  ksSend(b);
  ksSend("get_pk");
  ksSend("props ControlMode 1");
  ksSend("servers getProp 1 9 15 2 10 11 12 13 14");  // live data from now on
}

// Own-protocol treadmills (lib/Brands), tried only when neither FitShow, WalkingPad nor FTMS was usable (Merach and
// KICKR RUN: next to FTMS). byName = the brand its advertised name gave; BR_NONE = unknown name, then the services
// that only one brand uses are tried (HNK FFB0, KingSmith 1234, GFit, PitPat FF00/FFFF/FBA0, Domyos).
// First all per-connection brand state is reset; on success gBrand / gBrWrite are set and the brand's connect
// sequence is queued (sent by brLoop with its gaps).
void setupBrand(Brand byName) {
  gSpxAsm = brands::sperax::Assembler();
  gDomJoin = brands::domyos::Joiner();
  gBrLast = brands::Reading();
  gBrLogged = false;
  gBrCounter = 0;
  gBrMs = 0;
  gBrSecsAt = 0;
  gBrLastTx = 0;
  gBrQueue.clear();
  gBrNextTx = 0;
  gBrTarget100 = 100;
  gBrIncline = 0;
  gRangeMaxSpeed = 0;  // no FTMS range: filled from the brand's own status, if it tells
  gRangeMaxIncline = -1;
  const NimBLEUUID u16[] = {NimBLEUUID((uint16_t)0xfff0), NimBLEUUID((uint16_t)0xfff1), NimBLEUUID((uint16_t)0xfff2)};
  gSpStep = gSpIncStep = 0;
  gSpDistAt = 0;
  gBrDistM = 0;
  gBrCur = brands::Reading();
  gEchPollAt = 0;
  gSpxP3 = false;
  gBrWithResponse = false;
  gGfitKeep = nullptr;
  gSoleInfo = brands::sole::Info();
  gKsLines = brands::ks1234::Lines();
  gKsState = brands::ks1234::State();
  gKsStartTries = gKsSpeedTries = 0;
  gKsSpeedAt = 0;
  gBrRxAt = 0;
  gHnkReadyAt = 0;
  gLsQuery = brands::lifespan::Q_NONE;
  gLsPoll = 0;
  if (byName == BR_TRUE) {
    brands::truetm::isName(gTargetName.c_str(), gTrueKind);
    NimBLERemoteService* svc = gClient->getService(NimBLEUUID(brands::truetm::kService));
    if (svc && subscribe(svc->getCharacteristic(NimBLEUUID(brands::truetm::kNotify)), onBrand)) {
      gBrand = BR_TRUE;
      gBrWrite = nullptr;
      logf("True: status only (speed and incline): run it from its console");
    }
    return;
  }
  if (byName == BR_OCTANE && brandTry(BR_OCTANE, NimBLEUUID(brands::octane::kService), NimBLEUUID(brands::octane::kWrite),
                                      NimBLEUUID(brands::octane::kNotify))) {
    gOctAsm = brands::octane::Assembler();
    brQueue(brands::octane::kInit1, sizeof(brands::octane::kInit1), 300);
    brQueue(brands::octane::kInit2, sizeof(brands::octane::kInit2), 300);
    logf("Octane: status only (speed from its pace)");
    return;
  }
  if (byName == BR_LIFESPAN && brandTry(BR_LIFESPAN, u16[0], u16[2], u16[1])) {
    brands::Write w[6];
    size_t k = brands::lifespan::connectSequence(w, 6);
    brQueueAll(w, k);
    gRangeMaxSpeed = 6.4f;  // walking desks
    gRangeMaxIncline = 0;
    return;
  }
  if (byName == BR_FOCUS && brandTry(BR_FOCUS, u16[0], u16[2], u16[1])) {
    brands::Write w[10];
    size_t k = brands::focus::connectSequence(w, 10);
    brQueueAll(w, k);
    return;
  }
  if (byName == BR_PAFERS && brandTry(BR_PAFERS, NimBLEUUID(brands::pafers::kService), NimBLEUUID(brands::pafers::kWrite),
                                      NimBLEUUID(brands::pafers::kNotify))) {
    brands::Write w[12];
    size_t k = brands::pafers::connectSequence(w, 12);
    brQueueAll(w, k);
    return;
  }
  if (byName == BR_KICKRUN) {  // next to FTMS: data and incline from/to FTMS, speed on its own characteristic
    for (auto* svc : gClient->getServices(false)) {
      NimBLERemoteCharacteristic* c = svc->getCharacteristic(NimBLEUUID(brands::kickrun::kCommand));
      if (!c) continue;
      subscribe(c, onBrand);  // the paddle handshake comes here
      gBrand = BR_KICKRUN;
      gBrWrite = c;
      gKrFirst = true;
      gKrRemote = gKrFtmsCtl = false;
      logf("KICKR RUN: speed on %s, incline over FTMS; it follows a new speed after a push on its paddle",
           brands::kickrun::kCommand);
      logf("KICKR RUN: a stop from the bridge may also wait for the paddle - stop it on the treadmill itself");
      break;
    }
    return;
  }
  if (byName == BR_MERACH) {  // next to FTMS: data from FTMS, control on its own service
    NimBLERemoteService* svc = gClient->getService(NimBLEUUID(brands::merach::kService));
    NimBLERemoteCharacteristic* w = svc ? svc->getCharacteristic(NimBLEUUID(brands::merach::kWrite)) : nullptr;
    if (w) {
      gBrand = BR_MERACH;
      gBrWrite = w;
      gBrWithResponse = true;
      gRangeMaxSpeed = 6.4f;  // 4.0 mph
      gRangeMaxIncline = 12;
      logf("Merach: data from FTMS, control on service %s (FFF2)", brands::merach::kService);
    }
    return;
  }
  if (byName == BR_RZ && brandTry(BR_RZ, u16[0], u16[2], u16[1])) {
    logf("RZ_TreadMil: note: its belt keeps running when Bluetooth drops - keep the safety key at hand");
    return;
  }
  if (byName == BR_SOLE && brandTry(BR_SOLE, kMchpService, kMchpWrite, kMchpNotify)) {
    brQueue(brands::sole::kDeviceInfo, sizeof(brands::sole::kDeviceInfo), 500);
    return;
  }
  if ((byName == BR_HNK || byName == BR_NONE) &&
      brandTry(BR_HNK, NimBLEUUID((uint16_t)0xffb0), NimBLEUUID((uint16_t)0xffb2), NimBLEUUID((uint16_t)0xffb1))) {
    brQueue(&brands::fitime::kWake, 1, 500);
    uint8_t b[7];
    brQueue(b, brands::fitime::controller(7, 0, 0, b), 300);  // ready
    gHnkReadyAt = millis();
    return;
  }
  if (byName == BR_NONE || byName == BR_KS1234) {
    // the service and its characteristics come as 1234/FED7/FED8 or with a 0001 / 0002 prefix, per model
    static const char* const kPre[] = {"0000", "0001", "0002"};
    for (const char* p : kPre) {
      char sv[40], wr[40], nt[40];
      snprintf(sv, sizeof(sv), "%s1234-0000-1000-8000-00805f9b34fb", p);
      snprintf(wr, sizeof(wr), "%sfed7-0000-1000-8000-00805f9b34fb", p);
      snprintf(nt, sizeof(nt), "%sfed8-0000-1000-8000-00805f9b34fb", p);
      if (!brandTry(BR_KS1234, NimBLEUUID(sv), NimBLEUUID(wr), NimBLEUUID(nt))) continue;
      int table = 0;
      brands::ks1234::isName(gTargetName.c_str(), table);
      gKsLines.setTable(table);
      gKsTries = 0;
      gKsHeard = false;
      ksConnect();
      return;
    }
    if (byName == BR_KS1234) return;
  }
  if (byName == BR_NONE) {  // GFit: known by its characteristics, in a service that differs per model
    for (auto* svc : gClient->getServices(false)) {
      NimBLERemoteCharacteristic* w = svc->getCharacteristic(NimBLEUUID(brands::fitime::kGfitWrite));
      if (!w) continue;
      if (!brandTry(BR_GFIT, svc->getUUID(), NimBLEUUID(brands::fitime::kGfitWrite), NimBLEUUID(brands::fitime::kGfitNotify)))
        break;
      gGfitKeep = svc->getCharacteristic(NimBLEUUID(brands::fitime::kGfitKeep));
      if (gGfitKeep) gGfitKeep->writeValue(&brands::fitime::kWake, 1, !gGfitKeep->canWriteNoResponse());
      return;
    }
  }
  if (byName == BR_ECHELON) {
    brands::echelon::isName(gTargetName.c_str(), gEchS4);
    if (brandTry(BR_ECHELON, NimBLEUUID(brands::echelon::kService), NimBLEUUID(brands::echelon::kWrite),
                 NimBLEUUID(brands::echelon::kNotify1))) {
      NimBLERemoteService* svc = gClient->getService(NimBLEUUID(brands::echelon::kService));
      subscribe(svc->getCharacteristic(NimBLEUUID(brands::echelon::kNotify2)), onBrand);
      brands::Write w[12];
      size_t k = brands::echelon::connectSequence(gEchS4, w, 12);
      brQueueAll(w, k);
      return;
    }
  }
  if (byName == BR_ESLINKER) {
    brands::eslinker::isName(gTargetName.c_str(), gEsang);
    if (brandTry(BR_ESLINKER, u16[0], u16[2], u16[1])) {
      brands::Write w[16];
      size_t k = brands::eslinker::connectSequence(gEsang, w, 16);
      brQueueAll(w, k);
      if (!gEsang) logf("Eslinker: this model is read only (speed and incline from its status): use its remote");
      return;
    }
  }
  if (byName == BR_SPERAX && brandTry(BR_SPERAX, u16[0], u16[2], u16[1])) {
    gSpxP3 = brands::sperax::isP3Name(gTargetName.c_str());
    if (gSpxP3) {
      uint8_t b[16];
      brQueue(b, brands::sperax::frame(0x01, nullptr, 0, b, sizeof(b)), 300);  // hello
    }
    return;
  }
  if (byName == BR_SPIRIT) {
    brands::spirit::isName(gTargetName.c_str(), gSpiritModel);
    if (brandTry(BR_SPIRIT, kMchpService, kMchpWrite, kMchpNotify)) {
      brands::Write w[24];
      size_t k = brands::spirit::connectSequence(gSpiritModel, w, 24);
      brQueueAll(w, k);
      return;
    }
  }
  if (byName == BR_BOWFLEX) {  // the service found tells the model
    const char* notes[] = {"6be8f580-9803-11e3-ab03-0002a5d5c51b", "35ddd0a0-9803-11e3-9a8b-0002a5d5c51b",
                           "b8066ec0-9803-11e3-8346-0002a5d5c51b", "d57cda20-9803-11e3-8426-0002a5d5c51b"};
    for (int k = 0; k < 5; k++) {
      NimBLERemoteService* svc = gClient->getService(NimBLEUUID(brands::bowflex::kServices[k]));
      if (!svc) continue;
      NimBLERemoteCharacteristic* w = svc->getCharacteristic(kNautilusWrite);
      int subs = subscribe(svc->getCharacteristic(NimBLEUUID(brands::bowflex::kStatusChr)), onBrandMain) ? 1 : 0;
      for (const char* nid : notes) subs += subscribe(svc->getCharacteristic(NimBLEUUID(nid)), onBrand) ? 1 : 0;
      if (!w || !subs) continue;
      gBrand = BR_BOWFLEX;
      gBfKind = (brands::bowflex::Kind)k;
      if (gBfKind == brands::bowflex::T216 && strncasecmp(gTargetName.c_str(), "BOWFLEX T128", 12) == 0) gBfKind = brands::bowflex::T128;
      gBrWrite = w;
      gBrWithResponse = true;
      brands::Write iw[5];
      size_t m = brands::bowflex::initSequence(iw, 5);
      brQueueAll(iw, m);
      const char* kinds[] = {"T216", "T128", "T6", "BTX116", "T8J"};
      logf("Bowflex (%s layout): start and stop from the bridge; speed and incline on the console", kinds[gBfKind]);
      return;
    }
    byName = BR_NAUTILUS;  // an older module: as Nautilus
  }
  if (byName == BR_NAUTILUS) {
    // Several module versions: the status comes on one of these characteristics, depending on the model.
    const char* svcs[] = {"89e14b5e-a841-48ad-b580-935f4545fffc", "f12f71ab-c228-45f2-98a2-6654f9adbe78",
                          "19df5b20-31c7-11e6-a336-0002a5d5c51b", "688a15a0-3a30-11e6-b3f8-0002a5d5c51b",
                          "4b2387a0-be8e-11e3-8039-0002a5d5c51b", "edff9e80-cad7-11e5-ab63-0002a5d5c51b",
                          "b5c78780-cad7-11e5-b9f8-0002a5d5c51b"};
    const char* notes[] = {"a46a4a80-9803-11e3-8f3c-0002a5d5c51b", "6be8f580-9803-11e3-ab03-0002a5d5c51b",
                           "35ddd0a0-9803-11e3-9a8b-0002a5d5c51b", "b8066ec0-9803-11e3-8346-0002a5d5c51b",
                           "d57cda20-9803-11e3-8426-0002a5d5c51b"};
    for (const char* sid : svcs) {
      NimBLERemoteService* svc = gClient->getService(NimBLEUUID(sid));
      if (!svc) continue;
      NimBLERemoteCharacteristic* w = svc->getCharacteristic(kNautilusWrite);
      int subs = 0;
      for (const char* nid : notes) subs += subscribe(svc->getCharacteristic(NimBLEUUID(nid)), onBrand) ? 1 : 0;
      if (!w || !subs) continue;
      gBrand = BR_NAUTILUS;
      gBrWrite = w;
      const uint8_t hello[] = {0x07, 0x01, 0xD3, 0x00, 0x1F, 0x05, 0x01};  // what its own app sends after connecting
      brQueue(hello, sizeof(hello), 300);
      logf("Nautilus: using service %s (%d notify characteristics); status only, start the run on the console", sid, subs);
      return;
    }
  }
  if (byName == BR_PITPAT || byName == BR_NONE) {
    gBrFramed = true;  // the models on FF00/FFF0/FFFF want the 4D wrapper; the newest (FBA0) the bare request
    if (brandTry(BR_PITPAT, NimBLEUUID((uint16_t)0xff00), NimBLEUUID((uint16_t)0xff01), NimBLEUUID((uint16_t)0xff02))) return;
    if (brandTry(BR_PITPAT, NimBLEUUID((uint16_t)0xffff), NimBLEUUID((uint16_t)0xfff1), NimBLEUUID((uint16_t)0xfff2))) return;
    gBrFramed = false;
    if (brandTry(BR_PITPAT, NimBLEUUID((uint16_t)0xfba0), u16[1], u16[2])) return;
    gBrFramed = true;
    if (byName == BR_PITPAT && brandTry(BR_PITPAT, u16[0], u16[1], u16[2])) return;
  }
  if (byName == BR_DOMYOS || byName == BR_NONE) {
    if (brandTry(BR_DOMYOS, kMchpService, kMchpWrite, kMchpNotify))
      return;
  }
}

// Connects to gTargetAddr (blocking, up to 10 s) and finds the protocol; ends in Connected or Backoff.
void connect() {
  logf("connecting to '%s' %s ...", gTargetName.c_str(), gTargetAddr.toString().c_str());
  if (!gClient->connect(gTargetAddr)) {
    logf("connect failed");
    attemptFailed(15000);  // busy with a phone, out of range: try others first, then again
    return;
  }
  dumpServices();

  gWriteChr = nullptr;
  gBrand = BR_NONE;
  gBrWrite = nullptr;
  // Sperax and some PitPat models use FFF0 too (PitPat with write/notify the other way round): known by their name,
  // they are not tried as FitShow.
  Brand byName = brandForName(gTargetName);
  for (const auto& set : kUuidSets) {
    if (byName != BR_NONE) break;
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
  if (!gWriteChr && !gWpWrite && !gHasFtms) setupBrand(byName);
  else if (gHasFtms && !gWriteChr && !gWpWrite && gClient->getService(NimBLEUUID(brands::merach::kService)))
    setupBrand(BR_MERACH);  // its FTMS control point does not drive the belt
  else if (gHasFtms && !gWriteChr && !gWpWrite && brands::kickrun::isName(gTargetName.c_str()))
    setupBrand(BR_KICKRUN);  // the speed goes to Wahoo's own characteristic
  if (!gWriteChr && !gHasFtms && !gWpWrite && !gBrWrite && gBrand == BR_NONE) {  // a foot sensor picked as the treadmill
    NimBLERemoteService* rs = gClient->getService(NimBLEUUID((uint16_t)0x1814));
    if (rs && subscribe(rs->getCharacteristic(NimBLEUUID((uint16_t)0x2a53)), onBrand)) {
      gBrand = BR_FOOTPOD;
      logf("Foot sensor as the treadmill: speed, distance and time from the sensor; the belt is run from its console");
    }
  }
  if (!gWriteChr && !gHasFtms && !gWpWrite && !gBrWrite && gBrand == BR_NONE) {
    const char* other = brands::unsupportedBrand(gTargetName.c_str());
    if (other) logf("%s treadmill: its own protocol is not supported yet. A treadmill report (Bridge tab) helps to add it.", other);
    logf("neither FitShow nor FTMS usable - see /services");
    gClient->disconnect();
    attemptFailed(300000);  // it will not change by itself: 5 minutes
    return;
  }
  logf("protocols: FitShow %s, FTMS %s%s%s%s", gWriteChr ? "yes" : "no", gHasFtms ? "yes" : "no",
       gWpWrite ? ", WalkingPad yes" : "", gBrand ? ", " : "", gBrand ? kBrandNames[gBrand] : "");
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
  gFails = 0;
  setLastGood(gTargetAddr.toString());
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
  if (gBrand == BR_MERACH || gBrand == BR_KICKRUN) {  // its status for control.cpp, made from FTMS
    if (t.hasSpeed) gBrCur.speed100 = (uint16_t)lroundf(t.speedKmh * 100), gBrCur.state = gBrCur.speed100 ? 3 : 0;
    if (t.hasIncline) gBrCur.incline = (int8_t)lroundf(t.inclinePct);
    if (t.hasDistance) gBrCur.distM = t.distanceM;
    if (t.hasEnergy) gBrCur.kcal = t.kcalTotal;
    if (t.hasElapsed) gBrCur.seconds = t.elapsedS;
    if (t.hasHeartRate) gBrCur.hr = t.heartRate;
    brReading(gBrCur);
  }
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
    case 0x06:  // pause, as older bridge versions sent it
    case 0x0A:  // pause, as the FitShow app sends it
      gWpQueue.clear();  // a stop goes first, and twice in case the pad ignored one
      wpQueue(walkingpad::CMD_SPEED, 0);
      wpQueue(walkingpad::CMD_SPEED, 0);
      return true;
    default:
      return false;
  }
}

// ---------- own-protocol treadmills (lib/Brands) ----------

// Brands whose status has no workout time and distance: the bridge counts them itself from the belt speed.
bool brandCounts(Brand b) {
  switch (b) {
    case BR_NAUTILUS: case BR_ECHELON: case BR_ESLINKER: case BR_TRUE: case BR_FOCUS: case BR_PAFERS:
    case BR_OCTANE: case BR_FOOTPOD: case BR_BOWFLEX: case BR_IFIT:
      return true;
    default:
      return false;
  }
}

// One reading from a brand treadmill (lib/Brands) -> the common FitShow status (gLastStatus) that statistics,
// Home Assistant, control.cpp and the FTMS translation for apps all read. Also fills in what the brand does not
// send (time, distance) and learns the speed range for the limits.
void brReading(const brands::Reading& r) {
  uint32_t now = millis();
  brands::Reading x = r;
  // Counted values start again with each run (after the last run's values stayed visible while stopped).
  bool counted = brandCounts(gBrand);
  if (counted && x.state == 3 && gBrLast.state != 3) gBrMs = 0, gBrDistM = 0;
  if (gBrand == BR_SPIRIT && x.state == 3 && gBrLast.state != 3 && x.seconds < 5) gBrDistM = 0;
  if (gBrand == BR_SPIRIT || counted) {  // no distance in their status: from the speed
    if (x.state == 3 && gSpDistAt) gBrDistM += x.speed100 / 360000.0f * (now - gSpDistAt);  // km/h x100 * ms -> m
    gSpDistAt = x.state == 3 ? now : 0;
    x.distM = (uint32_t)gBrDistM;
  }
  if (gBrand == BR_DOMYOS || counted) {  // no time in their status: counted while the belt moves
    if (x.state == 3 && gBrSecsAt) gBrMs += now - gBrSecsAt;
    if (x.state != 3 && !x.distM && gBrand == BR_DOMYOS) gBrMs = 0;
    gBrSecsAt = x.state == 3 ? now : 0;
    x.seconds = gBrMs / 1000;
  }
  Status s;  // the same status a FitShow treadmill gives
  s.state = x.state;
  s.hasMetrics = true;
  uint32_t sp = (x.speed100 + 5) / 10;
  s.speedRaw = (uint8_t)(sp > 255 ? 255 : sp);
  s.incline = x.incline;
  s.seconds = (uint16_t)(x.seconds > 65535 ? 65535 : x.seconds);
  s.distanceRaw = (uint16_t)(x.distM > 65535 ? 65535 : x.distM);
  s.kcal = (uint16_t)(x.kcal > 65535 ? 65535 : x.kcal);
  s.steps = (uint16_t)(x.steps > 65535 ? 65535 : x.steps);
  s.heartRate = x.hr;
  gLastStatus = s;
  gLastStatusMs = now;
  gFramesRx++;
  // The top speed for the limits: PitPat tells its own; the Sperax RM-01 runs 0.2-4.0 km/h.
  if (gRangeMaxSpeed <= 0) {
    if (x.maxSpeed100 >= 100 && x.maxSpeed100 <= 2500) {
      gRangeMaxSpeed = x.maxSpeed100 / 100.0f;
      gRangeMaxIncline = x.maxIncline <= 40 ? x.maxIncline : 0;
      logf("%s range: max %.1f km/h, incline %d", kBrandNames[gBrand], gRangeMaxSpeed, gRangeMaxIncline);
    } else if (gBrand == BR_SPERAX && !gSpxP3 && (brands::sperax::isName(gTargetName.c_str()) &&
                                       gTargetName.find("02") == std::string::npos)) {
      gRangeMaxSpeed = 4.0f;
      gRangeMaxIncline = 0;
    }
  }
  if (!gBrLogged || x.state != gBrLast.state || x.speed100 != gBrLast.speed100 || x.incline != gBrLast.incline) {
    logf("%s: state %u, %.2f km/h, incline %d, %lus, %lu m, %lu kcal, %lu steps, hr %u", kBrandNames[gBrand], x.state,
         x.speed100 / 100.0, x.incline, (unsigned long)x.seconds, (unsigned long)x.distM, (unsigned long)x.kcal,
         (unsigned long)x.steps, x.hr);
    gBrLogged = true;
  }
  gBrLast = x;
}

void brHandle(const Packet& p) {
  if (!gBrLogged || gFramesRx < 3 || cfg.debug) logf("%s raw %s", kBrandNames[gBrand], hex(p.data, p.len).c_str());
  brands::Reading r;
  switch (gBrand) {
    case BR_PITPAT:
      if (brands::pitpat::parse(p.data, p.len, r)) brReading(r);
      break;
    case BR_SPERAX:
      gSpxAsm.feed(p.data, p.len, [&](uint8_t cmd, const uint8_t* d, size_t n) {
        brands::Reading t;
        if (gSpxP3 ? brands::sperax::parseP3(cmd, d, n, t) : brands::sperax::parseTelemetry(cmd, d, n, t)) brReading(t);
      });
      break;
    case BR_RZ:
      if (brands::rz::parse(p.data, p.len, r)) brReading(r);
      break;
    case BR_TRUE:
      if (brands::truetm::parse(p.data, p.len, gTrueKind, gBrCur)) brReading(gBrCur);
      break;
    case BR_KICKRUN: {
      uint8_t rep[8];
      size_t rn = 0;
      int k = brands::kickrun::handle(p.data, p.len, rep, rn);
      if (rn) brWrite(rep, rn);
      if (k == 1) logf("KICKR RUN: paddle pushed, it follows the new speed");
      if (k == 2) logf("KICKR RUN: push the paddle on the treadmill to confirm the speed");
      break;
    }
    case BR_LIFESPAN:
      if (brands::lifespan::parse(p.data, p.len, gLsQuery, gBrCur)) {
        gBrRxAt = millis();
        if (gLsQuery == brands::lifespan::Q_SPEED) brReading(gBrCur);
      }
      gLsQuery = brands::lifespan::Q_NONE;
      break;
    case BR_FOCUS:
      if (brands::focus::parse(p.data, p.len, gBrCur)) brReading(gBrCur);
      break;
    case BR_OCTANE:
      if (gOctAsm.feed(p.data, p.len, gBrCur)) brReading(gBrCur);
      break;
    case BR_BOWFLEX:
      if (brands::bowflex::parse(gBfKind, p.src == SRC_BRAND_MAIN, p.data, p.len, gBrCur)) brReading(gBrCur);
      break;
    case BR_FOOTPOD: {
      brands::rsc::Data d;
      if (!brands::rsc::parse(p.data, p.len, d)) break;
      gBrCur.speed100 = d.speed100 < 50 ? 0 : d.speed100;  // below 0.5 km/h: standing still
      gBrCur.state = gBrCur.speed100 ? 3 : 0;
      brReading(gBrCur);
      break;
    }
    case BR_PAFERS:
      if (brands::pafers::parse(p.data, p.len, gBrCur)) brReading(gBrCur);
      break;
    case BR_GFIT:
      if (brands::fitime::parseGfit(p.data, p.len, r)) brReading(r);
      break;
    case BR_HNK:
      if (p.len >= 3 && p.data[0] == 0xFA) gBrRxAt = millis();
      if (brands::fitime::parseHnk(p.data, p.len, gBrCur) || (p.len >= 3 && p.data[2] == 0x95)) {
        gBrCur.maxSpeed100 = 0;
        brReading(gBrCur);
      }
      break;
    case BR_SOLE: {
      uint8_t rep[64];
      size_t rn = 0;
      int k = brands::sole::handle(p.data, p.len, gBrCur, gSoleInfo, rep, rn);
      if (rn) brWrite(rep, rn);  // every message is acknowledged at once, or it repeats it
      if (k == 2)
        logf("Sole: model 0x%02X, %s, max speed %.1f, max incline %u", gSoleInfo.model,
             gSoleInfo.imperial ? "miles" : "km", gSoleInfo.maxSpeed10 / 10.0, gSoleInfo.maxIncline);
      if (k == 1) brReading(gBrCur);
      break;
    }
    case BR_KS1234:
      gKsLines.feed(p.data, p.len, [&](const char* line) {
        if (!gBrLogged || strncmp(line, "props", 5) != 0) logf("KingSmith RX '%s'", line);
        int err = gKsState.error;
        gKsHeard = true;
        if (!brands::ks1234::parseProps(line, gBrCur, gKsState)) return;
        gBrRxAt = millis();
        if (gKsState.error != err && gKsState.error <= -5000 && gKsState.error >= -9999 && gKsStartTries &&
            gKsStartTries < 3) {  // the pad refused the start: again
          gKsStartTries++;
          logf("KingSmith: start refused (error %d), trying again", gKsState.error);
          ksSend("props ControlMode 1");
          ksSend("props runState 1");
        }
        if (gKsState.controlMode == 2) logf("KingSmith: the pad is in its own (manual/auto) mode");
        brReading(gBrCur);
      });
      break;
    case BR_DOMYOS:
      if (gDomJoin.feed(p.data, p.len, r)) brReading(r);
      break;
    case BR_SPIRIT:
      if (brands::spirit::parse(p.data, p.len, r)) brReading(r);
      break;
    case BR_NAUTILUS:
      if (brands::nautilus::parse(p.data, p.len, r)) brReading(r);
      break;
    case BR_ECHELON: {
      uint8_t rep[24];
      size_t rn = 0;
      brands::echelon::handle(p.data, p.len, gEchS4, gBrCur, rep, rn);
      if (rn) {
        bool unlock = rn == 8 && rep[1] == 0xE0;
        bool ok = brWrite(rep, rn);
        if (unlock) logf("Echelon: unlock challenge answered%s", ok ? "" : " (write failed)");
      }
      if (p.len >= 2 && p.data[0] == 0xF0 && (p.data[1] == 0xD1 || p.data[1] == 0xD2 || p.data[1] == 0xD3))
        brReading(gBrCur);
      break;
    }
    case BR_ESLINKER: {
      uint8_t x = 0, b[8];
      int k = brands::eslinker::handle(p.data, p.len, gEsang, gBrCur, x);
      if (k == 2) {
        brWrite(b, brands::eslinker::handshakeAnswer((uint8_t)esp_random(), b));
        logf("Eslinker: handshake answered");
      } else if (k == 3) {
        brWrite(b, brands::eslinker::pairAnswer(x, 1 + esp_random() % 15, 1 + esp_random() % 15, b));
        logf("Eslinker: pairing answered");
      } else if (k == 1) {
        brReading(gBrCur);
      }
      break;
    }
    default:
      break;
  }
}

bool brWrite(const uint8_t* b, size_t n) {
  if (!gBrWrite || !gClient->isConnected()) return false;
  gBrLastTx = millis();
  return gBrWrite->writeValue(b, n, gBrWithResponse || !gBrWrite->canWriteNoResponse());
}

void brQueue(const uint8_t* d, size_t n, uint16_t gapMs) {
  if (gBrQueue.size() >= 24 || n > sizeof(brands::Write::data)) return;
  brands::Write w;
  w.len = (uint8_t)n;
  memcpy(w.data, d, n);
  w.gapMs = gapMs;
  gBrQueue.push_back(w);
}

void krSpeed(uint16_t speed100) {
  uint8_t b[8];
  if (!gKrRemote) brQueue(brands::kickrun::kRemote, sizeof(brands::kickrun::kRemote), 200), gKrRemote = true;
  brQueue(b, brands::kickrun::speed(speed100, gKrFirst, b), 300);
  gKrFirst = false;
}

void krIncline(int incline) {  // over its FTMS control point
  if (!gFtmsCp) return;
  if (!gKrFtmsCtl) {
    const uint8_t ctl = 0x00;
    gFtmsCp->writeValue(&ctl, 1, true);
    gKrFtmsCtl = true;
  }
  int16_t v = (int16_t)(incline * 10);
  const uint8_t cmd[3] = {0x03, (uint8_t)v, (uint8_t)(v >> 8)};
  gFtmsCp->writeValue(cmd, 3, true);
}

// FitShow control payloads (from control.cpp, and apps through the FTMS translation) for an own-protocol treadmill.
// 53 01 start (or resume) at the remembered speed, 53 02 <km/h x10> <incline> speed + incline (only remembered
// while the belt stands), 53 03 stop, 53 06 / 53 0A pause (= stop: none of these brands has a real pause).
// A stop clears the queue first and is queued twice, so a lost write cannot leave the belt running.
// Returns false when the brand cannot do it (the caller tells the user).
bool brControl(const uint8_t* p, size_t len) {
  if (!gBrWrite || len < 2 || p[0] != CMD_CONTROL) return false;
  uint8_t b[32];
  size_t n;
  bool stop = p[1] == 0x03 || p[1] == 0x06 || p[1] == 0x0A;
  if (stop) gBrQueue.clear();  // a stop goes first
  switch (p[1]) {
    case 0x00:  // user data before a start: not needed
      return true;
    case 0x01:  // start (or resume), at the last speed asked for
      switch (gBrand) {
        case BR_PITPAT:
          n = brands::pitpat::command(brands::pitpat::CMD_RUN, gBrTarget100, (uint8_t)gBrIncline, true, gBrFramed,
                                      gBrCounter++, b);
          brQueue(b, n, 300);
          break;
        case BR_SPERAX:
          if (gSpxP3) {
            brQueue(b, brands::sperax::runFrame(1, gBrTarget100, gBrIncline, b, sizeof(b)), 300);
            break;
          }
          n = brands::sperax::frame(0x00, nullptr, 0, b, sizeof(b));
          brQueue(b, n, 300);
          n = brands::sperax::speedFrame(gBrTarget100, b, sizeof(b));
          brQueue(b, n, 300);
          break;
        case BR_DOMYOS: {
          brands::Write w[20];
          size_t k = brands::domyos::startSequence(gBrTarget100, gBrIncline, w, 20);
          brQueueAll(w, k);
          break;
        }
        case BR_SPIRIT: {
          brands::Write w[4];
          size_t k = brands::spirit::start(gSpiritModel, w, 4);
          if (!k) {
            logf("Spirit: this model has no start command: start it on the console");
            return false;
          }
          brQueueAll(w, k);
          break;
        }
        case BR_ECHELON: {
          brands::Write w[6];
          size_t k = brands::echelon::start(gEchS4, w, 6);
          brQueueAll(w, k);
          gBrQueue.back().gapMs = 1500;  // the belt starts at its own speed; then the wanted one
          n = brands::echelon::speed(gBrTarget100, b);
          brQueue(b, n, 300);
          if (gBrIncline) brQueue(b, brands::echelon::incline(gBrIncline, b), 300);
          break;
        }
        case BR_ESLINKER:
          if (!gEsang) {
            logf("Eslinker: this model is read only: start it with its remote");
            return false;
          }
          brQueue(brands::eslinker::kStart, sizeof(brands::eslinker::kStart), 1500);
          brQueue(b, brands::eslinker::speed(gBrTarget100, b), 300);
          break;
        case BR_KICKRUN:  // no start command: the belt starts at the speed, after the paddle
          krSpeed(gBrTarget100);
          if (gBrIncline) krIncline(gBrIncline);
          break;
        case BR_LIFESPAN:
          brQueue(brands::lifespan::kStart, 5, 1500);
          brQueue(b, brands::lifespan::speed(gBrTarget100, b), 300);
          break;
        case BR_FOCUS:
          brQueue(b, brands::focus::control(1, 0, 0, b), 1500);
          brQueue(b, brands::focus::control(3, gBrTarget100, gBrIncline, b), 300);
          break;
        case BR_PAFERS:
          brQueue(brands::pafers::kStart, sizeof(brands::pafers::kStart), 1500);
          brQueue(b, brands::pafers::speed(gBrTarget100, b), 400);
          if (gBrIncline) brQueue(b, brands::pafers::incline(gBrIncline, b), 300);
          break;
        case BR_MERACH:
          brQueue(brands::merach::kStart, sizeof(brands::merach::kStart), 1500);
          brQueue(b, brands::merach::speedIncline(gBrTarget100, gBrIncline, b), 300);
          break;
        case BR_RZ:
          brQueue(b, brands::rz::start(b, sizeof(b)), 1500);
          brQueue(b, brands::rz::speedIncline(gBrTarget100, gBrIncline, b, sizeof(b)), 300);
          break;
        case BR_GFIT:
          brQueue(b, brands::fitime::controller(1, 0, 0, b), 1500);
          brQueue(b, brands::fitime::controller(3, (uint8_t)((gBrTarget100 + 5) / 10), 0, b), 300);
          if (gBrIncline) brQueue(b, brands::fitime::controller(4, 0, (uint8_t)gBrIncline, b), 300);
          break;
        case BR_HNK:
          brQueue(brands::fitime::kHnkStart, sizeof(brands::fitime::kHnkStart), 1500);
          brQueue(b, brands::fitime::hnkSpeed(gBrTarget100, gBrIncline, b), 300);
          break;
        case BR_SOLE: {
          brands::Write w[4];
          size_t k = brands::sole::startSequence(w, 4);
          brQueueAll(w, k);
          gSpStep = 2;  // then stepped to the wanted speed once it runs
          break;
        }
        case BR_BOWFLEX:
          brQueue(brands::bowflex::kStart, sizeof(brands::bowflex::kStart), 300);
          break;
        case BR_KS1234:
          gKsStartTries = 1;
          gKsSpeedTries = 0;
          gKsSpeedAt = 0;
          ksSend("props ControlMode 1");
          ksSend("props runState 1");  // runs at its own start speed; the wanted one follows in brLoop
          break;
        default:
          return false;
      }
      return true;
    case 0x02: {  // speed (km/h x10) and incline
      if (len < 3) return false;
      gBrTarget100 = (uint16_t)(p[2] * 10);
      gBrIncline = len >= 4 ? (int8_t)p[3] : 0;
      if (gBrIncline < 0) gBrIncline = 0;
      if (gLastStatus.state != 3) return true;  // remembered for the start
      switch (gBrand) {
        case BR_PITPAT:
          n = brands::pitpat::command(brands::pitpat::CMD_RUN, gBrTarget100, (uint8_t)gBrIncline, false, gBrFramed,
                                      gBrCounter++, b);
          brQueue(b, n, 300);
          break;
        case BR_SPERAX:
          n = gSpxP3 ? brands::sperax::runFrame(1, gBrTarget100, gBrIncline, b, sizeof(b))
                     : brands::sperax::speedFrame(gBrTarget100, b, sizeof(b));
          brQueue(b, n, 300);
          break;
        case BR_MERACH:
          brQueue(b, brands::merach::speedIncline(gBrTarget100, gBrIncline, b), 300);
          break;
        case BR_RZ:
          brQueue(b, brands::rz::speedIncline(gBrTarget100, gBrIncline, b, sizeof(b)), 300);
          break;
        case BR_LIFESPAN:
          brQueue(b, brands::lifespan::speed(gBrTarget100, b), 300);
          break;
        case BR_KICKRUN:
          krSpeed(gBrTarget100);
          if (gBrIncline != gLastStatus.incline) krIncline(gBrIncline);
          break;
        case BR_FOCUS:
          brQueue(b, brands::focus::control(3, gBrTarget100, gBrIncline, b), 300);
          break;
        case BR_PAFERS:
          brQueue(b, brands::pafers::speed(gBrTarget100, b), 400);
          if (gBrIncline != gLastStatus.incline) brQueue(b, brands::pafers::incline(gBrIncline, b), 300);
          break;
        case BR_GFIT:
          brQueue(b, brands::fitime::controller(3, (uint8_t)((gBrTarget100 + 5) / 10), 0, b), 300);
          if (gBrIncline != gLastStatus.incline) brQueue(b, brands::fitime::controller(4, 0, (uint8_t)gBrIncline, b), 300);
          break;
        case BR_HNK:
          brQueue(b, brands::fitime::hnkSpeed(gBrTarget100, gBrIncline, b), 300);
          break;
        case BR_SOLE:  // stepped towards in brLoop; its incline only from the console
          gSpStep = 2;
          break;
        case BR_KS1234:
          gKsSpeedTries = 0;
          gKsSpeedAt = 0;  // sent from brLoop
          break;
        case BR_DOMYOS: {
          uint8_t si[23];
          brands::domyos::speedIncline(gBrTarget100, gBrIncline, si);
          brQueue(si, 20, 0);
          brQueue(si + 20, 3, 300);
          break;
        }
        case BR_SPIRIT:  // stepped towards in brLoop
          gSpStep = gSpIncStep = 2;  // 2 = new target, direction not chosen yet
          break;
        case BR_ECHELON:
          brQueue(b, brands::echelon::speed(gBrTarget100, b), 300);
          if (gBrIncline != gLastStatus.incline) brQueue(b, brands::echelon::incline(gBrIncline, b), 300);
          break;
        case BR_ESLINKER:
          if (!gEsang) return false;
          brQueue(b, brands::eslinker::speed(gBrTarget100, b), 300);
          break;
        default:
          return false;
      }
      return true;
    }
    case 0x03:  // stop
    case 0x06:  // pause, as older bridge versions sent it
    case 0x0A:  // pause, as the FitShow app sends it
      for (int i = 0; i < 2; i++) {  // twice: one write can get lost
        switch (gBrand) {
          case BR_PITPAT:
            n = brands::pitpat::command(p[1] == 0x03 ? brands::pitpat::CMD_STOP : brands::pitpat::CMD_PAUSE, 0,
                                        (uint8_t)gBrIncline, false, gBrFramed, gBrCounter++, b);
            brQueue(b, n, 500);
            break;
          case BR_SPERAX:
            n = gSpxP3 ? brands::sperax::runFrame(2, 0, 0, b, sizeof(b)) : brands::sperax::speedFrame(0, b, sizeof(b));
            brQueue(b, n, 500);
            break;
          case BR_MERACH:
            brQueue(brands::merach::kStop, sizeof(brands::merach::kStop), 500);
            break;
          case BR_LIFESPAN:
            brQueue(brands::lifespan::kStop, 5, 500);
            break;
          case BR_KICKRUN:
            krSpeed(0);
            break;
          case BR_FOCUS:
            brQueue(b, brands::focus::control(2, 0, 0, b), 500);
            break;
          case BR_PAFERS:
            brQueue(brands::pafers::kStop, sizeof(brands::pafers::kStop), 500);
            break;
          case BR_RZ:
            brQueue(b, brands::rz::stop(b, sizeof(b)), 500);
            break;
          case BR_GFIT:
            brQueue(b, brands::fitime::controller(2, 0, 0, b), 500);
            break;
          case BR_HNK:
            brQueue(brands::fitime::kHnkStop, sizeof(brands::fitime::kHnkStop), 500);
            break;
          case BR_SOLE:
            gSpStep = 0;
            brQueue(brands::sole::kStop, sizeof(brands::sole::kStop), 500);
            break;
          case BR_KS1234:
            gKsStartTries = 0;
            if (!i) ksSend("props runState 0", 500);
            break;
          case BR_DOMYOS:
            brQueue(brands::domyos::kStop, sizeof(brands::domyos::kStop), 500);
            break;
          case BR_SPIRIT: {
            gSpStep = gSpIncStep = 0;
            if (i) break;  // its stop is already sent 4 times
            brands::Write w[4];
            size_t k = brands::spirit::stop(gSpiritModel, w, 4);
            if (!k) {
              logf("Spirit: this model has no stop command: stop it on the console");
              return false;
            }
            brQueueAll(w, k);
            break;
          }
          case BR_ECHELON:
            brQueue(brands::echelon::kStop, sizeof(brands::echelon::kStop), 500);
            break;
          case BR_ESLINKER:
            if (!gEsang) {
              logf("Eslinker: this model is read only: stop it with its remote or the safety key");
              return false;
            }
            brQueue(brands::eslinker::kStop, sizeof(brands::eslinker::kStop), 500);
            break;
          case BR_BOWFLEX:
            brQueue(brands::bowflex::kStop, sizeof(brands::bowflex::kStop), 500);
            break;
          default:
            return false;
        }
      }
      return true;
    default:
      return false;
  }
}

// Called every loop while connected to a brand treadmill. Commands first (one write per gap), then the brands that
// step to a target (Sole, Spirit: one button press per fresh status; KingSmith: speed again if it did not take),
// otherwise status requests / keep-alives about every second (LifeSpan: one question every 400 ms).
void brLoop(uint32_t now) {
  if (!gBrQueue.empty()) {
    if ((int32_t)(now - gBrNextTx) < 0) return;
    brands::Write w = gBrQueue.front();
    gBrQueue.pop_front();
    bool ok = brWrite(w.data, w.len);
    logf("%s TX %s%s", kBrandNames[gBrand], hex(w.data, w.len).c_str(), ok ? "" : " (write failed)");
    gBrNextTx = now + w.gapMs;
    return;
  }
  if ((int32_t)(now - gBrNextTx) < 0) return;
  // Sole: one "button" step at a time towards the target speed, with a fresh status in between.
  if (gBrand == BR_SOLE && gSpStep && gLastStatus.state == 3 && now - gLastStatusMs < 1500 && gLastStatusMs > gBrLastTx) {
    int diff = (int)gBrTarget100 - (int)gLastStatus.speedRaw * 10;
    int step = gSoleInfo.imperial ? 16 : 10;  // one button step: 0.1 mph or 0.1 km/h
    int dir = diff >= step / 2 + 1 ? 1 : diff <= -(step / 2 + 1) ? -1 : 0;
    if (!dir || (gSpStep != 2 && dir != gSpStep)) {
      gSpStep = 0;
    } else {
      uint8_t b[5];
      brQueue(b, brands::sole::step(dir > 0, b), 400);
      gSpStep = dir;
      return;
    }
  }
  if (gBrand == BR_KS1234 && gLastStatus.state == 3 && now - gLastStatusMs < 3000 && gKsSpeedTries < 3 &&
      now - gKsSpeedAt > 3000) {  // its speed only once the belt moves; again if it did not take
    int diff = (int)gBrTarget100 - (int)gBrCur.speed100;
    if (diff > 5 || diff < -5) {
      char line[40];
      snprintf(line, sizeof(line), "props CurrentSpeed %.1f", gBrTarget100 / 100.0);
      ksSend(line);
      gKsSpeedTries++;
      gKsSpeedAt = now;
      gKsStartTries = 0;
      return;
    }
  }
  if (gBrand == BR_SPIRIT && (gSpStep || gSpIncStep) && gLastStatus.state == 3 && now - gLastStatusMs < 1500 &&
      gLastStatusMs > gBrLastTx) {
    brands::Write w[2];
    size_t k = 0;
    if (gSpStep) {
      int diff = (int)gBrTarget100 - (int)gLastStatus.speedRaw * 10;
      int dir = diff >= 10 ? 1 : diff <= -10 ? -1 : 0;
      if (!dir || (gSpStep != 2 && dir != gSpStep)) gSpStep = 0;  // reached, or one step past it
      else k = brands::spirit::speedStep(gSpiritModel, dir > 0, w, 2), gSpStep = dir;
    } else if (gSpIncStep) {
      int diff = gBrIncline - gLastStatus.incline;
      int dir = diff > 0 ? 1 : diff < 0 ? -1 : 0;
      if (!dir || (gSpIncStep != 2 && dir != gSpIncStep)) gSpIncStep = 0;
      else k = brands::spirit::inclineStep(gSpiritModel, dir > 0, w, 2), gSpIncStep = k ? dir : 0;
    }
    brQueueAll(w, k);
    if (k) return;
  }
  if (gBrand == BR_LIFESPAN && now - gBrLastTx >= 400) {  // one question at a time; the speed every other one
    static const brands::lifespan::Query kOrder[] = {brands::lifespan::Q_SPEED, brands::lifespan::Q_STEPS,
                                                    brands::lifespan::Q_SPEED, brands::lifespan::Q_DIST,
                                                    brands::lifespan::Q_SPEED, brands::lifespan::Q_KCAL,
                                                    brands::lifespan::Q_SPEED, brands::lifespan::Q_TIME};
    uint8_t q[5];
    gLsQuery = kOrder[gLsPoll++ % 8];
    brWrite(q, brands::lifespan::query(gLsQuery, q));
    return;
  }
  if (now - gBrLastTx < 1000) return;
  uint8_t b[16];
  switch (gBrand) {
    case BR_PITPAT:
      brWrite(b, brands::pitpat::statusRequest(gBrFramed, gBrCounter++, b));
      break;
    case BR_SPERAX: {
      size_t n;
      if (!gSpxP3) {
        n = brands::sperax::frame(0x00, nullptr, 0, b, sizeof(b));  // keep-alive: the pad drops idle links
        brWrite(b, n);
      }
      n = brands::sperax::frame(0x19, nullptr, 0, b, sizeof(b));  // telemetry request (the P3's keep-alive too)
      brWrite(b, n);
      break;
    }
    case BR_FOCUS:
      brWrite(b, brands::focus::control(0, 0, 0, b));  // keep-alive
      break;
    case BR_KICKRUN:
      gBrLastTx = now;
      if (now - gLastFtmsMs > 3000 && now - gLastFtmsMs < 30000 && gBrLogged) brReading(gBrCur);
      break;
    case BR_PAFERS:
      brWrite(brands::pafers::kKeepAlive, sizeof(brands::pafers::kKeepAlive));
      break;
    case BR_MERACH:
      brWrite(brands::merach::kPoll, sizeof(brands::merach::kPoll));
      if (now - gLastFtmsMs > 3000 && now - gLastFtmsMs < 30000 && gBrLogged) brReading(gBrCur);  // keeps the status fresh between FTMS packets
      break;
    case BR_GFIT:
      gBrLastTx = now;
      if (gGfitKeep && now / 1000 % 2 == 0) gGfitKeep->writeValue(&brands::fitime::kWake, 1, !gGfitKeep->canWriteNoResponse());
      break;
    case BR_HNK:
      if (now - gHnkReadyAt > 45000) {  // keep-alive: "ready" again
        gHnkReadyAt = now;
        brWrite(b, brands::fitime::controller(7, 0, 0, b));
      } else {
        gBrLastTx = now;
      }
      if (gBrLogged && now - gBrRxAt < 30000) brReading(gBrCur);  // it sends only changes
      break;
    case BR_KS1234:
      gBrLastTx = now;
      if (!gKsHeard && now - gKsHelloAt > 6000 && gKsTries < brands::ks1234::kTables - 1) {
        gKsTries++;  // silence: it did not understand us, so its firmware uses another alphabet
        gKsLines.setTable((gKsLines.table() + 1) % brands::ks1234::kTables);
        logf("KingSmith: no answer, trying alphabet %d", gKsLines.table());
        ksConnect();
        break;
      }
      if (gBrRxAt && now - gBrRxAt > 6000) {  // quiet: ask for the live data again
        gBrRxAt = now;
        ksSend("servers getProp 1 9 15 2 10 11 12 13 14");
      }
      if (gBrLogged && now - gBrRxAt < 30000) brReading(gBrCur);  // partial updates: only what changed
      break;
    case BR_DOMYOS:
      brWrite(brands::domyos::kPoll, sizeof(brands::domyos::kPoll));
      break;
    case BR_SPIRIT:
      brWrite(brands::spirit::kPoll, sizeof(brands::spirit::kPoll));
      break;
    case BR_ECHELON:  // poll every 2 s; it notifies only changes, so the reading is refreshed here (time, distance)
      if (now - gEchPollAt >= 2000) {
        gEchPollAt = now;
        if (!++gBrCounter) gBrCounter = 1;
        brWrite(b, brands::echelon::poll(gBrCounter, b));
      } else {
        gBrLastTx = now;
      }
      if (gBrLogged) brReading(gBrCur);
      break;
    case BR_ESLINKER:
      if (gEsang) gBrLastTx = now;
      else brWrite(brands::eslinker::kKeepAwake, sizeof(brands::eslinker::kKeepAwake));
      if (gEsang && gBrLogged) brReading(gBrCur);
      break;
    default:  // Nautilus: sends by itself
      gBrLastTx = now;
      break;
  }
  if (!gWarnedSilent && gFramesRx == 0 && now - gConnectedAt > 8000) {
    gWarnedSilent = true;
    logf("%s: no status received yet - a treadmill report (Bridge tab) helps", kBrandNames[gBrand]);
  }
}

// Everything the BLE task queued since the last loop, decoded in the loop task (no locks needed for the state).
void drainRx() {
  Packet p;
  while (xQueueReceive(gRxQueue, &p, 0) == pdTRUE) {
    if (p.src == SRC_WALKINGPAD) {  // not passed to apps as-is: they get FTMS made from it
      wpHandle(p);
      continue;
    }
    if (p.src == SRC_BRAND || p.src == SRC_BRAND_MAIN) {
      brHandle(p);
      continue;
    }
    relayFromTreadmill(p.src, p.data, p.len);  // to connected apps: FitShow 1:1, FTMS when passed through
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
  freeScanResults();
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
    bool infoSvc = isInfoService(svc);
    for (auto* chr : svc->getCharacteristics(true)) {
      gInspText += "  char " + String(chr->getUUID().toString().c_str()) + chrProps(chr) + "\n";
      if (infoSvc && chr->canRead()) gInspText += valueLine(chr->readValue(), 24) + "\n";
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

// ---------- treadmill over Wi-Fi (iFit Wi-Fi console, setting wifi_treadmill) ----------

bool gWifiUp = false;
uint32_t gWifiRefresh = 0;

void wifiMessage(const char* text, size_t len) {
  brands::ifit::Values v;
  if (!brands::ifit::parse(text, len, v)) {
    if (cfg.debug) logf("iFit Wi-Fi RX %.*s", (int)(len > 200 ? 200 : len), text);
    return;
  }
  if (v.hasSpeed) gBrCur.speed100 = (uint16_t)(v.kph * 100 + 0.5f), gBrCur.state = gBrCur.speed100 ? 3 : 0;
  if (v.hasIncline) gBrCur.incline = (int8_t)(v.incline + (v.incline < 0 ? -0.5f : 0.5f));
  if (v.hasHr) gBrCur.hr = v.hr;
  if (v.hasMaxKph) gBrCur.maxSpeed100 = (uint16_t)(v.maxKph * 100);
  if (v.hasMaxIncline) gBrCur.maxIncline = (uint8_t)v.maxIncline;
  brReading(gBrCur);
  gWifiRefresh = millis();
}

void wifiModeLoop(uint32_t now) {
  wifiTmLoop();
  bool up = wifiTmConnected();
  if (up != gWifiUp) {
    gWifiUp = up;
    if (up) {
      gBrand = BR_IFIT;
      gBrCur = brands::Reading();
      gBrLast = brands::Reading();
      gBrLogged = false;
      gBrMs = 0;
      gBrSecsAt = 0;
      gRangeMaxSpeed = 0;
      gRangeMaxIncline = -1;
      gTargetName = "iFit Wi-Fi console";
      gConnectedAt = now;
      gFramesRx = 0;
      const uint8_t own[] = {0x02, 0x01, 0x06, 0x03, 0x03, 0x26, 0x18, 0x06, 0x16, 0x26, 0x18, 0x01, 0x01, 0x00};
      relaySetTreadmillAdvertisement(own, sizeof(own));  // plain FTMS for apps
      setState(State::Connected);
      relayTreadmillReady(true);
      logf("iFit Wi-Fi: speed and incline from the bridge; start and stop on the console");
    } else {
      gBrand = BR_NONE;
      setState(State::Backoff);
      relayTreadmillReady(false);
    }
  }
  if (up && now - gWifiRefresh > 1000) {  // the console only sends changes: keep the status fresh
    gWifiRefresh = now;
    brReading(gBrCur);
  }
}

bool wifiControl(const uint8_t* p, size_t len) {
  if (len < 2 || p[0] != CMD_CONTROL) return false;
  char t[96];
  switch (p[1]) {
    case 0x00:
      return true;
    case 0x02: {
      if (len < 3) return false;
      if (gBrCur.state != 3) return true;  // the console starts the belt
      size_t n = brands::ifit::setSpeed(p[2] / 10.0f, t, sizeof(t));
      bool ok = n && wifiTmSendText(t, n);
      if (len >= 4 && (int8_t)p[3] != gBrCur.incline) {
        n = brands::ifit::setIncline((float)(int8_t)p[3], t, sizeof(t));
        ok = n && wifiTmSendText(t, n) && ok;
      }
      return ok;
    }
    default:  // start, stop and pause: on the console
      logf("iFit Wi-Fi: start, stop and pause are done on the console");
      return false;
  }
}

// ---------- simulated treadmill (setting "simulator", lib/Simulator) ----------
// Takes the place of the real one: that is not searched or connected, so nothing here can move a belt. Status and
// control go the same way as for the brands, so limits, programs, auto-stop and apps behave as usual.
simulator::Treadmill gSim;
uint32_t gSimAt = 0, gSimReportAt = 0, gSimGoneAt = 0;  // gone: the "connection lost" button, 10 s

void simLoop(uint32_t now) {
  bool up = !gSimGoneAt || now - gSimGoneAt > 10000;
  if (up != (gState == State::Connected)) {
    if (up) {
      gSimGoneAt = 0;
      gBrand = BR_SIM;
      gBrLast = brands::Reading();
      gBrLogged = false;
      gRangeMaxSpeed = simulator::kMaxKmh;
      gRangeMaxIncline = simulator::kMaxIncline;
      gTargetName = "Simulator";
      gConnectedAt = now;
      gFramesRx = 0;
      const uint8_t own[] = {0x02, 0x01, 0x06, 0x03, 0x03, 0x26, 0x18, 0x06, 0x16, 0x26, 0x18, 0x01, 0x01, 0x00};
      relaySetTreadmillAdvertisement(own, sizeof(own));  // plain FTMS for apps
      setState(State::Connected);
      relayTreadmillReady(true);
    } else {
      gBrand = BR_NONE;
      setState(State::Backoff);
      relayTreadmillReady(false);
    }
  }
  if (now - gSimAt >= 100) {
    gSim.tick(gSimAt ? now - gSimAt : 0);
    gSimAt = now;
  }
  if (up && now - gSimReportAt >= 1000) {  // once a second, like a real one
    gSimReportAt = now;
    brands::Reading r;
    r.state = gSim.state;
    r.speed100 = (uint16_t)(gSim.kmh * 100 + 0.5f);
    r.incline = (int8_t)(gSim.incline + 0.5f);
    r.seconds = (uint32_t)gSim.seconds;
    r.distM = (uint32_t)gSim.meters;
    r.kcal = (uint32_t)gSim.kcal;
    r.steps = (uint32_t)gSim.steps;
    r.hr = (uint8_t)(gSim.hr + 0.5f);
    brReading(r);
  }
}

void treadmillSetup() {
  gRxQueue = xQueueCreate(32, sizeof(Packet));
  NimBLEDevice::init(cfg.bridgeName.c_str());  // GAP device name apps see for the relay
  {
    std::lock_guard<std::mutex> lk(gCandMx);
    gNearby.reserve(kMaxNearby);  // once: no doubling (and a moment with both copies) while devices turn up
  }
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&gScanCallbacks, false);
  scan->setActiveScan(true);  // ask for scan responses: that is where names usually are
  scan->setInterval(100);
  scan->setWindow(40);  // leave the shared radio time for Wi-Fi
  gClient = NimBLEDevice::createClient();
  gClient->setClientCallbacks(&gClientCallbacks, false);
  gClient->setConnectTimeout(10000);
  if (cfg.debug && cfg.simulator) {
    gSimMode = true;
    logf("SIMULATOR on: no real treadmill is connected");
    setState(State::Backoff);
    return;
  }
  if (cfg.wifiTreadmill.length()) {
    gWifiMode = true;
    wifiTmBegin(cfg.wifiTreadmill, wifiMessage);
    logf("Treadmill over Wi-Fi: %s (Bluetooth only for apps and sensors)", cfg.wifiTreadmill.c_str());
    setState(State::Backoff);
    return;
  }
  logf("BLE ready, scanning for '%s*' or a FitShow/FTMS service", TREADMILL_NAME_PREFIX);
  setState(State::Scanning);
}

void treadmillLoop() {
  uint32_t now = millis();
  inspectLoop();
  if (gInsp == INSP_LISTENING) return;  // the radio is busy with the inspected device
  if (gSimMode) {
    simLoop(now);
    return;
  }
  if (gWifiMode) {
    wifiModeLoop(now);
    return;
  }

  if (gDisconnected) {
    gDisconnected = false;
    gWriteChr = nullptr;
    gFtmsCp = nullptr;
    gHasFtms = false;
    gTechnogym = false;
    gWpWrite = nullptr;
    gWpQueue.clear();
    gBrWrite = nullptr;
    gGfitKeep = nullptr;  // pointers into the old connection's GATT tables: never use them again
    gBrand = BR_NONE;
    gBrQueue.clear();
    relayTreadmillReady(false);
    if (gState == State::Connected) setState(State::Backoff);
  }

  switch (gState) {
    case State::Scanning:
      if (gFound || takePick()) {
        setState(State::Connecting);
        connect();
      } else {
        startScan();
      }
      break;

    case State::Connecting:
      break;  // connect() is blocking and sets the next state

    case State::Backoff:
      if (now - gStateSince > backoffMs()) {
        gFound = false;
        setState(State::Scanning);
      }
      break;

    case State::Connected:
      drainRx();
      if (gWpWrite) wpLoop(now);
      if (gBrWrite) brLoop(now);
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
      // Automatic choice only: many small Bluetooth modules (not treadmills) offer FFF0 too. A FitShow treadmill
      // always answers the status poll; one that stays silent for 20 s (and has nothing else) is let go.
      if (!cfg.treadmillAddr.length() && gWriteChr && !gHasFtms && !gWpWrite && gBrand == BR_NONE &&
          gFramesRx == 0 && now - gConnectedAt > 20000) {
        logf("FitShow: no answer in 20 s - probably not a treadmill; trying others (pick it in the settings to keep it)");
        setLastGood("");
        gClient->disconnect();
        attemptFailed(300000);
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
  if (gSimMode) return gState == State::Connected ? "connected to 'Simulator'" : "simulator: connection lost";
  if (gWifiMode) return "iFit Wi-Fi console: " + wifiTmStateText();
  switch (gState) {
    case State::Scanning: return "scanning";
    case State::Connecting: return "connecting";
    case State::Backoff: return "waiting to retry";
    case State::Connected:
      return String("connected to '") + gTargetName.c_str() + "' " + gTargetAddr.toString().c_str() +
             " (FitShow " + (gWriteChr ? "yes" : "no") + ", FTMS " + (gHasFtms ? "yes" : "no") +
             (gWpWrite ? ", WalkingPad yes" : "") + (gBrand ? String(", ") + kBrandNames[gBrand] + " yes" : "") +
             ")";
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

// ---------- control ----------
// The bridge's own control comes only from control.cpp (limits, STOP always, auto-stop). The relay also calls
// treadmillFitshowControl for apps whose FTMS commands are translated (treadmills without FTMS).

bool treadmillSimulated() { return gSimMode; }
bool treadmillSimButton(const String& name) {
  if (!gSimMode) return false;
  if (name == "lost") {
    gSimGoneAt = millis() | 1;
    return true;
  }
  logf("SIMULATOR: console button '%s'", name.substring(0, 10).c_str());
  return gSim.button(name.c_str());
}

bool treadmillConnected() {
  if (gSimMode) return gState == State::Connected;
  if (gWifiMode) return gWifiUp;
  return gState == State::Connected && gClient && gClient->isConnected();
}
// A WalkingPad or another own-protocol treadmill counts as FitShow here: its status and control are translated
// (see wpControl, brControl).
bool treadmillHasFitshow() { return treadmillConnected() && (gWriteChr || gWpWrite || gBrWrite || gBrand != BR_NONE); }
bool treadmillIsWalkingPad() { return treadmillConnected() && gWpWrite && !gWriteChr; }
const char* treadmillBrand() { return treadmillConnected() ? kBrandNames[gBrand] : ""; }
bool treadmillHasFtmsControl() { return treadmillConnected() && gFtmsCp; }
bool treadmillHasFtms() { return treadmillConnected() && gHasFtms; }

// Keep in step with the stop in wifiControl and brControl, and with the Start / stop column of the README.
const char* treadmillStopBy() {
  if (gSimMode) return "bridge";
  if (gWifiMode) return "console";
  if (gBrand == BR_KICKRUN) return "paddle";
  if (gBrand != BR_NONE) {
    bool can = gBrWrite && !(gBrand == BR_SPIRIT && gSpiritModel == brands::spirit::XT_OTHER) &&
               !(gBrand == BR_ESLINKER && !gEsang);
    return can ? "bridge" : "console";
  }
  return treadmillHasFitshow() || treadmillHasFtmsControl() ? "bridge" : "console";
}

// A FitShow control payload (53 ..): sent as is to a FitShow treadmill, translated for the others. False = not
// sent (status-only brands have nothing to send it to).
bool treadmillFitshowControl(const uint8_t* payload, size_t len) {
  if (!treadmillHasFitshow()) return false;
  if (gSimMode) return gSim.control(payload, len);
  if (gWifiMode) return wifiControl(payload, len);
  if (gBrand != BR_NONE && !gBrWrite) return false;  // status only: run it from its console
  if (!gWriteChr) return gBrWrite ? brControl(payload, len) : wpControl(payload, len);
  return sendFrame(payload, len);
}

bool treadmillFtmsControl(const uint8_t* data, size_t len) {
  if (!treadmillHasFtmsControl()) return false;
  if (gTechnogym && len == 1 && data[0] == 0x00) {  // its "request control" carries a code
    data = brands::technogym::kRequestControl;
    len = sizeof(brands::technogym::kRequestControl);
  }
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
  if (!treadmillConnected() || !gWriteChr) return false;  // FitShow treadmills only (a WalkingPad or brand does not understand it)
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
  for (const Candidate& c : gCandidates)
    put(j, "%{\"address\":\"%\",\"name\":\"%\",\"rssi\":%,\"fitshow\":%,\"ftms\":%,\"walkingpad\":%,\"brand\":\"%\",\"seen_s_ago\":%}",
        {j.length() > 1 ? "," : "", c.addr, esc(c.name), c.rssi, c.fitshow, c.ftms, c.walkingpad, c.brand, (millis() - c.seenAt) / 1000});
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
    if (addr == n.addr.toString().c_str()) {
      if (!n.conn) {
        error = "this device does not accept connections";
        return false;
      }
      gInspAddr = n.addr.toString();
      gInspName = about(n).name.c_str();
      gInspType = n.addr.getType();
      gInspText = "";
      gInsp = INSP_WAITING;
      return true;
    }
  error = "device not seen";
  return false;
}

String treadmillNearbyJson() {
  std::lock_guard<std::mutex> lk(gCandMx);
  String j;
  put(j, "{\"inspect\":\"%\",\"inspect_address\":\"%\",\"connected\":%,\"devices\":[",
      {gInsp == INSP_NONE ? "none" : gInsp == INSP_DONE ? "done" : gInsp == INSP_FAILED ? "failed" : "busy", gInspAddr,
       gState == State::Connected});
  const char* sep = "";
  for (auto* n : nearbyByStrength()) {
    const NearbyInfo i = about(*n);
    put(j, "%{\"address\":\"%\",\"name\":\"%\",\"rssi\":%,\"connectable\":%,\"services\":\"%\"}",
        {sep, n->addr.toString(), esc(i.name), n->rssi, n->conn, i.services});
    sep = ",";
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
  r += "\nServices of the last treadmill the bridge connected to:\n";
  r += gServices;  // no copy of its own: the address is masked in the whole report below
  r += "\n";
  if (gTargetAddr.toString() != "00:00:00:00:00:00") r.replace(gTargetAddr.toString().c_str(), maskAddr(gTargetAddr.toString()));
  {
    std::lock_guard<std::mutex> lk(gCandMx);
    r += "Bluetooth devices nearby (strongest first):\n";
    size_t shown = 0;
    for (auto* n : nearbyByStrength()) {
      const NearbyInfo i = about(*n);
      if (i.name.isEmpty() && i.services.isEmpty()) continue;  // phones, watches etc. without a name: not a treadmill
      if (++shown > 15) break;
      put(r, "  % dBm '%' %%", {n->rssi, i.name, maskAddr(n->addr.toString()), n->conn ? "" : " (no connect)"});
      if (i.services.length()) put(r, " services: %", {i.services});
      if (i.maker.length()) put(r, " mfr: %", {i.maker});
      put(r, "\n");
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

void bleScansPause(bool on) {
  gScansPaused = on;
  if (!on) return;
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (scan->isScanning()) scan->stop();
  freeScanResults();
}

void bleScanStart(uint32_t ms) {
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (!scan->isScanning()) scan->start(ms, true);  // true = leave the earlier results alone, see onScanEnd
}

bool bleScansPaused() { return gScansPaused; }
