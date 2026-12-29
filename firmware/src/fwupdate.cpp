#include "fwupdate.h"

#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "config.h"
#include "control.h"
#include "dircon.h"
#include "json.h"
#include "log.h"
#include "network.h"
#include "relay.h"
#include "settings.h"
#include "stats.h"
#include "release_pick.h"
#include "treadmill.h"
#include "update_due.h"
#include "ca.h"
#include "version.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

bool updateIdleEnough(String& err) {
  if (!controlIdle()) { err = "the belt is controlled by the bridge: stop first"; return false; }
  if (relayAppConnected()) { err = "an app is connected: disconnect it first"; return false; }
  if (statsWorkoutActive()) { err = "a workout is running: wait until it has ended"; return false; }
  return true;
}

namespace {

enum Job : uint8_t { JOB_NONE = 0, JOB_CHECK = 1, JOB_INSTALL = 2 };
Preferences prefs;  // NVS "upd": job, latest, asset, page, state, checked (epoch)
String gLatest, gAsset, gPage, gState = "not checked yet";
uint32_t gChecked = 0, gTried = 0;  // epoch: last check that worked, last automatic try
uint32_t gRestartAt = 0;  // millis: restart into update mode (after the web reply went out)
Job gPending = JOB_NONE;

// v is newer than the running firmware (and allowed by the channel: pre-releases only with the beta setting)
bool isNewer(const String& v) {
  if (!v.length()) return false;
  if (!cfg.updateBeta && bridge::versionIsPrerelease(v.c_str())) return false;
  return bridge::versionCompare(v.c_str(), FW_VERSION) > 0;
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

// Collects an HTTP answer in a std::string, without a second copy of it in memory.
class StringSink : public Stream {
 public:
  explicit StringSink(std::string& out) : out_(out) {}
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* p, size_t n) override {
    if (out_.size() + n > out_.capacity()) return 0;  // longer than announced: never grow (that needs a copy)
    out_.append((const char*)p, n);
    return n;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}

 private:
  std::string& out_;
};

// GitHub answers with about 20 kB per release, so never ask for a list: that does not fit in the memory of an ESP32
// (8 releases, 120 kB, crashed the check; 3 releases, 66 kB, were refused as too large). Stable channel: the latest
// release. Beta channel: the newest one, which can be a pre-release.
const char* releasesUrl() {
  return cfg.updateBeta ? "https://api.github.com/repos/" UPDATE_REPO "/releases?per_page=1"
                        : "https://api.github.com/repos/" UPDATE_REPO "/releases/latest";
}

bool doCheck() {
  const String roots = caBundle(kUpdateRoots);
  WiFiClientSecure tls;
  tls.setCACert(roots.c_str());
  tls.setHandshakeTimeout(20);
  HTTPClient http;
  http.setUserAgent("TreadmillBridge/" FW_VERSION);
  http.setTimeout(15000);
  if (!http.begin(tls, releasesUrl())) { setState("check failed: no connection"); return false; }
  http.addHeader("Accept", "application/vnd.github+json");
  int code = http.GET();
  if (code < 0) {  // connection error right after Wi-Fi came up: try once more
    logf("UPDATE: %s, retrying", HTTPClient::errorToString(code).c_str());
    http.end();
    delay(3000);
    if (!http.begin(tls, releasesUrl())) { setState("check failed: no connection"); return false; }
    http.addHeader("Accept", "application/vnd.github+json");
    code = http.GET();
  }
  if (code != 200) {
    String e = code < 0 ? HTTPClient::errorToString(code) + " (" + tlsError(tls) + ")" : "HTTP " + String(code);
    setState("check failed: " + e);
    logf("UPDATE: check failed: %s", e.c_str());
    http.end();
    return false;
  }
  int size = http.getSize();  // -1 = not announced (chunked)
  size_t room = ESP.getMaxAllocHeap();
  size_t want = size > 0 ? (size_t)size : room / 2;
  if (want + 8192 > room) {
    setState("check failed: the answer is too large (" + String(size / 1024) + " kB)");
    logf("UPDATE: check failed: answer %d bytes, largest free block %u", size, (unsigned)room);
    http.end();
    return false;
  }
  std::string j;
  j.reserve(want + 2);
  j += '[';  // the latest release comes as one object, pickRelease reads a list
  StringSink sink(j);
  int got = http.writeToStream(&sink);
  http.end();
  if (got < 0 || (size > 0 && got != size)) {
    setState("check failed: incomplete answer");
    logf("UPDATE: check failed: got %d of %d bytes", got, size);
    return false;
  }
  logf("UPDATE: answer %d bytes, largest free block %u", got, (unsigned)room);
  if (j.size() > 1 && j[1] == '[') j.erase(0, 1);
  else j += ']';
  bridge::Release rel;
  bool ok = bridge::pickRelease(j, cfg.updateBeta, OTA_ASSET, rel);
  std::string().swap(j);  // free it before a download
  if (!ok) { setState("check failed: no release found"); return false; }
  gLatest = rel.version.c_str();
  gAsset = rel.asset.c_str();
  gPage = rel.page.c_str();
  gChecked = (uint32_t)time(nullptr);
  String asset = gAsset;
  bool newer = isNewer(gLatest);
  setState(newer ? (asset.length() ? "update available" : "update available, but the release has no " OTA_ASSET)
                 : "up to date");
  logf("UPDATE: latest release %s, running %s%s", gLatest.c_str(), FW_VERSION, newer ? " -> update available" : "");
  return true;
}

void doInstall() {
  logf("UPDATE: downloading %s", gAsset.c_str());
  const String roots = caBundle(kUpdateRoots);
  WiFiClientSecure tls;
  tls.setCACert(roots.c_str());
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

bool request(Job j, String& err) {
  if (gPending != JOB_NONE) { err = "already restarting for an update job"; return false; }
  if (WiFi.status() != WL_CONNECTED) { err = "no Wi-Fi"; return false; }
  if (!updateIdleEnough(err)) return false;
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
  gTried = prefs.getUInt("tried", 0);
  prefs.end();
  // after an install the stored state would be stale: recompute against the running version
  if (gLatest.length() && !gState.startsWith("check failed") && !gState.startsWith("install failed"))
    gState = isNewer(gLatest) ? "update available" : "up to date";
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
    networkClockStart();
    while (time(nullptr) < 1700000000 && millis() - t0 < 45000) delay(200);  // certificates need the date
    if (time(nullptr) < 1700000000) setState("check failed: clock not set (no NTP)");
    else if (doCheck() && job == JOB_INSTALL) {
      if (isNewer(gLatest) && gAsset.length()) doInstall();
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
  // The weekly check, see update_due.h.
  static uint32_t lastLook = 0, busyAt = 0;
  if (millis() - lastLook < 5000) return;
  lastLook = millis();
  String err;
  float kmh = 0;
  int incline = 0;
  const bool busy = !updateIdleEnough(err) || dirconConnected() || (controlReported(kmh, incline) && kmh > 0);
  if (busy) busyAt = millis();
  time_t now = time(nullptr);
  if (!cfg.updateCheck || gPending != JOB_NONE || busy || now < 1700000000) return;
  struct tm lt;
  localtime_r(&now, &lt);
  bridge::UpdateClock c;
  c.now = (uint32_t)now;
  c.weekday = lt.tm_wday, c.hour = lt.tm_hour, c.minute = lt.tm_min;
  c.checked = gChecked, c.tried = gTried;
  c.quietS = (millis() - busyAt) / 1000;
  c.treadmillOn = treadmillConnected();
  if (!bridge::updateCheckDue(c) || !request(JOB_CHECK, err)) return;
  gTried = c.now;
  prefs.begin("upd", false);
  prefs.putUInt("tried", gTried);
  prefs.end();
}

bool updateCheckNow(String& error) { return request(JOB_CHECK, error); }

bool updateInstall(String& error) {
  if (!updateAvailable()) { error = "no newer firmware found (check first)"; return false; }
  return request(JOB_INSTALL, error);
}

bool updateAvailable() { return gLatest.length() && gAsset.length() && isNewer(gLatest); }
const String& updateLatest() { return gLatest; }
const String& updateReleaseUrl() { return gPage; }
bool updateBusy() { return gPending != JOB_NONE; }

void updateJson(String& j) {
  put(j, "{\"current\":\"" FW_VERSION "\",\"latest\":\"%\",\"state\":\"%\",\"release_url\":\"%\",\"auto\":%,\"beta\":%,\"repo\":\"" UPDATE_REPO "\"",
      {esc(gLatest), gPending == JOB_CHECK ? Arg("restarting to check…") : gPending ? Arg("restarting to install…") : esc(gState), esc(gPage),
       cfg.updateCheck, cfg.updateBeta});
  if (gChecked) put(j, ",\"checked\":\"%\"", {statsIsoTime(gChecked)});
  put(j, ",\"available\":%,\"busy\":%}", {updateAvailable(), updateBusy()});
}
