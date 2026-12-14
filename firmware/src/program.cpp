#include "program.h"

#include <LittleFS.h>
#include <Preferences.h>
#include <WebServer.h>

#include "control.h"
#include "fit_workout.h"
#include "fitshow.h"
#include "hr.h"
#include "log.h"
#include "stats.h"
#include "settings.h"
#include "treadmill.h"
#include "workout.h"

namespace {

constexpr const char* kDir = "/p";
constexpr size_t kMaxFile = 16384;
constexpr int kMaxPrograms = 24;

workout::Program gProg;
workout::Runner gRun;
String gId;               // file id of the running program ("" = heart-rate mode)
bool gActive = false;
bool gStarted = false;    // the belt has run since the program started
uint32_t gStartAt = 0, gLastTick = 0, gLastSend = 0;
float gSentSpeed = -1;
int gSentIncline = -1000;
size_t gSentIdx = SIZE_MAX;
String gLast = "";        // how the last program ended
bool gInclProg = false;   // a step has set the incline (before that the incline is the treadmill's own: not scaled)
// "Your changes hold" (setting prog_manual): speed / incline of your own, kept until the next step.
bool gHoldS = false, gHoldI = false;
float gHoldSpeed = 0;
int gHoldIncline = 0;
float gSeenSpd = -1;
int gSeenInc = -1000;
uint32_t gSpdSince = 0, gIncSince = 0;
// The belt reached the value last sent (only then can a later difference be a change of yours, not a slow motor
// or a treadmill that cannot go there).
bool gSpdReached = false, gIncReached = false;

float sentSpeedClamped() { return gSentSpeed > controlMaxSpeed() ? controlMaxSpeed() : gSentSpeed; }
int sentInclineClamped() {
  int v = gSentIncline < 0 ? 0 : gSentIncline;
  return v > controlMaxIncline() ? controlMaxIncline() : v;
}
void holdSpeed(float v, const char* how) {
  if (gHoldS && fabsf(v - gHoldSpeed) < 0.05f) return;
  gHoldS = true;
  gHoldSpeed = v;
  gSentSpeed = v;
  gSpdReached = false;
  logf("PROGRAM: your speed %.1f km/h holds until the next step (%s)", v, how);
}
// What the program asks now: its own target, scaled incline, or your held value.
float effSpeed() { return gHoldS ? gHoldSpeed : gRun.speed(); }
int effIncline() {
  if (gHoldI) return gHoldIncline;
  if (gInclProg && cfg.inclineScale != 100) return (int)lroundf(gRun.incline() * cfg.inclineScale / 100.0f);
  return (int)gRun.incline();
}

void holdIncline(int v, const char* how) {
  if (gHoldI && v == gHoldIncline) return;
  gHoldI = true;
  gHoldIncline = v;
  gSentIncline = v;
  gIncReached = false;
  logf("PROGRAM: your incline %d %% holds until the next step (%s)", v, how);
}

// Examples written the first time, so the list is never empty.
const char* const kExamples[][2] = {
    {"intervals", "name: Intervals 6 x 1 min\n# warm up, 6 fast minutes, cool down\n5:00 5\nrepeat 6\n 1:00 9\n 2:00 5.5\nend\n5:00 4.5\n"},
    {"hill-walk", "name: Hill walk\n5:00 4.5 0\n5:00 5 2-6\n10:00 5 6\n5:00 5 6-0\n5:00 4.5 0\n"},
    {"heart-rate-130", "name: Heart rate 130\n# the speed follows the heart rate (strap or treadmill sensor)\n3:00 4.5\n30:00 hr 130 max 7\n3:00 4.5\n"},
};
// Added in example set 2 (also on bridges that already have programs, once; deleted ones do not come back).
// The bridge's speed and incline limits apply: steps above them run at the limit.
const char* const kExamples2[][2] = {
    {"beginner-run-walk", "name: Beginner run/walk\n# easy running and walking in turns, for the first weeks of running\n"
                          "5:00 5\nrepeat 8\n 1:00 8\n 1:30 5.5\nend\n5:00 4.5\n"},
    {"fat-burn-walk", "name: Fat-burn walk\n# 40 minutes brisk walking with changing incline\n5:00 4.5 0\n"
                      "repeat 3\n 5:00 5.5 4\n 5:00 5.5 8\nend\n5:00 4.5 0\n"},
    {"incline-walk-12", "name: Incline walk 12 %\n# steady steep walk, gentle on the joints (needs 12 % incline)\n"
                        "3:00 4 0-12\n24:00 4.8 12\n3:00 4 12-0\n"},
    {"hill-intervals", "name: Hill intervals\n# 6 climbs of 2 minutes\n5:00 5 1\nrepeat 6\n 2:00 5.5 8\n 2:00 5 1\nend\n"
                       "5:00 4.5 0\n"},
    {"pyramid", "name: Pyramid intervals\n# 1-2-3-2-1 minutes fast, with easy minutes between\n5:00 5.5\n1:00 9\n1:00 5.5\n"
                "2:00 9\n2:00 5.5\n3:00 9\n2:00 5.5\n2:00 9\n1:00 5.5\n1:00 9\n5:00 4.5\n"},
    {"progression-run", "name: Progression run\n# start easy, end fast\n5:00 6 1\n20:00 7-10 1\n5:00 5.5 0\n"},
    {"tempo-5k", "name: 5 km tempo run\n1km 7 1\n3km 10 1\n1km 6.5 0\n"},
    {"steady-10k", "name: 10 km steady\n500m 6 1\n9km 9 1\n500m 5.5 0\n"},
    {"zone-2", "name: Zone 2 heart rate\n# easy endurance: the speed keeps the heart rate around 125\n5:00 4.5\n"
               "35:00 hr 125 max 8\n5:00 4.5\n"},
};
constexpr uint8_t kExampleSet = 2;

String path(const String& id) { return String(kDir) + "/" + id + ".txt"; }

String slug(const String& name) {
  String s;
  for (char c : name) {
    char l = (char)tolower((unsigned char)c);
    if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9')) s += l;
    else if (s.length() && s[s.length() - 1] != '-') s += '-';
    if (s.length() >= 24) break;
  }
  while (s.length() && s[s.length() - 1] == '-') s.remove(s.length() - 1);
  return s.length() ? s : String("program");
}

bool validId(const String& id) {
  if (!id.length() || id.length() > 24) return false;
  for (char c : id)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  return true;
}

String readFile(const String& id) {
  File f = LittleFS.open(path(id), "r");
  if (!f) return "";
  String s = f.readString();
  f.close();
  return s;
}

bool load(const String& id, workout::Program& p, String& err) {
  String t = readFile(id);
  if (!t.length()) { err = "program not found"; return false; }
  std::string e;
  if (!workout::parse(std::string(t.c_str(), t.length()), cfg.thresholdKmh, p, e)) { err = e.c_str(); return false; }
  if (p.name.empty()) p.name = id.c_str();
  return true;
}

String esc(const String& s) {
  String o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c >= 0x20) o += c;
  }
  return o;
}

String fmtTime(uint32_t s) {
  char b[16];
  if (s >= 3600) snprintf(b, sizeof(b), "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
  else snprintf(b, sizeof(b), "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
  return b;
}

String summary(const String& id, const workout::Program& p) {
  return "{\"id\":\"" + id + "\",\"name\":\"" + esc(p.name.c_str()) + "\",\"steps\":" + String(p.steps.size()) +
         ",\"total_s\":" + String(p.totalS) + ",\"total_m\":" + String(p.totalM) + "}";
}

String num(float v, int dec) { return v == workout::kKeep ? String("null") : String(v, dec); }

// Every step, for the charts on the web page: [seconds, metres, speed from, to, incline from, to, hr, hr max].
String stepsJson(const workout::Program& p) {
  String j;
  j.reserve(p.steps.size() * 40 + 96);
  j = "{\"name\":\"" + esc(p.name.c_str()) + "\",\"total_s\":" + String(p.totalS) + ",\"total_m\":" + String(p.totalM) +
      ",\"steps\":[";
  for (size_t i = 0; i < p.steps.size(); i++) {
    const workout::Step& t = p.steps[i];
    if (i) j += ',';
    j += '[';
    j += String(t.durS) + ',' + String(t.distM) + ',' + num(t.speed0, 1) + ',' + num(t.speed1, 1) + ',' + num(t.incl0, 1) +
         ',' + num(t.incl1, 1) + ',' + String(t.hr) + ',' + String(t.hrMax, 1) + ']';
  }
  return j + "]}";
}

void finish(const String& why) {
  gActive = false;
  gLast = why;
  logf("PROGRAM: %s", why.c_str());
}

int freshHr() {
  uint8_t bpm = 0;
  if (hrBpm(bpm) && bpm) return bpm;
  fitshow::Status s;
  uint32_t age;
  if (treadmillLastStatus(s, age) && age < 3000 && s.hasMetrics && s.heartRate) return s.heartRate;
  ftms::TreadmillData t;
  if (treadmillLastFtms(t, age) && age < 3000 && t.hasHeartRate && t.heartRate) return t.heartRate;
  return 0;
}

bool start(String& err) {
  gRun.begin(&gProg, cfg.startSpeed, 0);
  float sp = gRun.speed() > 0 ? gRun.speed() : cfg.startSpeed;
  if (!controlStart("", sp, err)) return false;
  gActive = true;
  gStarted = false;
  gStartAt = gLastTick = millis();
  gLastSend = 0;
  gSentSpeed = -1;
  gSentIncline = -1000;
  gSentIdx = SIZE_MAX;
  gLast = "";
  gInclProg = false;
  gHoldS = gHoldI = false;
  gSpdReached = gIncReached = false;
  gSeenSpd = -1;
  gSeenInc = -1000;
  logf("PROGRAM: '%s' started (%u steps)", gProg.name.c_str(), (unsigned)gProg.steps.size());
  return true;
}

void writeExample(const char* id, const char* text) {
  if (LittleFS.exists(path(id))) return;
  File f = LittleFS.open(path(id), "w");
  if (f) {
    f.print(text);
    f.close();
  }
}

int programCount() {
  int n = 0;
  File dir = LittleFS.open(kDir);
  if (!dir) return 0;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) n += String(f.name()).endsWith(".txt"), f.close();
  dir.close();
  return n;
}

void writeExamples() {
  Preferences p;
  p.begin("prog", false);
  uint8_t have = p.getUChar("exv", 0);
  if (!LittleFS.exists(kDir)) {  // first start: everything
    LittleFS.mkdir(kDir);
    for (auto& e : kExamples) writeExample(e[0], e[1]);
    have = 1;
  } else if (!have) {
    have = 1;  // a bridge from before the example sets: set 1 was written then
  }
  if (have < 2) {
    int n = programCount(), added = 0;
    for (auto& e : kExamples2)
      if (n + added < kMaxPrograms && !LittleFS.exists(path(e[0]))) writeExample(e[0], e[1]), added++;
    if (added) logf("PROGRAM: %d example programs added", added);
  }
  if (have != kExampleSet) p.putUChar("exv", kExampleSet);
  p.end();
}

}  // namespace

void programSetup() { writeExamples(); }

bool programActive() { return gActive; }

void programLoop() {
  if (!gActive) return;
  uint32_t now = millis();
  static uint32_t last = 0;
  if (now - last < 250) return;
  last = now;
  String phase = controlPhase();
  if (phase == "running") {
    uint32_t dt = now - gLastTick;
    gLastTick = now;
    float spd = 0;
    int inc = 0;
    bool reported = controlReported(spd, inc);
    if (gStarted) gRun.tick(dt, spd, freshHr(), controlMaxSpeed());
    gStarted = true;
    if (gRun.done()) {
      controlStop(false, "program finished");
      return finish("finished: " + String(gProg.name.c_str()));
    }
    bool stepChanged = gRun.index() != gSentIdx;
    if (stepChanged) {  // a hold lasts until a step that sets that value again ("-" or no incline keeps it)
      const workout::Step& st = gProg.steps[gRun.index()];
      if (st.speed0 != workout::kKeep || st.hr) gHoldS = false;
      if (st.incl0 != workout::kKeep) gHoldI = false;
    }
    if (gProg.steps[gRun.index()].incl0 != workout::kKeep) gInclProg = true;
    float ts = gRun.speed();
    int ti = gHoldI ? gHoldIncline : effIncline();
    // A change at the console (or by an app): the belt settles at another speed / incline than the program set.
    if (cfg.progManual && reported && !stepChanged && gSentIdx != SIZE_MAX) {
      if (fabsf(spd - gSeenSpd) > 0.05f) gSpdSince = now;
      if (inc != gSeenInc) gIncSince = now;
      gSeenSpd = spd;
      gSeenInc = inc;
      if (fabsf(spd - sentSpeedClamped()) < 0.15f) gSpdReached = true;
      if (inc == sentInclineClamped()) gIncReached = true;
      if (!gHoldS && gSpdReached && spd > 0 && now - gLastSend > 4000 && now - gSpdSince > 3000 && fabsf(spd - sentSpeedClamped()) >= 0.25f)
        holdSpeed(spd, "changed on the treadmill");
      if (!gHoldI && gIncReached && now - gLastSend > 4000 && now - gIncSince > 4000 && inc != sentInclineClamped())
        holdIncline(inc, "changed on the treadmill");
    }
    if (gHoldS) ts = gHoldSpeed;
    if (gHoldI) ti = gHoldIncline;
    bool differs = fabsf(ts - gSentSpeed) > 0.04f || ti != gSentIncline;
    // Step changes at once; ramps and heart-rate changes at most every 2 s.
    if (ts > 0 && differs && (stepChanged || now - gLastSend > 2000)) {
      String err;
      if (controlSetTarget(ts, ti, err, true)) {
        if (fabsf(ts - gSentSpeed) > 0.04f) gSpdReached = false;
        if (ti != gSentIncline) gIncReached = false;
        gSentSpeed = ts;
        gSentIncline = ti;
        gLastSend = now;
      } else {
        logf("PROGRAM: target refused: %s", err.c_str());
      }
    }
    if (stepChanged) gSentIdx = gRun.index();
    return;
  }
  gLastTick = now;  // the clock stands still while starting, paused or stopping
  if (phase == "idle") {
    if (gStarted) return finish("stopped at step " + String(gRun.index() + 1) + " of " + String(gProg.steps.size()));
    if (now - gStartAt > 3000) return finish("the belt did not start");
  }
}

void programUserTarget(float speedKmh, int incline, bool speedChanged, bool inclineChanged) {
  if (!gActive || !cfg.progManual || gSentIdx == SIZE_MAX || strcmp(controlPhase(), "running") != 0) return;
  if (speedChanged && fabsf(speedKmh - sentSpeedClamped()) > 0.04f) holdSpeed(speedKmh, "set by you");
  if (inclineChanged && incline != sentInclineClamped()) holdIncline(incline, "set by you");
}

String programStateText() {
  if (!gActive) return "";
  String s = String(gProg.name.c_str()) + " " + String(gRun.index() + 1) + "/" + String(gProg.steps.size());
  s += " · " + String(effSpeed(), 1) + " km/h";
  if (gRun.hrMode()) s += " · hr " + String(gProg.steps[gRun.index()].hr);
  if (gRun.stepLeftS()) s += " · " + fmtTime(gRun.stepLeftS()) + " left";
  else if (gRun.stepLeftM()) s += " · " + String(gRun.stepLeftM()) + " m left";
  return s;
}

String programJson() {
  String j = "{\"active\":" + String(gActive ? "true" : "false") + ",\"last\":\"" + esc(gLast) + "\"";
  if (gActive) {
    size_t i = gRun.index();
    j += ",\"id\":\"" + gId + "\",\"name\":\"" + esc(gProg.name.c_str()) + "\",\"step\":" + String(i + 1) +
         ",\"steps\":" + String(gProg.steps.size()) + ",\"left_s\":" + String(gRun.stepLeftS()) +
         ",\"left_m\":" + String(gRun.stepLeftM()) + ",\"elapsed_s\":" + String(gRun.elapsedS()) +
         ",\"total_s\":" + String(gProg.totalS) + ",\"total_m\":" + String(gProg.totalM) +
         ",\"distance_m\":" + String((uint32_t)gRun.distanceM()) + ",\"target_kmh\":" + String(effSpeed(), 1) +
         ",\"target_incline\":" + String(effIncline()) + ",\"incline_scale\":" + String(cfg.inclineScale) +
         ",\"hold\":\"" + String(gHoldS && gHoldI ? "both" : gHoldS ? "speed" : gHoldI ? "incline" : "") + "\"";
    if (i < gProg.steps.size() && gProg.steps[i].hr) j += ",\"hr_target\":" + String(gProg.steps[i].hr);
    if (i + 1 < gProg.steps.size()) {
      const workout::Step& n = gProg.steps[i + 1];
      j += ",\"next\":{\"dur_s\":" + String(n.durS) + ",\"dist_m\":" + String(n.distM) +
           ",\"kmh\":" + (n.speed0 == workout::kKeep ? String("null") : String(n.speed0, 1)) +
           ",\"incline\":" + (n.incl0 == workout::kKeep ? String("null") : String(n.incl0, 0)) +
           ",\"hr\":" + String(n.hr) + "}";
    }
  }
  return j + "}";
}

namespace {
WebServer* gSrv = nullptr;
bool (*gAuth)() = nullptr;
void send(int code, const String& body) { gSrv->send(code, "application/json", body); }
void err(int code, const String& e) { send(code, "{\"ok\":false,\"error\":\"" + esc(e) + "\"}"); }
bool auth() { return gAuth(); }
}  // namespace

void programRegisterApi(WebServer& srv, bool (*authFn)()) {
  gSrv = &srv;
  gAuth = authFn;
  WebServer& server = srv;

  server.on("/api/programs", HTTP_GET, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    String j = "{\"programs\":[";
    File dir = LittleFS.open(kDir);
    bool first = true;
    if (dir) {
      for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        String n = f.name();
        f.close();
        int slash = n.lastIndexOf('/');
        if (slash >= 0) n = n.substring(slash + 1);
        if (!n.endsWith(".txt")) continue;
        String id = n.substring(0, n.length() - 4);
        workout::Program p;
        String e;
        if (!first) j += ",";
        first = false;
        if (load(id, p, e)) j += summary(id, p);
        else j += "{\"id\":\"" + id + "\",\"name\":\"" + id + "\",\"error\":\"" + esc(e) + "\"}";
      }
      dir.close();
    }
    j += "],\"threshold_kmh\":" + String(cfg.thresholdKmh, 1) + ",\"run\":" + programJson() + "}";
    send(200, j);
  });

  server.on("/api/program", HTTP_GET, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    String id = server.arg("id");
    if (!validId(id)) return err(400, "bad id");
    String t = readFile(id);
    if (!t.length()) return err(404, "program not found");
    server.send(200, "text/plain; charset=utf-8", t);
  });

  // A saved program as a Garmin workout (FIT): copy it to the watch's GARMIN/NewFiles folder.
  server.on("/api/program.fit", HTTP_GET, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    String id = server.arg("id");
    if (!validId(id)) return err(400, "bad id");
    workout::Program p;
    String e;
    if (!load(id, p, e)) return err(404, e.length() ? e : String("program not found"));
    std::vector<uint8_t> f;
    std::string fe;
    if (!bridge::fitWorkout(p, statsClockValid() ? (uint32_t)time(nullptr) : 0, f, fe)) return err(422, fe.c_str());
    server.sendHeader("Content-Disposition", "attachment; filename=\"" + id + ".fit\"");
    server.send_P(200, "application/octet-stream", (const char*)f.data(), f.size());
  });

  // Steps of a saved program (id=) or, without id, of the running one: for the profile charts.
  server.on("/api/program/steps", HTTP_GET, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    if (!server.hasArg("id")) {
      if (!gActive) return err(404, "no program running");
      return send(200, stepsJson(gProg));
    }
    String id = server.arg("id"), e;
    if (!validId(id)) return err(400, "bad id");
    workout::Program p;
    if (!load(id, p, e)) return err(400, e);
    send(200, stepsJson(p));
  });

  // Checks a program without saving it (live preview in the editor).
  server.on("/api/program/check", HTTP_POST, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    String text = server.hasArg("text") ? server.arg("text") : server.arg("plain");
    if (text.length() > kMaxFile) return err(413, "program too large (max 16 kB)");
    workout::Program p;
    std::string e;
    if (!workout::parse(std::string(text.c_str(), text.length()), cfg.thresholdKmh, p, e)) return err(400, e.c_str());
    String j = stepsJson(p);
    send(200, "{\"ok\":true," + j.substring(1));
  });

  // Save (create or replace): text = the program (own format or .zwo), id = optional (to replace one).
  server.on("/api/program", HTTP_POST, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    String text = server.hasArg("text") ? server.arg("text") : server.arg("plain");
    if (!text.length()) return err(400, "empty program");
    if (text.length() > kMaxFile) return err(413, "program too large (max 16 kB)");
    workout::Program p;
    std::string e;
    if (!workout::parse(std::string(text.c_str(), text.length()), cfg.thresholdKmh, p, e)) return err(400, e.c_str());
    String id = server.arg("id");
    if (!id.length()) id = slug(p.name.length() ? String(p.name.c_str()) : String("program"));
    if (!validId(id)) return err(400, "bad id");
    if (!LittleFS.exists(path(id))) {
      int count = 0;
      File dir = LittleFS.open(kDir);
      if (dir) {
        for (File f = dir.openNextFile(); f; f = dir.openNextFile()) count++, f.close();
        dir.close();
      }
      if (count >= kMaxPrograms) return err(409, "too many programs: delete one first");
      if (LittleFS.totalBytes() - LittleFS.usedBytes() < text.length() + 8192) return err(507, "flash full");
    }
    File f = LittleFS.open(path(id), "w");
    if (!f) return err(500, "could not save");
    f.print(text);
    f.close();
    if (p.name.empty()) p.name = id.c_str();
    logf("PROGRAM: saved '%s' (%u steps)", p.name.c_str(), (unsigned)p.steps.size());
    send(200, "{\"ok\":true,\"program\":" + summary(id, p) + "}");
  });

  server.on("/api/program/delete", HTTP_POST, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    String id = server.arg("id");
    if (!validId(id)) return err(400, "bad id");
    if (gActive && id == gId) return err(409, "this program is running");
    LittleFS.remove(path(id));
    send(200, "{\"ok\":true}");
  });

  // Start: id = a saved program, or hr = heart-rate mode (speed follows hr, optional max km/h).
  server.on("/api/program/start", HTTP_POST, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    if (gActive) return err(409, "a program is already running");
    String e;
    if (server.hasArg("hr")) {
      int hr = server.arg("hr").toInt();
      float mx = server.hasArg("max") ? server.arg("max").toFloat() : 0;
      if (hr < 60 || hr > 220) return err(400, "heart rate must be 60-220");
      String t = "name: Heart rate " + String(hr) + "\n6:00:00 hr " + String(hr) + (mx > 0 ? " max " + String(mx, 1) : "") + "\n";
      std::string pe;
      if (!workout::parseText(t.c_str(), gProg, pe)) return err(400, pe.c_str());
      gId = "";
    } else {
      String id = server.arg("id");
      if (!validId(id)) return err(400, "bad id");
      if (!load(id, gProg, e)) return err(400, e);
      gId = id;
    }
    if (!start(e)) return err(409, e);
    send(200, "{\"ok\":true}");
  });

  server.on("/api/program/skip", HTTP_POST, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    if (!gActive) return err(409, "no program running");
    gRun.skip();
    logf("PROGRAM: skipped to step %u", (unsigned)(gRun.index() + 1));
    send(200, "{\"ok\":true}");
  });

  // Ends the program; the belt keeps running at its speed (STOP stops it).
  server.on("/api/program/end", HTTP_POST, []() {
    WebServer& server = *gSrv;
    if (!auth()) return;
    if (gActive) finish("ended, belt kept running");
    send(200, "{\"ok\":true}");
  });
}
