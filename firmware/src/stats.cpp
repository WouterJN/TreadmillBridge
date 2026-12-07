#include "stats.h"

#include <Preferences.h>
#include <time.h>

#include "fitshow.h"
#include "ftms.h"
#include "log.h"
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

void save() {
  prefs.begin("stats", false);
  prefs.putDouble("dist", gTot.distanceM);
  prefs.putDouble("kcal", gTot.kcal);
  prefs.putUInt("time", gTot.timeS);
  prefs.putUInt("steps", gTot.steps);
  prefs.putUInt("wo", gTot.workouts);
  prefs.putBytes("last", &gLast, sizeof(gLast));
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

void finishWorkout(const char* why) {
  if (!gActive) return;
  gActive = false;
  gHavePrev = false;
  if (gCur.timeS >= 30 || gCur.distanceM >= 50) {
    gCur.avgKmh = gCur.timeS ? gCur.distanceM * 3.6f / gCur.timeS : 0;
    gCur.endedUptimeS = millis() / 1000;
    gCur.valid = true;
    gLast = gCur;
    memmove(gHist + 1, gHist, sizeof(Record) * (kHistory - 1));
    gHist[0] = Record{gCurStart, gCur.timeS, gCur.distanceM, gCur.steps, (uint16_t)min<uint32_t>(gCur.kcal, 65535),
                      (uint16_t)(gCur.avgKmh * 100), (uint16_t)(gCur.maxKmh * 100)};
    if (gHistCount < kHistory) gHistCount++;
    saveHistory();
    logf("STATS: workout finished (%s): %u m, %u s, %u kcal, %u steps, avg %.1f km/h, max %.1f km/h", why,
         (unsigned)gCur.distanceM, (unsigned)gCur.timeS, (unsigned)gCur.kcal, (unsigned)gCur.steps, gCur.avgKmh, gCur.maxKmh);
  } else {
    gTot.workouts--;  // too short to count as a workout (time/distance stay counted)
  }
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
  prefs.end();
  gLast.endedUptimeS = 0;  // uptime of an earlier boot means nothing now
  logf("STATS: %.2f km, %u workouts, %.0f kcal, %u h %u min in total", gTot.distanceM / 1000, (unsigned)gTot.workouts,
       gTot.kcal, (unsigned)(gTot.timeS / 3600), (unsigned)(gTot.timeS % 3600 / 60));
}

void statsLoop() {
  static uint32_t lastSample = 0;
  uint32_t now = millis();
  if (now - lastSample < 1000) return;
  lastSample = now;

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

  // counters went back (to 0): the treadmill ended the workout
  if (time < gPrevTime || dist < gPrevDist) { finishWorkout("treadmill reset its counters"); return; }
  // belt stopped and nothing moves for 60 s: ended (some treadmills keep the counters until the next start)
  if (speed <= 0) {
    if (!gZeroSince) gZeroSince = now;
    if (now - gZeroSince > 60000) { finishWorkout("belt stopped"); return; }
  } else {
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
  logf("STATS: all totals reset");
}

void statsSet(double distanceKm, double kcal, uint32_t hours) {
  gTot.distanceM = distanceKm * 1000.0;
  gTot.kcal = kcal;
  gTot.timeS = hours * 3600;
  save();
  logf("STATS: totals set to %.1f km, %.0f kcal, %u h", distanceKm, kcal, (unsigned)hours);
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
    j += "{\"start\":\"" + statsIsoTime(r.start) + "\",\"time_s\":" + String(r.timeS) + ",\"km\":" +
         String(r.distanceM / 1000.0, 3) + ",\"kcal\":" + String(r.kcal) + ",\"steps\":" + String(r.steps) +
         ",\"avg_kmh\":" + String(r.avg100 / 100.0, 2) + ",\"max_kmh\":" + String(r.max100 / 100.0, 1) + "}";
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
