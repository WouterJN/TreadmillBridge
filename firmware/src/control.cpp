// Belt control: the only code that moves the belt on behalf of the bridge (web page, Home Assistant, programs).
// Every command passes the same limits; STOP is always allowed.
//
// Phases (gPhase):
//
//   Idle ──controlStart──> Starting ──belt RUNNING──> Running ──controlStop──> Stopping ──belt still──> Idle
//                             ^                          │                        │ (pause)
//                             └──── controlResume ── Paused <─────────────────────┘
//
// - Starting: the start sequence of the protocol in use (stepStart): FitShow user data + 53 01, or FTMS
//   request control + start. The target speed is sent once the treadmill reports RUNNING (its countdown
//   ignores speed commands).
//   FTMS: also every 4 s before that, for treadmills that wait for a speed before they move.
// - Running / Starting: every loop safety::stopReason() (lib/Safety) stops the belt when the heartbeat is older than
//   heartbeat_s (only with auto-stop on), the maximum run time is over (if set), the treadmill reports a speed
//   above the limit + margin, or the belt has not reached RUNNING 20 s after the start.
// - Stopping: the stop is repeated every 2 s until the belt reports still (max 4 tries). A pause is sent once and
//   only repeated when nothing happens: a second one while the belt slows down can end the workout in the treadmill,
//   with its display back at 0. A pause that the treadmill does not accept becomes a real stop.
// - Paused: kept by the bridge also for treadmills without a pause of their own (they stop and reset their
//   counters; the resume sends the full start again and the statistics add up). After PAUSE_MAX_MIN = stop
//   (after a program: PROGRAM_PAUSE_MIN).
// Belt state comes from the treadmill's own report (beltReport), never from what the bridge sent.

#include "control.h"
#include "safety.h"

#include <initializer_list>

#include "config.h"
#include "fitshow.h"
#include "ftms.h"
#include "json.h"
#include "log.h"
#include "program.h"
#include "relay.h"
#include "settings.h"
#include "treadmill.h"

namespace {

// Protocol the bridge uses for its own workout. FitShow also covers WalkingPad, brand treadmills and the iFit
// Wi-Fi console: treadmill.cpp translates the FitShow commands for them.
enum class Proto { None, FitShow, Ftms };

Proto gProto = Proto::None;
Phase gPhase = Phase::Idle;
uint32_t gPhaseSince = 0;    // millis() when the phase began
uint32_t gRunSince = 0;      // start of the workout (for the maximum run time; kept over a pause)
uint32_t gArmedUntil = 0;    // optional arming (setting require_arm): 0 = not armed
uint32_t gLastHeartbeat = 0; // last sign that someone watches (page, Home Assistant): the auto-stop counts from here
int gStep = 0;           // sub-step within Starting
uint32_t gStepAt = 0;
float gTargetSpeed = 1.0f;   // what the bridge wants (already clamped to the limits)
int gTargetIncline = 0;
int gStopTries = 0;          // stop / pause commands sent in this Stopping phase
uint32_t gLastStopTx = 0;
uint32_t gStillSince = 0;    // Stopping: when the belt came to a stand (0 = it still moves)
float gStopSpeed = 0;        // belt speed at the last stop command: lower now = it is slowing down
bool gStopPause = false;     // the Stopping phase is a pause, not a stop
bool gResuming = false;      // Starting after a real (state 10) pause: no user data, the treadmill keeps its counters
bool gResumed = false;       // Starting after any pause (keeps the run time)
uint32_t gPausedSince = 0;
uint32_t gPauseMaxMs = PAUSE_MAX_MIN * 60000UL;  // this pause becomes a stop after so long
bool gPauseEnded = false;    // see controlPauseEnded()
bool gWasMoving = false;     // a pause only counts if the belt was running
float gLastSpeed = 0;        // last speed seen while the belt moved outside the bridge's control (console, app)
int gLastIncline = 0;
safety::OwnValues gOwn;      // speed / incline changed on the treadmill after the bridge set it
bool gOutside = false;       // Idle: the bridge set a target for a belt that it did not start (gTarget* count, see gOwn)
String gLastEvent = "idle";

const char* protoName(Proto p) { return p == Proto::FitShow ? "fitshow" : p == Proto::Ftms ? "ftms" : "none"; }

void setPhase(Phase p) {
  gPhase = p;
  gPhaseSince = millis();
  if (p == Phase::Idle || p == Phase::Running) gPauseMaxMs = PAUSE_MAX_MIN * 60000UL;
}

void event(const String& e) {
  gLastEvent = e;
  logf("CONTROL: %s", e.c_str());
}

// Arming is optional (setting require_arm) and only needed to START.
bool armed() { return gArmedUntil && (int32_t)(gArmedUntil - millis()) > 0; }

// Effective limits: the settings, but never above what the treadmill itself reports.
float maxSpeed() {
  float ts;
  int ti;
  return treadmillRange(ts, ti) && ts < cfg.maxSpeed ? ts : cfg.maxSpeed;
}
int maxIncline() {
  if (cfg.fixedIncline()) return 0;
  float ts;
  int ti;
  if (!treadmillRange(ts, ti) || (ti == 0 && cfg.inclineMode == INC_MOTOR)) return cfg.maxIncline;
  return ti < cfg.maxIncline ? ti : cfg.maxIncline;
}

float clampSpeed(float v) {
  if (!(v >= 0.5f)) v = 0.5f;  // also for "not a number"
  if (v > maxSpeed()) v = maxSpeed();
  return v;
}
int clampIncline(int v) {
  if (v < 0) v = 0;
  if (v > maxIncline()) v = maxIncline();
  return v;
}

// What the treadmill itself reports, for the protocol in use.
bool beltReport(float& speed, bool& moving, bool& running) {
  uint32_t age;
  // No active protocol (e.g. STOP pressed while idle): check with whatever is available,
  // otherwise "stopping" can never be confirmed and the next start is refused.
  Proto p = gProto;
  if (p == Proto::None) p = treadmillHasFitshow() ? Proto::FitShow : treadmillHasFtmsControl() ? Proto::Ftms : Proto::None;
  if (p == Proto::FitShow) {
    fitshow::Status s;
    if (!treadmillLastStatus(s, age) || age > 3000) return false;
    speed = s.hasMetrics ? s.speedKmh() : 0;
    running = s.state == 3;  // RUNNING (2 = START countdown)
    moving = running || s.state == 2 || speed > 0;
    return true;
  }
  if (p == Proto::Ftms) {
    ftms::TreadmillData t;
    if (!treadmillLastFtms(t, age) || age > 3000) return false;
    speed = t.hasSpeed ? t.speedKmh : 0;
    running = moving = speed > 0;
    return true;
  }
  return false;
}

// FitShow state as the treadmill reports it now, or -1 (no fresh FitShow status).
int fsState() {
  fitshow::Status s;
  uint32_t age;
  if (!treadmillHasFitshow() || !treadmillLastStatus(s, age) || age > 3000) return -1;
  return s.state;
}

// The belt runs again after a pause: the pause does not count for the maximum run time.
void leavePaused(uint32_t now) {
  if (gPausedSince) gRunSince += now - gPausedSince;
  gPausedSince = 0;
}

void enterPaused(const String& why) {
  setPhase(Phase::Paused);
  gPausedSince = millis();
  event(why);
}

// ---- protocol commands ----

// FitShow control payload (without the 02 .. checksum 03 frame, which treadmill.cpp adds).
bool fsSend(std::initializer_list<uint8_t> bytes) {
  uint8_t b[fitshow::kMaxPayload];
  size_t n = 0;
  for (uint8_t x : bytes) b[n++] = x;
  return treadmillFitshowControl(b, n);
}

// FTMS control point write (op code + parameters).
bool ftmsSend(std::initializer_list<uint8_t> bytes) {
  uint8_t b[20];
  size_t n = 0;
  for (uint8_t x : bytes) b[n++] = x;
  return treadmillFtmsControl(b, n);
}

// Sends gTargetSpeed / gTargetIncline with the protocol in use. FTMS has a command for each: a value that is the
// treadmill's own (changed there, perhaps still on its way) is then left alone. FitShow always takes both: with an
// incline set by hand (or none) it gets its own incline back, so an incline motor stays where it is.
void sendTarget(bool withSpeed = true, bool withIncline = true) {
  if (gProto == Proto::FitShow) {
    // 53 02 <km/h x10> <incline>
    fsSend({fitshow::CMD_CONTROL, 0x02, (uint8_t)(gTargetSpeed * 10 + 0.5f),
            (uint8_t)(cfg.fixedIncline() ? treadmillOwnIncline() : gTargetIncline)});
  } else if (gProto == Proto::Ftms) {
    uint16_t sp = (uint16_t)(gTargetSpeed * 100 + 0.5f);  // 0.01 km/h
    int16_t in = (int16_t)(gTargetIncline * 10);          // 0.1 %
    if (withSpeed) ftmsSend({0x02, (uint8_t)(sp & 0xFF), (uint8_t)(sp >> 8)});
    if (withIncline && !cfg.fixedIncline()) ftmsSend({0x03, (uint8_t)(in & 0xFF), (uint8_t)((uint16_t)in >> 8)});
  }
}

// One stop (or pause, gStopPause) command. Works also when the bridge did not start the belt (gProto None).
void sendStop() {
  Proto p = gProto;
  if (p == Proto::None) p = treadmillHasFitshow() ? Proto::FitShow : Proto::Ftms;
  if (p == Proto::FitShow && treadmillHasFitshow()) {
    // 53 0A pause / 53 03 stop, as the FitShow app sends them
    fsSend({fitshow::CMD_CONTROL, (uint8_t)(gStopPause ? fitshow::CTRL_PAUSE : fitshow::CTRL_STOP)});
  } else if (treadmillHasFtmsControl()) {
    ftmsSend({0x00});                                    // request control (harmless if already granted)
    ftmsSend({0x08, (uint8_t)(gStopPause ? 0x02 : 0x01)});  // stop/pause
  }
  gLastStopTx = millis();
  gStopTries++;
}

// ---- start sequence (called from controlLoop while Starting) ----

// The treadmill reports that the belt runs: now it listens to the speed (during its countdown it does not).
void beltRuns(uint32_t now) {
  sendTarget();
  if (gResumed) leavePaused(now);
  else gRunSince = now;
  gResuming = gResumed = false;
  setPhase(Phase::Running);
  event("running, target " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
}

void stepStart(uint32_t now, float speed, bool running) {
  if (gProto == Proto::FitShow) {
    switch (gStep) {
      case 0:  // user data first, as the FitShow app does (not for a resume: the app sends only 53 01)
        if (*treadmillBrand()) sendTarget();  // these start at the speed asked for last: that must be this one
        if (!gResuming) fsSend({fitshow::CMD_CONTROL, 0x00, 0x00, 0x00, 110, 30, 75, 170});
        gStep = 1;
        gStepAt = now;
        break;
      case 1:
        if (now - gStepAt > (gResuming ? 0u : 400u)) {
          fsSend({fitshow::CMD_CONTROL, 0x01, 0, 0, 0, 0, 0, 0, 0, 0});  // start, also resume after a pause
          gStep = 2;
          gStepAt = now;
          event(gResuming ? "resume sent, waiting for the belt" : "start sent, waiting for countdown to finish");
        }
        break;
      case 2:
        // The controller ignores speed during the START countdown: wait for RUNNING.
        if (running) {
          beltRuns(now);
        }
        break;
    }
  } else {  // FTMS
    switch (gStep) {
      case 0:
        ftmsSend({0x00});  // request control
        gStep = 1;
        gStepAt = now;
        break;
      case 1:
        if (now - gStepAt > 500) {
          ftmsSend({0x07});  // start/resume
          gStep = 2;
          gStepAt = now;
          event("FTMS start sent");
        }
        break;
      case 2:
        if (running) {
          beltRuns(now);
        } else if (now - gStepAt > 4000) {  // still counting down, or it waits for a speed before it moves: ask again
          gStepAt = now;
          sendTarget();
        }
        break;
    }
  }
  (void)speed;
}

}  // namespace

const char* phaseName(Phase p) {
  switch (p) {
    case Phase::Idle: return "idle";
    case Phase::Starting: return "starting";
    case Phase::Running: return "running";
    case Phase::Stopping: return "stopping";
    case Phase::Paused: return "paused";
  }
  return "?";
}

// ---------- public ----------

void controlArm() {
  gArmedUntil = millis() + TEST_ARM_S * 1000UL;
  if (!gArmedUntil) gArmedUntil = 1;
  gLastHeartbeat = millis();
  event("armed: start within " + String(TEST_ARM_S) + " s (max " + String(maxSpeed(), 1) + " km/h, incline " +
        String(maxIncline()) + ")");
}

void controlDisarm() {
  gArmedUntil = 0;
  if (gPhase != Phase::Idle && gPhase != Phase::Stopping && gPhase != Phase::Paused) controlStop(false, "disarmed");
  event("disarmed");
}

void controlHeartbeat() { gLastHeartbeat = millis(); }

// START: refused unless idle, connected, no Bluetooth app connected to the bridge (an app runs its own workout)
// and armed if required.
// Empty proto = FitShow if the treadmill has it (also translated brands), else FTMS.
bool controlStart(const String& proto, float speedKmh, String& error) {
  if (cfg.requireArm && !armed()) { error = "not armed"; return false; }
  if (!treadmillConnected()) { error = "treadmill not connected"; return false; }
  if (gPhase != Phase::Idle) { error = String("busy: ") + phaseName(gPhase); return false; }
  if (relayAppInControl()) { error = "an app is connected to the bridge over Bluetooth: control the belt from the app"; return false; }

  Proto p = Proto::None;
  if (proto == "fitshow") p = Proto::FitShow;
  else if (proto == "ftms") p = Proto::Ftms;
  else if (proto.length() == 0) p = treadmillHasFitshow() ? Proto::FitShow : Proto::Ftms;
  if (p == Proto::FitShow && !treadmillHasFitshow()) { error = "treadmill has no FitShow service"; return false; }
  if (p == Proto::Ftms && !treadmillHasFtmsControl()) { error = "treadmill has no FTMS control point"; return false; }
  if (p == Proto::None) { error = "unknown protocol"; return false; }

  gProto = p;
  gTargetSpeed = clampSpeed(speedKmh > 0 ? speedKmh : cfg.startSpeed);
  gTargetIncline = 0;
  gStep = 0;
  gStopTries = 0;
  gResuming = gResumed = false;
  gPausedSince = 0;
  gLastHeartbeat = millis();
  setPhase(Phase::Starting);
  event(String("START requested via ") + protoName(p) + ", " + String(gTargetSpeed, 1) + " km/h");
  return true;
}

bool controlResume(String& error) {
  if (gPhase != Phase::Paused) { error = String("not paused: ") + phaseName(gPhase); return false; }
  if (cfg.requireArm && !armed()) { error = "not armed"; return false; }
  if (!treadmillConnected()) { error = "treadmill not connected"; return false; }
  if (relayAppInControl()) { error = "an app is connected to the bridge over Bluetooth: resume in the app"; return false; }
  int st = gProto == Proto::FitShow ? fsState() : -1;
  if (gProto == Proto::FitShow && st != fitshow::STATE_PAUSED && st != 0 && st != 1) {
    error = String("treadmill is not ready: ") + (st >= 0 ? fitshow::stateName(st) : "no state");
    return false;
  }
  gTargetSpeed = clampSpeed(gTargetSpeed);
  gTargetIncline = clampIncline(gTargetIncline);
  gStep = 0;
  gStopTries = 0;
  // A treadmill with a real pause (state 10) continues with 53 01 alone. Others took the pause as a stop and reset
  // their counters: the full start is sent again and the bridge adds up.
  gResumed = true;
  gResuming = gProto == Proto::FitShow ? st == fitshow::STATE_PAUSED : true;
  gLastHeartbeat = millis();
  setPhase(Phase::Starting);
  event("RESUME requested, " + String(gTargetSpeed, 1) + " km/h");
  return true;
}

// New target speed / incline (clamped). fromProgram: set by a running program, which does not count as a heartbeat.
bool controlSetTarget(float speedKmh, int incline, String& error, bool fromProgram) {
  if (!isfinite(speedKmh)) { error = "that is not a speed"; return false; }
  // Arming is only needed to START; a running belt can always be adjusted.
  float curSpeed;
  int curIncline;
  controlCurrent(curSpeed, curIncline);
  const bool known = gPhase != Phase::Idle || gOutside;  // gTarget* are what the bridge set for this belt
  bool withSpeed = fabsf(speedKmh - curSpeed) > 0.04f || (known && fabsf(curSpeed - gTargetSpeed) < 0.04f);
  bool withIncline = incline != curIncline || (known && curIncline == gTargetIncline);
  if (!withSpeed && !withIncline) withSpeed = withIncline = true;
  if (gPhase == Phase::Idle) {
    // The belt runs, but the bridge did not start it: started in an app connected to the bridge, or on the treadmill
    // itself (also after a program, or after the bridge restarted). Adjust it directly; the phase stays Idle, so
    // the bridge's own auto-stop does not apply. STOP from the bridge is still sent (controlStop).
    const bool app = relayAppInControl();
    float spd = 0;
    bool moving = false, running = false;
    if (!beltReport(spd, moving, running) || !running) {
      error = app ? "no workout running in the app" : "the belt is not running";
      return false;
    }
    if (treadmillHasFitshow()) {
      gProto = Proto::FitShow;  // only for this one command
    } else if (!app && treadmillHasFtmsControl() && (!gLastStopTx || millis() - gLastStopTx > 15000)) {
      gProto = Proto::Ftms;     // plain FTMS cannot tell "slowing down after a stop" from "running": wait that out
      ftmsSend({0x00});         // request control
    } else {
      error = app ? "treadmill has no FitShow service" : "the belt is stopping";
      return false;
    }
    const float before = gTargetSpeed;
    const int beforeIncline = gTargetIncline;
    gTargetSpeed = clampSpeed(speedKmh);
    gTargetIncline = clampIncline(incline);
    if (gOutside) gOwn.sent(millis(), gTargetSpeed, gTargetIncline, before, beforeIncline);
    else gOwn.reset(millis());
    gOutside = true;
    sendTarget(withSpeed, withIncline);
    gProto = Proto::None;
    event(String(app ? "app" : "treadmill") + " workout: target " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
    return true;
  }
  if (gPhase == Phase::Paused) {  // remembered for the resume
    gTargetSpeed = clampSpeed(speedKmh);
    gTargetIncline = clampIncline(incline);
    event("paused: resume at " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
    return true;
  }
  if (gPhase != Phase::Running && gPhase != Phase::Starting) { error = "the belt is stopping"; return false; }
  const float prevSpeed = gTargetSpeed;
  const int prevIncline = gTargetIncline;
  gTargetSpeed = clampSpeed(speedKmh);
  gTargetIncline = clampIncline(incline);
  if (!fromProgram) gLastHeartbeat = millis();  // a program on the bridge is not a sign that someone is watching
  if (!fromProgram)
    programUserTarget(gTargetSpeed, gTargetIncline, fabsf(gTargetSpeed - prevSpeed) > 0.04f, gTargetIncline != prevIncline);
  gOwn.sent(millis(), gTargetSpeed, gTargetIncline, prevSpeed, prevIncline);
  if (gPhase == Phase::Running) sendTarget(withSpeed, withIncline);  // while Starting it is sent once RUNNING
  event("target " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
  return true;
}

// STOP / PAUSE: always accepted, whoever started the belt (bridge, console, app) and whatever the phase.
void controlStop(bool pause, const char* reason) {
  // Already paused, or stopping (which is repeated until the belt stands still): a second tap on Pause changes nothing.
  if (pause && (gPhase == Phase::Paused || gPhase == Phase::Stopping)) return;
  // Only a belt that really moved is remembered as paused: FTMS and some FitShow treadmills cannot report a pause.
  bool moving = false, running = false;
  if (!beltReport(gStopSpeed, moving, running)) gStopSpeed = 0;
  gWasMoving = gPhase == Phase::Running || gPhase == Phase::Starting || (gPhase == Phase::Idle && moving);
  if (pause && gPhase == Phase::Idle) {  // pausing a workout started at the console: resume at its speed
    if (gProto == Proto::None) gProto = treadmillHasFitshow() ? Proto::FitShow : treadmillHasFtmsControl() ? Proto::Ftms : Proto::None;
    float spd;
    int inc;
    if (!controlReported(spd, inc) || spd <= 0) spd = gLastSpeed > 0 ? gLastSpeed : cfg.startSpeed, inc = gLastIncline;
    gTargetSpeed = clampSpeed(spd);
    gTargetIncline = clampIncline(inc);
    gRunSince = millis();
  } else if (pause && gPhase == Phase::Running) {  // resume at your own speed and incline, not at an earlier target
    float spd;
    int inc;
    controlCurrent(spd, inc);
    gTargetSpeed = clampSpeed(spd);
    gTargetIncline = clampIncline(inc);
  }
  if (!pause && gPhase == Phase::Paused) gPauseEnded = true;
  gStopPause = pause;
  gResuming = false;
  gStopTries = 0;
  gStillSince = 0;
  setPhase(Phase::Stopping);
  sendStop();
  event(String(pause ? "PAUSE" : "STOP") + " (" + reason + ")");
}

void controlPauseAfterProgram(float resumeKmh) {
  controlStop(true, "program finished");
  if (gPhase != Phase::Stopping) return;
  gTargetSpeed = clampSpeed(resumeKmh);
  gTargetIncline = 0;
  gPauseMaxMs = PROGRAM_PAUSE_MIN * 60000UL;
}

bool controlPauseEnded() {
  const bool ended = gPauseEnded;
  gPauseEnded = false;
  return ended;
}

// Runs every loop: follows the belt, repeats stops, runs the safety checks. See the phases at the top.
void controlLoop() {
  uint32_t now = millis();
  {
    float spd;
    int inc;
    const bool reported = controlReported(spd, inc);
    if (gPhase != Phase::Idle || !reported || spd <= 0) gOutside = false;
    if (gPhase != Phase::Running && !gOutside) gOwn.reset(now);
    else if (reported) gOwn.tick(now, spd, inc, gTargetSpeed, gTargetIncline);
  }
  if (gPhase == Phase::Idle) {
    float spd;
    int inc;
    static float at = 0;  // where the speed stands still: a belt that pauses itself slows down first
    static uint32_t since = 0;
    if (!controlReported(spd, inc) || spd <= 0) {
      at = 0;
    } else {
      if (at == 0) gLastSpeed = 0;  // a new run
      if (fabsf(spd - at) > 0.05f) at = spd, since = now;
      if (gLastSpeed <= 0 || now - since > 2500) gLastSpeed = spd, gLastIncline = inc;
    }
    // Paused at the console or by an app that has gone: take it over, so it can be resumed or stopped from here.
    // With an app connected the app is in charge (it shows its own resume button).
    static uint32_t seenSince = 0;
    if (treadmillConnected() && !relayAppInControl() && fsState() == fitshow::STATE_PAUSED) {
      if (!seenSince) seenSince = now;
      if (now - seenSince > 2000) {
        seenSince = 0;
        gProto = Proto::FitShow;
        gRunSince = now;
        gTargetSpeed = clampSpeed(gLastSpeed > 0 ? gLastSpeed : cfg.startSpeed);
        gTargetIncline = clampIncline(gLastIncline);
        enterPaused("treadmill reports paused");
      }
    } else {
      seenSince = 0;
    }
    return;
  }

  if (!treadmillConnected()) {
    event("BLE connection lost - belt state unknown: use the console stop or the safety key");
    gProto = Proto::None;
    setPhase(Phase::Idle);
    return;
  }

  float speed = 0;
  bool moving = false, running = false;
  bool fresh = beltReport(speed, moving, running);

  if (gPhase == Phase::Stopping) {
    if (fresh && !moving) {
      if (!gStillSince) gStillSince = now ? now : 1;
    } else if (fresh) {
      gStillSince = 0;
    }
    if (fresh && !moving && now - gPhaseSince > 1500) {
      int st = gProto == Proto::FitShow ? fsState() : -1;
      if (!gStopPause) {
        event("belt stopped");
      } else if (relayAppInControl()) {
        event("paused (resume in the app)");
      } else if (gProto == Proto::FitShow && st == fitshow::STATE_PAUSED) {
        return enterPaused("paused");
      } else if (gProto == Proto::Ftms && gWasMoving) {
        return enterPaused("paused");
      } else if (gProto == Proto::FitShow && st != 0 && st != 1 && now - gStillSince < 8000) {
        return;  // belt still, waiting for the treadmill to report paused or stopped: only then it takes a resume
      } else if (gWasMoving) {
        // No pause in the treadmill itself (it stopped and reset its counters): the bridge keeps the workout.
        return enterPaused("paused (the treadmill stopped; resume starts it again)");
      } else {
        event(String("pause: the treadmill reports ") + (st >= 0 ? fitshow::stateName(st) : "no state") + ", not paused");
      }
      setPhase(Phase::Idle);
      gProto = Proto::None;
    } else if (fresh && !moving) {
      // still, but not confirmed yet: no need to send it again
    } else if (now - gLastStopTx > 2000) {
      // A fast belt needs longer than 4 tries to come to a stand: while it slows down the stop works, so keep
      // sending it without counting (at most 60 s).
      const bool slowing = fresh && speed < gStopSpeed - 0.15f && now - gPhaseSince < 60000;
      if (slowing) gStopTries = 1;
      gStopSpeed = speed;
      const int st = gProto == Proto::FitShow ? fsState() : -1;
      const bool taken = slowing || st == fitshow::STATE_STOPPING || st == fitshow::STATE_PAUSED;
      if (gStopTries < 4 && gStopPause && taken) {  // the pause works: only watch (a belt that rolls on gets the STOP)
        if (!slowing) gStopTries++;
        gLastStopTx = now;
      } else if (gStopTries < 4) {
        sendStop();
      } else if (gStopPause) {  // the treadmill does not take the pause command, or rolls on: stop it for real
        gStopPause = false;
        gStopTries = 0;
        setPhase(Phase::Stopping);
        sendStop();
        event("pause not accepted by the treadmill: STOP sent");
      } else {
        event("stop not confirmed after 4 tries - use the console stop or the safety key");
        setPhase(Phase::Idle);
        gProto = Proto::None;
      }
    }
    return;
  }

  if (gPhase == Phase::Paused) {
    if (fresh && moving) {  // resumed at the console (or by the app)
      leavePaused(now);
      setPhase(Phase::Running);
      gLastHeartbeat = now;
      gStopTries = 0;
      event("resumed at the treadmill");
    } else if (now - gPausedSince > gPauseMaxMs) {
      controlStop(false, "paused too long");
    }
    return;  // the belt is still: no heartbeat needed
  }

  // ---- safety checks while Starting / Running ----
  safety::RunState rs;
  rs.starting = gPhase == Phase::Starting;
  rs.msInPhase = now - gPhaseSince;
  rs.msRunning = now - gRunSince;
  rs.msSinceHeartbeat = now - gLastHeartbeat;
  rs.autoStop = cfg.autoStop;
  rs.heartbeatS = cfg.heartbeatS;
  rs.maxRunMin = cfg.maxRunMin > 0 ? (uint32_t)cfg.maxRunMin : 0;
  rs.fresh = fresh;
  rs.speedKmh = speed;
  rs.maxSpeedKmh = maxSpeed();
  rs.overspeedMarginKmh = TEST_OVERSPEED_MARGIN_KMH;
  if (const char* why = safety::stopReason(rs)) return controlStop(false, why);

  if (gPhase == Phase::Starting) stepStart(now, speed, running);

  // Stopped at the treadmill itself (console STOP, safety key, the app): give control back instead of staying
  // "running" forever (which also blocked the next Start and kept the HA heartbeat alive).
  static uint32_t stillSince = 0;
  if (gPhase == Phase::Running && now - gPhaseSince > 10000 && fresh && !moving) {  // not during the ramp-up
    if (!stillSince) stillSince = now;
    if (now - stillSince > 3000) {
      stillSince = 0;
      if (gProto == Proto::FitShow && fsState() == fitshow::STATE_PAUSED && !relayAppInControl()) {
        gTargetSpeed = clampSpeed(gOwn.settledSpeed(gTargetSpeed));  // resume at the speed from before the pause
        gTargetIncline = clampIncline(gOwn.settledIncline(gTargetIncline));
        return enterPaused("paused at the treadmill");
      }
      event("belt stopped at the treadmill");
      setPhase(Phase::Idle);
      gProto = Proto::None;
    }
  } else {
    stillSince = 0;
  }
}

void controlJson(String& j) {
  uint32_t now = millis();
  float speed = 0;
  bool moving = false, running = false;
  bool fresh = beltReport(speed, moving, running);
  float nowSpeed;
  int nowIncline;
  controlCurrent(nowSpeed, nowIncline);
  put(j, "{\"phase\":\"%\",\"protocol\":\"%\",\"armed\":%,\"armed_left_s\":%,\"heartbeat_age_s\":%,\"run_s\":%,\"paused_s\":%,"
         "\"target_kmh\":%,\"target_incline\":%,\"now_kmh\":%,\"now_incline\":%,\"reported_kmh\":%,\"last_event\":\"%\",",
      {phaseName(gPhase), protoName(gProto), armed(), armed() ? (gArmedUntil - now) / 1000 : 0, (now - gLastHeartbeat) / 1000,
       gPhase == Phase::Running ? (now - gRunSince) / 1000 : 0, gPhase == Phase::Paused ? (now - gPausedSince) / 1000 : 0,
       {gTargetSpeed, 1}, gTargetIncline, {nowSpeed, 1}, nowIncline, fresh ? Arg(speed, 2) : Arg(nullptr), esc(gLastEvent)});
  put(j, "\"limits\":{\"max_kmh\":%,\"max_incline\":%,\"manual_incline\":%,\"max_run_s\":%,\"heartbeat_s\":%,\"auto_stop\":%,\"speed_presets\":\"%\","
         "\"incline_presets\":\"%\",\"start_kmh\":%,\"require_arm\":%,\"arm_s\":%}}",
      {{maxSpeed(), 1}, maxIncline(), cfg.fixedIncline() ? Arg(cfg.fixedInclinePct(), 1) : Arg(nullptr), cfg.maxRunMin * 60, cfg.heartbeatS, cfg.autoStop, cfg.speedPresets, cfg.inclinePresets,
       {cfg.startSpeed, 1}, cfg.requireArm, TEST_ARM_S});
}

float controlMaxSpeed() { return maxSpeed(); }
int controlMaxIncline() { return maxIncline(); }
float controlTargetSpeed() { return gTargetSpeed; }
int controlTargetIncline() { return gTargetIncline; }

void controlCurrent(float& speedKmh, int& incline) {
  if (gPhase == Phase::Idle && !gOutside && controlReported(speedKmh, incline) && speedKmh > 0) {
    if (speedKmh < 1.0f) speedKmh = 1.0f;  // just starting: not a speed to keep
    if (cfg.fixedIncline()) incline = (int)lroundf(cfg.fixedInclinePct());
    return;
  }
  speedKmh = gOwn.speed(gTargetSpeed);
  incline = cfg.fixedIncline() ? (int)lroundf(cfg.fixedInclinePct()) : gOwn.incline(gTargetIncline);
}

bool controlReported(float& speedKmh, int& incline) {
  fitshow::Status s;
  uint32_t age;
  if (treadmillLastStatus(s, age) && age < 3000 && s.hasMetrics) {
    speedKmh = s.speedKmh();
    incline = cfg.fixedIncline() ? (int)lroundf(cfg.fixedInclinePct()) : s.incline;
    return true;
  }
  ftms::TreadmillData t;
  if (treadmillLastFtms(t, age) && age < 3000 && t.hasSpeed) {
    speedKmh = t.speedKmh;
    incline = cfg.fixedIncline() ? (int)lroundf(cfg.fixedInclinePct()) : (t.hasIncline ? (int)(t.inclinePct + 0.5f) : 0);
    return true;
  }
  return false;
}

const char* controlPhase() { return phaseName(gPhase); }
Phase controlPhaseNow() { return gPhase; }
bool controlInPause() {
  return gPhase == Phase::Paused || (gPhase == Phase::Stopping && gStopPause) || (gPhase == Phase::Starting && gResumed);
}
bool controlArmed() { return armed(); }
uint32_t controlArmedLeftS() { return armed() ? (gArmedUntil - millis()) / 1000 : 0; }
const String& controlLastEvent() { return gLastEvent; }
