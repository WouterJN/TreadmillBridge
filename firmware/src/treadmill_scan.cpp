// Scanning and the choice of the treadmill (the BLE task's scan callback, the loop's takePick), the picker and the
// nearby list for the web settings, and the treadmill report with its "look inside one device". See the overview at
// the top of treadmill.cpp.

#include "treadmill_int.h"
#include "fitshow_sw.h"
#ifdef USING_NIMBLE_ARDUINO_HEADERS  // as NimBLEScan.cpp does: the event queue of the BLE task
#include "nimble/porting/nimble/include/nimble/nimble_port.h"
#else
#include "nimble/nimble_port.h"
#endif

namespace tmi {

// ---------- scanning ----------

// What a device nearby says about itself.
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
    char pickedAddr[18], podAddr[18];
    {
      std::lock_guard<std::mutex> lk(gCandMx);
      memcpy(pickedAddr, gPickedAddr, sizeof(pickedAddr));
      memcpy(podAddr, gPodAddr, sizeof(podAddr));
    }
    std::string addr = dev->getAddress().toString();
    std::string name = dev->haveName() ? dev->getName() : "";
    bool fitshowSvc = dev->isAdvertisingService(kUuidSets[0].service) ||
                      dev->isAdvertisingService(kUuidSets[1].service) || fitshow::isSwName(name.c_str(), true);
    bool ftms = dev->isAdvertisingService(kFtms);
    bool notTreadmill = ftms && ftmsNotTreadmill(dev, kFtms);  // an FTMS bike / rower / cross trainer
    bool wp = walkingpad::isWalkingPadName(name.c_str()) || dev->isAdvertisingService(kWalkingPad);
    Brand br = brandForName(name);
    if (br == BR_NONE) {  // a few are known by the service they advertise
      if (dev->isAdvertisingService(kKs1234)) br = BR_KS1234;
      else if (dev->isAdvertisingService(kHnk)) br = BR_HNK;
      else if (dev->isAdvertisingService(kMerach)) br = BR_MERACH;
      else if (!ftms && !fitshowSvc && !wp && dev->isAdvertisingService(kRsc) &&
               strcasecmp(podAddr, addr.c_str()) != 0)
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
    bool picked = pickedAddr[0] != 0;
    bool match = picked ? strcasecmp(addr.c_str(), pickedAddr) == 0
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

NimBLEScanCallbacks* scanCallbacks() { return &gScanCallbacks; }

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
      for (auto& p : gInspPkts) {
        brands::pitpat::hideSerial(p.data, p.len);  // reports are posted in public
        gInspText += "  " + String(p.chr.c_str()) + ": " + hex(p.data, p.len) + "\n";
      }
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

}  // namespace tmi

using namespace tmi;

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
