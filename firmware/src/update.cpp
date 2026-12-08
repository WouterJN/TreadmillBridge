#include "update.h"

#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "config.h"
#include "control.h"
#include "log.h"
#include "relay.h"
#include "settings.h"
#include "stats.h"
#include "update_ca.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

namespace {

enum Job : uint8_t { JOB_NONE = 0, JOB_CHECK = 1, JOB_INSTALL = 2 };
Preferences prefs;  // NVS "upd": job, latest, asset, page, state, checked (epoch)
String gLatest, gAsset, gPage, gState = "not checked yet";
uint32_t gChecked = 0;
uint32_t gRestartAt = 0;  // millis: restart into update mode (after the web reply went out)
Job gPending = JOB_NONE;

// "v0.13.2" / "0.13.2" -> comparable number
uint32_t versionNum(const String& v) {
  int a = 0, b = 0, c = 0;
  sscanf(v.c_str() + (v.startsWith("v") ? 1 : 0), "%d.%d.%d", &a, &b, &c);
  return (uint32_t)a * 1000000 + b * 1000 + c;
}

String field(const String& j, const char* key, int from = 0) {
  String k = String("\"") + key + "\":\"";
  int p = j.indexOf(k, from);
  if (p < 0) return "";
  p += k.length();
  int e = j.indexOf('"', p);
  return e > p ? j.substring(p, e) : "";
}

void save() {
  prefs.begin("upd", false);
  prefs.putString("latest", gLatest);
  prefs.putString("asset", gAsset);
  prefs.putString("page", gPage);
  prefs.putString("state", gState);
  prefs.putUInt("checked", gChecked);
  prefs.end();
}

void setJob(Job j) {
  prefs.begin("upd", false);
  prefs.putUChar("job", j);
  prefs.end();
}

void setState(String s) {
  s.replace("\"", "'");
  s.replace("\\", "/");
  gState = s;
}

String tlsError(WiFiClientSecure& tls) {
  char b[100] = "";
  tls.lastError(b, sizeof(b));
  return String(b);
}

bool doCheck() {
  WiFiClientSecure tls;
  tls.setCACert(kUpdateRootCAs);
  tls.setHandshakeTimeout(20);
  HTTPClient http;
  http.setUserAgent("TreadmillBridge/" FW_VERSION);
  http.setTimeout(15000);
  if (!http.begin(tls, "https://api.github.com/repos/" UPDATE_REPO "/releases/latest")) { setState("check failed: no connection"); return false; }
  http.addHeader("Accept", "application/vnd.github+json");
  int code = http.GET();
  if (code != 200) {
    String e = code < 0 ? HTTPClient::errorToString(code) + " (" + tlsError(tls) + ")" : "HTTP " + String(code);
    setState("check failed: " + e);
    logf("UPDATE: check failed: %s", e.c_str());
    http.end();
    return false;
  }
  String j = http.getString();
  http.end();
  String tag = field(j, "tag_name");
  if (!tag.length()) { setState("check failed: no release found"); return false; }
  String asset;
  for (int p = 0; (p = j.indexOf("\"browser_download_url\":\"", p)) >= 0; p++) {
    String u = field(j, "browser_download_url", p);
    if (u.endsWith("/treadmill-bridge-ota.bin")) { asset = u; break; }
  }
  gLatest = tag.startsWith("v") ? tag.substring(1) : tag;
  gAsset = asset;
  gPage = field(j, "html_url");
  gChecked = (uint32_t)time(nullptr);
  bool newer = versionNum(gLatest) > versionNum(FW_VERSION);
  setState(newer ? (asset.length() ? "update available" : "update available, but the release has no treadmill-bridge-ota.bin")
                 : "up to date");
  logf("UPDATE: latest release %s, running %s%s", gLatest.c_str(), FW_VERSION, newer ? " -> update available" : "");
  return true;
}

void doInstall() {
  logf("UPDATE: downloading %s", gAsset.c_str());
  WiFiClientSecure tls;
  tls.setCACert(kUpdateRootCAs);
  tls.setHandshakeTimeout(20);
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  t_httpUpdate_return r = httpUpdate.update(tls, gAsset);
  if (r == HTTP_UPDATE_OK) {
    setState("installed " + gLatest);
    logf("UPDATE: installed %s", gLatest.c_str());
  } else {
    String e = httpUpdate.getLastErrorString() + " (" + tlsError(tls) + ")";
    setState("install failed: " + e);
    logf("UPDATE: install FAILED: %s", e.c_str());
  }
}

bool idleEnough(String& err) {
  if (strcmp(controlPhase(), "idle") != 0) { err = "the belt is controlled by the bridge: stop first"; return false; }
  if (relayAppConnected()) { err = "an app is connected: disconnect it first"; return false; }
  if (statsWorkoutActive()) { err = "a workout is running: wait until it has ended"; return false; }
  return true;
}

bool request(Job j, String& err) {
  if (gPending != JOB_NONE) { err = "already restarting for an update job"; return false; }
  if (WiFi.status() != WL_CONNECTED) { err = "no Wi-Fi"; return false; }
  if (!idleEnough(err)) return false;
  setJob(j);
  gPending = j;
  gRestartAt = millis() + 1500;
  logf("UPDATE: restarting into update mode to %s", j == JOB_CHECK ? "check for updates" : "install the update");
  return true;
}

}  // namespace

void updateSetup() {
  prefs.begin("upd", true);
  gLatest = prefs.getString("latest", "");
  gAsset = prefs.getString("asset", "");
  gPage = prefs.getString("page", "");
  gState = prefs.getString("state", "not checked yet");
  gChecked = prefs.getUInt("checked", 0);
  prefs.end();
  // after an install the stored state would be stale: recompute against the running version
  if (gLatest.length() && !gState.startsWith("check failed") && !gState.startsWith("install failed"))
    gState = versionNum(gLatest) > versionNum(FW_VERSION) ? "update available" : "up to date";
}

bool updateModePending() {
  prefs.begin("upd", true);
  uint8_t j = prefs.getUChar("job", JOB_NONE);
  prefs.end();
  return j != JOB_NONE;
}

void updateModeRun() {
  prefs.begin("upd", true);
  Job job = (Job)prefs.getUChar("job", JOB_NONE);
  prefs.end();
  setJob(JOB_NONE);  // first: a crash here must not loop
  logf("UPDATE MODE: %s (no Bluetooth meanwhile)", job == JOB_INSTALL ? "installing" : "checking");
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("treadmill-bridge");
  if (cfg.wifiSsid.length()) WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
  else WiFi.begin();
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 30000) delay(200);
  if (WiFi.status() != WL_CONNECTED) {
    setState("check failed: no Wi-Fi in update mode");
  } else {
    configTzTime(cfg.timezone.c_str(), WiFi.gatewayIP().toString().c_str(), "pool.ntp.org");
    while (time(nullptr) < 1700000000 && millis() - t0 < 45000) delay(200);  // certificates need the date
    if (time(nullptr) < 1700000000) setState("check failed: clock not set (no NTP)");
    else if (doCheck() && job == JOB_INSTALL) {
      if (versionNum(gLatest) > versionNum(FW_VERSION) && gAsset.length()) doInstall();
      else setState("install skipped: no newer firmware");
    }
  }
  save();
  logf("UPDATE MODE: done (%s), restarting", gState.c_str());
  delay(500);
  ESP.restart();
  for (;;) delay(1000);
}

void updateLoop() {
  if (gRestartAt && (int32_t)(millis() - gRestartAt) >= 0) {
    delay(200);
    ESP.restart();
  }
  // weekly automatic check: Sunday night ~03:30 local time, only while idle
  static uint32_t lastTry = 0;
  if (!cfg.updateCheck || gPending != JOB_NONE || millis() - lastTry < 60000) return;
  lastTry = millis();
  time_t now = time(nullptr);
  if (now < 1700000000) return;
  struct tm lt;
  localtime_r(&now, &lt);
  bool window = lt.tm_wday == 0 && lt.tm_hour == 3 && lt.tm_min >= 30;
  if (window && (uint32_t)now - gChecked > 6UL * 86400) {
    String err;
    if (!request(JOB_CHECK, err)) logf("UPDATE: weekly check postponed: %s", err.c_str());
  }
}

bool updateCheckNow(String& error) { return request(JOB_CHECK, error); }

bool updateInstall(String& error) {
  if (!updateAvailable()) { error = "no newer firmware found (check first)"; return false; }
  return request(JOB_INSTALL, error);
}

bool updateAvailable() { return gLatest.length() && gAsset.length() && versionNum(gLatest) > versionNum(FW_VERSION); }
String updateLatest() { return gLatest; }
String updateReleaseUrl() { return gPage; }
bool updateBusy() { return gPending != JOB_NONE; }

String updateJson() {
  String j = "{\"current\":\"" FW_VERSION "\",\"latest\":\"" + gLatest + "\",\"state\":\"" +
             (gPending ? String(gPending == JOB_CHECK ? "restarting to check…" : "restarting to install…") : gState) +
             "\",\"release_url\":\"" + gPage + "\",\"auto\":" + (cfg.updateCheck ? "true" : "false") + ",\"repo\":\"" UPDATE_REPO "\"";
  if (gChecked) j += ",\"checked\":\"" + statsIsoTime(gChecked) + "\"";
  j += String(",\"available\":") + (updateAvailable() ? "true" : "false") + ",\"busy\":" + (gPending ? "true" : "false") + "}";
  return j;
}
