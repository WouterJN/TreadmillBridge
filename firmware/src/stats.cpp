#include "stats.h"

#include "fit.h"
#include "tcx.h"

#include <LittleFS.h>
#include <Preferences.h>
#include <climits>
#include <vector>
#include <time.h>

#include "config.h"
#include "control.h"
#include "fitshow.h"
#include "ftms.h"
#include "hr.h"
#include "log.h"
#include "settings.h"
#include "strava.h"
#include "treadmill.h"

namespace {

Preferences prefs;
Totals gTot;
Workout gLast;
bool gDirty = false;
uint32_t gLastSave = 0;

// current workout
bool gActive = false;
bool gHavePrev = false;
uint32_t gPrevDist = 0, gPrevTime = 0, gPrevKcal = 0, gPrevSteps = 0;
Workout gCur;
uint32_t gCurStart = 0;  // epoch, 0 = clock not set

struct __attribute__((packed)) Record {
  uint32_t start;  // epoch (0 = unknown)
  uint32_t timeS, distanceM, steps;
  uint16_t kcal, avg100, max100;
};
const int kHistory = 50;
Record gHist[kHistory];
int gHistCount = 0;  // gHist[0] = newest

void saveHistory() {
  prefs.begin("stats", false);
  prefs.putBytes("hist", gHist, sizeof(Record) * gHistCount);
  prefs.end();
}
uint32_t gZeroSince = 0;

Record curRecord() {
  return Record{gCurStart, gCur.timeS, gCur.distanceM, gCur.steps, (uint16_t)min<uint32_t>(gCur.kcal, 65535),
                (uint16_t)(gCur.avgKmh * 100), (uint16_t)(gCur.maxKmh * 100)};
}
void addHistory(const Record& r) {
  memmove(gHist + 1, gHist, sizeof(Record) * (kHistory - 1));
  gHist[0] = r;
  if (gHistCount < kHistory) gHistCount++;
  saveHistory();
}

// maintenance: total distance and date of the last "done"
double gMaintM = 0;
uint32_t gMaintDate = 0;

void saveMaint() {
  prefs.begin("stats", false);
  prefs.putDouble("mkm", gMaintM);
  prefs.putUInt("mdate", gMaintDate);
  prefs.end();
}

// ---- track of the current workout: a sample every gEvery s; when full, every other one is dropped ----
struct __attribute__((packed)) Sample {
  uint16_t t;        // s since start
  uint32_t distM;
  uint16_t speed100; // 0.01 km/h
  uint8_t hr;        // 0 = none
  int8_t incline;
};
const int kMaxSamples = 720;  // 1 h at 5 s; longer workouts get coarser
Sample* gSamples = nullptr;  // allocated only during a workout (keeps memory free for e.g. updates)
int gNSamples = 0;
uint16_t gEvery = 5;
uint32_t gNextSampleT = 0;

struct __attribute__((packed)) TrackHdr {
  uint32_t magic;  // 'TBW1'
  uint32_t start, timeS, distM, kcal, steps;
  uint16_t avg100, max100, n, every;
};
const uint32_t kMagic = 0x31574254;
const int kMaxTracks = 30;
bool gFs = false;

String trackPath(uint32_t start) { return "/w/" + String(start) + ".bin"; }

void addSample(uint32_t t, uint32_t distM, float kmh, uint8_t hr, int incline) {
  if (!gSamples) gSamples = (Sample*)malloc(sizeof(Sample) * kMaxSamples);
  if (!gSamples) return;
  if (gNSamples == kMaxSamples) {  // full: keep every other sample, double the interval
    for (int i = 0; i < kMaxSamples / 2; i++) gSamples[i] = gSamples[i * 2];
    gNSamples = kMaxSamples / 2;
    gEvery *= 2;
  }
  gSamples[gNSamples++] = Sample{(uint16_t)min<uint32_t>(t, 65535), distM, (uint16_t)(kmh * 100 + 0.5f), hr,
                                 (int8_t)constrain(incline, -100, 100)};
  gNextSampleT = t + gEvery;
}

// Oldest tracks go when there are too many or the flash is nearly full.
void pruneTracks() {
  for (int round = 0; round < kMaxTracks; round++) {
    File dir = LittleFS.open("/w");
    if (!dir) return;
    int count = 0;
    uint32_t oldest = UINT32_MAX;
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      count++;
      uint32_t st = (uint32_t)strtoul(f.name(), nullptr, 10);
      if (st && st < oldest) oldest = st;
    }
    dir.close();
    bool full = LittleFS.totalBytes() - LittleFS.usedBytes() < 16384;
    if ((count < kMaxTracks && !full) || oldest == UINT32_MAX) return;
    LittleFS.remove(trackPath(oldest));
  }
}

void saveTrack(const Workout& w, uint32_t start) {
  if (!gFs || !start || !gNSamples) return;
  pruneTracks();
  File f = LittleFS.open(trackPath(start), "w");
  if (!f) { logf("STATS: could not save the workout track"); return; }
  TrackHdr h{kMagic, start, w.timeS, w.distanceM, w.kcal, w.steps, (uint16_t)(w.avgKmh * 100), (uint16_t)(w.maxKmh * 100),
             (uint16_t)gNSamples, gEvery};
  f.write((const uint8_t*)&h, sizeof(h));
  f.write((const uint8_t*)gSamples, sizeof(Sample) * gNSamples);
  f.close();
}

void removeTracks() {
  if (!gFs) return;
  File dir = LittleFS.open("/w");
  std::vector<String> names;
  if (dir)
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) names.push_back(String("/w/") + f.name());
  dir.close();
  for (auto& n : names) LittleFS.remove(n);
}

String isoUtc(uint32_t epoch) { return bridge::isoUtc(epoch).c_str(); }

void save() {
  prefs.begin("stats", false);
  prefs.putDouble("dist", gTot.distanceM);
  prefs.putDouble("kcal", gTot.kcal);
  prefs.putUInt("time", gTot.timeS);
  prefs.putUInt("steps", gTot.steps);
  prefs.putUInt("wo", gTot.workouts);
  prefs.putBytes("last", &gLast, sizeof(gLast));
  // The running workout too: after a power cut or crash it still gets into the history (statsSetup).
  if (gActive) {
    gCur.avgKmh = gCur.timeS ? gCur.distanceM * 3.6f / gCur.timeS : 0;
    Record r = curRecord();
    prefs.putBytes("cur", &r, sizeof(r));
  } else if (prefs.isKey("cur")) {
    prefs.remove("cur");
  }
  prefs.end();
  gDirty = false;
  gLastSave = millis();
}

// Only accept plausible increases (1 sample per second; generous for gaps in the data).
uint32_t delta(uint32_t cur, uint32_t prev, uint32_t maxStep) {
  if (cur < prev) return 0;  // counter reset (new workout) - handled by the caller
  uint32_t d = cur - prev;
  return d <= maxStep ? d : 0;
}

// Ends the current workout: under 30 s and 50 m it does not count as a workout; otherwise it goes into the
// history, its track is saved for export, and the uploads / notification are started (strava.cpp).
void finishWorkout(const char* why) {
  if (!gActive) return;
  gActive = false;
  gHavePrev = false;
  if (gCur.timeS >= 30 || gCur.distanceM >= 50) {
    gCur.avgKmh = gCur.timeS ? gCur.distanceM * 3.6f / gCur.timeS : 0;
    gCur.endedUptimeS = millis() / 1000;
    gCur.valid = true;
    gLast = gCur;
    addHistory(curRecord());
    saveTrack(gCur, gCurStart);
    stravaWorkoutFinished(gCurStart, gCur.timeS);
    logf("STATS: workout finished (%s): %u m, %u s, %u kcal, %u steps, avg %.1f km/h, max %.1f km/h", why,
         (unsigned)gCur.distanceM, (unsigned)gCur.timeS, (unsigned)gCur.kcal, (unsigned)gCur.steps, gCur.avgKmh, gCur.maxKmh);
  } else {
    gTot.workouts--;  // too short to count as a workout (time/distance stay counted)
  }
  free(gSamples);
  gSamples = nullptr;
  gNSamples = 0;
  save();
}

}  // namespace

void statsSetup() {
  prefs.begin("stats", true);
  gTot.distanceM = prefs.getDouble("dist", 0);
  gTot.kcal = prefs.getDouble("kcal", 0);
  gTot.timeS = prefs.getUInt("time", 0);
  gTot.steps = prefs.getUInt("steps", 0);
  gTot.workouts = prefs.getUInt("wo", 0);
  if (prefs.getBytesLength("last") == sizeof(gLast)) prefs.getBytes("last", &gLast, sizeof(gLast));
  size_t hb = prefs.getBytesLength("hist");
  if (hb && hb % sizeof(Record) == 0 && hb <= sizeof(gHist)) {
    prefs.getBytes("hist", gHist, hb);
    gHistCount = hb / sizeof(Record);
  }
  Record cut{};
  bool haveCut = prefs.isKey("cur") && prefs.getBytes("cur", &cut, sizeof(cut)) == sizeof(cut);
  bool haveMaint = prefs.isKey("mkm");
  gMaintM = prefs.getDouble("mkm", 0);
  gMaintDate = prefs.getUInt("mdate", 0);
  prefs.end();
  if (!haveMaint) {  // first start with this feature: the interval starts now
    gMaintM = gTot.distanceM;
    saveMaint();
  }
  gFs = LittleFS.begin(true);  // formats the (unused) data partition the first time
  if (gFs) {
    if (!LittleFS.exists("/w")) LittleFS.mkdir("/w");
    logf("STATS: track storage %u of %u kB used", (unsigned)(LittleFS.usedBytes() / 1024), (unsigned)(LittleFS.totalBytes() / 1024));
  } else {
    logf("STATS: track storage NOT available (workouts are not kept for export)");
  }
  if (haveCut) {  // the bridge went off during a workout: keep what was saved of it (no track)
    if (cut.timeS >= 30 || cut.distanceM >= 50) {
      addHistory(cut);
      gLast = Workout{};
      gLast.distanceM = cut.distanceM; gLast.timeS = cut.timeS; gLast.kcal = cut.kcal; gLast.steps = cut.steps;
      gLast.avgKmh = cut.avg100 / 100.0f; gLast.maxKmh = cut.max100 / 100.0f; gLast.valid = true;
      logf("STATS: the bridge went off during a workout: %u m, %u s kept", (unsigned)cut.distanceM, (unsigned)cut.timeS);
    }
    save();  // removes "cur"
  }
  gLast.endedUptimeS = 0;  // uptime of an earlier boot means nothing now
  logf("STATS: %.2f km, %u workouts, %.0f kcal, %u h %u min in total", gTot.distanceM / 1000, (unsigned)gTot.workouts,
       gTot.kcal, (unsigned)(gTot.timeS / 3600), (unsigned)(gTot.timeS % 3600 / 60));
}

// Once a second: follows the treadmill's own counters (FTMS first, FitShow status as fallback) and adds their
// increases to the workout and the totals. Start = time and speed above 0; end = counters reset, 60 s still,
// connection lost, or a pause that became too long. Implausible jumps are ignored (delta()).
void statsLoop() {
  static uint32_t lastSample = 0;
  uint32_t now = millis();
  if (now - lastSample < 1000) return;
  lastSample = now;
  if (!gMaintDate && statsClockValid()) {
    gMaintDate = (uint32_t)::time(nullptr);
    saveMaint();
  }

  if (!treadmillConnected()) {
    if (gActive) finishWorkout("connection lost");
    return;
  }
  // Same sources as the rest of the bridge: FTMS first, FitShow as fallback.
  ftms::TreadmillData t;
  fitshow::Status s;
  uint32_t ageT = 0, ageS = 0;
  bool haveT = treadmillLastFtms(t, ageT) && ageT < 3000;
  bool haveS = treadmillLastStatus(s, ageS) && ageS < 3000;
  if (!haveT && !haveS) return;
  uint32_t dist = haveT && t.hasDistance ? t.distanceM : (haveS ? s.distanceRaw : 0);
  uint32_t time = haveT && t.hasElapsed ? t.elapsedS : (haveS ? s.seconds : 0);
  uint32_t kcal = haveT && t.hasEnergy ? t.kcalTotal : (haveS ? s.kcal : 0);
  uint32_t steps = haveS ? s.steps : 0;
  float speed = haveT && t.hasSpeed ? t.speedKmh : (haveS ? s.speedKmh() : 0);

  if (!gActive) {
    if (time > 0 && speed > 0) {  // a workout is running
      gActive = true;
      gCur = Workout{};
      gCurStart = statsClockValid() ? (uint32_t)::time(nullptr) : 0;
      gNSamples = 0;
      gEvery = 5;
      gNextSampleT = 0;
      gTot.workouts++;
      gPrevDist = dist; gPrevTime = time; gPrevKcal = kcal; gPrevSteps = steps;  // start counting from here
      if (time <= 15) {  // we saw it start: count the first seconds too
        gCur.distanceM = dist; gCur.timeS = time; gCur.kcal = kcal; gCur.steps = steps;
        gTot.distanceM += dist; gTot.timeS += time; gTot.kcal += kcal; gTot.steps += steps;
      }  // else: joined a running workout (e.g. after a bridge restart, already counted up to the last save)
      gHavePrev = true;
      gZeroSince = 0;
      gDirty = true;
      logf("STATS: workout started");
    }
    return;
  }

  // Paused (FitShow state 10, or the bridge paused it): one workout, until the pause becomes a stop.
  bool paused = (haveS && s.state == fitshow::STATE_PAUSED) || controlInPause();
  // counters went back (to 0): the treadmill ended the workout - unless the bridge paused it or is resuming it
  // (a treadmill without a pause of its own resets its counters on pause): then keep adding from the new values.
  if (time < gPrevTime || dist < gPrevDist) {
    if (!paused) { finishWorkout("treadmill reset its counters"); return; }
    gPrevDist = dist; gPrevTime = time; gPrevKcal = kcal; gPrevSteps = steps;
  }
  // belt stopped and nothing moves for 60 s: ended (some treadmills keep the counters until the next start)
  // A pause is timed on its own and restarts the 60 s, so the moment after a resume is never seen as "stopped".
  static uint32_t pausedSince = 0;
  if (paused) {
    gZeroSince = 0;
    if (!pausedSince) pausedSince = now;
    if (now - pausedSince > (PAUSE_MAX_MIN + 1) * 60000UL) { pausedSince = 0; finishWorkout("paused too long"); return; }
  } else if (speed <= 0) {
    pausedSince = 0;
    if (!gZeroSince) gZeroSince = now;
    if (now - gZeroSince > 60000) { finishWorkout("belt stopped"); return; }
  } else {
    pausedSince = 0;
    gZeroSince = 0;
  }

  uint32_t dD = delta(dist, gPrevDist, 100), dT = delta(time, gPrevTime, 120), dK = delta(kcal, gPrevKcal, 20),
           dS = delta(steps, gPrevSteps, 50);
  gPrevDist = dist; gPrevTime = time; gPrevKcal = kcal; gPrevSteps = steps;
  if (dD | dT | dK | dS) {
    gTot.distanceM += dD; gTot.timeS += dT; gTot.kcal += dK; gTot.steps += dS;
    gCur.distanceM += dD; gCur.timeS += dT; gCur.kcal += dK; gCur.steps += dS;
    gDirty = true;
  }
  if (speed > gCur.maxKmh) gCur.maxKmh = speed;
  if (gCur.timeS >= gNextSampleT) {
    uint8_t hr = 0;
    if (!hrBpm(hr)) hr = haveT && t.hasHeartRate ? t.heartRate : (haveS && s.hasMetrics ? s.heartRate : 0);
    int inc = haveT && t.hasIncline ? (int)lroundf(t.inclinePct) : (haveS ? s.incline : 0);
    addSample(gCur.timeS, gCur.distanceM, speed, hr, inc);
  }
  if (gDirty && now - gLastSave > 60000) save();  // at most once a minute during a workout (flash wear)
}

const Totals& statsTotals() { return gTot; }
const Workout& statsLastWorkout() { return gLast; }
bool statsWorkoutActive() { return gActive; }

void statsReset() {
  gTot = Totals{};
  gLast = Workout{};
  gHistCount = 0;
  save();
  saveHistory();
  removeTracks();
  gMaintM = 0;
  gMaintDate = statsClockValid() ? (uint32_t)::time(nullptr) : 0;
  saveMaint();
  logf("STATS: all totals reset");
}

void statsSet(double distanceKm, double kcal, double hours) {
  if (distanceKm >= 0) {
    gMaintM += distanceKm * 1000.0 - gTot.distanceM;  // km since the last maintenance stay the same
    saveMaint();
    gTot.distanceM = distanceKm * 1000.0;
  }
  if (kcal >= 0) gTot.kcal = kcal;
  if (hours >= 0) gTot.timeS = (uint32_t)(hours * 3600 + 0.5);
  save();
  logf("STATS: totals set to %.1f km, %.0f kcal, %.1f h", gTot.distanceM / 1000.0, gTot.kcal, gTot.timeS / 3600.0);
}

String statsJson() {
  String j = "{\"total_km\":" + String(gTot.distanceM / 1000.0, 3) + ",\"total_kcal\":" + String(gTot.kcal, 0) +
             ",\"total_time_s\":" + String(gTot.timeS) + ",\"total_steps\":" + String(gTot.steps) +
             ",\"workouts\":" + String(gTot.workouts) + ",\"active\":" + (gActive ? "true" : "false");
  if (gActive)
    j += ",\"current\":{\"km\":" + String(gCur.distanceM / 1000.0, 3) + ",\"time_s\":" + String(gCur.timeS) +
         ",\"kcal\":" + String(gCur.kcal) + ",\"max_kmh\":" + String(gCur.maxKmh, 1) + "}";
  if (gLast.valid)
    j += ",\"last\":{\"km\":" + String(gLast.distanceM / 1000.0, 3) + ",\"time_s\":" + String(gLast.timeS) +
         ",\"kcal\":" + String(gLast.kcal) + ",\"steps\":" + String(gLast.steps) + ",\"avg_kmh\":" + String(gLast.avgKmh, 1) +
         ",\"max_kmh\":" + String(gLast.maxKmh, 1) +
         (gLast.endedUptimeS ? ",\"ended_s_ago\":" + String(millis() / 1000 - gLast.endedUptimeS) : String("")) + "}";
  return j + "}";
}

bool statsClockValid() { return ::time(nullptr) > 1700000000; }

String statsIsoTime(uint32_t epoch) {
  if (!epoch) return "";
  time_t t = epoch;
  struct tm tmv;
  localtime_r(&t, &tmv);
  char b[32];
  strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%S%z", &tmv);  // e.g. 2026-12-07T21:30:00+0100
  String s(b);
  if (s.length() == 24) s = s.substring(0, 22) + ":" + s.substring(22);  // +0100 -> +01:00 (ISO 8601)
  return s;
}

String statsHistoryJson() {
  String j = "[";
  for (int i = 0; i < gHistCount; i++) {
    const Record& r = gHist[i];
    if (i) j += ",";
    bool tcx = gFs && r.start && LittleFS.exists(trackPath(r.start));
    j += "{\"id\":" + String(r.start) + ",\"tcx\":" + (tcx ? "true" : "false") + ",\"start\":\"" + statsIsoTime(r.start) + "\",\"time_s\":" + String(r.timeS) + ",\"km\":" +
         String(r.distanceM / 1000.0, 3) + ",\"kcal\":" + String(r.kcal) + ",\"steps\":" + String(r.steps) +
         ",\"avg_kmh\":" + String(r.avg100 / 100.0, 2) + ",\"max_kmh\":" + String(r.max100 / 100.0, 1) + stravaHistoryField(r.start) + "}";
  }
  return j + "]";
}

String statsHistoryCsv() {
  String c = "start,duration_s,distance_km,kcal,steps,avg_kmh,max_kmh\n";
  for (int i = 0; i < gHistCount; i++) {
    const Record& r = gHist[i];
    c += statsIsoTime(r.start) + "," + String(r.timeS) + "," + String(r.distanceM / 1000.0, 3) + "," + String(r.kcal) + "," +
         String(r.steps) + "," + String(r.avg100 / 100.0, 2) + "," + String(r.max100 / 100.0, 1) + "\n";
  }
  return c;
}

// ---------- maintenance ----------

bool statsMaintEnabled() { return cfg.maintKm > 0 || cfg.maintDays > 0; }

float statsMaintKmLeft() { return cfg.maintKm - (gTot.distanceM - gMaintM) / 1000.0; }

int statsMaintDaysLeft() {
  if (cfg.maintDays <= 0 || !gMaintDate || !statsClockValid()) return INT32_MIN;
  int32_t days = ((int32_t)::time(nullptr) - (int32_t)gMaintDate) / 86400;
  return cfg.maintDays - days;
}

bool statsMaintDue() {
  if (cfg.maintKm > 0 && statsMaintKmLeft() <= 0) return true;
  int d = statsMaintDaysLeft();
  return d != INT32_MIN && d <= 0;
}

void statsMaintDone() {
  gMaintM = gTot.distanceM;
  gMaintDate = statsClockValid() ? (uint32_t)::time(nullptr) : 0;
  saveMaint();
  logf("STATS: maintenance done, new interval starts at %.1f km", gTot.distanceM / 1000);
}

String statsMaintJson() {
  String j = "{\"enabled\":" + String(statsMaintEnabled() ? "true" : "false") + ",\"due\":" + (statsMaintDue() ? "true" : "false") +
             ",\"km_since\":" + String((gTot.distanceM - gMaintM) / 1000.0, 1);
  if (cfg.maintKm > 0) j += ",\"km_left\":" + String(statsMaintKmLeft(), 1);
  int d = statsMaintDaysLeft();
  if (d != INT32_MIN) j += ",\"days_left\":" + String(d);
  if (gMaintDate) j += ",\"last\":\"" + statsIsoTime(gMaintDate) + "\"";
  return j + "}";
}

// ---------- TCX export ----------

namespace {

// Reads a stored track: onLap(lap, number of points) once, then onPoint per sample. False if there is no track.
bool readTrack(uint32_t start, const std::function<void(const bridge::TcxLap&, uint16_t)>& onLap,
               const std::function<void(const bridge::TcxPoint&, int8_t)>& onPoint) {
  if (!gFs || !start) return false;
  File f = LittleFS.open(trackPath(start), "r");
  if (!f) return false;
  TrackHdr h;
  if (f.read((uint8_t*)&h, sizeof(h)) != sizeof(h) || h.magic != kMagic) { f.close(); return false; }
  // average / max heart rate from the samples
  uint32_t hrSum = 0, hrN = 0, hrMax = 0;
  Sample sm;
  // Distance per point: from the belt speed, scaled so the total matches the treadmill's counter. The counter itself
  // moves in 10 m steps on many treadmills, which Strava turns into a wobbling pace (30 m, 30 m, 40 m per 10 s).
  double integ = 0;
  uint32_t prevT = 0;
  uint16_t prevSp = 0;
  uint16_t n = 0;
  for (uint16_t i = 0; i < h.n && f.read((uint8_t*)&sm, sizeof(sm)) == sizeof(sm); i++, n++) {
    if (sm.hr) { hrSum += sm.hr; hrN++; hrMax = max<uint32_t>(hrMax, sm.hr); }
    if (i) integ += (prevSp + sm.speed100) / 2.0 / 360.0 * (sm.t - prevT);
    prevT = sm.t;
    prevSp = sm.speed100;
  }
  // the counter after the last sample is in h.distM; distance up to the last sample from the counter itself
  f.seek(sizeof(h) + (size_t)(n ? n - 1 : 0) * sizeof(Sample));
  uint32_t lastCounter = 0;
  if (n && f.read((uint8_t*)&sm, sizeof(sm)) == sizeof(sm)) lastCounter = sm.distM;
  double scale = integ > 50 ? lastCounter / integ : 0;
  bool smooth = scale > 0.7 && scale < 1.4;  // else (odd data): the counter as it is
  f.seek(sizeof(h));
  bridge::TcxLap lap;
  lap.start = h.start;
  lap.timeS = h.timeS;
  lap.distM = h.distM;
  lap.maxSpeed100 = h.max100;
  lap.kcal = h.kcal;
  lap.steps = h.steps;
  if (hrN) {
    lap.avgHr = (uint8_t)((hrSum + hrN / 2) / hrN);
    lap.maxHr = (uint8_t)hrMax;
  }
  onLap(lap, n);
  double run = 0;
  prevT = 0;
  prevSp = 0;
  for (uint16_t i = 0; i < n && f.read((uint8_t*)&sm, sizeof(sm)) == sizeof(sm); i++) {
    if (i) run += (prevSp + sm.speed100) / 2.0 / 360.0 * (sm.t - prevT);
    prevT = sm.t;
    prevSp = sm.speed100;
    bridge::TcxPoint p;
    p.t = sm.t;
    p.distM = smooth ? run * scale : sm.distM;
    p.speed100 = sm.speed100;
    p.hr = sm.hr;
    onPoint(p, sm.incline);
  }
  f.close();
  return true;
}

int32_t tzOffset(uint32_t at) {
  time_t t = at;
  struct tm lt, ut;
  localtime_r(&t, &lt);
  gmtime_r(&t, &ut);
  lt.tm_isdst = 0;
  ut.tm_isdst = 0;
  return (int32_t)difftime(mktime(&lt), mktime(&ut));
}

}  // namespace

bool statsTcx(uint32_t start, const std::function<void(const String&)>& out) {
  bridge::TcxLap lap;
  String o;
  bool ok = readTrack(
      start,
      [&](const bridge::TcxLap& l, uint16_t) {
        lap = l;
        out(bridge::tcxHead(lap).c_str());
      },
      [&](const bridge::TcxPoint& p, int8_t) {
        o += bridge::tcxPoint(lap, p).c_str();
        if (o.length() > 1200) { out(o); o = ""; }
      });
  if (!ok) return false;
  o += bridge::tcxTail(lap).c_str();
  out(o);
  return true;
}

bool statsFit(uint32_t start, size_t& size, const std::function<void(const uint8_t*, size_t)>& out) {
  bridge::FitWriter* w = nullptr;
  uint8_t buf[256];
  size_t nb = 0;
  auto sink = [&](const uint8_t* p, size_t n) {
    while (n) {
      size_t k = min(n, sizeof(buf) - nb);
      memcpy(buf + nb, p, k);
      nb += k;
      p += k;
      n -= k;
      if (nb == sizeof(buf)) { out(buf, nb); nb = 0; }
    }
  };
  bool ok = readTrack(
      start,
      [&](const bridge::TcxLap& lap, uint16_t n) {
        size = bridge::FitWriter::fileSize(n);
        bool walk = lap.timeS && lap.distM * 3.6 / lap.timeS < 7.0;  // same rule as the uploads
        w = new bridge::FitWriter(sink, lap, walk, n, tzOffset(lap.start));
      },
      [&](const bridge::TcxPoint& p, int8_t incline) { w->point(p, incline); });
  if (!ok) { delete w; return false; }
  w->finish();
  delete w;
  if (nb) out(buf, nb);
  return true;
}

bool statsFitSize(uint32_t start, size_t& size) {
  bool ok = readTrack(
      start, [&](const bridge::TcxLap&, uint16_t n) { size = bridge::FitWriter::fileSize(n); },
      [](const bridge::TcxPoint&, int8_t) {});
  return ok;
}

bool statsWorkoutLap(uint32_t start, bridge::TcxLap& lap) {
  bool found = false;
  for (int i = 0; i < gHistCount; i++)
    if (gHist[i].start == start) {
      const Record& r = gHist[i];
      lap.start = r.start;
      lap.timeS = r.timeS;
      lap.distM = r.distanceM;
      lap.steps = r.steps;
      lap.kcal = r.kcal;
      lap.maxSpeed100 = r.max100;
      found = true;
      break;
    }
  // heart rate (and the rest, if the history no longer has it) from the stored track
  readTrack(
      start,
      [&](const bridge::TcxLap& l, uint16_t) {
        if (!found) lap = l;
        lap.avgHr = l.avgHr;
        lap.maxHr = l.maxHr;
        found = true;
      },
      [](const bridge::TcxPoint&, int8_t) {});
  return found;
}

bool statsWorkoutInfo(uint32_t start, uint32_t& timeS, float& avgKmh) {
  for (int i = 0; i < gHistCount; i++)
    if (gHist[i].start == start) {
      timeS = gHist[i].timeS;
      avgKmh = gHist[i].avg100 / 100.0f;
      return true;
    }
  return false;
}

// The current workout for the graph, so a page opened during (or shortly after) a workout shows it from the
// start. Sample times are workout seconds: "ago" counts back from the newest sample.
String statsTrackJson() {
  String j = "{\"active\":" + String(gActive ? "true" : "false") + ",\"s\":[";
  if (gActive && gSamples) {
    j.reserve(24 * gNSamples + 40);
    for (int i = 0; i < gNSamples; i++) {
      const Sample& s = gSamples[i];
      if (i) j += ",";
      j += "[" + String(gCur.timeS > s.t ? gCur.timeS - s.t : 0) + "," + String(s.speed100 / 100.0, 1) + "," + String(s.incline) +
           "," + String(s.hr) + "]";
    }
  }
  return j + "]}";
}

String statsWorkoutJson(uint32_t start) {
  const Record* r = nullptr;
  for (int i = 0; i < gHistCount; i++)
    if (gHist[i].start == start) r = &gHist[i];
  File f;
  TrackHdr h{};
  bool track = gFs && start && (f = LittleFS.open(trackPath(start), "r")) &&
               f.read((uint8_t*)&h, sizeof(h)) == sizeof(h) && h.magic == kMagic;
  if (!r && !track) {
    if (f) f.close();
    return "";
  }
  uint32_t timeS = r ? r->timeS : h.timeS, distM = r ? r->distanceM : h.distM, kcal = r ? r->kcal : h.kcal,
           steps = r ? r->steps : h.steps;
  float avg = (r ? r->avg100 : h.avg100) / 100.0f, mx = (r ? r->max100 : h.max100) / 100.0f;
  String j;
  j.reserve(track ? 28 * h.n + 200 : 200);
  j = "{\"start\":\"" + statsIsoTime(start) + "\",\"time_s\":" + String(timeS) + ",\"dist_m\":" + String(distM) +
      ",\"kcal\":" + String(kcal) + ",\"steps\":" + String(steps) + ",\"avg_kmh\":" + String(avg, 2) +
      ",\"max_kmh\":" + String(mx, 1) + ",\"s\":[";
  if (track) {
    Sample sm;
    for (uint16_t i = 0; i < h.n && f.read((uint8_t*)&sm, sizeof(sm)) == sizeof(sm); i++) {
      if (i) j += ',';
      j += '[' + String(sm.t) + ',' + String(sm.speed100 / 100.0, 2) + ',' + String(sm.incline) + ',' + String(sm.hr) +
           ',' + String(sm.distM) + ']';
    }
    f.close();
  }
  return j + "]}";
}

bool statsDeleteWorkout(uint32_t start) {
  if (!start) return false;
  bool found = false;
  for (int i = 0; i < gHistCount; i++)
    if (gHist[i].start == start) {
      memmove(gHist + i, gHist + i + 1, sizeof(Record) * (gHistCount - i - 1));
      gHistCount--, i--, found = true;
    }
  if (found) saveHistory();
  bool file = gFs && LittleFS.exists(trackPath(start)) && LittleFS.remove(trackPath(start));
  if (found || file) {
    stravaForget(start);
    logf("STATS: workout of %s deleted from the history", statsIsoTime(start).c_str());
  }
  return found || file;
}

// ---------- backup ----------

String statsBackupJson() {
  return "{\"dist_m\":" + String(gTot.distanceM, 0) + ",\"total_kcal\":" + String(gTot.kcal, 0) + ",\"total_time_s\":" +
         String(gTot.timeS) + ",\"total_steps\":" + String(gTot.steps) + ",\"total_workouts\":" + String(gTot.workouts) +
         ",\"maint_m\":" + String(gMaintM, 0) + ",\"maint_date\":" + String(gMaintDate) + "}";
}

bool statsRestoreJson(const String& j) {
  String v;
  if (!jsonValue(j, "dist_m", v)) return false;
  gTot.distanceM = max(0.0, v.toDouble());
  if (jsonValue(j, "total_kcal", v)) gTot.kcal = max(0.0, v.toDouble());
  if (jsonValue(j, "total_time_s", v)) gTot.timeS = strtoul(v.c_str(), nullptr, 10);
  if (jsonValue(j, "total_steps", v)) gTot.steps = strtoul(v.c_str(), nullptr, 10);
  if (jsonValue(j, "total_workouts", v)) gTot.workouts = strtoul(v.c_str(), nullptr, 10);
  gMaintM = jsonValue(j, "maint_m", v) ? v.toDouble() : gTot.distanceM;
  gMaintDate = jsonValue(j, "maint_date", v) ? strtoul(v.c_str(), nullptr, 10) : 0;
  save();
  saveMaint();
  logf("STATS: totals restored from a backup (%.1f km, %u workouts)", gTot.distanceM / 1000, (unsigned)gTot.workouts);
  return true;
}
