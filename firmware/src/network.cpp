#include "network.h"

#include <ArduinoOTA.h>
#include <DNSServer.h>
#include <esp_wifi.h>
#include <ESPmDNS.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>

#include "fitshow.h"
#include "ftms.h"
#include "config.h"
#include "control.h"
#include "live.h"
#include "safety.h"
#include "log.h"
#include "mqtt.h"
#include "program.h"
#include "dircon.h"
#include "relay.h"
#include "settings.h"
#include "stats.h"
#include "strava.h"
#include "health.h"
#include "hr.h"
#include "pod.h"
#include "treadmill.h"
#include "update.h"
#include "webui.h"
#include "strava_util.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

static const char* kHostname = "treadmill-bridge";
static const char* kWebUser = "admin";

static WebServer server(80);
static bool gStarted = false;
static bool gOtaStarted = false;
static void startServices();
String jsonEsc(const String& s);
static bool gApActive = false;  // Wi-Fi setup hotspot on
static String gApName;
static bool gUploadAuthorized = false;
static wl_status_t gLastWifi = WL_IDLE_STATUS;

// Device names come from the air: escape before putting them in HTML.
static String esc(const String& s) {
  String o;
  o.reserve(s.length());
  for (char c : s) {
    switch (c) {
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '&': o += "&amp;"; break;
      case '"': o += "&quot;"; break;
      default: o += c;
    }
  }
  return o;
}

static bool requireAuth();

// A gzipped page from webui.h (every browser unpacks it by itself).
// Translations for the pages (web/i18n): English text -> other language. No login needed (also used by /setup).
static void sendI18n(const uint8_t* gz, size_t len) {
  server.sendHeader("Content-Encoding", "gzip");
  server.sendHeader("Cache-Control", "no-cache");
  server.send_P(200, "application/json", (const char*)gz, len);
}

static void sendPage(const uint8_t* gz, size_t len) {
  server.sendHeader("Content-Encoding", "gzip");
  server.sendHeader("Cache-Control", "no-cache");
  server.send_P(200, "text/html", (const char*)gz, len);
}

// The dashboard (src/webui.h). It needs the password because it can control the belt.
static void handleRoot() {
  if (!requireAuth()) return;
  sendPage(kIndexHtmlGz, kIndexHtmlGzLen);
}

// ---------- JSON API + belt control ----------

// No admin password yet (first start): nothing that needs a login works until one is set at /setup.
// With the web login switched off (Settings → Web login) the pages open without a password; the password still
// exists for firmware updates from PlatformIO (OTA).
static bool authOk() {
  if (cfg.adminPass.length() == 0) return false;
  return !cfg.webLogin || server.authenticate(kWebUser, cfg.adminPass.c_str());
}

// A browser also sends a saved login when ANOTHER website makes the request (cross-site request forgery): a page
// on the internet could then start the belt. Commands (anything but GET) are refused when the browser says they come
// from another site (Origin, else Referer). Scripts and Home Assistant send neither and are not affected.
static bool sameSite(bool reply = true) {
  if (server.method() == HTTP_GET || server.method() == HTTP_HEAD) return true;
  String from = server.header("Origin");
  if (!from.length()) from = server.header("Referer");
  if (safety::sameSite(from.c_str(), server.hostHeader().c_str())) return true;
  logf("web: %s refused: sent from another website (%s)", server.uri().c_str(), from.c_str());
  if (reply) server.send(403, "application/json", "{\"ok\":false,\"error\":\"refused: the request came from another website\"}");
  return false;
}

// Every protected handler starts with this: same-site check, admin password set, login (unless switched off).
static bool requireAuth() {
  if (!sameSite()) return false;
  if (cfg.adminPass.length() == 0) {
    if (server.uri().startsWith("/api/")) {
      server.send(403, "application/json", "{\"ok\":false,\"error\":\"set an admin password first at /setup\"}");
    } else {
      server.sendHeader("Location", "/setup");
      server.send(302);
    }
    return false;
  }
  if (authOk()) return true;
  server.requestAuthentication();
  return false;
}

// Device names come from the air: escape before putting them in JSON.
String jsonEsc(const String& s) {
  String o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c >= 0x20) o += c;
  }
  return o;
}

static void sendJson(int code, const String& body) { server.send(code, "application/json", body); }

static String jsonErr(const String& e) { return "{\"ok\":false,\"error\":\"" + e + "\"}"; }

// Built every second (live push, page polling). Reserved once up front: growing a String by ~60 appends means as
// many reallocations, which fragment the small internal heap that Bluetooth and TLS also need.
static String statusJson() {
  String j;
  j.reserve(3072);
  j += "{\"version\":\"" FW_VERSION "\",\"chip\":\"" CHIP_NAME "\",\"uptime_s\":";
  j += String(millis() / 1000);
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"connected\":" + String(treadmillConnected() ? "true" : "false");
  j += ",\"fitshow\":" + String(treadmillHasFitshow() ? "true" : "false");
  j += ",\"ftms_control\":" + String(treadmillHasFtmsControl() ? "true" : "false");
  j += ",\"brand\":\"" + String(treadmillBrand()) + "\"";
  j += ",\"stop_by\":\"" + String(treadmillStopBy()) + "\"";
  j += ",\"app_connected\":" + String(relayAppConnected() ? "true" : "false");
  j += ",\"treadmill\":\"" + jsonEsc(treadmillStateText()) + "\"";
  j += ",\"relay\":\"" + jsonEsc(relayStateText()) + "\"";
  j += ",\"mqtt\":\"" + jsonEsc(mqttStateText()) + "\"";
  j += ",\"ip\":\"" + WiFi.localIP().toString() + "\"";
  j += ",\"heap\":" + String(ESP.getFreeHeap());  // internal RAM (what TLS and Bluetooth need)
  if (psramFound()) j += ",\"psram\":{\"size\":" + String(ESP.getPsramSize()) + ",\"free\":" + String(ESP.getFreePsram()) + "}";
  j += ",\"build\":\"" __DATE__ " " __TIME__ "\"";
  j += ",\"program\":" + programJson();
  j += ",\"dircon\":\"" + jsonEsc(dirconStateText()) + "\"";
  { int pw = estimatedPowerW(); if (pw >= 0) j += ",\"power_w\":" + String(pw); }
  if (cfg.debug) j += ",\"debug\":true";
  fitshow::Status s;
  uint32_t age;
  if (treadmillLastStatus(s, age)) {
    j += ",\"fitshow_status\":{\"state\":\"" + String(fitshow::stateName(s.state)) + "\",\"state_code\":" + String(s.state) +
         ",\"age_ms\":" + String(age);
    if (s.hasCode) j += ",\"code\":" + String(s.code);
    if (s.hasMetrics) {
      j += ",\"kmh\":" + String(s.speedKmh(), 1) + ",\"incline\":" + String((int)s.incline) +
           ",\"seconds\":" + String((unsigned)s.seconds) + ",\"distance_raw\":" + String((unsigned)s.distanceRaw) +
           ",\"kcal\":" + String((unsigned)s.kcal) + ",\"steps\":" + String((unsigned)s.steps) +
           ",\"hr\":" + String((unsigned)s.heartRate);
    }
    j += "}";
  }
  ftms::TreadmillData t;
  if (treadmillLastFtms(t, age)) {
    j += ",\"ftms_data\":{\"age_ms\":" + String(age);
    if (t.hasSpeed) j += ",\"kmh\":" + String(t.speedKmh, 2);
    if (t.hasIncline) j += ",\"incline_pct\":" + String(t.inclinePct, 1);
    if (t.hasDistance) j += ",\"distance_m\":" + String(t.distanceM);
    if (t.hasElapsed) j += ",\"seconds\":" + String((unsigned)t.elapsedS);
    if (t.hasEnergy) j += ",\"kcal\":" + String((unsigned)t.kcalTotal);
    if (t.hasHeartRate) j += ",\"hr\":" + String((unsigned)t.heartRate);
    if (t.hasAvgSpeed) j += ",\"avg_kmh\":" + String(t.avgSpeedKmh, 2);
    if (t.hasElevation) j += ",\"elev_m\":" + String(t.elevGainPosM / 10.0f, 1);
    if (t.hasEnergy && t.kcalPerHour != 0xFFFF) j += ",\"kcal_h\":" + String((unsigned)t.kcalPerHour);
    if (t.hasMet) j += ",\"met\":" + String(t.met, 1);
    if (t.hasRemaining) j += ",\"remaining_s\":" + String((unsigned)t.remainingS);
    if (t.hasForcePower) j += ",\"power_w\":" + String(t.powerW);
    j += "}";
  }
  String mach, train;
  if (treadmillFtmsStatus(mach, train))
    j += ",\"ftms_status\":{\"machine\":\"" + jsonEsc(mach) + "\",\"training\":\"" + jsonEsc(train) + "\"}";
  j += ",\"stats\":" + statsJson();
  {
    uint8_t b = 0;
    j += ",\"hr_strap\":{\"state\":\"" + hrStateText() + "\",\"bpm\":" + (hrBpm(b) ? String(b) : String("null")) + "}";
    uint8_t cad;
    int16_t pw;
    j += ",\"pod\":{\"state\":\"" + jsonEsc(podStateText()) + "\",\"cadence\":" + (podCadence(cad) ? String(cad) : String("null")) +
         ",\"power_w\":" + (podPower(pw) ? String(pw) : String("null")) + "}";
    j += ",\"clock\":\"" + (statsClockValid() ? statsIsoTime((uint32_t)::time(nullptr)) : String("not set")) + "\"";
  }
  j += ",\"maint\":" + statsMaintJson();
  j += ",\"update\":" + updateJson();
  j += ",\"live\":" + String(liveClients());
  j += ",\"zwift\":" + relayZwiftJson();
  j += ",\"control\":" + controlJson() + "}";
  return j;
}

static void handleApiStatus() {
  if (!requireAuth()) return;
  sendJson(200, statusJson());
}

static void handleApiLog() {
  if (!requireAuth()) return;
  uint32_t next = 0;
  String body = logSince((uint32_t)server.arg("since").toInt(), next);
  server.sendHeader("X-Log-Next", String(next));
  server.send(200, "text/plain; charset=utf-8", body);
}

static void handleArm() {
  if (!requireAuth()) return;
  controlArm();
  sendJson(200, "{\"ok\":true}");
}

static void handleDisarm() {
  controlDisarm();  // no password: disarming only makes things safer
  sendJson(200, "{\"ok\":true}");
}

static void handleHeartbeat() {
  if (!requireAuth()) return;
  controlHeartbeat();
  sendJson(200, "{\"ok\":true}");
}

static void handleStart() {
  if (!requireAuth()) return;
  String err;
  float speed = server.hasArg("speed") ? server.arg("speed").toFloat() : 0;
  if (!controlStart(server.arg("proto"), speed, err)) return sendJson(409, jsonErr(err));
  sendJson(200, "{\"ok\":true}");
}

static void handleResume() {
  if (!requireAuth()) return;
  String err;
  if (!controlResume(err)) return sendJson(409, jsonErr(err));
  sendJson(200, "{\"ok\":true}");
}

static void handleTarget() {
  if (!requireAuth()) return;
  String err;
  if (!controlSetTarget(server.arg("speed").toFloat(), server.arg("incline").toInt(), err))
    return sendJson(409, jsonErr(err));
  sendJson(200, "{\"ok\":true}");
}

static void handleStop() {
  // No password on purpose: stopping must always be possible.
  controlStop(server.arg("pause") == "1", "web/api request");
  sendJson(200, "{\"ok\":true}");
}

static void handleSettingsGet() {
  if (!requireAuth()) return;
  sendJson(200, settingsJson());
}

static void handleSettingsPost() {
  if (!requireAuth()) return;
  bool restart = false;
  String err;
  auto get = [](const char* k, String& v) -> bool {
    if (!server.hasArg(k)) return false;
    v = server.arg(k);
    return true;
  };
  if (!settingsUpdate(get, restart, err)) return sendJson(400, jsonErr(err));
  setenv("TZ", cfg.timezone.c_str(), 1);
  tzset();
  mqttRediscover();  // limits may have changed
  sendJson(200, String("{\"ok\":true,\"restart_needed\":") + (restart ? "true" : "false") + "}");
}

static bool idleForRestart(String& err) {
  if (strcmp(controlPhase(), "idle") != 0) { err = "the belt is controlled by the bridge: stop first"; return false; }
  if (relayAppConnected()) { err = "an app is connected: disconnect it first"; return false; }
  return true;
}

static void handleSettingsReset() {
  if (!requireAuth()) return;
  settingsReset();
  mqttRediscover();
  sendJson(200, "{\"ok\":true,\"restart_needed\":true}");
}

static void handleRestart() {
  if (!requireAuth()) return;
  String err;
  if (!idleForRestart(err)) return sendJson(409, jsonErr(err));
  sendJson(200, "{\"ok\":true}");
  logf("restart requested from the web page");
  delay(500);
  ESP.restart();
}

static void handleControlPage() {  // old test-control page: now part of the dashboard
  server.sendHeader("Location", "/");
  server.send(302);
}

static void handleSend() {
  if (!requireAuth()) return;
  if (!cfg.debug) {
    server.send(403, "text/plain", "turn on Settings - Debug first");
    return;
  }
  uint8_t payload[fitshow::kMaxPayload];
  size_t n = fitshow::parseHex(server.arg("hex").c_str(), payload, sizeof(payload));
  if (!n) {
    server.send(400, "text/plain", "bad hex, use e.g. 50 02");
    return;
  }
  String err;
  if (!treadmillSendPayload(payload, n, err)) {
    server.send(409, "text/plain", err);
    return;
  }
  server.sendHeader("Location", "/log");
  server.send(303);
}

static void handleUpdatePage() {
  if (!requireAuth()) return;
  server.send(200, "text/html",
              "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'></head><body>"
              "<h2>Firmware update</h2><p>Current: " FW_VERSION "</p>"
              "<form method='POST' action='/update' enctype='multipart/form-data'>"
              "<input type='file' name='firmware' accept='.bin'> <button>Upload</button></form>"
              "<p><small>Use .pio/build/esp32dev/firmware.bin</small></p></body></html>");
}

static void handleUpdateDone() {
  if (!gUploadAuthorized) return server.requestAuthentication();
  bool ok = !Update.hasError();
  server.sendHeader("Connection", "close");
  server.send(ok ? 200 : 500, "text/plain", ok ? "Update OK, rebooting..." : "Update FAILED, see /log");
  if (ok) {
    delay(500);
    ESP.restart();
  }
}

static void handleUpdateUpload() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    gUploadAuthorized = authOk() && sameSite(false);
    if (!gUploadAuthorized) return;
    logf("web update: receiving %s", up.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) logf("web update: begin failed: %s", Update.errorString());
  } else if (!gUploadAuthorized) {
    return;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) logf("web update: write failed: %s", Update.errorString());
  } else if (up.status == UPLOAD_FILE_END) {
    if (Update.end(true)) logf("web update: %u bytes OK", up.totalSize);
    else logf("web update: end failed: %s", Update.errorString());
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    logf("web update: aborted");
  }
}

// ---------- first-start setup page (Wi-Fi + admin password) ----------

static void handleSetupPage() {
  if (cfg.adminPass.length() && !requireAuth()) return;  // open only until a password exists
  sendPage(kSetupHtmlGz, kSetupHtmlGzLen);
}

static void handleWifiStatus() {
  if (cfg.adminPass.length() && !requireAuth()) return;
  sendJson(200, networkWifiJson());
}

static void handleWifiScan() {
  if (cfg.adminPass.length() && !requireAuth()) return;
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_FAILED) {
    WiFi.scanNetworks(true);  // async
    return sendJson(200, "{\"scanning\":true}");
  }
  if (n == WIFI_SCAN_RUNNING) return sendJson(200, "{\"scanning\":true}");
  String j = "{\"scanning\":false,\"networks\":[";
  int added = 0;
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    bool dup = false;
    for (int k = 0; k < i; k++) dup |= WiFi.SSID(k) == ssid;
    if (dup) continue;
    if (added++) j += ",";
    j += "{\"ssid\":\"" + jsonEsc(ssid) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
         ",\"open\":" + (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  j += "]}";
  WiFi.scanDelete();
  sendJson(200, j);
}

static void handleSetupSave() {
  bool first = cfg.adminPass.length() == 0;
  if (first && !sameSite()) return;
  if (!first && !requireAuth()) return;
  String admin = server.arg("admin_password");
  if (first && admin.length() < 8) return sendJson(400, jsonErr("choose an admin password of at least 8 characters"));
  if (admin.length() && admin.length() < 8) return sendJson(400, jsonErr("admin password: at least 8 characters"));
  String ssid = server.arg("ssid");
  String pass = server.arg("wifi_password");
  ssid.trim();
  if (ssid.length() > 32) return sendJson(400, jsonErr("network name too long"));
  if (pass.length() && (pass.length() < 8 || pass.length() > 63)) return sendJson(400, jsonErr("Wi-Fi password: 8–63 characters"));
  if (admin.length()) settingsSetAdminPassword(admin);
  if (ssid.length()) {
    settingsSetWifi(ssid, pass);
    WiFi.disconnect(false);
    WiFi.begin(ssid.c_str(), pass.c_str());
    logf("Wi-Fi: connecting to '%s' (from setup page)", ssid.c_str());
  }
  if (!gOtaStarted && cfg.adminPass.length()) {
    ArduinoOTA.setPassword(cfg.adminPass.c_str());
    ArduinoOTA.begin();
    gOtaStarted = true;
  }
  sendJson(200, "{\"ok\":true}");
}

// Captive portal: phones probe these URLs; while the hotspot is on, everything unknown goes to /setup.
static void handleNotFound() {
  if (gApActive && server.hostHeader() != WiFi.softAPIP().toString()) {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/setup");
    server.send(302);
    return;
  }
  server.send(404, "text/plain", "not found");
}

// Once Wi-Fi (or the hotspot) is up: OTA, mDNS, all web routes and the live push. The route list below is the
// whole web API; every handler checks the login itself (requireAuth), except STOP / pause / disarm and the first-start setup.
static void startServices() {
  ArduinoOTA.setHostname(kHostname);
  ArduinoOTA.onStart([]() { logf("OTA update starting"); });
  ArduinoOTA.onEnd([]() { logf("OTA update done, rebooting"); });
  ArduinoOTA.onError([](ota_error_t e) { logf("OTA error %u", (unsigned)e); });
  if (cfg.adminPass.length()) {
    ArduinoOTA.setPassword(cfg.adminPass.c_str());
    ArduinoOTA.begin();  // also starts mDNS as treadmill-bridge.local
    gOtaStarted = true;
  } else {
    logf("OTA: off until an admin password is set at /setup");
    MDNS.begin(kHostname);
  }
  MDNS.addService("http", "tcp", 80);
  dirconStartServices();

  server.on("/setup", HTTP_GET, handleSetupPage);
  server.on("/i18n/nl.json", HTTP_GET, []() { sendI18n(kI18nNlGz, kI18nNlGzLen); });
  server.on("/i18n/de.json", HTTP_GET, []() { sendI18n(kI18nDeGz, kI18nDeGzLen); });
  server.on("/api/setup", HTTP_POST, handleSetupSave);
  server.on("/api/wifi", HTTP_GET, handleWifiStatus);
  server.on("/api/wifi/scan", HTTP_GET, handleWifiScan);
  server.on("/api/pod/devices", HTTP_GET, []() {
    if (!requireAuth()) return;
    if (server.hasArg("scan")) podScanNow();
    sendJson(200, podCandidatesJson());
  });
  server.on("/api/hr/devices", HTTP_GET, []() {
    if (!requireAuth()) return;
    if (server.hasArg("scan")) hrScanNow();
    sendJson(200, hrCandidatesJson());
  });
  server.on("/api/treadmills", HTTP_GET, []() {
    if (!requireAuth()) return;
    sendJson(200, treadmillCandidatesJson());
  });
  // Treadmill report: everything needed to add support for an unknown treadmill, without IP addresses or Wi-Fi names.
  server.on("/api/report", HTTP_GET, []() {
    if (!requireAuth()) return;
    String r = "Treadmill Bridge " FW_VERSION " (" CHIP_NAME "), up " + String(millis() / 60000) + " min\n";
    r += "Memory: " + String(ESP.getFreeHeap() / 1024) + " kB free" +
         (psramFound() ? ", PSRAM " + String(ESP.getPsramSize() / 1024) + " kB (" + String(ESP.getFreePsram() / 1024) + " kB free)" : String(", no PSRAM")) + "\n";
    r += String("Settings: treadmill ") + (cfg.treadmillAddr.length() ? "chosen" : "first found") +
         ", app relay " + (cfg.relayEnabled ? "on" : "off") + ", FTMS for apps " + (cfg.ftmsMode ? "translate" : "auto") +
         ", footpod " + (cfg.footpod ? "on" : "off") + ", heart-rate strap " + (cfg.hrEnabled ? "on" : "off") + "\n";
    String crash = healthLastCrash();
    if (crash.length()) r += "Last crash: " + crash + "\n";
    r += treadmillReport();
    server.send(200, "text/plain; charset=utf-8", r);
  });
  server.on("/api/nearby", HTTP_GET, []() {
    if (!requireAuth()) return;
    sendJson(200, treadmillNearbyJson());
  });
  server.on("/api/inspect", HTTP_POST, []() {
    if (!requireAuth()) return;
    String err;
    if (!treadmillInspect(server.arg("address"), err)) return sendJson(409, jsonErr(err));
    sendJson(200, "{\"ok\":true}");
  });
  for (const char* u : {"/generate_204", "/gen_204", "/hotspot-detect.html", "/connecttest.txt", "/ncsi.txt"})
    server.on(u, []() {
      server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/setup");
      server.send(302);
    });
  server.onNotFound(handleNotFound);

  server.on("/", handleRoot);
  // Everything needs the admin login, except STOP / pause / disarm (stopping must always be possible) and the
  // setup page while no password exists yet.
  server.on("/log", []() {
    if (!requireAuth()) return;
    server.send(200, "text/plain; charset=utf-8", logDump());
  });
  server.on("/services", []() {
    if (!requireAuth()) return;
    server.send(200, "text/plain; charset=utf-8", treadmillServices());
  });
  server.on("/send", handleSend);
  server.on("/control", HTTP_GET, handleControlPage);
  server.on("/api/status", HTTP_GET, handleApiStatus);
  server.on("/api/log", HTTP_GET, handleApiLog);
  server.on("/api/live/token", HTTP_GET, []() {
    if (!requireAuth()) return;
    sendJson(200, "{\"port\":" + String(kLivePort) + ",\"token\":\"" + liveNewToken() + "\"}");
  });
  server.on("/api/control/arm", HTTP_POST, handleArm);
  server.on("/api/control/disarm", HTTP_POST, handleDisarm);
  server.on("/api/control/heartbeat", HTTP_POST, handleHeartbeat);
  server.on("/api/control/start", HTTP_POST, handleStart);
  server.on("/api/control/target", HTTP_POST, handleTarget);
  server.on("/api/control/stop", HTTP_POST, handleStop);
  server.on("/api/control/resume", HTTP_POST, handleResume);
  programRegisterApi(server, requireAuth);
  server.on("/api/settings", HTTP_GET, handleSettingsGet);
  server.on("/api/settings", HTTP_POST, handleSettingsPost);
  server.on("/api/settings/reset", HTTP_POST, handleSettingsReset);
  server.on("/api/restart", HTTP_POST, handleRestart);
  server.on("/api/history", HTTP_GET, []() {
    if (!requireAuth()) return;
    sendJson(200, statsHistoryJson());
  });
  server.on("/api/history.csv", HTTP_GET, []() {
    if (!requireAuth()) return;
    server.sendHeader("Content-Disposition", "attachment; filename=treadmill-workouts.csv");
    server.send(200, "text/csv", statsHistoryCsv());
  });
  server.on("/api/stats/reset", HTTP_POST, []() {
    if (!requireAuth()) return;
    statsReset();
    sendJson(200, "{\"ok\":true}");
  });
  server.on("/api/stats/set", HTTP_POST, []() {
    if (!requireAuth()) return;
    // empty or missing field = keep that total
    auto val = [](const char* k) { String v = server.arg(k); v.trim(); return v.length() ? v.toDouble() : -1.0; };
    double km = val("km"), kcal = val("kcal"), h = val("hours");
    if (km > 1e6 || kcal > 1e8 || h > 100000) return sendJson(400, jsonErr("values out of range"));
    statsSet(km, kcal, h);
    sendJson(200, "{\"ok\":true}");
  });
  server.on("/api/maintenance/done", HTTP_POST, []() {
    if (!requireAuth()) return;
    statsMaintDone();
    mqttRediscover();
    sendJson(200, "{\"ok\":true}");
  });
  server.on("/api/workout.tcx", HTTP_GET, []() {
    if (!requireAuth()) return;
    uint32_t start = strtoul(server.arg("start").c_str(), nullptr, 10);
    String name = "treadmill-" + statsIsoTime(start).substring(0, 16) + ".tcx";
    name.replace(":", "");
    name.replace("T", "-");
    bool begun = false;
    bool ok = statsTcx(start, [&](const String& part) {
      if (!begun) {
        server.sendHeader("Content-Disposition", "attachment; filename=" + name);
        server.setContentLength(CONTENT_LENGTH_UNKNOWN);
        server.send(200, "application/vnd.garmin.tcx+xml", "");
        begun = true;
      }
      server.sendContent(part);
    });
    if (!ok && !begun) return sendJson(404, jsonErr("no track stored for this workout"));
    server.sendContent("");  // end of chunked reply
  });
  server.on("/api/workout.fit", HTTP_GET, []() {
    if (!requireAuth()) return;
    uint32_t start = strtoul(server.arg("start").c_str(), nullptr, 10);
    size_t size = 0;
    if (!statsFitSize(start, size)) return sendJson(404, jsonErr("no track stored for this workout"));
    String name = "treadmill-" + statsIsoTime(start).substring(0, 16) + ".fit";
    name.replace(":", "");
    name.replace("T", "-");
    server.sendHeader("Content-Disposition", "attachment; filename=" + name);
    server.setContentLength(size);
    server.send(200, "application/vnd.ant.fit", "");
    WiFiClient c = server.client();
    statsFit(start, size, [&](const uint8_t* p, size_t n) { c.write(p, n); });
  });
  server.on("/api/backup", HTTP_GET, []() {
    if (!requireAuth()) return;
    String j = "{\"backup\":\"treadmill-bridge\",\"firmware\":\"" FW_VERSION "\",\"created\":\"" +
               (statsClockValid() ? statsIsoTime((uint32_t)::time(nullptr)) : String("")) + "\",\n\"settings\":" +
               settingsBackupJson() + ",\n\"stats\":" + statsBackupJson() + "}\n";
    server.sendHeader("Content-Disposition", "attachment; filename=treadmill-bridge-backup.json");
    server.send(200, "application/json", j);
  });
  server.on("/api/restore", HTTP_POST, []() {
    if (!requireAuth()) return;
    String body = server.arg("plain");
    String kind;
    if (!jsonValue(body, "backup", kind) || kind != "treadmill-bridge") return sendJson(400, jsonErr("this is not a Treadmill Bridge backup file"));
    int st = body.indexOf("\"stats\"");
    String settingsPart = st > 0 ? body.substring(0, st) : body;  // keep the stats keys out of the settings
    bool restart = false;
    String err;
    if (!settingsFromJson(settingsPart, restart, err)) return sendJson(400, jsonErr("settings: " + err));
    bool counters = server.arg("counters") == "1" && st > 0;
    if (counters && !statsRestoreJson(body.substring(st))) return sendJson(400, jsonErr("counters missing in the file"));
    setenv("TZ", cfg.timezone.c_str(), 1);
    tzset();
    mqttRediscover();
    logf("backup restored (settings%s)", counters ? " + counters" : "");
    sendJson(200, String("{\"ok\":true,\"restart_needed\":") + (restart ? "true" : "false") + "}");
  });
  server.on("/api/update/check", HTTP_POST, []() {
    if (!requireAuth()) return;
    String err;
    if (!updateCheckNow(err)) return sendJson(409, jsonErr(err));
    sendJson(200, "{\"ok\":true}");
  });
  server.on("/api/update/install", HTTP_POST, []() {
    if (!requireAuth()) return;
    String err;
    if (!updateInstall(err)) return sendJson(409, jsonErr(err));
    sendJson(200, "{\"ok\":true}");
  });
  // One finished workout (history chart), and deleting one
  server.on("/api/workout.json", HTTP_GET, []() {
    if (!requireAuth()) return;
    String j = statsWorkoutJson(strtoul(server.arg("start").c_str(), nullptr, 10));
    if (!j.length()) return sendJson(404, jsonErr("workout not found"));
    sendJson(200, j);
  });
  server.on("/api/history/delete", HTTP_POST, []() {
    if (!requireAuth()) return;
    if (!statsDeleteWorkout(strtoul(server.arg("start").c_str(), nullptr, 10)))
      return sendJson(404, jsonErr("workout not found"));
    sendJson(200, "{\"ok\":true}");
  });
  // Graph: the current workout, so a page opened mid-workout shows it from the start
  server.on("/api/track", HTTP_GET, []() {
    if (!requireAuth()) return;
    sendJson(200, statsTrackJson());
  });
  // ---- Strava ----
  server.on("/api/strava", HTTP_GET, []() {
    if (!requireAuth()) return;
    sendJson(200, stravaJson());
  });
  // which service: ?to=strava|icu|runalyze|sporttracks|smashrun|webhook|notify (default strava)
  auto svcArg = [](UploadSvc& svc) -> bool {
    String to = server.arg("to");
    if (!to.length()) { svc = SVC_STRAVA; return true; }
    if (uploadSvcFromName(to, svc)) return true;
    sendJson(400, jsonErr("unknown service"));
    return false;
  };
  server.on("/api/strava/connect", HTTP_POST, [svcArg]() {
    if (!requireAuth()) return;
    UploadSvc svc;
    if (!svcArg(svc)) return;
    String url, err;
    if (!stravaAuthorizeUrl(svc, server.arg("redirect"), url, err)) return sendJson(409, jsonErr(err));
    sendJson(200, "{\"ok\":true,\"url\":\"" + jsonEsc(url) + "\"}");
  });
  server.on("/api/strava/code", HTTP_POST, [svcArg]() {  // the pasted address (when the service cannot send the browser back)
    if (!requireAuth()) return;
    UploadSvc svc;
    if (!svcArg(svc)) return;
    int s = svc;
    String err;
    if (!stravaSetCode(s, server.arg("code"), err)) return sendJson(409, jsonErr(jsonEsc(err)));
    sendJson(200, "{\"ok\":true}");
  });
  // the services send the browser back here after approving (Strava: /strava, SportTracks / Smashrun: /oauth)
  auto callback = []() {
    if (!requireAuth()) return;
    String q = "?";
    for (const char* k : {"state", "code", "scope", "error"})
      if (server.hasArg(k)) q += String(k) + "=" + bridge::urlEncode(server.arg(k).c_str()).c_str() + "&";
    String err;
    int svc = -1;
    bool ok = stravaSetCode(svc, q, err);
    String to = svc == SVC_SPORTTRACKS ? "sporttracks" : svc == SVC_SMASHRUN ? "smashrun" : "strava";
    server.sendHeader("Location", ok ? "/?connected=" + to + "#settings"
                                     : "/?connected=" + to + "&error=" + String(bridge::urlEncode(err.c_str()).c_str()) + "#settings");
    server.send(302);
  };
  server.on("/strava", HTTP_GET, callback);
  server.on("/oauth", HTTP_GET, callback);
  server.on("/api/strava/upload", HTTP_POST, [svcArg]() {
    if (!requireAuth()) return;
    UploadSvc svc;
    if (!svcArg(svc)) return;
    String err;
    if (!stravaUpload(svc, strtoul(server.arg("start").c_str(), nullptr, 10), err)) return sendJson(409, jsonErr(err));
    sendJson(200, "{\"ok\":true}");
  });
  server.on("/api/strava/disconnect", HTTP_POST, [svcArg]() {
    if (!requireAuth()) return;
    UploadSvc svc;
    if (!svcArg(svc)) return;
    stravaDisconnect(svc);
    sendJson(200, "{\"ok\":true}");
  });
  server.on("/api/diag/tls", HTTP_POST, []() {  // diagnostic: one HTTPS connection with Bluetooth on (no upload)
    if (!requireAuth()) return;
    String json, err;
    if (!stravaTlsTest(server.arg("to"), server.arg("roots") == "all", json, err)) return sendJson(409, jsonErr(err));
    sendJson(200, json);
  });
  server.on("/update", HTTP_GET, handleUpdatePage);
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpdateUpload);
  server.begin();
  static const char* kHeaders[] = {"Origin", "Referer"};
  server.collectHeaders(kHeaders, 2);  // for sameSite(); after begin(), which clears the list
  liveBegin(statusJson);
  gStarted = true;
  logf("web: http://%s/ or http://%s.local/", WiFi.localIP().toString().c_str(), kHostname);
}

// ---------- Wi-Fi: station, with a setup hotspot as fallback ----------
//
// - Connects with the network from the settings, or (if none) the one stored in the ESP32 by an earlier firmware.
// - No network configured, or no connection for kApFallbackMs: starts the open hotspot "TreadmillBridge-XXXX"
//   with a captive portal (any address opens /setup). The station keeps trying in the background.
// - Once connected again and nobody uses the hotspot, the hotspot is switched off.

static const uint32_t kApFallbackMs = 45000;
static const uint32_t kApOffAfterConnectMs = 60000;
static DNSServer gDns;
static uint32_t gLastConnected = 0;   // last time the station was connected (or boot)
static uint32_t gConnectedSince = 0;
static uint32_t gLastRetry = 0;

static bool haveStoredWifi() {
  if (cfg.wifiSsid.length()) return true;
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return false;
  return conf.sta.ssid[0] != 0;
}

static void startAp() {
  if (gApActive) return;
  uint64_t mac = ESP.getEfuseMac();
  char name[32];
  snprintf(name, sizeof(name), "TreadmillBridge-%04X", (unsigned)((mac >> 32) & 0xFFFF));
  gApName = name;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(name);  // open: the setup page itself is protected once an admin password exists
  delay(100);
  gDns.start(53, "*", WiFi.softAPIP());
  gApActive = true;
  logf("Wi-Fi setup hotspot '%s' started: connect and open http://%s/setup", name, WiFi.softAPIP().toString().c_str());
  if (!gStarted) startServices();
}

static void stopAp() {
  if (!gApActive) return;
  gDns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  gApActive = false;
  logf("Wi-Fi setup hotspot stopped");
}

static void beginStation() {
  // Scan all channels and take the STRONGEST access point of the network (default: the first one found,
  // which with several access points can be a far one).
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  if (cfg.wifiSsid.length()) {
    WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
    logf("Wi-Fi: connecting to '%s'", cfg.wifiSsid.c_str());
    return;
  }
  // No network in the settings: reuse the credentials an earlier firmware stored in the ESP32.
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK && conf.sta.ssid[0]) {
    char ssid[33] = {0}, pass[65] = {0};
    memcpy(ssid, conf.sta.ssid, 32);
    memcpy(pass, conf.sta.password, 64);
    WiFi.begin(ssid, pass);
    logf("Wi-Fi: connecting to stored network '%s' (strongest access point)", ssid);
  } else {
    WiFi.begin();
    logf("Wi-Fi: connecting with the network stored in the ESP32");
  }
}

// Roam check: the ESP32 does not roam by itself and an automatic reconnect can end up on a far access point.
// Shortly after connecting and then every 10 minutes (only while the belt and the app are idle): scan, and if an
// access point of the same network is clearly stronger, connect to that one (Wi-Fi drops for a few seconds).
static uint32_t gNextRoamCheck = 0;
static bool gRoamScanning = false;

static bool stationCredentials(String& ssid, String& pass) {
  if (cfg.wifiSsid.length()) { ssid = cfg.wifiSsid; pass = cfg.wifiPass; return true; }
  wifi_config_t conf;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || !conf.sta.ssid[0]) return false;
  char s[33] = {0}, p[65] = {0};
  memcpy(s, conf.sta.ssid, 32);
  memcpy(p, conf.sta.password, 64);
  ssid = s;
  pass = p;
  return true;
}

static void roamLoop(uint32_t now) {
  if (WiFi.status() != WL_CONNECTED || gApActive) return;
  bool idle = !strcmp(controlPhase(), "idle") && !relayAppConnected();
  if (!gRoamScanning) {
    if (!idle || (int32_t)(now - gNextRoamCheck) < 0) return;
    if (WiFi.scanComplete() == WIFI_SCAN_RUNNING) return;  // someone else is scanning (setup page)
    WiFi.scanDelete();
    if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) { gNextRoamCheck = now + 60000; return; }
    gRoamScanning = true;
    return;
  }
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  gRoamScanning = false;
  gNextRoamCheck = now + 600000;
  if (n <= 0) return;
  String cur = WiFi.SSID(), curBssid = WiFi.BSSIDstr();
  int curRssi = WiFi.RSSI(), best = -1;
  for (int i = 0; i < n; i++)
    if (WiFi.SSID(i) == cur && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best))) best = i;
  if (best >= 0 && WiFi.BSSIDstr(best) != curBssid && WiFi.RSSI(best) > curRssi + 12 && idle) {
    String ssid, pass;
    if (stationCredentials(ssid, pass) && ssid == cur) {
      logf("Wi-Fi: switching to a stronger access point %s (%d dBm, now %d dBm on %s)", WiFi.BSSIDstr(best).c_str(),
           WiFi.RSSI(best), curRssi, curBssid.c_str());
      uint8_t bssid[6];
      memcpy(bssid, WiFi.BSSID(best), 6);
      int ch = WiFi.channel(best);
      WiFi.scanDelete();
      WiFi.begin(ssid.c_str(), pass.c_str(), ch, bssid);
      return;
    }
  }
  WiFi.scanDelete();
}

void networkSetup() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(kHostname);
  WiFi.setAutoReconnect(true);
  gLastConnected = millis();
  if (!haveStoredWifi()) {
    logf("Wi-Fi: no network configured");
    startAp();
  }
  beginStation();  // always try: harmless when nothing is stored
}

void networkLoop() {
  uint32_t now = millis();
  wl_status_t st = WiFi.status();
  if (st != gLastWifi) {
    gLastWifi = st;
    if (st == WL_CONNECTED) {
      logf("Wi-Fi connected to '%s', IP %s", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
      gConnectedSince = now;
      gNextRoamCheck = now + 30000;
      // Clock for the workout history: the router first (usually also an NTP server), then the public pool.
      configTzTime(cfg.timezone.c_str(), WiFi.gatewayIP().toString().c_str(), "pool.ntp.org");
      if (!gStarted) startServices();
    } else {
      logf("Wi-Fi status %d", (int)st);
    }
  }
  if (st == WL_CONNECTED) {
    gLastConnected = now;
    if (gApActive && now - gConnectedSince > kApOffAfterConnectMs && WiFi.softAPgetStationNum() == 0) stopAp();
  } else {
    if (!gApActive && now - gLastConnected > kApFallbackMs) {
      logf("Wi-Fi: no connection for %u s", (unsigned)(kApFallbackMs / 1000));
      startAp();
    }
    // Keep trying in the background, but not while someone is using the hotspot (retries hop channels).
    if (gApActive && haveStoredWifi() && WiFi.softAPgetStationNum() == 0 && now - gLastRetry > 30000) {
      gLastRetry = now;
      beginStation();
    }
  }
  roamLoop(now);
  if (gApActive) gDns.processNextRequest();
  if (gStarted) {
    if (gOtaStarted) ArduinoOTA.handle();
    liveLoop();
    server.handleClient();
  }
}

String networkWifiJson() {
  String j = "{\"connected\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false");
  j += ",\"ssid\":\"" + jsonEsc(WiFi.SSID()) + "\",\"ip\":\"" + WiFi.localIP().toString() + "\"";
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"hotspot\":" + String(gApActive ? "true" : "false");
  j += ",\"hotspot_name\":\"" + gApName + "\"";
  j += ",\"password_set\":" + String(cfg.adminPass.length() ? "true" : "false") + "}";
  return j;
}
