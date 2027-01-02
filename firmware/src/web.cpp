#include "web.h"

#include <Update.h>
#include <WiFi.h>
#include <libb64/cencode.h>
#include <lwip/sockets.h>

#include "config.h"
#include "control.h"
#include "fitshow.h"
#include "ftms.h"
#include "health.h"
#include "hr.h"
#include "live.h"
#include "log.h"
#include "mqtt.h"
#include "dircon.h"
#include "network.h"
#include "pod.h"
#include "program.h"
#include "relay.h"
#include "safety.h"
#include "settings.h"
#include "stats.h"
#include "strava.h"
#include "strava_util.h"
#include "treadmill.h"
#include "fwupdate.h"
#include "webui.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

Web server(80);

static const char* kWebUser = "admin";
static bool gUploadAuthorized = false, gUploadOk = false;
static String gUploadRefused;  // why a firmware upload was not installed (belt in use)

// ---------- the server itself ----------

static constexpr uint32_t kSilentMs = 5000;   // a connection that sends no request is closed after this
static constexpr uint32_t kCrowdedMs = 1000;  // ... or after this when another one is waiting for its place
static constexpr long kStalledS = 5;          // a browser that takes nothing for so long is gone

// WebServer reads a request with blocking calls, the body too (before any handler checks the login): a browser that
// sent only part of one would hold up the main loop, and with it the safety checks, and a large body would fill the
// memory. So a request is looked at in the socket first and served only once its header, and its body (the first
// 4 kB of a larger one), is all there. Too large, or a larger body without the login: answered without reading it.
enum class Req : uint8_t { Wait, Serve, TooBig, Login, LongHead };
static constexpr size_t kMaxBody = 32768;  // a firmware upload (/update) may be larger
static constexpr size_t kInSocket = 4096;  // fits in what the socket holds (TCP window 5760)
static constexpr size_t kOpenBody = 2048;  // larger bodies need the login before they are read

static bool loginHeaderOk(const char* v, size_t n);

static __attribute__((noinline)) Req requestIn(WiFiClient& c) {
  const int fd = c.fd();
  // A peek shows only the first TCP segment that came in (lwIP), at most 1436 bytes. A browser's header is well under
  // 1 kB and comes in one segment; a longer one could hide the length or the login, and is refused.
  char b[1460];
  const int n = recv(fd, b, sizeof(b) - 1, MSG_PEEK | MSG_DONTWAIT);
  if (n <= 0) return Req::Wait;
  b[n] = 0;
  const char* end = strstr(b, "\r\n\r\n");
  size_t head = end ? end - b + 4 : 0;
  if (!end && (end = strstr(b, "\n\n"))) head = end - b + 2;
  if (!head) return n >= 1024 ? Req::LongHead : Req::Wait;  // shorter: the rest may still come
  unsigned long len = 0;
  const char* auth = nullptr;
  size_t authLen = 0;
  for (const char* p = strchr(b, '\n'); p && p < b + head; p = strchr(p + 1, '\n')) {
    const char* l = p + 1;
    if (!strncasecmp(l, "content-length:", 15)) {
      len = strtoul(l + 15, nullptr, 10);  // "-1" or too many digits: a huge number, refused below
    } else if (!strncasecmp(l, "authorization:", 14)) {
      for (auth = l + 14; *auth == ' '; auth++) {}
      authLen = strcspn(auth, "\r\n");
    }
  }
  if (!len) return Req::Serve;
  if (len > kMaxBody && strncmp(b, "POST /update ", 13) != 0) return Req::TooBig;
  if (len > kOpenBody && cfg.adminPass.length() && (cfg.webLogin || networkFromHotspot(c)) && !loginHeaderOk(auth, authLen))
    return Req::Login;
  int in = 0;
  if (lwip_ioctl(fd, FIONREAD, &in) < 0) return Req::Wait;
  return (size_t)in >= head + std::min<size_t>(len, kInSocket) ? Req::Serve : Req::Wait;
}

// An answer straight into the socket, for a request that is not read.
static void refuse(WiFiClient& c, Req why) {
  const char* r = why == Req::TooBig
                      ? "HTTP/1.1 413 Payload Too Large\r\nContent-Type: application/json\r\nConnection: close\r\n"
                        "Content-Length: 40\r\n\r\n{\"ok\":false,\"error\":\"request too large\"}"
                  : why == Req::LongHead
                      ? "HTTP/1.1 431 Request Header Fields Too Large\r\nContent-Type: application/json\r\n"
                        "Connection: close\r\nContent-Length: 39\r\n\r\n{\"ok\":false,\"error\":\"header too large\"}"
                      : "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"Login Required\"\r\n"
                        "Content-Type: application/json\r\nConnection: close\r\n"
                        "Content-Length: 35\r\n\r\n{\"ok\":false,\"error\":\"log in first\"}";
  char drain[256];  // what has arrived is taken first: closing with unread data would reset the connection, and the
  int k = 0;        // browser could lose this answer
  while (k++ < 32 && recv(c.fd(), drain, sizeof(drain), MSG_DONTWAIT) > 0) {}
  ::send(c.fd(), r, strlen(r), MSG_DONTWAIT);
  logf("web: request refused unread (%s)", why == Req::TooBig ? "too large" : why == Req::LongHead ? "header too large" : "no login");
  c.stop();
}

void Web::handleClient() {
  uint32_t now = millis();
  // The last answered connection: let it go once the browser has closed it, at the latest after 2 s (as WebServer does).
  if (_currentStatus == HC_WAIT_CLOSE && (!_currentClient.connected() || now - _statusChange > HTTP_MAX_CLOSE_WAIT)) {
    _currentClient = WiFiClient();
    _currentStatus = HC_NONE;
  }
  Waiting *next = nullptr, *oldest = nullptr;
  for (Waiting& w : wait_) {
    if (w.c.fd() < 0) {
      if (!_server.hasClient()) continue;
      w.c = _server.available();
      w.since = now;
      if (w.c.fd() < 0) continue;
    }
    const Req r = requestIn(w.c);
    if (r == Req::TooBig || r == Req::Login || r == Req::LongHead) {
      refuse(w.c, r);
      w.c = WiFiClient();
      continue;
    }
    const bool ready = r == Req::Serve;
    if (!ready && (now - w.since > kSilentMs || !w.c.connected())) {  // silent, half a request, or gone
      w.c = WiFiClient();
      continue;
    }
    if (!oldest || now - w.since > now - oldest->since) oldest = &w;
    if (ready && (!next || now - w.since > now - next->since)) next = &w;
  }
  if (next) {
    _currentClient = next->c;
    next->c = WiFiClient();
    _currentStatus = HC_WAIT_READ;
    _statusChange = now;
    WebServer::handleClient();  // reads the request, calls the handler, closes the connection
    // WebServer keeps the arguments (a program upload: its whole text) until the next request; in the meantime they
    // sit in the middle of the free memory, and the next large request may not find a block big enough.
    delete[] _currentArgs;
    _currentArgs = nullptr;
    _currentArgCount = 0;
    delete[] _postArgs;
    _postArgs = nullptr;
    _postArgsLen = 0;
    return;
  }
  if (oldest && now - oldest->since > kCrowdedMs && wait_[0].c.fd() >= 0 && wait_[1].c.fd() >= 0 && wait_[2].c.fd() >= 0 &&
      _server.hasClient()) {
    oldest->c = _server.available();
    oldest->since = now;
  }
  delay(1);
}

// Sends everything, unless the browser is gone: the main loop, with the safety checks, waits for this.
size_t Web::push(const char* p, size_t n) {
  const int fd = _currentClient.fd();
  size_t done = 0;
  while (fd >= 0 && done < n) {
    int r = ::send(fd, p + done, n - done, MSG_DONTWAIT);
    if (r > 0) {
      done += r;
      continue;
    }
    if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) break;
    fd_set w;
    FD_ZERO(&w);
    FD_SET(fd, &w);
    timeval tv{kStalledS, 0};
    if (select(fd + 1, nullptr, &w, nullptr, &tv) <= 0) break;
  }
  if (done < n) _currentClient.stop();  // nothing more is sent
  return done;
}

void Web::reply(int code, const char* type, const String& body) {
  String h;
  _prepareHeader(h, code, type, body.length());
  const bool small = h.length() + body.length() <= 1436 && h.concat(body);
  push(h.c_str(), h.length());
  if (!small) push(body.c_str(), body.length());
}

static void redirect(const String& to) {
  server.sendHeader("Location", to);
  server.reply(302, "text/html", "");
}

void sendJson(int code, const String& body) { server.reply(code, "application/json", body); }
void sendOk() { sendJson(200, "{\"ok\":true}"); }
void sendErr(int code, const String& text) {
  String j;
  put(j, "{\"ok\":false,\"error\":\"%\"}", {esc(text)});
  sendJson(code, j);
}
static void sendRestartNeeded(bool restart) {
  String j;
  put(j, "{\"ok\":true,\"restart_needed\":%}", {restart});
  sendJson(200, j);
}
static void sendText(int code, const String& text) { server.reply(code, "text/plain; charset=utf-8", text); }

void Reply::write(const char* p, size_t n) {
  if (!n) return;
  if (!begun_) {
    begun_ = true;
    buf_ = (char*)malloc(kHead + kData + 7);
    if (file_.length()) server.sendHeader("Content-Disposition", "attachment; filename=" + file_);
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, type_, "");
  }
  if (!buf_) return server.sendContent(p, n);  // no memory left: in the pieces as they come
  while (n) {
    size_t k = min(n, kData - n_);
    memcpy(buf_ + kHead + n_, p, k);
    n_ += k;
    p += k;
    n -= k;
    if (n_ == kData) flush(false);
  }
}

void Reply::flush(bool last) {
  char* p = buf_ + kHead;
  size_t n = n_;
  if (server.chunked()) {
    if (n) {
      char h[kHead + 1];
      snprintf(h, sizeof(h), "%03x\r\n", (unsigned)n);
      p = buf_;
      memcpy(p, h, kHead);
      memcpy(p + kHead + n, "\r\n", 2);
      n += kHead + 2;
    }
    if (last) {
      memcpy(p + n, "0\r\n\r\n", 5);
      n += 5;
      server.chunksDone();
    }
  }
  server.push(p, n);
  n_ = 0;
}

Reply::~Reply() {
  if (buf_) flush(true);  // without a buffer the server itself ends the reply
  free(buf_);
}

// ---------- login ----------

// No admin password yet (first start): nothing that needs a login works until one is set at /setup.
// With the web login switched off (Settings → Web login) the pages open without a password on your own network; the
// password still counts for firmware updates from PlatformIO (OTA) and on the setup hotspot, which is open to everyone.
//
// A wrong password makes the next try wait (1 s, after 5 wrong ones in a row 10 s): guessing takes too long that way.
// The wait is not a delay (that would hold up the main loop): tries in it are answered "wait" without a check.
static uint32_t gBadLoginAt = 0;
static uint8_t gBadLogins = 0;
static bool gLoginWaits = false;  // the last authOk() did not check: a try too soon after a wrong one

static bool loginWaiting() { return gBadLogins && millis() - gBadLoginAt < (gBadLogins >= 5 ? 10000u : 1000u); }

static bool authOk() {
  gLoginWaits = false;
  if (cfg.adminPass.length() == 0) return false;
  if (!cfg.webLogin && !networkFromHotspot(server.client())) return true;
  if (!server.hasHeader("Authorization")) return false;  // the first request of a browser: no try yet
  if (loginWaiting()) {
    gLoginWaits = true;
    return false;
  }
  if (server.authenticate(kWebUser, cfg.adminPass.c_str())) {
    gBadLogins = 0;
    return true;
  }
  if (gBadLogins < 255) gBadLogins++;
  gBadLoginAt = millis();
  logf("web: wrong password for %s (%u in a row)", server.uri().c_str(), gBadLogins);
  return false;
}

// requestIn(): the Authorization header of a request that is not read yet, "Basic <base64 of admin:password>".
static bool loginHeaderOk(const char* v, size_t n) {
  if (!v || n < 6 || strncasecmp(v, "Basic ", 6) != 0) return false;
  if (loginWaiting()) return false;
  for (v += 6, n -= 6; n && *v == ' '; v++, n--) {}
  char plain[80], enc[112];
  const int k = snprintf(plain, sizeof(plain), "%s:%s", kWebUser, cfg.adminPass.c_str());
  if (k <= 0 || k >= (int)sizeof(plain)) return false;
  const int m = base64_encode_chars(plain, k, enc);
  if (m <= 0) return false;
  uint8_t d = (size_t)m == n ? 0 : 1;
  for (int i = 0; i < m && i < (int)n; i++) d |= (uint8_t)(v[i] ^ enc[i]);  // same time for every wrong one
  if (d == 0) return true;
  if (gBadLogins < 255) gBadLogins++;  // counts like any wrong password: no guessing around the wait this way
  gBadLoginAt = millis();
  logf("web: wrong password (%u in a row)", gBadLogins);
  return false;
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
  if (reply) sendErr(403, "refused: the request came from another website");
  return false;
}

// Every protected handler starts with this: same-site check, admin password set, login (unless switched off).
bool requireAuth() {
  if (!sameSite()) return false;
  if (cfg.adminPass.length() == 0) {
    if (server.uri().startsWith("/api/")) {
      sendErr(403, "set an admin password first at /setup");
    } else {
      redirect("/setup");
    }
    return false;
  }
  if (authOk()) return true;
  if (gLoginWaits) {  // a wrong password itself asks again (401) below
    sendErr(429, "wrong password: wait a moment before the next try");
    return false;
  }
  server.requestAuthentication();
  return false;
}

// ---------- pages ----------

// A gzipped page from webui.h (every browser unpacks it by itself). The browser keeps it and asks every time whether
// it is still the same (ETag): then 44 kB stay where they are.
static void sendGz(const char* type, const uint8_t* gz, size_t len, const char* tag) {
  server.sendHeader("Cache-Control", "no-cache");
  server.sendHeader("ETag", tag);
  if (server.header("If-None-Match").indexOf(tag) >= 0) {
    server.setContentLength(len);
    return server.reply(304, type, "");
  }
  server.sendHeader("Content-Encoding", "gzip");
  server.send_P(200, type, (const char*)gz, len);
}

// The dashboard. It needs the password because it can control the belt.
static void handleRoot() {
  if (requireAuth()) sendGz("text/html", kIndexHtmlGz, kIndexHtmlGzLen, kIndexHtmlGzTag);
}
static void handleSetupPage() {
  if (cfg.adminPass.length() && !requireAuth()) return;  // open only until a password exists
  sendGz("text/html", kSetupHtmlGz, kSetupHtmlGzLen, kSetupHtmlGzTag);
}
// Translations for the pages (web/i18n): English text -> other language. No login needed (also used by /setup).
static void handleNl() { sendGz("application/json", kI18nNlGz, kI18nNlGzLen, kI18nNlGzTag); }
static void handleDe() { sendGz("application/json", kI18nDeGz, kI18nDeGzLen, kI18nDeGzTag); }
static void handleEs() { sendGz("application/json", kI18nEsGz, kI18nEsGzLen, kI18nEsGzTag); }
static void handleIt() { sendGz("application/json", kI18nItGz, kI18nItGzLen, kI18nItGzTag); }
static void handlePl() { sendGz("application/json", kI18nPlGz, kI18nPlGzLen, kI18nPlGzTag); }
static void handlePt() { sendGz("application/json", kI18nPtGz, kI18nPtGzLen, kI18nPtGzTag); }
static void handlePtBr() { sendGz("application/json", kI18nPtBrGz, kI18nPtBrGzLen, kI18nPtBrGzTag); }

static void handleControlPage() { redirect("/"); }  // old test-control page: now part of the dashboard

// ---------- status ----------

// Built every second (live push, page polling), in one block: growing a String step by step means many reallocations,
// which fragment the small internal memory that Bluetooth and TLS also need.
static void statusJson(String& j) {
  static size_t usual = 2048;
  j.reserve(usual + 128);
  put(j, "{\"version\":\"" FW_VERSION "\",\"chip\":\"" CHIP_NAME "\",\"uptime_s\":%,\"rssi\":%,\"connected\":%,\"fitshow\":%,"
         "\"ftms_control\":%,\"brand\":\"%\",\"stop_by\":\"%\",\"app_connected\":%,\"treadmill\":\"%\",\"relay\":\"%\",\"mqtt\":\"%\","
         "\"ip\":\"%\",\"hostname\":\"%\",\"heap\":%",
      {millis() / 1000, WiFi.RSSI(), treadmillConnected(), treadmillHasFitshow(), treadmillHasFtmsControl(), treadmillBrand(),
       treadmillStopBy(), relayAppInControl(), esc(treadmillStateText()), esc(relayStateText()), esc(mqttStateText()),
       WiFi.localIP().toString(), esc(networkHostname()), ESP.getFreeHeap()});  // heap: internal RAM (what TLS and Bluetooth need)
  if (psramFound()) put(j, ",\"psram\":{\"size\":%,\"free\":%}", {ESP.getPsramSize(), ESP.getFreePsram()});
  put(j, ",\"start_reason\":\"%\"", {healthResetReason()});
  put(j, ",\"build\":\"" __DATE__ " " __TIME__ "\",\"program\":");
  programJson(j);
  put(j, ",\"dircon\":\"%\"", {esc(dirconStateText())});
  int est = estimatedPowerW();
  if (est >= 0) put(j, ",\"power_w\":%", {est});
  if (cfg.debug) put(j, ",\"debug\":true");
  if (treadmillSimulated()) put(j, ",\"simulator\":true");
  fitshow::Status s;
  uint32_t age;
  if (treadmillLastStatus(s, age)) {
    put(j, ",\"fitshow_status\":{\"state\":\"%\",\"state_code\":%,\"age_ms\":%", {fitshow::stateName(s.state), s.state, age});
    if (s.hasCode) put(j, ",\"code\":%", {s.code});
    if (cfg.fixedIncline()) put(j, ",\"incline_pct\":%", {{cfg.fixedInclinePct(), 1}});
    if (s.hasMetrics)
      put(j, ",\"kmh\":%,\"incline\":%,\"seconds\":%,\"distance_raw\":%,\"kcal\":%,\"steps\":%,\"hr\":%",
          {{s.speedKmh(), 1}, s.incline, s.seconds, s.distanceRaw, s.kcal, s.steps, s.heartRate});
    put(j, "}");
  }
  ftms::TreadmillData t;
  if (treadmillLastFtms(t, age)) {
    put(j, ",\"ftms_data\":{\"age_ms\":%", {age});
    if (t.hasSpeed) put(j, ",\"kmh\":%", {{t.speedKmh, 2}});
    if (t.hasIncline) put(j, ",\"incline_pct\":%", {{t.inclinePct, 1}});
    if (t.hasDistance) put(j, ",\"distance_m\":%", {t.distanceM});
    if (t.hasElapsed) put(j, ",\"seconds\":%", {t.elapsedS});
    if (t.hasEnergy) put(j, ",\"kcal\":%", {t.kcalTotal});
    if (t.hasHeartRate) put(j, ",\"hr\":%", {t.heartRate});
    if (t.hasAvgSpeed) put(j, ",\"avg_kmh\":%", {{t.avgSpeedKmh, 2}});
    if (t.hasElevation) put(j, ",\"elev_m\":%", {{t.elevGainPosM / 10.0f, 1}});
    if (t.hasEnergy && t.kcalPerHour != 0xFFFF) put(j, ",\"kcal_h\":%", {t.kcalPerHour});
    if (t.hasMet) put(j, ",\"met\":%", {{t.met, 1}});
    if (t.hasRemaining) put(j, ",\"remaining_s\":%", {t.remainingS});
    if (t.hasForcePower) put(j, ",\"power_w\":%", {t.powerW});
    put(j, "}");
  }
  String mach, train;
  if (treadmillFtmsStatus(mach, train))
    put(j, ",\"ftms_status\":{\"machine\":\"%\",\"training\":\"%\"}", {esc(mach), esc(train)});
  put(j, ",\"stats\":");
  statsJson(j);
  uint8_t bpm = 0, cad = 0;
  int16_t watts = 0;
  const bool haveBpm = hrBpm(bpm), haveCad = podCadence(cad), haveW = podPower(watts);
  put(j, ",\"hr_strap\":{\"state\":\"%\",\"bpm\":%},\"pod\":{\"state\":\"%\",\"cadence\":%,\"power_w\":%},\"clock\":\"%\",\"maint\":",
      {esc(hrStateText()), haveBpm ? Arg(bpm) : Arg(nullptr), esc(podStateText()), haveCad ? Arg(cad) : Arg(nullptr),
       haveW ? Arg(watts) : Arg(nullptr), statsClockValid() ? statsIsoTime((uint32_t)::time(nullptr)) : String("not set")});
  statsMaintJson(j);
  put(j, ",\"update\":");
  updateJson(j);
  put(j, ",\"live\":%,\"zwift\":", {liveClients()});
  relayZwiftJson(j);
  put(j, ",\"control\":");
  controlJson(j);
  put(j, "}");
  usual = j.length();
}

static void handleApiStatus() {
  if (!requireAuth()) return;
  String j;
  statusJson(j);
  sendJson(200, j);
}

static void handleApiLog() {  // the lines since the last time (about 3 kB at most; the rest with the next request)
  if (!requireAuth()) return;
  uint32_t next = 0;
  String body = logSince((uint32_t)server.arg("since").toInt(), next);
  server.sendHeader("X-Log-Next", String(next));
  sendText(200, body);
}

static void handleLog() {  // the whole log
  if (!requireAuth()) return;
  Reply out("text/plain; charset=utf-8");
  for (uint32_t at = 0, next = 0;; at = next) {
    String s = logSince(at, next);
    if (s.isEmpty()) return;
    out.write(s);
  }
}

static void handleServices() {
  if (requireAuth()) sendText(200, treadmillServices());
}

static void handleLiveToken() {
  if (!requireAuth()) return;
  String j;
  put(j, "{\"port\":%,\"token\":\"%\"}", {kLivePort, liveNewToken()});
  sendJson(200, j);
}

// Treadmill report: everything needed to add support for an unknown treadmill, without IP addresses or Wi-Fi names.
static void handleReport() {
  if (!requireAuth()) return;
  Reply r("text/plain; charset=utf-8");
  r.put("Treadmill Bridge " FW_VERSION " (" CHIP_NAME "), up % min\nMemory: % kB free (lowest %, largest block %)",
        {millis() / 60000, ESP.getFreeHeap() / 1024, ESP.getMinFreeHeap() / 1024, ESP.getMaxAllocHeap() / 1024});
  if (psramFound()) r.put(", PSRAM % kB (% kB free)", {ESP.getPsramSize() / 1024, ESP.getFreePsram() / 1024});
  else r.put(", no PSRAM");
  auto onOff = [](bool b) { return b ? "on" : "off"; };
  r.put("\nSettings: treadmill %, app relay %, FTMS for apps %, footpod %, heart-rate strap %\n",
        {cfg.treadmillAddr.length() ? "chosen" : "first found", onOff(cfg.relayEnabled), cfg.ftmsMode ? "translate" : "auto",
         onOff(cfg.footpod), onOff(cfg.hrEnabled)});
  r.put("Last start: %\n", {healthResetReason()});
  String crash = healthLastCrash();
  if (crash.length()) r.put("Last crash: %\n", {crash});
  r.write(treadmillReport());
}

// ---------- belt control (all through control.cpp) ----------

static void handleArm() {
  if (!requireAuth()) return;
  controlArm();
  sendOk();
}

static void handleDisarm() {
  controlDisarm();  // no password: disarming only makes things safer
  sendOk();
}

static void handleHeartbeat() {
  if (!requireAuth()) return;
  controlHeartbeat();
  sendOk();
}

static void handleStart() {
  if (!requireAuth()) return;
  String err;
  float speed = server.hasArg("speed") ? server.arg("speed").toFloat() : 0;
  if (!controlStart(server.arg("proto"), speed, err)) return sendErr(409, err);
  sendOk();
}

static void handleResume() {
  if (!requireAuth()) return;
  String err;
  if (!controlResume(err)) return sendErr(409, err);
  sendOk();
}

static void handleTarget() {
  if (!requireAuth()) return;
  String err;
  float speed;
  int incline;
  controlCurrent(speed, incline);  // a value that is not in the request stays as it is
  if (server.hasArg("speed")) speed = server.arg("speed").toFloat();
  if (server.hasArg("incline")) {
    const float v = server.arg("incline").toFloat();
    if (!isfinite(v)) return sendErr(400, "that is not an incline");
    incline = (int)lroundf(v);
  }
  if (!controlSetTarget(speed, incline, err)) return sendErr(409, err);
  sendOk();
}

static void handleStop() {
  // No password on purpose: stopping must always be possible.
  controlStop(server.arg("pause") == "1", "web/api request");
  sendOk();
}

static void handleSimulator() {  // a button on the simulated treadmill
  if (!requireAuth()) return;
  if (!treadmillSimButton(server.arg("button"))) return sendErr(409, "the simulator is off, or it has no such button");
  sendOk();
}

static void handleSend() {
  if (!requireAuth()) return;
  if (!cfg.debug) return sendText(403, "turn on Settings - Debug first");
  uint8_t payload[fitshow::kMaxPayload];
  size_t n = fitshow::parseHex(server.arg("hex").c_str(), payload, sizeof(payload));
  if (!n) return sendText(400, "bad hex, use e.g. 50 02");
  String err;
  if (!treadmillSendPayload(payload, n, err)) return sendText(409, err);
  server.sendHeader("Location", "/log");
  server.reply(303, "text/html", "");
}

// ---------- settings ----------

static void applySettings() {
  setenv("TZ", cfg.timezone.c_str(), 1);
  tzset();
  relaySettingsChanged();
  mqttRediscover();  // limits may have changed
}

static void handleSettingsGet() {
  if (!requireAuth()) return;
  String j;
  settingsJson(j);
  sendJson(200, j);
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
  if (!settingsUpdate(get, restart, err)) return sendErr(400, err);
  applySettings();
  sendRestartNeeded(restart);
}

static void handleSettingsReset() {
  if (!requireAuth()) return;
  settingsReset();
  relaySettingsChanged();
  mqttRediscover();
  sendRestartNeeded(true);
}

static bool idleForRestart(String& err) {
  if (!controlIdle()) { err = "the belt is controlled by the bridge: stop first"; return false; }
  if (relayAppConnected()) { err = "an app is connected: disconnect it first"; return false; }
  return true;
}

static void handleRestart() {
  if (!requireAuth()) return;
  String err;
  if (!treadmillSimulated() && !idleForRestart(err)) return sendErr(409, err);  // a simulated belt may just end
  sendOk();
  logf("restart requested from the web page");
  delay(500);
  ESP.restart();
}

static void handleBackup() {
  if (!requireAuth()) return;
  Reply out("application/json", "treadmill-bridge-backup.json");
  String j;
  settingsBackupJson(j);
  out.put("{\"backup\":\"treadmill-bridge\",\"firmware\":\"" FW_VERSION "\",\"created\":\"%\",\n\"settings\":%,\n\"stats\":",
          {statsClockValid() ? statsIsoTime((uint32_t)::time(nullptr)) : String(""), j});
  j = "";
  statsBackupJson(j);
  out.put("%}\n", {j});
}

static void handleRestore() {
  if (!requireAuth()) return;
  String body = server.arg("plain");
  String kind;
  if (!jsonValue(body, "backup", kind) || kind != "treadmill-bridge") return sendErr(400, "this is not a Treadmill Bridge backup file");
  int st = body.indexOf("\"stats\"");
  String stats;
  if (st > 0) {  // keep the stats keys out of the settings
    stats = body.substring(st);
    body.remove(st);
  }
  bool restart = false;
  String err;
  if (!settingsFromJson(body, restart, err)) return sendErr(400, "settings: " + err);
  bool counters = server.arg("counters") == "1" && st > 0;
  if (counters && !statsRestoreJson(stats)) return sendErr(400, "counters missing in the file");
  applySettings();
  logf("backup restored (settings%s)", counters ? " + counters" : "");
  sendRestartNeeded(restart);
}

// ---------- Wi-Fi and the first-start setup page ----------

static void handleWifiStatus() {
  if (cfg.adminPass.length() && !requireAuth()) return;
  String j;
  networkWifiJson(j);
  sendJson(200, j);
}

static void handleWifiScan() {
  if (cfg.adminPass.length() && !requireAuth()) return;
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_FAILED) WiFi.scanNetworks(true);  // async
  if (n < 0) return sendJson(200, "{\"scanning\":true}");
  String j = "{\"scanning\":false,\"networks\":[";
  bool first = true;
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    bool dup = false;
    for (int k = 0; k < i; k++) dup |= WiFi.SSID(k) == ssid;
    if (dup) continue;
    put(j, "%{\"ssid\":\"%\",\"rssi\":%,\"open\":%}",
        {first ? "" : ",", esc(ssid), WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
    first = false;
  }
  put(j, "]}");
  WiFi.scanDelete();
  sendJson(200, j);
}

static void handleSetupSave() {
  bool first = cfg.adminPass.length() == 0;
  if (first && !sameSite()) return;
  if (!first && !requireAuth()) return;
  String admin = server.arg("admin_password");
  if (first && admin.length() < 8) return sendErr(400, "choose an admin password of at least 8 characters");
  if (admin.length() && (admin.length() < 8 || admin.length() > 64)) return sendErr(400, "admin password: 8–64 characters");
  String ssid = server.arg("ssid");
  String pass = server.arg("wifi_password");
  ssid.trim();
  if (ssid.length() > 32) return sendErr(400, "network name too long");
  if (pass.length() && (pass.length() < 8 || pass.length() > 63)) return sendErr(400, "Wi-Fi password: 8–63 characters");
  String host = cfg.hostname;
  bool hostChanged = false;
  if (server.hasArg("hostname")) {
    String err;
    if (!settingsNormalizeHostname(server.arg("hostname"), host, err)) return sendErr(400, err);
    hostChanged = host != cfg.hostname;
  }
  if (admin.length()) settingsSetAdminPassword(admin);
  if (hostChanged) settingsSetHostname(host);
  networkOtaStart();
  if (hostChanged) networkHostnameChanged();
  if (ssid.length()) {
    settingsSetWifi(ssid, pass);
    WiFi.disconnect(false);
    WiFi.begin(ssid.c_str(), pass.c_str());
    logf("Wi-Fi: connecting to '%s' (from setup page)", ssid.c_str());
  }
  String j;
  put(j, "{\"ok\":true,\"hostname\":\"%\"}", {esc(networkHostname())});
  sendJson(200, j);
}

// Captive portal: phones probe these addresses; while the hotspot is on, everything unknown goes to /setup.
static void handlePortal() { redirect("http://" + WiFi.softAPIP().toString() + "/setup"); }
static void handleNotFound() {
  if (networkHotspotOn() && server.hostHeader() != WiFi.softAPIP().toString()) return handlePortal();
  server.reply(404, "text/plain", "not found");
}

// ---------- sensors and treadmills nearby ----------

static void handlePodDevices() {
  if (!requireAuth()) return;
  if (server.hasArg("scan")) podScanNow();
  sendJson(200, podCandidatesJson());
}
static void handleHrDevices() {
  if (!requireAuth()) return;
  if (server.hasArg("scan")) hrScanNow();
  sendJson(200, hrCandidatesJson());
}
static void handleTreadmills() {
  if (requireAuth()) sendJson(200, treadmillCandidatesJson());
}
static void handleNearby() {
  if (requireAuth()) sendJson(200, treadmillNearbyJson());
}
static void handleInspect() {
  if (!requireAuth()) return;
  String err;
  if (!treadmillInspect(server.arg("address"), err)) return sendErr(409, err);
  sendOk();
}

// ---------- workouts and totals ----------

static uint32_t startArg() { return strtoul(server.arg("start").c_str(), nullptr, 10); }  // a workout: its start time
static String workoutFile(uint32_t start, const char* ext) {                              // treadmill-2026-12-07-2130.tcx
  String name = "treadmill-" + statsIsoTime(start).substring(0, 16) + ext;
  name.replace(":", "");
  name.replace("T", "-");
  return name;
}

static void handleHistory() {
  if (!requireAuth()) return;
  Reply out("application/json");
  statsHistoryJson(out);
}
static void handleHistoryCsv() {
  if (!requireAuth()) return;
  Reply out("text/csv", "treadmill-workouts.csv");
  statsHistoryCsv(out);
}
static void handleHistoryDelete() {
  if (!requireAuth()) return;
  if (!statsDeleteWorkout(startArg())) return sendErr(404, "workout not found");
  sendOk();
}
static void handleTrack() {  // the current workout, so a page opened mid-workout shows it from the start
  if (!requireAuth()) return;
  Reply out("application/json");
  statsTrackJson(out);
}
static void handleWorkoutJson() {  // one finished workout (history chart)
  if (!requireAuth()) return;
  Reply out("application/json");
  if (!statsWorkoutJson(startArg(), out)) sendErr(404, "workout not found");
}
static void handleWorkoutTcx() {
  if (!requireAuth()) return;
  uint32_t start = startArg();
  Reply out("application/vnd.garmin.tcx+xml", workoutFile(start, ".tcx"));
  if (!statsTcx(start, out)) sendErr(404, "no track stored for this workout");
}
static void handleWorkoutFit() {
  if (!requireAuth()) return;
  uint32_t start = startArg();
  size_t size = 0;
  if (!statsFitSize(start, size)) return sendErr(404, "no track stored for this workout");
  server.sendHeader("Content-Disposition", "attachment; filename=" + workoutFile(start, ".fit"));
  server.setContentLength(size);
  server.send(200, "application/vnd.ant.fit", "");
  statsFit(start, [](const uint8_t* p, size_t n) { server.push((const char*)p, n); });
}
static void handleStatsReset() {
  if (!requireAuth()) return;
  statsReset();
  sendOk();
}
static void handleStatsSet() {
  if (!requireAuth()) return;
  // empty or missing field = keep that total
  auto val = [](const char* k) { String v = server.arg(k); v.trim(); return v.length() ? v.toDouble() : -1.0; };
  double km = val("km"), kcal = val("kcal"), h = val("hours");
  if (km > 1e6 || kcal > 1e8 || h > 100000) return sendErr(400, "values out of range");
  statsSet(km, kcal, h);
  sendOk();
}
static void handleMaintDone() {
  if (!requireAuth()) return;
  statsMaintDone();
  mqttRediscover();
  sendOk();
}

// ---------- uploads ----------

// which service: ?to=strava|icu|runalyze|sporttracks|smashrun|webhook|notify (default strava)
static bool svcArg(UploadSvc& svc) {
  String to = server.arg("to");
  svc = SVC_STRAVA;
  if (!to.length() || uploadSvcFromName(to, svc)) return true;
  sendErr(400, "unknown service");
  return false;
}
static void handleStrava() {
  if (requireAuth()) sendJson(200, stravaJson());
}
static void handleStravaConnect() {
  UploadSvc svc;
  if (!requireAuth() || !svcArg(svc)) return;
  String url, err;
  if (!stravaAuthorizeUrl(svc, server.arg("redirect"), url, err)) return sendErr(409, err);
  String j;
  put(j, "{\"ok\":true,\"url\":\"%\"}", {esc(url)});
  sendJson(200, j);
}
static void handleStravaCode() {  // the pasted address (when the service cannot send the browser back)
  UploadSvc svc;
  if (!requireAuth() || !svcArg(svc)) return;
  int s = svc;
  String err;
  if (!stravaSetCode(s, server.arg("code"), err)) return sendErr(409, err);
  sendOk();
}
// the services send the browser back here after approving (Strava: /strava, SportTracks / Smashrun: /oauth)
static void handleOauthBack() {
  if (!requireAuth()) return;
  String q = "?";
  for (const char* k : {"state", "code", "scope", "error"})
    if (server.hasArg(k)) q += String(k) + "=" + bridge::urlEncode(server.arg(k).c_str()).c_str() + "&";
  String err, to = "/?connected=";
  int svc = -1;
  bool ok = stravaSetCode(svc, q, err, true);
  to += svc == SVC_SPORTTRACKS ? "sporttracks" : svc == SVC_SMASHRUN ? "smashrun" : "strava";
  if (!ok) to += String("&error=") + bridge::urlEncode(err.c_str()).c_str();
  redirect(to + "#settings");
}
static void handleStravaUpload() {
  UploadSvc svc;
  if (!requireAuth() || !svcArg(svc)) return;
  String err;
  if (!stravaUpload(svc, startArg(), err)) return sendErr(409, err);
  sendOk();
}
static void handleStravaDisconnect() {
  UploadSvc svc;
  if (!requireAuth() || !svcArg(svc)) return;
  stravaDisconnect(svc);
  sendOk();
}
static void handleDiagTls() {  // diagnostic: one HTTPS connection with Bluetooth on (no upload)
  if (!requireAuth()) return;
  String json, err;
  if (!stravaTlsTest(server.arg("to"), server.arg("roots") == "all", json, err)) return sendErr(409, err);
  sendJson(200, json);
}

// ---------- firmware ----------

static void handleUpdateCheck() {
  if (!requireAuth()) return;
  String err;
  if (!updateCheckNow(err)) return sendErr(409, err);
  sendOk();
}
static void handleUpdateInstall() {
  if (!requireAuth()) return;
  String err;
  if (!updateInstall(err)) return sendErr(409, err);
  sendOk();
}

static void handleUpdatePage() {
  if (!requireAuth()) return;
  server.reply(200, "text/html",
              "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'></head><body>"
              "<h2>Firmware update</h2><p>Current: " FW_VERSION "</p>"
              "<form method='POST' action='/update' enctype='multipart/form-data'>"
              "<input type='file' name='firmware' accept='.bin'> <button>Upload</button></form>"
              "<p><small>Use .pio/build/esp32dev/firmware.bin</small></p></body></html>");
}

static void handleUpdateDone() {
  if (!gUploadAuthorized) return server.requestAuthentication();
  gUploadAuthorized = false;
  if (gUploadRefused.length()) return server.reply(409, "text/plain", "Update refused: " + gUploadRefused);
  server.reply(gUploadOk ? 200 : 500, "text/plain", gUploadOk ? "Update OK, rebooting..." : "Update FAILED, see /log");
  if (gUploadOk) {
    delay(500);
    ESP.restart();
  }
}

static void handleUpdateUpload() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    gUploadAuthorized = authOk() && sameSite(false);
    gUploadOk = false;
    gUploadRefused = "";
    if (!gUploadAuthorized) return;
    if (!updateIdleEnough(gUploadRefused)) {  // the upload holds up the main loop: not while someone runs
      logf("web update: refused: %s", gUploadRefused.c_str());
      return;
    }
    logf("web update: receiving %s", up.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) logf("web update: begin failed: %s", Update.errorString());
  } else if (!gUploadAuthorized || gUploadRefused.length()) {
    return;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) logf("web update: write failed: %s", Update.errorString());
  } else if (up.status == UPLOAD_FILE_END) {
    gUploadOk = Update.end(true);
    if (gUploadOk) logf("web update: %u bytes OK", up.totalSize);
    else logf("web update: end failed: %s", Update.errorString());
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    logf("web update: aborted");
  }
}

// ---------- the whole web API ----------
//
// Every handler checks the login itself (requireAuth), except STOP / pause / disarm (stopping must always be possible),
// the translations, and the setup page while no password exists yet.
static const Route kRoutes[] = {
    {"/", HTTP_ANY, handleRoot},
    {"/api/status", HTTP_GET, handleApiStatus},
    {"/api/log", HTTP_GET, handleApiLog},
    {"/api/live/token", HTTP_GET, handleLiveToken},
    {"/api/control/heartbeat", HTTP_POST, handleHeartbeat},
    {"/api/control/target", HTTP_POST, handleTarget},
    {"/api/control/stop", HTTP_POST, handleStop},
    {"/api/control/start", HTTP_POST, handleStart},
    {"/api/control/resume", HTTP_POST, handleResume},
    {"/api/control/arm", HTTP_POST, handleArm},
    {"/api/control/disarm", HTTP_POST, handleDisarm},
    {"/api/simulator", HTTP_POST, handleSimulator},
    {"/api/track", HTTP_GET, handleTrack},
    {"/api/history", HTTP_GET, handleHistory},
    {"/api/history.csv", HTTP_GET, handleHistoryCsv},
    {"/api/history/delete", HTTP_POST, handleHistoryDelete},
    {"/api/workout.json", HTTP_GET, handleWorkoutJson},
    {"/api/workout.tcx", HTTP_GET, handleWorkoutTcx},
    {"/api/workout.fit", HTTP_GET, handleWorkoutFit},
    {"/api/stats/reset", HTTP_POST, handleStatsReset},
    {"/api/stats/set", HTTP_POST, handleStatsSet},
    {"/api/maintenance/done", HTTP_POST, handleMaintDone},
    {"/api/settings", HTTP_GET, handleSettingsGet},
    {"/api/settings", HTTP_POST, handleSettingsPost},
    {"/api/settings/reset", HTTP_POST, handleSettingsReset},
    {"/api/restart", HTTP_POST, handleRestart},
    {"/api/backup", HTTP_GET, handleBackup},
    {"/api/restore", HTTP_POST, handleRestore},
    {"/api/wifi", HTTP_GET, handleWifiStatus},
    {"/api/wifi/scan", HTTP_GET, handleWifiScan},
    {"/api/setup", HTTP_POST, handleSetupSave},
    {"/api/pod/devices", HTTP_GET, handlePodDevices},
    {"/api/hr/devices", HTTP_GET, handleHrDevices},
    {"/api/treadmills", HTTP_GET, handleTreadmills},
    {"/api/report", HTTP_GET, handleReport},
    {"/api/nearby", HTTP_GET, handleNearby},
    {"/api/inspect", HTTP_POST, handleInspect},
    {"/api/strava", HTTP_GET, handleStrava},
    {"/api/strava/connect", HTTP_POST, handleStravaConnect},
    {"/api/strava/code", HTTP_POST, handleStravaCode},
    {"/api/strava/upload", HTTP_POST, handleStravaUpload},
    {"/api/strava/disconnect", HTTP_POST, handleStravaDisconnect},
    {"/api/diag/tls", HTTP_POST, handleDiagTls},
    {"/api/update/check", HTTP_POST, handleUpdateCheck},
    {"/api/update/install", HTTP_POST, handleUpdateInstall},
    {"/strava", HTTP_GET, handleOauthBack},
    {"/oauth", HTTP_GET, handleOauthBack},
    {"/i18n/nl.json", HTTP_GET, handleNl},
    {"/i18n/de.json", HTTP_GET, handleDe},
    {"/i18n/es.json", HTTP_GET, handleEs},
    {"/i18n/it.json", HTTP_GET, handleIt},
    {"/i18n/pl.json", HTTP_GET, handlePl},
    {"/i18n/pt.json", HTTP_GET, handlePt},
    {"/i18n/pt-br.json", HTTP_GET, handlePtBr},
    {"/log", HTTP_ANY, handleLog},
    {"/services", HTTP_ANY, handleServices},
    {"/send", HTTP_ANY, handleSend},
    {"/control", HTTP_GET, handleControlPage},
    {"/setup", HTTP_GET, handleSetupPage},
    {"/update", HTTP_GET, handleUpdatePage},
    {"/update", HTTP_POST, handleUpdateDone},
    {"/generate_204", HTTP_ANY, handlePortal},  // captive portal checks of phones and computers
    {"/gen_204", HTTP_ANY, handlePortal},
    {"/hotspot-detect.html", HTTP_ANY, handlePortal},
    {"/connecttest.txt", HTTP_ANY, handlePortal},
    {"/ncsi.txt", HTTP_ANY, handlePortal},
    {nullptr, HTTP_ANY, nullptr},
};

// One handler for all routes: server.on() would keep about 120 bytes of memory for each of them.
class Routes : public RequestHandler {
 public:
  bool canHandle(HTTPMethod method, String uri) override {
    fn_ = nullptr;
    for (const Route* table : {kRoutes, kProgramRoutes})
      for (const Route* r = table; r->uri && !fn_; r++)
        if ((r->method == HTTP_ANY || r->method == method) && uri == r->uri) fn_ = r->fn;
    return fn_ != nullptr;
  }
  bool handle(WebServer&, HTTPMethod, String) override {
    fn_();
    return true;
  }
  bool canUpload(String) override { return fn_ == handleUpdateDone; }
  void upload(WebServer&, String, HTTPUpload&) override { handleUpdateUpload(); }

 private:
  void (*fn_)() = nullptr;
};

void webBegin() {
  server.addHandler(new Routes);
  server.onNotFound(handleNotFound);
  server.begin();
  static const char* kHeaders[] = {"Origin", "Referer", "If-None-Match"};
  server.collectHeaders(kHeaders, 3);  // after begin(), which clears the list
  liveBegin(statusJson);
}

void webLoop() {
  liveLoop();
  server.handleClient();
}
