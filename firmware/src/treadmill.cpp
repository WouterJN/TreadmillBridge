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
//
// Files: this one (state, connection, FitShow / FTMS / WalkingPad, Wi-Fi console, simulator, public API),
// treadmill_scan.cpp (scanning, choice, picker, report), treadmill_brands.cpp (own-protocol treadmills); what they
// share is in treadmill_int.h.

#include "treadmill_int.h"

#include "fitshow_sw.h"

namespace tmi {

std::vector<Candidate> gCandidates;
std::mutex gCandMx;
// The picked treadmill and foot sensor as the scan callback (BLE task) sees them. Saving the settings replaces cfg's
// Strings in the loop task, so the callback compares against these copies instead. Under gCandMx.
char gPickedAddr[18] = "", gPodAddr[18] = "";
std::vector<Nearby> gNearby;  // guarded by gCandMx
const size_t kMaxNearby = 30;
volatile uint8_t gInsp = INSP_NONE;
std::string gInspAddr, gInspName;
uint8_t gInspType = 0;
uint32_t gInspUntil = 0;
NimBLEClient* gInspClient = nullptr;
String gInspText;
std::vector<InspPkt> gInspPkts;  // guarded by gCandMx
String gFtmsMachine = "";   // last FTMS machine status event (2ADA)
String gFtmsTraining = "";  // last FTMS training status (2AD3)
float gRangeMaxSpeed = 0;  // 0 = unknown (read from FTMS 2AD4/2AD5 at connect)
int gRangeMaxIncline = -1;
Pick gPick;                      // guarded by gCandMx
const uint32_t kChooseMs = 2500;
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
uint8_t gLastRaw[sizeof(Packet::data)];  // takes a whole packet
size_t gLastRawLen = 0;

// Start-up sequence after connecting: ask for info, then poll status.
const uint8_t kInfoRequests[][2] = {{CMD_INFO, INFO_MODEL}, {CMD_INFO, INFO_SPEED}, {CMD_INFO, INFO_INCLINE}};
size_t gInfoSent = 0;
uint32_t gLastTx = 0;
uint32_t gConnectedAt = 0;
uint32_t gFramesRx = 0;
bool gWarnedSilent = false;
static bool gSw = false;  // a FitShow "SW" module (lib/FitShow/fitshow_sw.h): registers before the start, its FTMS is empty
static SwModule gSwModule;

// FTMS (the standard fitness-machine protocol)
bool gHasFtms = false;    // the treadmill's FTMS data could be subscribed to
bool gTechnogym = false;  // Technogym MyRun: FTMS with a coded "request control"
// The treadmill's FTMS control point. Written by control.cpp (the bridge's own control), by the relay for apps
// (their writes passed on unchanged), and for KICKR RUN's incline.
NimBLERemoteCharacteristic* gFtmsCp = nullptr;
uint8_t gFtmsRespOp = 0, gFtmsRespResult = 0;
uint32_t gFtmsRespMs = 0;
ftms::TreadmillData gLastFtms;
static ftms::Merger gFtmsParts;  // for treadmills that split their data over two packets
uint32_t gLastFtmsMs = 0;
uint32_t gFtmsRx = 0;
uint32_t gLastFtmsLog = 0;
float gLoggedSpeed = -1, gLoggedIncline = -1000;
bool gWarnedFtmsSilent = false;

// WalkingPad (KingSmith, older models): its status is turned into a FitShow status and FitShow control commands
// are translated, so statistics, Home Assistant, control (with all safety limits) and FTMS for apps work unchanged.
NimBLERemoteCharacteristic* gWpWrite = nullptr;
std::deque<WpCmd> gWpQueue;
uint32_t gWpLastTx = 0;
walkingpad::Status gWpLast;
bool gWpLogged = false;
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
  char buf[3 * 96 + 1];
  toHex(d, n, buf, sizeof(buf));
  return String(buf);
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

// A FitShow "SW" module? By its name, or, when the advertisement had none, by what it says about itself.
static bool isSwModule() {
  if (!gWriteChr || gWriteChr->getUUID() != kUuidSets[1].write) return false;  // they use FFE0
  if (isSwName(gTargetName.c_str(), false)) return true;
  auto text = [](uint16_t service, uint16_t chr) {
    NimBLEAttValue v = gClient->getValue(NimBLEUUID(service), NimBLEUUID(chr));
    return std::string((const char*)v.data(), v.size());
  };
  const std::string name = text(0x1800, 0x2a00);
  if (gTargetName.empty()) gTargetName = name;
  return isSwName(name.c_str(), false) || text(0x180a, 0x2a29) == "Freqchip";
}

// Its FTMS service only sends zeros; the speed range in it is right.
static void setupSwModule() {
  float lo, hi, step;
  uint8_t buf[8];
  size_t n = 0;
  NimBLERemoteService* svc = gClient->getService(kFtms);
  if (svc && readChr(svc, ftms::UUID_SPEED_RANGE, buf, sizeof(buf), n) && ftms::parseSpeedRange(buf, n, lo, hi, step) &&
      hi >= 1 && hi <= 40) {
    gRangeMaxSpeed = hi;
    gRangeMaxIncline = 40;  // not known: the setting counts
  }
  gSwModule.connected();
  logf("FitShow SW module: registering, then the belt can start; its own FTMS is empty and not used");
}

// Time without any contact before Bluetooth gives up the connection, in 10 ms. PitPat treadmills lose it easily (and
// beep at every new one), so they get longer. The interval (30-50 ms) and the 2.56 s are the library's own values.
constexpr uint16_t kLinkTimeout = 256, kLinkTimeoutPitpat = 600;
void linkTimeout(uint16_t t) { gClient->setConnectionParams(24, 40, 0, t, 16, 16); }

// Connects to gTargetAddr (blocking, up to 10 s) and finds the protocol; ends in Connected or Backoff.
void connect() {
  logf("connecting to '%s' %s ...", gTargetName.c_str(), gTargetAddr.toString().c_str());
  linkTimeout(brandForName(gTargetName) == BR_PITPAT ? kLinkTimeoutPitpat : kLinkTimeout);
  if (!gClient->connect(gTargetAddr)) {
    logf("connect failed");
    attemptFailed(15000);  // busy with a phone, out of range: try others first, then again
    return;
  }
  dumpServices();

  gWriteChr = nullptr;
  gBrand = BR_NONE;
  gBrWrite = nullptr;
  gRangeMaxSpeed = 0;  // nothing of an earlier treadmill
  gRangeMaxIncline = -1;
  gFtmsMachine = gFtmsTraining = "";
  gFtmsParts.reset();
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

  gSw = isSwModule();
  if (gSw) setupSwModule();
  gHasFtms = !gSw && setupFtms();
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
  if (gBrand == BR_PITPAT && byName != BR_PITPAT) {  // known by its service only: the longer time from now on
    linkTimeout(kLinkTimeoutPitpat);
    gClient->updateConnParams(24, 40, 0, kLinkTimeoutPitpat);
  }
  const NimBLEConnInfo link = gClient->getConnInfo();
  logf("Bluetooth connection: interval %.1f ms, given up after %.1f s without contact", link.getConnInterval() * 1.25f,
       link.getConnTimeout() / 100.0f);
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
    if (gSw) gSwModule.apply(f, n, millis(), s);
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
  gLastFtms = gFtmsParts.feed(t, now);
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

}  // namespace tmi

using namespace tmi;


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

void treadmillSettingsChanged() {
  std::lock_guard<std::mutex> lk(gCandMx);
  strlcpy(gPickedAddr, cfg.treadmillAddr.c_str(), sizeof(gPickedAddr));
  strlcpy(gPodAddr, cfg.podAddr.c_str(), sizeof(gPodAddr));
}

void treadmillSetup() {
  treadmillSettingsChanged();
  gRxQueue = xQueueCreate(32, sizeof(Packet));
  NimBLEDevice::init(cfg.bridgeName.c_str());  // GAP device name apps see for the relay
  {
    std::lock_guard<std::mutex> lk(gCandMx);
    gNearby.reserve(kMaxNearby);  // once: no doubling (and a moment with both copies) while devices turn up
  }
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(scanCallbacks(), false);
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
    gSw = false;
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
      if (hrConnecting() || podConnecting()) break;  // one connection attempt at a time (5 s at most)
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
        if (gSw) {
          const bool wasReady = gSwModule.registered();
          uint8_t p[8];
          const size_t n = gSwModule.next(now, now - gLastStatusMs < 3000 ? gLastStatus.state : 0, p);
          if (n) sendFrame(p, n);
          if (!wasReady && gSwModule.registered()) logf("FitShow SW module: registered, ready for a workout");
        } else if (gInfoSent < sizeof(kInfoRequests) / sizeof(kInfoRequests[0])) {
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
             (gWpWrite ? ", WalkingPad yes" : "") + (gSw ? ", SW module" : "") + (gBrand ? String(", ") + kBrandNames[gBrand] + " yes" : "") +
             ")";
  }
  return "?";
}

String treadmillServices() { return gServices; }

bool treadmillLastStatus(Status& out, uint32_t& ageMs) {
  if (!gLastStatusMs) return false;
  out = gLastStatus;
  if (cfg.fixedIncline()) out.incline = (int8_t)lroundf(cfg.fixedInclinePct());
  ageMs = millis() - gLastStatusMs;
  return true;
}

int treadmillOwnIncline() { return gLastStatusMs ? gLastStatus.incline : 0; }

bool treadmillLastFtms(ftms::TreadmillData& out, uint32_t& ageMs) {
  if (!gLastFtmsMs) return false;
  out = gLastFtms;
  if (cfg.fixedIncline()) {
    out.hasIncline = true;
    out.inclinePct = cfg.fixedInclinePct();
    out.rampDeg = atanf(cfg.fixedInclinePct() / 100.0f) * (180.0f / 3.14159265f);
  }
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
    gSimGoneAt = millis();
    if (!gSimGoneAt) gSimGoneAt = 1;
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
  if (gSw && len >= 2 && payload[1] == 0x00) return sendFrame(kSwUser, sizeof(kSwUser));  // the user it was registered for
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

