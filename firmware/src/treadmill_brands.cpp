// Treadmills with their own protocol (lib/Brands): finding their service at connect (setupBrand), turning their
// messages into a FitShow status (brHandle) and the FitShow control from control.cpp into their commands (brControl).
// See the overview at the top of treadmill.cpp.

#include "treadmill_int.h"

namespace tmi {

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
void ksSend(const char* line, uint16_t gapMs) {
  uint8_t w[160];
  size_t n = brands::ks1234::encode(line, w, sizeof(w), gKsLines.table());
  for (size_t i = 0; i < n; i += 20) brQueue(w + i, n - i < 20 ? n - i : 20, i + 20 >= n ? gapMs : 20);
  logf("KingSmith TX '%s'", line);
}

uint32_t gKsHelloAt = 0;  // last handshake; no answer at all = the next alphabet
uint8_t gKsTries = 0;
bool gKsHeard = false;

uint32_t gPitpatAnswerAt = 0;  // PitPat: last answer to a status request (0 = none on this connection)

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
  gPitpatAnswerAt = 0;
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
    uint8_t b[7] = {};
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
      uint8_t b[16] = {};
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
    if (brandTry(BR_PITPAT, NimBLEUUID((uint16_t)0xffff), NimBLEUUID((uint16_t)0xff01), NimBLEUUID((uint16_t)0xff02)))
      return;  // e.g. BA04 and some BA06-B1
    gBrFramed = false;
    if (brandTry(BR_PITPAT, NimBLEUUID((uint16_t)0xfba0), NimBLEUUID((uint16_t)0xfba1), NimBLEUUID((uint16_t)0xfba2)))
      return;  // e.g. DeerRun BA16-B ("PitPat-T01")
    if (brandTry(BR_PITPAT, NimBLEUUID((uint16_t)0xfba0), u16[1], u16[2])) return;
    gBrFramed = true;
    if (byName == BR_PITPAT && brandTry(BR_PITPAT, u16[0], u16[1], u16[2])) return;
  }
  if (byName == BR_DOMYOS || byName == BR_NONE) {
    if (brandTry(BR_DOMYOS, kMchpService, kMchpWrite, kMchpNotify))
      return;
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
  if (!gBrLogged || gFramesRx < 3 || cfg.debug) {
    Packet shown = p;
    if (gBrand == BR_PITPAT) brands::pitpat::hideSerial(shown.data, shown.len);
    logf("%s raw %s", kBrandNames[gBrand], hex(shown.data, shown.len).c_str());
  }
  brands::Reading r;
  switch (gBrand) {
    case BR_PITPAT: {
      uint8_t start = 0;
      if (!brands::pitpat::parse(p.data, p.len, r, &start)) break;
      // Newer models also send a short status by themselves. It only stands in while the answers to our requests stay
      // away: with both, a counter could take a step back, and that ends the workout.
      const uint32_t now = millis();
      if (start != brands::pitpat::kStartShort) gPitpatAnswerAt = now ? now : 1;
      else if (gPitpatAnswerAt && now - gPitpatAnswerAt < 2500) break;
      // The short status has no steps: the last known number stays, or the steps after it would count twice.
      else if (r.seconds >= gBrLast.seconds && r.distM >= gBrLast.distM) r.steps = gBrLast.steps;
      brReading(r);
      break;
    }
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
  if (gBrQueue.size() >= 24 || n > sizeof(brands::Write::data)) {
    logf("%s: command of %u bytes dropped (%u waiting)", kBrandNames[gBrand], (unsigned)n, (unsigned)gBrQueue.size());
    return;
  }
  brands::Write w;
  w.len = (uint8_t)n;
  memcpy(w.data, d, n);
  w.gapMs = gapMs;
  gBrQueue.push_back(w);
}

void krSpeed(uint16_t speed100) {
  uint8_t b[8] = {};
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
  uint8_t b[32] = {};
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
      uint8_t b[5] = {};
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
    uint8_t q[5] = {};
    gLsQuery = kOrder[gLsPoll++ % 8];
    brWrite(q, brands::lifespan::query(gLsQuery, q));
    return;
  }
  if (now - gBrLastTx < 1000) return;
  uint8_t b[16] = {};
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

}  // namespace tmi
