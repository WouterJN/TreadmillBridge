#include "stats.h"

#include "fit.h"
#include "tcx.h"
#include "track.h"

#include <LittleFS.h>
#include <Preferences.h>
#include <climits>
#include <dirent.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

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
float gLastKmh = 0;      // speed in the last data from the treadmill
float gCurElevM = 0;     // cumulative positive climb of the current workout (m)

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
using Sample = bridge::TrackSample;
const int kMaxSamples = 720;  // 1 h at 5 s; longer workouts get coarser
Sample* gSamples = nullptr;  // allocated only during a workout (keeps memory free for e.g. updates)
int gNSamples = 0;
uint16_t gEvery = 5;
uint32_t gNextSampleT = 0;

struct __attribute__((packed)) TrackHdr {
  uint32_t magic;
  uint32_t start, timeS, distM, kcal, steps;
  uint16_t avg100, max100, n, every;
};
const uint32_t kMagic1 = 0x31574254;  // 'TBW1', up to 0.19: the samples as they are in memory
const uint32_t kMagic2 = 0x32574254;  // 'TBW2': packed (track.h)
const int kMaxTracks = kHistory;
bool gFs = false;
// Which workouts have a track (/w/<start>.bin): asking the file system costs 25 ms per file.
uint32_t gTracks[kMaxTracks];
int gNTracks = 0;

String trackPath(uint32_t start) { return "/w/" + String(start) + ".bin"; }

void listTracks() {
  gNTracks = 0;
  DIR* d = opendir("/littlefs/w");
  if (!d) return;
  while (struct dirent* e = readdir(d)) {
    uint32_t st = strtoul(e->d_name, nullptr, 10);
    if (st && gNTracks < kMaxTracks) gTracks[gNTracks++] = st;
  }
  closedir(d);
}

bool hasTrack(uint32_t start) {
  for (int i = 0; i < gNTracks; i++)
    if (gTracks[i] == start) return start != 0;
  return false;
}

bool removeTrack(uint32_t start) {
  for (int i = 0; i < gNTracks; i++)
    if (gTracks[i] == start) {
      gTracks[i] = gTracks[--gNTracks];
      return LittleFS.remove(trackPath(start));
    }
  return false;
}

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
  while (gNTracks && (gNTracks >= kMaxTracks || LittleFS.totalBytes() - LittleFS.usedBytes() < 16384)) {
    uint32_t oldest = gTracks[0];
    for (int i = 1; i < gNTracks; i++) oldest = min(oldest, gTracks[i]);
    removeTrack(oldest);
  }
}

void saveTrack(const Workout& w, uint32_t start) {
  if (!gFs || !start || !gNSamples) return;
  pruneTracks();
  File f = LittleFS.open(trackPath(start), "w");
  if (!f) { logf("STATS: could not save the workout track"); return; }
  TrackHdr h{kMagic2, start, w.timeS, w.distanceM, w.kcal, w.steps, (uint16_t)(w.avgKmh * 100), (uint16_t)(w.maxKmh * 100),
             (uint16_t)gNSamples, gEvery};
  bool ok = f.write((const uint8_t*)&h, sizeof(h)) == sizeof(h);
  bridge::TrackCodec codec(gEvery);
  uint8_t buf[256];
  size_t n = 0;
  for (int i = 0; i < gNSamples; i++) {
    n += codec.encode(gSamples[i], buf + n);
    if (n > sizeof(buf) - codec.kMaxBytes || i == gNSamples - 1) ok &= f.write(buf, n) == n, n = 0;
  }
  f.close();
  if (!hasTrack(start)) gTracks[gNTracks++] = start;
  if (!ok) logf("STATS: the workout track is not complete (flash full?)");
}

// Reads a stored track, both formats, sample by sample.
class TrackReader {
 public:
  TrackHdr h{};
  ~TrackReader() { if (fd_ >= 0) ::close(fd_); }
  bool open(uint32_t start) {
    if (!hasTrack(start) || (fd_ = ::open(("/littlefs" + trackPath(start)).c_str(), O_RDONLY)) < 0) return false;
    return ::read(fd_, &h, sizeof(h)) == sizeof(h) && (h.magic == kMagic1 || h.magic == kMagic2) && rewind();
  }
  bool rewind() {
    codec_ = bridge::TrackCodec(h.every);
    i_ = len_ = at_ = 0;
    return lseek(fd_, sizeof(h), SEEK_SET) == sizeof(h);
  }
  bool next(Sample& s) {
    if (i_ >= h.n) return false;
    i_++;
    if (h.magic == kMagic2) return codec_.decode(s, [this]() { return byte(); });
    uint8_t* p = (uint8_t*)&s;
    for (size_t k = 0; k < sizeof(s); k++) {
      int b = byte();
      if (b < 0) return false;
      p[k] = (uint8_t)b;
    }
    return true;
  }

 private:
  int byte() {
    if (at_ == len_) {
      len_ = ::read(fd_, buf_, sizeof(buf_));
      at_ = 0;
      if (len_ <= 0) return len_ = 0, -1;
    }
    return buf_[at_++];
  }
  int fd_ = -1;
  bridge::TrackCodec codec_{0};
  uint16_t i_ = 0;
  uint8_t buf_[256] = {};
  int len_ = 0, at_ = 0;
};

void save() {
  prefs.begin("stats", false);
  prefs.putDouble("dist", gTot.distanceM);
  prefs.putDouble("kcal", gTot.kcal);
  prefs.putUInt("time", gTot.timeS);
  prefs.putUInt("steps", gTot.steps);
  prefs.putUInt("wo", gTot.workouts);
  prefs.putBytes("last", &gLast, sizeof(gLast));
  // The running workout too: after a power cut or crash it still gets into the history (statsSetup).
  if (gActive && !treadmillSimulated()) {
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
  if (treadmillSimulated()) {  // not in the history, totals or uploads
    logf("STATS: simulated workout finished (%s): %u m, %u s (not kept)", why, (unsigned)gCur.distanceM, (unsigned)gCur.timeS);
  } else if (gCur.timeS >= 30 || gCur.distanceM >= 50) {
    gCur.avgKmh = gCur.timeS ? gCur.distanceM * 3.6f / gCur.timeS : 0;
    gCur.endedUptimeS = millis() / 1000;
    gCur.valid = true;
    gLast = gCur;
    addHistory(curRecord());
    saveTrack(gCur, gCurStart);
    stravaWorkoutFinished(gCurStart, gCur.timeS);
    logf("STATS: workout finished (%s): %u m, %u s, %u kcal, %u steps, avg %.1f km/h, max %.1f km/h", why,
         (unsigned)gCur.distanceM, (unsigned)gCur.timeS, (unsigned)gCur.kcal, (unsigned)gCur.steps, gCur.avgKmh, gCur.maxKmh);
  } else if (gTot.workouts) {
    gTot.workouts--;  // too short to count as a workout (time/distance stay counted)
  }
  free(gSamples);
  gSamples = nullptr;
  gNSamples = 0;
  gCurElevM = 0;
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
    listTracks();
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
// increases to the workout and the totals. Start = time and speed above 0; end = counters reset, 60 s still, 60 s
// without a connection, or a pause that became too long. Implausible jumps are ignored (delta()).
void statsLoop() {
  static uint32_t lastSample = 0;
  uint32_t now = millis();
  if (now - lastSample < 1000) return;
  const uint32_t tick = now - lastSample;
  lastSample = now;
  if (!gMaintDate && statsClockValid()) {
    gMaintDate = (uint32_t)::time(nullptr);
    saveMaint();
  }

  if (controlPauseEnded()) finishWorkout("stopped during a pause");  // the next start is a new one, however soon

  // A short loss of the connection while the belt runs does not end the workout: the treadmill counts on, and what it
  // did meanwhile is added when it is back. A belt that stood still already is finished at once.
  static uint32_t lostSince = 0, lastGood = 0;
  if (!treadmillConnected()) {
    if (!gActive) return;
    if (!lostSince) {
      lostSince = now;
      save();  // the power may go too
    }
    if (gLastKmh <= 0 || now - lostSince > 60000) finishWorkout("connection lost");
    return;
  }
  lostSince = 0;
  // Same sources as the rest of the bridge: FTMS first, FitShow as fallback.
  ftms::TreadmillData t;
  fitshow::Status s;
  uint32_t ageT = 0, ageS = 0;
  bool haveT = treadmillLastFtms(t, ageT) && ageT < 3000;
  bool haveS = treadmillLastStatus(s, ageS) && ageS < 3000;
  if (haveS && s.state == 3 && !s.hasMetrics) haveS = false;  // "running" without values: not counters at 0
  // Connected but silent: some treadmills only send data while the belt runs. After 60 s the workout is over.
  static uint32_t silentSince = 0;
  if (!haveT && !haveS) {
    if (!gActive || controlInPause()) silentSince = 0;
    else if (!silentSince) silentSince = now;
    else if (now - silentSince > 60000) { silentSince = 0; finishWorkout("no more data from the treadmill"); }
    return;
  }
  silentSince = 0;
  const uint32_t gapS = lastGood && gActive ? (now - lastGood) / 1000 : 0;  // seconds without data before this one
  lastGood = now;
  uint32_t dist = haveT && t.hasDistance ? t.distanceM : (haveS ? s.distanceRaw : 0);
  uint32_t time = haveT && t.hasElapsed ? t.elapsedS : (haveS ? s.seconds : 0);
  uint32_t kcal = haveT && t.hasEnergy ? t.kcalTotal : (haveS ? s.kcal : 0);
  uint32_t steps = haveS ? s.steps : 0;
  float speed = haveT && t.hasSpeed ? t.speedKmh : (haveS ? s.speedKmh() : 0);
  float incPct = cfg.fixedIncline() ? cfg.fixedInclinePct()
                 : haveT && t.hasIncline ? t.inclinePct
                 : haveS && s.hasMetrics ? (float)s.incline : 0.0f;
  gLastKmh = speed;
  // Counted here when the treadmill does not send it (FTMS leaves both to the maker): time and distance of the belt.
  static float ownS = 0, ownM = 0;
  if (!gActive && speed <= 0) ownS = ownM = 0;
  if (speed > 0) {
    const float s1 = min<uint32_t>(tick, 5000) / 1000.0f;
    ownS += s1;
    ownM += speed / 3.6f * s1;
  }
  if (!haveS && !t.hasElapsed) time = (uint32_t)ownS;
  if (!haveS && !t.hasDistance) dist = (uint32_t)ownM;

  if (!gActive) {
    if (time > 0 && speed > 0) {  // a workout is running
      gActive = true;
      gCur = Workout{};
      gCurStart = statsClockValid() ? (uint32_t)::time(nullptr) : 0;
      gNSamples = 0;
      gEvery = 5;
      gNextSampleT = 0;
      const bool count = !treadmillSimulated();
      if (count) gTot.workouts++;
      gPrevDist = dist; gPrevTime = time; gPrevKcal = kcal; gPrevSteps = steps;  // start counting from here
      gCurElevM = 0;
      if (time <= 15) {  // we saw it start: count the first seconds too
        gCur.distanceM = dist; gCur.timeS = time; gCur.kcal = kcal; gCur.steps = steps;
        if (incPct > 0) gCurElevM = dist * (incPct / 100.0f);
        if (count) gTot.distanceM += dist, gTot.timeS += time, gTot.kcal += kcal, gTot.steps += steps;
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

  // after a gap in the data: as much more as fits in it (30 km/h)
  uint32_t dD = delta(dist, gPrevDist, 100 + gapS * 9), dT = delta(time, gPrevTime, 120), dK = delta(kcal, gPrevKcal, 20 + gapS),
           dS = delta(steps, gPrevSteps, 50 + gapS * 5);
  gPrevDist = dist; gPrevTime = time; gPrevKcal = kcal; gPrevSteps = steps;
  if (dD | dT | dK | dS) {
    if (!treadmillSimulated()) gTot.distanceM += dD, gTot.timeS += dT, gTot.kcal += dK, gTot.steps += dS;
    gCur.distanceM += dD; gCur.timeS += dT; gCur.kcal += dK; gCur.steps += dS;
    if (dD && incPct > 0) gCurElevM += dD * (incPct / 100.0f);
    gDirty = true;
  }
  if (speed > gCur.maxKmh) gCur.maxKmh = speed;
  if (gCur.timeS >= gNextSampleT) {
    uint8_t hr = 0;
    if (!hrBpm(hr)) hr = haveT && t.hasHeartRate ? t.heartRate : (haveS && s.hasMetrics ? s.heartRate : 0);
    int inc = (int)lroundf(incPct);
    addSample(gCur.timeS, gCur.distanceM, speed, hr, inc);
  }
  if (gDirty && now - gLastSave > 60000) save();  // at most once a minute during a workout (flash wear)
}

const Totals& statsTotals() { return gTot; }
const Workout& statsLastWorkout() { return gLast; }
const Workout* statsCurrentWorkout() { return gActive ? &gCur : nullptr; }
float statsCurrentElevationM() { return gActive ? gCurElevM : 0.0f; }
bool statsWorkoutActive() { return gActive; }

void statsReset() {
  gTot = Totals{};
  gLast = Workout{};
  gCurElevM = 0;
  gHistCount = 0;
  save();
  saveHistory();
  while (gNTracks) removeTrack(gTracks[0]);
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

void statsJson(String& j) {
  put(j, "{\"total_km\":%,\"total_kcal\":%,\"total_time_s\":%,\"total_steps\":%,\"workouts\":%,\"active\":%",
      {{gTot.distanceM / 1000.0, 3}, {gTot.kcal, 0}, gTot.timeS, gTot.steps, gTot.workouts, gActive});
  if (gActive) {
    put(j, ",\"current\":{\"km\":%,\"time_s\":%,\"kcal\":%,\"steps\":%,\"max_kmh\":%",
        {{gCur.distanceM / 1000.0, 3}, gCur.timeS, gCur.kcal, gCur.steps, {gCur.maxKmh, 1}});
    if (gCurElevM >= 0.1f) put(j, ",\"elev_m\":%", {{gCurElevM, 1}});
    put(j, "}");
  }
  if (gLast.valid) {
    put(j, ",\"last\":{\"km\":%,\"time_s\":%,\"kcal\":%,\"steps\":%,\"avg_kmh\":%,\"max_kmh\":%",
        {{gLast.distanceM / 1000.0, 3}, gLast.timeS, gLast.kcal, gLast.steps, {gLast.avgKmh, 1}, {gLast.maxKmh, 1}});
    if (gLast.endedUptimeS) put(j, ",\"ended_s_ago\":%", {millis() / 1000 - gLast.endedUptimeS});
    put(j, "}");
  }
  put(j, "}");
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

void statsHistoryJson(TextSink& out) {
  out.put("[");
  for (int i = 0; i < gHistCount; i++) {
    const Record& r = gHist[i];
    out.put("%{\"id\":%,\"tcx\":%,\"start\":\"%\",\"time_s\":%,\"km\":%,\"kcal\":%,\"steps\":%,\"avg_kmh\":%,\"max_kmh\":%%}",
            {i ? "," : "", r.start, hasTrack(r.start), statsIsoTime(r.start), r.timeS, {r.distanceM / 1000.0, 3}, r.kcal, r.steps,
             {r.avg100 / 100.0, 2}, {r.max100 / 100.0, 1}, stravaHistoryField(r.start)});
  }
  out.put("]");
}

void statsHistoryCsv(TextSink& out) {
  out.put("start,duration_s,distance_km,kcal,steps,avg_kmh,max_kmh\n");
  for (int i = 0; i < gHistCount; i++) {
    const Record& r = gHist[i];
    out.put("%,%,%,%,%,%,%\n", {statsIsoTime(r.start), r.timeS, {r.distanceM / 1000.0, 3}, r.kcal, r.steps, {r.avg100 / 100.0, 2},
                                {r.max100 / 100.0, 1}});
  }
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

void statsMaintJson(String& j) {
  put(j, "{\"enabled\":%,\"due\":%,\"km_since\":%", {statsMaintEnabled(), statsMaintDue(), {(gTot.distanceM - gMaintM) / 1000.0, 1}});
  if (cfg.maintKm > 0) put(j, ",\"km_left\":%", {{statsMaintKmLeft(), 1}});
  int d = statsMaintDaysLeft();
  if (d != INT32_MIN) put(j, ",\"days_left\":%", {d});
  if (gMaintDate) put(j, ",\"last\":\"%\"", {statsIsoTime(gMaintDate)});
  put(j, "}");
}

// ---------- TCX / FIT export ----------

namespace {

// A stored track for an export: the summary first, then the points.
class TrackExport {
 public:
  bridge::TcxLap lap;
  uint16_t n = 0;  // points
  bool open(uint32_t start) {
    if (!rd_.open(start)) return false;
    const TrackHdr& h = rd_.h;
    uint32_t hrSum = 0, hrN = 0;
    // Distance per point: from the belt speed, scaled so the total matches the treadmill's counter. The counter itself
    // moves in 10 m steps on many treadmills, which Strava turns into a wobbling pace (30 m, 30 m, 40 m per 10 s).
    double integ = 0, integAsc = 0, cntAsc = 0;
    uint32_t counter = 0, prevCnt = 0;
    int8_t lastInc = 0;
    bool anyClimb = false, first = true;
    Sample sm;
    for (; rd_.next(sm); n++) {
      if (sm.hr) hrSum += sm.hr, hrN++, lap.maxHr = max<uint8_t>(lap.maxHr, sm.hr);
      double d = run(sm);
      integ += d;
      if (sm.incline > 0) {
        anyClimb = true;
        if (!first) {
          integAsc += d * (sm.incline / 100.0);
          if (sm.distM > prevCnt) cntAsc += (sm.distM - prevCnt) * (sm.incline / 100.0);
        }
      }
      first = false;
      prevCnt = sm.distM;
      lastInc = sm.incline;
      counter = sm.distM;
    }
    started_ = false;
    // the counter after the last sample is in h.distM; distance up to the last sample from the counter itself
    scale_ = integ > 50 ? counter / integ : 0;
    if (scale_ <= 0.7 || scale_ >= 1.4) scale_ = 0;  // odd data: the counter as it is
    double tailAsc = (lastInc > 0 && h.distM > counter) ? (h.distM - counter) * (lastInc / 100.0) : 0;
    double asc = (scale_ > 0 ? integAsc * scale_ : cntAsc) + tailAsc;
    lap.ascentM = asc >= 0.5 ? (uint16_t)min<double>(65535.0, asc + 0.5) : 0;
    hasAlt_ = anyClimb;
    alt_ = 0;
    prevDist_ = 0;
    altStarted_ = false;
    if (hrN) lap.avgHr = (uint8_t)((hrSum + hrN / 2) / hrN);
    lap.start = h.start;
    lap.timeS = h.timeS;
    lap.distM = h.distM;
    lap.maxSpeed100 = h.max100;
    lap.kcal = h.kcal;
    lap.steps = h.steps;
    return rd_.rewind();
  }
  bool next(bridge::TcxPoint& p, int8_t& incline) {
    Sample sm;
    if (!rd_.next(sm)) return false;
    dist_ += run(sm);
    double curDist = scale_ > 0 ? dist_ * scale_ : (double)sm.distM;
    if (altStarted_ && sm.incline > 0 && curDist > prevDist_) alt_ += (curDist - prevDist_) * (sm.incline / 100.0);
    altStarted_ = true;
    prevDist_ = curDist;
    p.t = sm.t;
    p.distM = curDist;
    p.altM = alt_;
    p.hasAlt = hasAlt_;
    p.speed100 = sm.speed100;
    p.hr = sm.hr;
    incline = sm.incline;
    return true;
  }

 private:
  // metres since the sample before this one, from the speed
  double run(const Sample& sm) {
    double d = started_ && sm.t >= prevT_ ? (prevSp_ + sm.speed100) / 2.0 / 360.0 * (sm.t - prevT_) : 0;
    started_ = true;
    prevT_ = sm.t;
    prevSp_ = sm.speed100;
    return d;
  }
  TrackReader rd_;
  double scale_ = 0, dist_ = 0, alt_ = 0, prevDist_ = 0;
  uint16_t prevT_ = 0, prevSp_ = 0;
  bool started_ = false, altStarted_ = false, hasAlt_ = false;
};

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

bool statsTcx(uint32_t start, TextSink& out) {
  TrackExport t;
  if (!t.open(start)) return false;
  std::string s = bridge::tcxHead(t.lap);
  out.write(s.data(), s.size());
  bridge::TcxPoint p;
  int8_t incline;
  char b[bridge::kTcxPointMax];
  while (t.next(p, incline)) out.write(b, bridge::tcxPoint(t.lap, p, b));
  s = bridge::tcxTail(t.lap);
  out.write(s.data(), s.size());
  return true;
}

bool statsFit(uint32_t start, const std::function<void(const uint8_t*, size_t)>& out) {
  TrackExport t;
  if (!t.open(start)) return false;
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
  bool walk = t.lap.timeS && t.lap.distM * 3.6 / t.lap.timeS < 7.0;  // same rule as the uploads
  bridge::FitWriter w(sink, t.lap, walk, t.n, tzOffset(t.lap.start));
  bridge::TcxPoint p;
  int8_t incline;
  while (t.next(p, incline)) w.point(p, incline);
  w.finish();
  if (nb) out(buf, nb);
  return true;
}

bool statsFitSize(uint32_t start, size_t& size) {
  TrackExport t;
  if (!t.open(start)) return false;
  size = bridge::FitWriter::fileSize(t.n);
  return true;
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
  TrackExport t;  // heart rate (and the rest, if the history no longer has it) from the stored track
  if (t.open(start)) {
    if (!found) lap = t.lap;
    lap.avgHr = t.lap.avgHr;
    lap.maxHr = t.lap.maxHr;
    lap.ascentM = t.lap.ascentM;
    found = true;
  }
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
void statsTrackJson(TextSink& out) {
  out.put("{\"active\":%,\"s\":[", {gActive});
  for (int i = 0; gActive && gSamples && i < gNSamples; i++) {
    const Sample& s = gSamples[i];
    out.put("%[%,%,%,%]", {i ? "," : "", gCur.timeS > s.t ? gCur.timeS - s.t : 0, {s.speed100 / 100.0, 1}, s.incline, s.hr});
  }
  out.put("]}");
}

bool statsWorkoutJson(uint32_t start, TextSink& out) {
  const Record* r = nullptr;
  for (int i = 0; i < gHistCount; i++)
    if (gHist[i].start == start) r = &gHist[i];
  TrackReader rd;
  bool track = rd.open(start);
  if (!r && !track) return false;
  const TrackHdr& h = rd.h;
  out.put("{\"start\":\"%\",\"time_s\":%,\"dist_m\":%,\"kcal\":%,\"steps\":%,\"avg_kmh\":%,\"max_kmh\":%,\"s\":[",
          {statsIsoTime(start), r ? r->timeS : h.timeS, r ? r->distanceM : h.distM, r ? r->kcal : h.kcal, r ? r->steps : h.steps,
           {(r ? r->avg100 : h.avg100) / 100.0f, 2}, {(r ? r->max100 : h.max100) / 100.0f, 1}});
  Sample sm;
  for (int i = 0; track && rd.next(sm); i++)
    out.put("%[%,%,%,%,%]", {i ? "," : "", sm.t, {sm.speed100 / 100.0, 2}, sm.incline, sm.hr, sm.distM});
  out.put("]}");
  return true;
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
  bool file = removeTrack(start);
  if (found || file) {
    stravaForget(start);
    logf("STATS: workout of %s deleted from the history", statsIsoTime(start).c_str());
  }
  return found || file;
}

// ---------- backup ----------

void statsBackupJson(String& j) {
  put(j, "{\"dist_m\":%,\"total_kcal\":%,\"total_time_s\":%,\"total_steps\":%,\"total_workouts\":%,\"maint_m\":%,\"maint_date\":%}",
      {{gTot.distanceM, 0}, {gTot.kcal, 0}, gTot.timeS, gTot.steps, gTot.workouts, {gMaintM, 0}, gMaintDate});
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
