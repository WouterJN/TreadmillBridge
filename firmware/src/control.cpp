#include "control.h"

#include <initializer_list>

#include "config.h"
#include "fitshow.h"
#include "ftms.h"
#include "log.h"
#include "relay.h"
#include "settings.h"
#include "treadmill.h"

namespace {

enum class Proto { None, FitShow, Ftms };
enum class Phase { Idle, Starting, Running, Stopping };

Proto gProto = Proto::None;
Phase gPhase = Phase::Idle;
uint32_t gPhaseSince = 0;
uint32_t gRunSince = 0;
uint32_t gArmedUntil = 0;
uint32_t gLastHeartbeat = 0;
int gStep = 0;           // sub-step within Starting
uint32_t gStepAt = 0;
float gTargetSpeed = 1.0f;
int gTargetIncline = 0;
bool gTargetSent = false;
int gStopTries = 0;
uint32_t gLastStopTx = 0;
bool gStopPause = false;
String gLastEvent = "idle";

const char* protoName(Proto p) { return p == Proto::FitShow ? "fitshow" : p == Proto::Ftms ? "ftms" : "none"; }
const char* phaseName(Phase p) {
  switch (p) {
    case Phase::Idle: return "idle";
    case Phase::Starting: return "starting";
    case Phase::Running: return "running";
    case Phase::Stopping: return "stopping";
  }
  return "?";
}

void setPhase(Phase p) {
  gPhase = p;
  gPhaseSince = millis();
}

void event(const String& e) {
  gLastEvent = e;
  logf("CONTROL: %s", e.c_str());
}

bool armed() { return gArmedUntil && (int32_t)(gArmedUntil - millis()) > 0; }

// Effective limits: the settings, but never above what the treadmill itself reports.
float maxSpeed() {
  float ts;
  int ti;
  return treadmillRange(ts, ti) && ts < cfg.maxSpeed ? ts : cfg.maxSpeed;
}
int maxIncline() {
  float ts;
  int ti;
  return treadmillRange(ts, ti) && ti < cfg.maxIncline ? ti : cfg.maxIncline;
}

float clampSpeed(float v) {
  if (v < 0.5f) v = 0.5f;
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

// ---- protocol commands ----

bool fsSend(std::initializer_list<uint8_t> bytes) {
  uint8_t b[fitshow::kMaxPayload];
  size_t n = 0;
  for (uint8_t x : bytes) b[n++] = x;
  return treadmillFitshowControl(b, n);
}

bool ftmsSend(std::initializer_list<uint8_t> bytes) {
  uint8_t b[20];
  size_t n = 0;
  for (uint8_t x : bytes) b[n++] = x;
  return treadmillFtmsControl(b, n);
}

void sendTarget() {
  if (gProto == Proto::FitShow) {
    // 53 02 <km/h x10> <incline>
    fsSend({fitshow::CMD_CONTROL, 0x02, (uint8_t)(gTargetSpeed * 10 + 0.5f), (uint8_t)gTargetIncline});
  } else if (gProto == Proto::Ftms) {
    uint16_t sp = (uint16_t)(gTargetSpeed * 100 + 0.5f);  // 0.01 km/h
    int16_t in = (int16_t)(gTargetIncline * 10);          // 0.1 %
    ftmsSend({0x02, (uint8_t)(sp & 0xFF), (uint8_t)(sp >> 8)});
    ftmsSend({0x03, (uint8_t)(in & 0xFF), (uint8_t)((uint16_t)in >> 8)});
  }
  gTargetSent = true;
}

void sendStop() {
  Proto p = gProto;
  if (p == Proto::None) p = treadmillHasFitshow() ? Proto::FitShow : Proto::Ftms;
  if (p == Proto::FitShow && treadmillHasFitshow()) {
    fsSend({fitshow::CMD_CONTROL, (uint8_t)(gStopPause ? 0x06 : 0x03)});  // 53 06 pause / 53 03 stop
  } else if (treadmillHasFtmsControl()) {
    ftmsSend({0x00});                                    // request control (harmless if already granted)
    ftmsSend({0x08, (uint8_t)(gStopPause ? 0x02 : 0x01)});  // stop/pause
  }
  gLastStopTx = millis();
  gStopTries++;
}

// ---- start sequence (called from controlLoop while Starting) ----

void stepStart(uint32_t now, float speed, bool running) {
  if (gProto == Proto::FitShow) {
    switch (gStep) {
      case 0:  // user data first, as the FitShow app and qdomyos-zwift do
        fsSend({fitshow::CMD_CONTROL, 0x00, 0x00, 0x00, 110, 30, 75, 170});
        gStep = 1;
        gStepAt = now;
        break;
      case 1:
        if (now - gStepAt > 400) {
          fsSend({fitshow::CMD_CONTROL, 0x01, 0, 0, 0, 0, 0, 0, 0, 0});  // start
          gStep = 2;
          gStepAt = now;
          event("start sent, waiting for countdown to finish");
        }
        break;
      case 2:
        // The controller ignores speed during the START countdown: wait for RUNNING.
        if (running) {
          sendTarget();
          gRunSince = now;
          setPhase(Phase::Running);
          event("running, target " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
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
        if (running || now - gStepAt > 4000) {
          sendTarget();
          gRunSince = now;
          setPhase(Phase::Running);
          event("running, target " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
        }
        break;
    }
  }
  (void)speed;
}

}  // namespace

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
  if (gPhase != Phase::Idle && gPhase != Phase::Stopping) controlStop(false, "disarmed");
  event("disarmed");
}

void controlHeartbeat() { gLastHeartbeat = millis(); }

bool controlStart(const String& proto, float speedKmh, String& error) {
  if (cfg.requireArm && !armed()) { error = "not armed"; return false; }
  if (!treadmillConnected()) { error = "treadmill not connected"; return false; }
  if (gPhase != Phase::Idle) { error = String("busy: ") + phaseName(gPhase); return false; }
  if (relayAppConnected()) { error = "FitShow app is connected via the relay: control from the app"; return false; }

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
  gTargetSent = false;
  gStep = 0;
  gStopTries = 0;
  gLastHeartbeat = millis();
  setPhase(Phase::Starting);
  event(String("START requested via ") + protoName(p) + ", " + String(gTargetSpeed, 1) + " km/h");
  return true;
}

bool controlSetTarget(float speedKmh, int incline, String& error) {
  // Arming is only needed to START; a running belt can always be adjusted.
  if (gPhase == Phase::Idle && relayAppConnected()) {
    // Workout started from the FitShow app: adjust speed/incline on the treadmill
    // directly with FitShow 53 02, the command the app itself uses. Start/stop stay with the app (STOP here works).
    float spd = 0;
    bool moving = false, running = false;
    if (!beltReport(spd, moving, running) || !running) { error = "no workout running in the FitShow app"; return false; }
    if (!treadmillHasFitshow()) { error = "treadmill has no FitShow service"; return false; }
    gTargetSpeed = clampSpeed(speedKmh);
    gTargetIncline = clampIncline(incline);
    fsSend({fitshow::CMD_CONTROL, 0x02, (uint8_t)(gTargetSpeed * 10 + 0.5f), (uint8_t)gTargetIncline});
    event("app workout: target " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
    return true;
  }
  if (gPhase != Phase::Running && gPhase != Phase::Starting) { error = "belt not started by the bridge"; return false; }
  gTargetSpeed = clampSpeed(speedKmh);
  gTargetIncline = clampIncline(incline);
  gLastHeartbeat = millis();
  if (gPhase == Phase::Running) sendTarget();  // while Starting it is sent once RUNNING
  event("target " + String(gTargetSpeed, 1) + " km/h incline " + String(gTargetIncline));
  return true;
}

void controlStop(bool pause, const char* reason) {
  gStopPause = pause;
  gStopTries = 0;
  setPhase(Phase::Stopping);
  sendStop();
  event(String(pause ? "PAUSE" : "STOP") + " (" + reason + ")");
}

void controlLoop() {
  if (gPhase == Phase::Idle) return;
  uint32_t now = millis();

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
    if (fresh && !moving && now - gPhaseSince > 1500) {
      event("belt stopped");
      setPhase(Phase::Idle);
      gProto = Proto::None;
    } else if (now - gLastStopTx > 2000) {
      if (gStopTries < 4) {
        sendStop();
      } else {
        event("stop not confirmed after 4 tries - use the console stop or the safety key");
        setPhase(Phase::Idle);
        gProto = Proto::None;
      }
    }
    return;
  }

  // ---- safety checks while Starting / Running ----
  if (cfg.autoStop && now - gLastHeartbeat > cfg.heartbeatS * 1000UL) return controlStop(false, "heartbeat lost");
  if (cfg.maxRunMin > 0 && gPhase == Phase::Running && now - gRunSince > cfg.maxRunMin * 60000UL)
    return controlStop(false, "max run time");
  if (fresh && speed > maxSpeed() + TEST_OVERSPEED_MARGIN_KMH)
    return controlStop(false, "overspeed reported by treadmill");
  if (gPhase == Phase::Starting && now - gPhaseSince > 20000) return controlStop(false, "did not reach RUNNING within 20 s");

  if (gPhase == Phase::Starting) stepStart(now, speed, running);

  // Stopped at the treadmill itself (console STOP, safety key, the app): give control back instead of staying
  // "running" forever (which also blocked the next Start and kept the HA heartbeat alive).
  static uint32_t stillSince = 0;
  if (gPhase == Phase::Running && now - gRunSince > 10000 && fresh && !moving) {  // not during the ramp-up
    if (!stillSince) stillSince = now;
    if (now - stillSince > 3000) {
      stillSince = 0;
      event("belt stopped at the treadmill");
      setPhase(Phase::Idle);
      gProto = Proto::None;
    }
  } else {
    stillSince = 0;
  }
}

String controlJson() {
  uint32_t now = millis();
  float speed = 0;
  bool moving = false, running = false;
  bool fresh = beltReport(speed, moving, running);
  String j = "{";
  j += "\"phase\":\"" + String(phaseName(gPhase)) + "\"";
  j += ",\"protocol\":\"" + String(protoName(gProto)) + "\"";
  j += ",\"armed\":" + String(armed() ? "true" : "false");
  j += ",\"armed_left_s\":" + String(armed() ? (gArmedUntil - now) / 1000 : 0);
  j += ",\"heartbeat_age_s\":" + String((now - gLastHeartbeat) / 1000);
  j += ",\"run_s\":" + String(gPhase == Phase::Running ? (now - gRunSince) / 1000 : 0);
  j += ",\"target_kmh\":" + String(gTargetSpeed, 1);
  j += ",\"target_incline\":" + String(gTargetIncline);
  j += ",\"reported_kmh\":" + (fresh ? String(speed, 2) : String("null"));
  j += ",\"last_event\":\"" + gLastEvent + "\"";
  j += ",\"limits\":{\"max_kmh\":" + String(maxSpeed(), 1) + ",\"max_incline\":" + String(maxIncline()) +
       ",\"max_run_s\":" + String(cfg.maxRunMin * 60) + ",\"heartbeat_s\":" + String(cfg.heartbeatS) + ",\"auto_stop\":" + (cfg.autoStop ? "true" : "false") +
       ",\"speed_presets\":\"" + cfg.speedPresets + "\",\"incline_presets\":\"" + cfg.inclinePresets + "\"" +
       ",\"start_kmh\":" + String(cfg.startSpeed, 1) + ",\"require_arm\":" + String(cfg.requireArm ? "true" : "false") +
       ",\"arm_s\":" + String(TEST_ARM_S) + "}";
  j += "}";
  return j;
}

float controlMaxSpeed() { return maxSpeed(); }
int controlMaxIncline() { return maxIncline(); }

bool controlReported(float& speedKmh, int& incline) {
  fitshow::Status s;
  uint32_t age;
  if (treadmillLastStatus(s, age) && age < 3000 && s.hasMetrics) {
    speedKmh = s.speedKmh();
    incline = s.incline;
    return true;
  }
  ftms::TreadmillData t;
  if (treadmillLastFtms(t, age) && age < 3000 && t.hasSpeed) {
    speedKmh = t.speedKmh;
    incline = t.hasIncline ? (int)(t.inclinePct + 0.5f) : 0;
    return true;
  }
  return false;
}

const char* controlPhase() { return phaseName(gPhase); }
bool controlArmed() { return armed(); }
uint32_t controlArmedLeftS() { return armed() ? (gArmedUntil - millis()) / 1000 : 0; }
String controlLastEvent() { return gLastEvent; }
