#include "program.h"

#include <LittleFS.h>
#include <Preferences.h>
#include <dirent.h>
#include <esp_heap_caps.h>

#include "control.h"
#include "fit_workout.h"
#include "fitshow.h"
#include "hr.h"
#include "log.h"
#include "safety.h"
#include "stats.h"
#include "settings.h"
#include "treadmill.h"
#include "web.h"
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
bool gPausedAtEnd = false;  // it is over and the belt waits in the pause after it
bool gInclProg = false;   // a step has set the incline (before that the incline is the treadmill's own: not scaled)
// "Your changes hold" (setting prog_manual): speed / incline of your own, kept until the next step.
bool gHoldS = false, gHoldI = false;
float gHoldSpeed = 0;
int gHoldIncline = 0;
safety::ConsoleWatch gWatch;  // a change at the console (lib/Safety, unit-tested)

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
  gWatch.sentSpeed();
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
  gWatch.sentIncline();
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

// Is this the name in that program file? Looks only at its first lines: the whole program does not have to fit in memory.
bool programNamed(const String& id, const String& name) {
  char b[513];
  FILE* f = fopen(("/littlefs" + path(id)).c_str(), "r");
  if (!f) return false;
  b[fread(b, 1, sizeof(b) - 1, f)] = 0;
  fclose(f);
  for (const char* p = b; *p; p++) {
    const bool line = (p == b || p[-1] == '\n') && !strncasecmp(p, "name:", 5), tag = !strncasecmp(p, "<name>", 6);
    if (!line && !tag) continue;
    for (p += line ? 5 : 6; *p == ' ' || *p == '\t'; p++) {}
    if (strncmp(p, name.c_str(), name.length()) != 0) return false;
    p += name.length();
    while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    return !*p || *p == '\n' || *p == '#' || *p == '<' || name.length() >= 57;  // a longer name was cut at 60
  }
  return false;
}

// A file name for a new program. "Week 1" and "Week 10" of a long name can come down to the same text, and a name in
// Greek or Chinese has no letters for it at all: another program is never replaced for that, only one of the same name.
String freeId(const String& name) {
  const String base = slug(name.length() ? name : String("program"));
  for (int i = 1; i <= kMaxPrograms + 1; i++) {
    const String nr = i > 1 ? "-" + String(i) : String("");
    const String id = base.substring(0, 24 - nr.length()) + nr;
    if (!LittleFS.exists(path(id)) || (name.length() && programNamed(id, name))) return id;
  }
  return base;
}

bool validId(const String& id) {
  if (!id.length() || id.length() > 24) return false;
  for (char c : id)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  return true;
}

std::string readFile(const String& id) {
  std::string s;
  FILE* f = fopen(("/littlefs" + path(id)).c_str(), "r");
  if (!f) return s;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  rewind(f);
  if (n > 0 && n <= (long)kMaxFile && ESP.getMaxAllocHeap() > (uint32_t)n + 1024) {
    s.resize(n);
    s.resize(fread(&s[0], 1, n, f));
  }
  fclose(f);
  return s;
}

bool load(const String& id, workout::Program& p, String& err) {
  std::string t = readFile(id), e;
  if (t.empty()) { err = "program not found"; return false; }
  if (!workout::parse(t, cfg.thresholdKmh, p, e)) { err = e.c_str(); return false; }
  if (p.name.empty()) p.name = id.c_str();
  return true;
}

String fmtTime(uint32_t s) {
  char b[16];
  if (s >= 3600) snprintf(b, sizeof(b), "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
  else snprintf(b, sizeof(b), "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
  return b;
}

void summary(String& j, const String& id, const workout::Program& p) {
  put(j, "{\"id\":\"%\",\"name\":\"%\",\"steps\":%,\"total_s\":%,\"total_m\":%}", {id, esc(p.name), p.steps.size(), p.totalS, p.totalM});
}

Arg num(float v, int dec) { return v == workout::kKeep ? Arg(nullptr) : Arg(v, dec); }

// Every step, for the charts on the web page: [seconds, metres, speed from, to, incline from, to, hr, hr max].
void sendSteps(const workout::Program& p, const char* pre = "{") {
  Reply j("application/json");
  j.put("%\"name\":\"%\",\"total_s\":%,\"total_m\":%,\"steps\":[", {pre, esc(p.name), p.totalS, p.totalM});
  const char* sep = "";
  for (const workout::Step& t : p.steps) {
    j.put("%[%,%,%,%,%,%,%,%]", {sep, t.durS, t.distM, num(t.speed0, 1), num(t.speed1, 1), num(t.incl0, 1), num(t.incl1, 1), t.hr, {t.hrMax, 1}});
    sep = ",";
  }
  j.put("]}");
}

// The steps of a long program take up to 19 kB: given back as soon as it is over. gRun still points at gProg, but
// nothing reads the steps while !gActive (gRun.index() reads only its own counter); start() sets gRun up again.
void freeProgram() {
  std::vector<workout::Step>().swap(gProg.steps);
}

void finish(const String& why) {
  gActive = false;
  gLast = why;
  logf("PROGRAM: %s", why.c_str());
  freeProgram();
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
  gWatch.reset();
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

// The ids of all saved programs.
std::vector<String> programIds() {
  std::vector<String> ids;
  DIR* d = opendir("/littlefs/p");
  if (!d) return ids;
  while (struct dirent* e = readdir(d)) {
    String n = e->d_name;
    if (n.endsWith(".txt")) ids.push_back(n.substring(0, n.length() - 4));
  }
  closedir(d);
  return ids;
}
int programCount() { return (int)programIds().size(); }

// The list of programs for the web page. Reading and checking all files takes a while, so the text is kept until a
// program or the threshold speed changes.
String gList;
float gListThreshold = 0;

const String& programList() {
  if (gList.length() && gListThreshold == cfg.thresholdKmh) return gList;
  gList = "";
  gListThreshold = cfg.thresholdKmh;
  const char* sep = "";
  for (const String& id : programIds()) {
    gList += sep;
    sep = ",";
    workout::Program p;
    String e;
    if (load(id, p, e)) summary(gList, id, p);
    else put(gList, "{\"id\":\"%\",\"name\":\"%\",\"error\":\"%\"}", {id, id, esc(e)});
  }
  return gList;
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

// A long program needs one block of up to 19 kB for its steps: only when that leaves room for Bluetooth, Wi-Fi and TLS.
bool roomForSteps(size_t bytes) {
  const size_t block = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), free = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  if (block >= bytes + 4096 && free >= bytes + 20000) return true;
  logf("PROGRAM: no room for %u bytes of steps (largest block %u, free %u)", (unsigned)bytes, (unsigned)block, (unsigned)free);
  return false;
}

void programSetup() {
  workout::roomFor = roomForSteps;
  writeExamples();
}

bool programActive() { return gActive; }

void programLoop() {
  if (gPausedAtEnd && !controlInPause()) gPausedAtEnd = false;  // resumed, or stopped
  if (!gActive) return;
  uint32_t now = millis();
  static uint32_t last = 0;
  if (now - last < 250) return;
  last = now;
  const Phase phase = controlPhaseNow();
  if (phase == Phase::Running) {
    uint32_t dt = now - gLastTick;
    gLastTick = now;
    float spd = 0;
    int inc = 0;
    bool reported = controlReported(spd, inc);
    if (gStarted) gRun.tick(dt, spd, freshHr(), controlMaxSpeed());
    gStarted = true;
    if (gRun.done()) {
      String err;
      // Setting "After a program". Run on: at the chosen speed, flat. The belt stays under the bridge's control (page,
      // limits, auto-stop), and STOP ends it. Pause: the workout can go on for a while, or STOP ends it.
      if (cfg.progEnd == PROG_RUN && controlSetTarget(cfg.progEndKmh, 0, err, true))
        return finish("finished: " + String(gProg.name.c_str()) + ", the belt runs on at " + String(controlTargetSpeed(), 1) + " km/h");
      if (cfg.progEnd == PROG_PAUSE) controlPauseAfterProgram(cfg.progEndKmh);
      else controlStop(false, "program finished");
      gPausedAtEnd = cfg.progEnd == PROG_PAUSE;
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
      uint8_t mine = gWatch.tick(now, spd, inc, sentSpeedClamped(), sentInclineClamped(), gLastSend, gHoldS, gHoldI);
      if (mine & safety::ConsoleWatch::SPEED) holdSpeed(spd, "changed on the treadmill");
      if (!cfg.fixedIncline() && (mine & safety::ConsoleWatch::INCLINE)) holdIncline(inc, "changed on the treadmill");
    }
    if (gHoldS) ts = gHoldSpeed;
    if (gHoldI) ti = gHoldIncline;
    bool differs = fabsf(ts - gSentSpeed) > 0.04f || ti != gSentIncline;
    // Step changes at once; ramps and heart-rate changes at most every 2 s.
    if (ts > 0 && differs && (stepChanged || now - gLastSend > 2000)) {
      String err;
      if (controlSetTarget(ts, ti, err, true)) {
        if (fabsf(ts - gSentSpeed) > 0.04f) gWatch.sentSpeed();
        if (ti != gSentIncline) gWatch.sentIncline();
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
  if (phase == Phase::Idle) {
    if (gStarted) return finish("stopped at step " + String(gRun.index() + 1) + " of " + String(gProg.steps.size()));
    if (now - gStartAt > 3000) return finish("the belt did not start");
  }
}

void programUserTarget(float speedKmh, int incline, bool speedChanged, bool inclineChanged) {
  if (!gActive || !cfg.progManual || gSentIdx == SIZE_MAX || controlPhaseNow() != Phase::Running) return;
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

void programJson(String& j) {
  put(j, "{\"active\":%,\"last\":\"%\",\"paused_at_end\":%", {gActive, esc(gLast), gPausedAtEnd});
  size_t i = gRun.index();
  if (gActive) {
    put(j, ",\"id\":\"%\",\"name\":\"%\",\"step\":%,\"steps\":%,\"left_s\":%,\"left_m\":%,\"elapsed_s\":%,\"total_s\":%,\"total_m\":%,"
           "\"distance_m\":%,\"target_kmh\":%,\"target_incline\":%,\"incline_scale\":%,\"end_kmh\":%,\"end_pause\":%,\"hold\":\"%\"",
        {gId, esc(gProg.name), i + 1, gProg.steps.size(), gRun.stepLeftS(), gRun.stepLeftM(), gRun.elapsedS(), gProg.totalS,
         gProg.totalM, (uint32_t)gRun.distanceM(), {effSpeed(), 1}, effIncline(), cfg.inclineScale,
         {cfg.progEnd == PROG_RUN ? min(cfg.progEndKmh, controlMaxSpeed()) : 0.0f, 1}, cfg.progEnd == PROG_PAUSE,
         gHoldS && gHoldI ? "both" : gHoldS ? "speed" : gHoldI ? "incline" : ""});
    if (i < gProg.steps.size() && gProg.steps[i].hr) put(j, ",\"hr_target\":%", {gProg.steps[i].hr});
    if (i + 1 < gProg.steps.size()) {
      const workout::Step& n = gProg.steps[i + 1];
      put(j, ",\"next\":{\"dur_s\":%,\"dist_m\":%,\"kmh\":%,\"incline\":%,\"hr\":%}", {n.durS, n.distM, num(n.speed0, 1), num(n.incl0, 0), n.hr});
    }
  }
  put(j, "}");
}

// ---------- web API ----------

namespace {

// The program in the request: the form field "text", or the whole body. False: refused, already answered.
bool programArg(workout::Program& p, std::string& text) {
  {
    const String& t = server.argRef(server.hasArg("text") ? "text" : "plain");
    if (t.length() > kMaxFile) return sendErr(413, "program too large (max 16 kB)"), false;
    text.assign(t.c_str(), t.length());
  }
  std::string e;
  if (!workout::parse(text, cfg.thresholdKmh, p, e)) return sendErr(400, e.c_str()), false;
  return true;
}

bool idArg(String& id) {
  id = server.arg("id");
  if (validId(id)) return true;
  sendErr(400, "bad id");
  return false;
}

void handleList() {
  if (!requireAuth()) return;
  Reply out("application/json");
  String run;
  programJson(run);
  out.put("{\"programs\":[%],\"threshold_kmh\":%,\"run\":%}", {programList(), {cfg.thresholdKmh, 1}, run});
}

void handleGet() {
  String id;
  if (!requireAuth() || !idArg(id)) return;
  std::string t = readFile(id);
  if (t.empty()) return sendErr(404, "program not found");
  Reply("text/plain; charset=utf-8").write(t.data(), t.size());
}

// A saved program as a Garmin workout (FIT): copy it to the watch's GARMIN/NewFiles folder.
void handleFit() {
  String id, e;
  if (!requireAuth() || !idArg(id)) return;
  workout::Program p;
  if (!load(id, p, e)) return sendErr(404, e.length() ? e : String("program not found"));
  std::vector<uint8_t> f;
  std::string fe;
  if (!bridge::fitWorkout(p, statsClockValid() ? (uint32_t)time(nullptr) : 0, f, fe)) return sendErr(422, fe.c_str());
  server.sendHeader("Content-Disposition", "attachment; filename=\"" + id + ".fit\"");
  server.send_P(200, "application/octet-stream", (const char*)f.data(), f.size());
}

// Steps of a saved program (id=) or, without id, of the running one: for the profile charts.
void handleSteps() {
  if (!requireAuth()) return;
  if (!server.hasArg("id")) {
    if (!gActive) return sendErr(404, "no program running");
    return sendSteps(gProg);
  }
  String id, e;
  if (!idArg(id)) return;
  workout::Program p;
  if (!load(id, p, e)) return sendErr(400, e);
  sendSteps(p);
}

// Checks a program without saving it (live preview in the editor).
void handleCheck() {
  workout::Program p;
  std::string text;
  if (requireAuth() && programArg(p, text)) sendSteps(p, "{\"ok\":true,");
}

// Save (create or replace): text = the program (own format or .zwo), id = optional (to replace one).
void handleSave() {
  if (!requireAuth()) return;
  if (!server.argRef("text").length() && !server.argRef("plain").length()) return sendErr(400, "empty program");
  workout::Program p;
  std::string text;
  if (!programArg(p, text)) return;
  String id = server.arg("id");
  if (!id.length()) id = freeId(p.name.c_str());
  if (!validId(id)) return sendErr(400, "bad id");
  if (!LittleFS.exists(path(id))) {
    if (programCount() >= kMaxPrograms) return sendErr(409, "too many programs: delete one first");
    if (LittleFS.totalBytes() - LittleFS.usedBytes() < text.size() + 8192) return sendErr(507, "flash full");
  }
  gList = "";
  File f = LittleFS.open(path(id), "w");
  if (!f) return sendErr(500, "could not save");
  const bool ok = f.write((const uint8_t*)text.data(), text.size()) == text.size();
  f.close();
  if (!ok) return sendErr(500, "could not save");
  if (p.name.empty()) p.name = id.c_str();
  logf("PROGRAM: saved '%s' (%u steps)", p.name.c_str(), (unsigned)p.steps.size());
  String j = "{\"ok\":true,\"program\":";
  summary(j, id, p);
  sendJson(200, j + "}");
}

void handleDelete() {
  String id;
  if (!requireAuth() || !idArg(id)) return;
  if (gActive && id == gId) return sendErr(409, "this program is running");
  LittleFS.remove(path(id));
  gList = "";
  sendOk();
}

// Start: id = a saved program, or hr = heart-rate mode (speed follows hr, optional max km/h).
void handleStart() {
  if (!requireAuth()) return;
  if (gActive) return sendErr(409, "a program is already running");
  String e, id;
  if (server.hasArg("hr")) {
    int hr = server.arg("hr").toInt();
    float mx = server.hasArg("max") ? server.arg("max").toFloat() : 0;
    if (hr < 60 || hr > 220) return sendErr(400, "heart rate must be 60-220");
    String t = "name: Heart rate " + String(hr) + "\n6:00:00 hr " + String(hr) + (mx > 0 ? " max " + String(mx, 1) : "") + "\n";
    std::string pe;
    if (!workout::parseText(t.c_str(), gProg, pe)) {
      freeProgram();
      return sendErr(400, pe.c_str());
    }
  } else {
    if (!idArg(id)) return;
    if (!load(id, gProg, e)) {
      freeProgram();
      return sendErr(400, e);
    }
  }
  gId = id;
  if (!start(e)) {
    freeProgram();
    return sendErr(409, e);
  }
  sendOk();
}

void handleSkip() {
  if (!requireAuth()) return;
  if (!gActive) return sendErr(409, "no program running");
  gRun.skip();
  logf("PROGRAM: skipped to step %u", (unsigned)(gRun.index() + 1));
  sendOk();
}

// Ends the program; the belt keeps running at its speed (STOP stops it).
void handleEnd() {
  if (!requireAuth()) return;
  if (gActive) finish("ended, belt kept running");
  sendOk();
}

}  // namespace

const Route kProgramRoutes[] = {
    {"/api/programs", HTTP_GET, handleList},       {"/api/program", HTTP_GET, handleGet},
    {"/api/program", HTTP_POST, handleSave},       {"/api/program/steps", HTTP_GET, handleSteps},
    {"/api/program/start", HTTP_POST, handleStart}, {"/api/program/skip", HTTP_POST, handleSkip},
    {"/api/program/end", HTTP_POST, handleEnd},    {"/api/program/check", HTTP_POST, handleCheck},
    {"/api/program/delete", HTTP_POST, handleDelete}, {"/api/program.fit", HTTP_GET, handleFit},
    {nullptr, HTTP_ANY, nullptr},
};
