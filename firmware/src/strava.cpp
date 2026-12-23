#include "strava.h"

#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <base64.h>
#include <esp_random.h>
#include <time.h>

#include <vector>

#include "control.h"
#include "json.h"
#include "log.h"
#include "mqtt.h"
#include "network.h"
#include "relay.h"
#include "settings.h"
#include "stats.h"
#include "ca.h"
#include "strava_util.h"
#include "treadmill.h"
#include "fwupdate.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

namespace {

// NVS "strava": per OAuth service (prefix "" Strava, "st_" SportTracks, "sm_" Smashrun) rt/at/exp/who/code/redir;
// run (upload mode requested); per service its list (ups, upi, …) and last result (err, ierr, …); next (epoch of the
// next automatic try)
Preferences prefs;

enum : uint8_t { UP_QUEUED = 1, UP_DONE = 2, UP_FAILED = 3, UP_SKIPPED = 4 };
struct __attribute__((packed)) Up {
  uint32_t start;
  uint64_t activity;  // the service's activity id (intervals.icu: the number after the "i"); 0 = none given
  uint8_t st, tries;
};
const uint8_t kMaxTries = 3;
const char* const kId[SVC_COUNT] = {"strava", "icu", "runalyze", "sporttracks", "smashrun", "webhook", "notify"};
const char* const kName[SVC_COUNT] = {"Strava", "intervals.icu", "Runalyze", "SportTracks", "Smashrun", "Webhook", "Notification"};
const char* const kUpKey[SVC_COUNT] = {"ups", "upi", "upr", "upt", "upm", "upw", "upn"};
const char* const kErrKey[SVC_COUNT] = {"err", "ierr", "rerr", "terr", "merr", "werr", "nerr"};
const uint8_t kCap[SVC_COUNT] = {50, 50, 30, 30, 30, 5, 5};  // newest first; older ones drop off
Up* gUps[SVC_COUNT];  // a list gets its memory when its service is used
int gNUps[SVC_COUNT] = {};
String gErr[SVC_COUNT];

// OAuth (Strava, SportTracks, Smashrun)
struct OAuth {
  UploadSvc svc;
  const char* pfx;
  String refresh, access, who, code, redirect, authState;
  uint32_t exp;
};
OAuth gOa[3] = {{SVC_STRAVA, "", "", "", "", "", "", "", 0},
                {SVC_SPORTTRACKS, "st_", "", "", "", "", "", "", 0},
                {SVC_SMASHRUN, "sm_", "", "", "", "", "", "", 0}};
OAuth* oa(UploadSvc s) {
  for (auto& o : gOa)
    if (o.svc == s) return &o;
  return nullptr;
}

uint32_t gNext = 0;
bool gUrgent = false;  // a click asked for it: go as soon as idle
uint32_t gRestartAt = 0;
uint32_t gQuietSince = 0;
bool gInPlace = false;  // sending with Bluetooth running: no all-roots fallback (that set does not fit in RAM)
int gLastCode = 0;      // of the last HTTP request (-1 = no connection, nothing was sent)
bool gNoNet = false;    // this run: a service could not be reached at all
// Light TLS (ECDSA chains: intervals.icu, Runalyze, ntfy.sh) with Bluetooth running: measured ~43 kB at the peak of the
// handshake. RSA-4096 chains (Strava, Telegram, …) do not fit next to Bluetooth: upload mode.
const uint32_t kInPlaceMinBlock = 48000;

void setErr(UploadSvc s, String e) {
  e.replace("\"", "'");
  e.replace("\\", "/");
  e.replace("\n", " ");
  if (e.length() > 160) e = e.substring(0, 160);
  gErr[s] = e;
}

bool room(int s) { return gUps[s] || (gUps[s] = (Up*)calloc(kCap[s], sizeof(Up))); }

String key(const OAuth& o, const char* k) { return String(o.pfx) + k; }

void load() {
  prefs.begin("strava", true);
  for (auto& o : gOa) {
    o.refresh = prefs.getString(key(o, "rt").c_str(), "");
    o.access = prefs.getString(key(o, "at").c_str(), "");
    o.exp = prefs.getUInt(key(o, "exp").c_str(), 0);
    o.who = prefs.getString(key(o, "who").c_str(), "");
    o.code = prefs.getString(key(o, "code").c_str(), "");
    o.redirect = prefs.getString(key(o, "redir").c_str(), "");
  }
  gNext = prefs.getUInt("next", 0);
  for (int s = 0; s < SVC_COUNT; s++) {
    gErr[s] = prefs.getString(kErrKey[s], "");
    size_t n = prefs.getBytesLength(kUpKey[s]);
    gNUps[s] = 0;
    if (n && n % sizeof(Up) == 0 && n <= sizeof(Up) * kCap[s] && room(s)) {
      prefs.getBytes(kUpKey[s], gUps[s], n);
      gNUps[s] = n / sizeof(Up);
    }
  }
  prefs.end();
}

void save() {
  prefs.begin("strava", false);
  for (auto& o : gOa) {
    prefs.putString(key(o, "rt").c_str(), o.refresh);
    prefs.putString(key(o, "at").c_str(), o.access);
    prefs.putUInt(key(o, "exp").c_str(), o.exp);
    prefs.putString(key(o, "who").c_str(), o.who);
    prefs.putString(key(o, "code").c_str(), o.code);
    prefs.putString(key(o, "redir").c_str(), o.redirect);
  }
  prefs.putUInt("next", gNext);
  for (int s = 0; s < SVC_COUNT; s++) {
    prefs.putString(kErrKey[s], gErr[s]);
    if (gNUps[s]) prefs.putBytes(kUpKey[s], gUps[s], sizeof(Up) * gNUps[s]);
    else prefs.remove(kUpKey[s]);
  }
  prefs.end();
}

void setRun(bool on) {
  prefs.begin("strava", false);
  prefs.putUChar("run", on ? 1 : 0);
  prefs.end();
}

Up* find(UploadSvc s, uint32_t start) {
  for (int i = 0; i < gNUps[s]; i++)
    if (gUps[s][i].start == start) return &gUps[s][i];
  return nullptr;
}

Up* add(UploadSvc s, uint32_t start) {  // nullptr: no memory
  Up* u = find(s, start);
  if (u) return u;
  if (!room(s)) return nullptr;
  memmove(gUps[s] + 1, gUps[s], sizeof(Up) * (kCap[s] - 1));
  if (gNUps[s] < kCap[s]) gNUps[s]++;
  gUps[s][0] = Up{start, 0, UP_QUEUED, 0};
  return &gUps[s][0];
}

int queued(UploadSvc s) {
  int n = 0;
  for (int i = 0; i < gNUps[s]; i++) n += gUps[s][i].st == UP_QUEUED;
  return n;
}

const String& clientId(UploadSvc s) { return s == SVC_STRAVA ? cfg.stravaId : s == SVC_SPORTTRACKS ? cfg.stId : cfg.smId; }
const String& clientSecret(UploadSvc s) {
  return s == SVC_STRAVA ? cfg.stravaSecret : s == SVC_SPORTTRACKS ? cfg.stSecret : cfg.smSecret;
}

bool notifyConfigured() {
  if (cfg.ntfType == "ntfy") return cfg.ntfUrl.length() > 0;
  if (cfg.ntfType == "pushover" || cfg.ntfType == "telegram") return cfg.ntfToken.length() && cfg.ntfUser.length();
  return false;
}

// set up (credentials filled in)
bool configured(UploadSvc s) {
  switch (s) {
    case SVC_STRAVA:
    case SVC_SPORTTRACKS:
    case SVC_SMASHRUN: return clientId(s).length() && clientSecret(s).length();
    case SVC_ICU: return cfg.icuKey.length() > 0;
    case SVC_RUNALYZE: return cfg.rnzToken.length() > 0;
    case SVC_WEBHOOK: return cfg.whUrl.length() > 0;
    case SVC_NOTIFY: return notifyConfigured();
    default: return false;
  }
}
bool connected(UploadSvc s) {
  OAuth* o = oa(s);
  return !o || o->refresh.length() > 0;
}
bool ready(UploadSvc s) { return configured(s) && connected(s); }
bool autoOn(UploadSvc s) {
  switch (s) {
    case SVC_STRAVA: return cfg.stravaAuto;
    case SVC_ICU: return cfg.icuAuto;
    case SVC_RUNALYZE: return cfg.rnzAuto;
    case SVC_SPORTTRACKS: return cfg.stAuto;
    case SVC_SMASHRUN: return cfg.smAuto;
    default: return true;  // webhook / notification: set up = on
  }
}
bool codePending() {
  for (auto& o : gOa)
    if (o.code.length() && configured(o.svc)) return true;
  return false;
}

// Where a service can be sent from: only in upload mode, always in place (plain http), or in place with enough RAM.
enum Where { W_MODE, W_PLAIN, W_LIGHT };
Where where(UploadSvc s) {
  switch (s) {
    case SVC_ICU:
    case SVC_RUNALYZE: return W_LIGHT;
    case SVC_WEBHOOK: return cfg.whUrl.startsWith("http://") ? W_PLAIN : W_MODE;
    case SVC_NOTIFY:
      if (cfg.ntfType != "ntfy") return W_MODE;
      if (cfg.ntfUrl.startsWith("http://")) return W_PLAIN;
      return bridge::urlHost(cfg.ntfUrl.c_str()) == "ntfy.sh" ? W_LIGHT : W_MODE;
    default: return W_MODE;
  }
}

bool idle(String* err) {
  const char* e = nullptr;
  if (!controlIdle()) e = "the belt is controlled by the bridge: stop first";
  else if (relayAppConnected()) e = "an app is connected: disconnect it first";
  else if (statsWorkoutActive()) e = "a workout is running: wait until it has ended";
  else if (updateBusy()) e = "a firmware update is busy";
  if (e && err) *err = e;
  return !e;
}

// ---------- HTTP(S) ----------

String jv(const String& j, const char* k) {
  String v;
  return jsonValue(j, k, v) ? v : String("");
}

// error text from a JSON reply (Strava: message/field/code; others: error/message/description)
String apiError(int code, const String& body) {
  String m = jv(body, "message"), f = jv(body, "field"), c = jv(body, "code");
  if (!m.length()) m = jv(body, "error_description");
  if (!m.length()) m = jv(body, "description");
  if (!m.length()) m = jv(body, "error");
  String e = "HTTP " + String(code);
  if (m.length()) e += ": " + m;
  if (f.length()) e += " (" + f + (c.length() ? " " + c : String("")) + ")";
  return e;
}

// Only the root certificate the site uses: each root loaded costs RAM during the handshake. Other sites: nullptr = all.
const char* caFor(const String& host) {
  if (host == "www.strava.com" || host == "api.telegram.org") return kCaGoDaddyG2;
  if (host == "intervals.icu" || host == "runalyze.com") return kCaGtsR4;
  if (host == "ntfy.sh") return kCaIsrgX2;
  if (host == "api.sporttracks.mobi") return kCaAmazon1;
  if (host == "api.smashrun.com" || host == "secure.smashrun.com") return kCaIsrgX1;
  if (host == "api.pushover.net") return kCaDigicertG2;
  return nullptr;
}

struct Header {
  const char* name;
  String value;
};

// An answer of a service is kept up to 8000 characters (enough for every token exchange and error text). What comes
// after that is read and dropped, so the connection ends normally, and the String grows a few times, not per byte.
constexpr size_t kMaxReply = 8000;
class CapSink : public Stream {
 public:
  CapSink(String& out, size_t max) : out_(out), max_(max) {}
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* p, size_t n) override {
    const size_t k = out_.length() < max_ ? std::min(n, max_ - out_.length()) : 0;
    if (k) out_.concat((const char*)p, k);  // no memory: only the tail is lost
    return n;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}

 private:
  String& out_;
  size_t max_;
};

int requestWith(const char* ca, const String& url, const char* method, const String& body, const char* type,
                const std::vector<Header>& headers, String& reply) {
  bool tls = url.startsWith("https://");
  WiFiClientSecure sc;
  WiFiClient pc;
  String all;
  if (tls) {
    if (!ca) all = caBundle(kUploadRoots);
    sc.setCACert(ca ? ca : all.c_str());
    sc.setHandshakeTimeout(20);
  }
  HTTPClient http;
  http.setUserAgent("TreadmillBridge/" FW_VERSION);
  http.setTimeout(tls ? 20000 : 8000);
  http.setConnectTimeout(tls ? 20000 : 5000);
  bool ok = tls ? http.begin(sc, url) : http.begin(pc, url);
  if (!ok) { reply = "bad address"; return -1; }
  for (auto& h : headers) http.addHeader(h.name, h.value);
  if (body.length() && type) http.addHeader("Content-Type", type);
  int code = http.sendRequest(method, body);
  if (code > 0) {
    reply = "";
    CapSink sink(reply, kMaxReply);
    http.writeToStream(&sink);  // Content-Length and chunked answers alike; the rest of a long one is dropped
  } else {
    reply = HTTPClient::errorToString(code);
  }
  http.end();
  gLastCode = code;
  return code;
}

// With the site's own root first; the full set when the connection fails (e.g. the site changed provider).
int request(const String& url, const char* method, const String& body, const char* type, const std::vector<Header>& headers,
            String& reply) {
  String host = bridge::urlHost(url.c_str()).c_str();
  const char* ca = caFor(host);
  int code = requestWith(ca, url, method, body, type, headers, reply);
  if (code == HTTPC_ERROR_CONNECTION_REFUSED && url.startsWith("https://") && ca && !gInPlace) {
    logf("UPLOAD: %s: no connection with its own root, trying all roots", host.c_str());
    code = requestWith(nullptr, url, method, body, type, headers, reply);
  }
  return code;
}

String bearer(UploadSvc s) { return "Bearer " + oa(s)->access; }

String when(uint32_t start) {
  String w = statsIsoTime(start).substring(0, 16);
  w.replace("T", " ");
  return w;
}

String enc(const String& s) { return bridge::urlEncode(std::string(s.c_str())).c_str(); }

// ---------- OAuth ----------

const char* tokenUrl(UploadSvc s) {
  return s == SVC_STRAVA        ? "https://www.strava.com/oauth/token"
         : s == SVC_SPORTTRACKS ? "https://api.sporttracks.mobi/oauth2/token"
                                : "https://secure.smashrun.com/oauth2/token";
}

bool takeTokens(OAuth& o, const String& body) {
  String at = jv(body, "access_token"), rt = jv(body, "refresh_token");
  if (!at.length() || (!rt.length() && !o.refresh.length())) return false;
  o.access = at;
  if (rt.length()) o.refresh = rt;  // SportTracks may keep the old refresh token
  String ea = jv(body, "expires_at"), ei = jv(body, "expires_in");
  if (ea.length()) o.exp = strtoul(ea.c_str(), nullptr, 10);
  else if (ei.length()) o.exp = (uint32_t)time(nullptr) + strtoul(ei.c_str(), nullptr, 10);
  else o.exp = (uint32_t)time(nullptr) + 3600;
  String fn = jv(body, "firstname"), ln = jv(body, "lastname");  // Strava's athlete
  if (fn.length() || ln.length()) {
    o.who = fn + " " + ln.substring(0, 1);
    o.who.trim();
  }
  return true;
}

int tokenCall(OAuth& o, const String& form, String& body) {
  int code = request(tokenUrl(o.svc), "POST", form, "application/x-www-form-urlencoded", {{"Accept", "application/json"}}, body);
  if (o.svc == SVC_SPORTTRACKS && (code == 400 || code == 415)) {  // its documentation shows JSON as well
    String j = "{";
    int i = 0;
    while (i < (int)form.length()) {
      int amp = form.indexOf('&', i);
      if (amp < 0) amp = form.length();
      String kv = form.substring(i, amp);
      int eq = kv.indexOf('=');
      String k = kv.substring(0, eq), v = bridge::queryParam(("?" + kv).c_str(), k.c_str()).c_str();
      put(j, "%\"%\":\"%\"", {j.length() > 1 ? "," : "", k, esc(v)});
      i = amp + 1;
    }
    j += "}";
    code = request(tokenUrl(o.svc), "POST", j, "application/json", {{"Accept", "application/json"}}, body);
  }
  return code;
}

bool exchangeCode(OAuth& o) {
  String body;
  String form = "client_id=" + enc(clientId(o.svc)) + "&client_secret=" + enc(clientSecret(o.svc)) + "&code=" + enc(o.code) +
                "&grant_type=authorization_code";
  if (o.svc != SVC_STRAVA) form += "&redirect_uri=" + enc(o.redirect);
  int code = tokenCall(o, form, body);
  o.code = "";
  if ((code == 200 || code == 201) && takeTokens(o, body)) {
    setErr(o.svc, "connected");
    logf("UPLOAD: %s connected%s%s", kName[o.svc], o.who.length() ? " as " : "", o.who.c_str());
    return true;
  }
  setErr(o.svc, "connecting failed: " + (code > 0 ? apiError(code, body) : body));
  logf("UPLOAD: %s: %s", kName[o.svc], gErr[o.svc].c_str());
  return false;
}

bool ensureToken(UploadSvc s) {
  OAuth& o = *oa(s);
  if (o.access.length() && o.exp > (uint32_t)time(nullptr) + 600) return true;
  String body;
  String form = "client_id=" + enc(clientId(s)) + "&client_secret=" + enc(clientSecret(s)) + "&refresh_token=" + enc(o.refresh) +
                "&grant_type=refresh_token";
  int code = tokenCall(o, form, body);
  if ((code == 200 || code == 201) && takeTokens(o, body)) return true;
  if (code == 400 || code == 401) {  // access withdrawn at the service, or another client id/secret
    o.refresh = o.access = "";
    o.exp = 0;
    setErr(s, String(kName[s]) + " refused the stored access (" + apiError(code, body) + "): connect again");
  } else {
    setErr(s, "token refresh failed: " + (code > 0 ? apiError(code, body) : body));
  }
  if (gLastCode == HTTPC_ERROR_CONNECTION_REFUSED) gNoNet = true;
  logf("UPLOAD: %s: %s", kName[s], gErr[s].c_str());
  return false;
}

// ---------- file uploads ----------

// Reads an HTTP reply (status, headers, body; chunked or not) until the server closes.
int readReply(WiFiClientSecure& c, String& body) {
  uint32_t t0 = millis();
  String line;
  int code = -1;
  bool chunked = false;
  auto readLine = [&](String& l) -> bool {
    l = "";
    while (millis() - t0 < 60000) {
      if (!c.available()) {
        if (!c.connected()) return l.length() > 0;
        delay(5);
        continue;
      }
      char ch = c.read();
      if (ch == '\n') { l.trim(); return true; }
      if (l.length() < 2000) l += ch;
    }
    return false;
  };
  if (!readLine(line)) return -1;
  int sp = line.indexOf(' ');
  if (sp > 0) code = line.substring(sp + 1).toInt();
  while (readLine(line) && line.length()) {
    String l = line;
    l.toLowerCase();
    if (l.startsWith("transfer-encoding:") && l.indexOf("chunked") > 0) chunked = true;
  }
  body = "";
  // n bytes of the body (n < 0: until the server closes), in blocks: the String grows a few times, not per byte.
  auto take = [&](long n) {
    char buf[256];
    while (n != 0 && millis() - t0 < 60000) {
      const int av = c.available();
      if (av <= 0) {
        if (!c.connected()) break;
        delay(5);
        continue;
      }
      size_t want = std::min<size_t>(av, sizeof(buf));
      if (n > 0) want = std::min<size_t>(want, (size_t)n);
      const int got = c.read((uint8_t*)buf, want);
      if (got <= 0) break;
      const size_t keep = body.length() < kMaxReply ? std::min<size_t>(got, kMaxReply - body.length()) : 0;
      if (keep) body.concat(buf, keep);
      if (n > 0) n -= got;
    }
  };
  if (chunked) {
    while (readLine(line)) {
      long n = strtol(line.c_str(), nullptr, 16);
      if (n <= 0) break;
      take(n);
      readLine(line);  // CRLF after the chunk
    }
  } else {
    take(-1);
  }
  return code;
}

// POST multipart/form-data: the fields, then the workout's TCX file streamed from the flash.
// -1 = no connection, -2 = no track.
int postTcx(const char* host, const String& path, const Header& auth, uint32_t start,
            const std::vector<std::pair<const char*, std::string>>& fields, const char* fileField, String& reply) {
  struct Count : TextSink {
    size_t n = 0;
    void write(const char*, size_t k) override { n += k; }
  } len;
  if (!statsTcx(start, len)) { reply = "no track stored"; return -2; }
  const size_t tcxLen = len.n;
  std::string b = "TreadmillBridge" + std::to_string(start) + std::to_string(esp_random() & 0xFFFF);
  std::string pre;
  for (auto& f : fields) pre += bridge::multipartField(b, f.first, f.second);
  pre += bridge::multipartFileHead(b, fileField, "treadmill-" + std::to_string(start) + ".tcx", "application/xml");
  std::string post = bridge::multipartEnd(b);
  String all;
  WiFiClientSecure c;
  const char* ca = caFor(host);
  if (!ca) all = caBundle(kUploadRoots);
  c.setCACert(ca ? ca : all.c_str());
  c.setHandshakeTimeout(20);
  c.setTimeout(20);
  if (!c.connect(host, 443)) {  // with the site's own root; then all roots (the site may have changed provider)
    char e[100] = "";
    c.lastError(e, sizeof(e));
    if (gInPlace || !ca) {
      reply = String("no connection (") + e + ")";
      gLastCode = -1;
      return -1;
    }
    logf("UPLOAD: %s: no connection with its own root (%s), trying all roots", host, e);
    c.stop();
    all = caBundle(kUploadRoots);
    c.setCACert(all.c_str());
    if (!c.connect(host, 443)) {
      c.lastError(e, sizeof(e));
      reply = String("no connection (") + e + ")";
      gLastCode = -1;
      return -1;
    }
  }
  c.print("POST " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: TreadmillBridge/" FW_VERSION "\r\n" + auth.name + ": " +
          auth.value + "\r\nAccept: application/json\r\nContent-Type: multipart/form-data; boundary=" + b.c_str() +
          "\r\nContent-Length: " + String((unsigned)(pre.size() + tcxLen + post.size())) + "\r\nConnection: close\r\n\r\n");
  c.write((const uint8_t*)pre.data(), pre.size());
  struct Body : TextSink {  // in pieces of 1 kB: every write is an encrypted record of its own
    WiFiClientSecure& c;
    size_t n = 0;
    uint8_t b[1024] = {};
    explicit Body(WiFiClientSecure& client) : c(client) {}
    void write(const char* p, size_t k) override {
      for (; k--; p++) {
        b[n++] = (uint8_t)*p;
        if (n == sizeof(b)) flush();
      }
    }
    void flush() { if (n) c.write(b, n); n = 0; }
  };
  {
    std::unique_ptr<Body> out(new Body(c));
    statsTcx(start, *out);
    out->flush();
  }
  c.write((const uint8_t*)post.data(), post.size());
  int code = readReply(c, reply);
  c.stop();
  gLastCode = code < 0 ? HTTPC_ERROR_READ_TIMEOUT : code;  // sent, but no answer: may have arrived
  return code;
}

String workoutName(bool walk) { return walk ? "Treadmill walk" : "Treadmill run"; }

// The common answers: no track, no connection, refused, rate limit. True when handled (result in u / go).
bool commonResult(UploadSvc s, Up& u, int code, const String& body, bool& go) {
  go = true;
  if (code == -2) { u.st = UP_FAILED; setErr(s, "no track stored for the workout of " + when(u.start)); return true; }
  if (code < 0) { setErr(s, "no connection: " + body); go = false; return true; }
  if (code == 401 || code == 403) {
    OAuth* o = oa(s);
    if (o) { o->access = ""; o->exp = 0; }
    setErr(s, String(kName[s]) + " refused the access (" + apiError(code, body) + ")");
    go = false;
    return true;
  }
  if (code == 429) { u.tries--; setErr(s, String(kName[s]) + "'s rate limit: trying again later"); go = false; return true; }
  return false;
}

void failedTry(UploadSvc s, Up& u, int code, const String& body) {
  setErr(s, "failed: " + (code > 0 ? apiError(code, body) : String("no reply")));
  if (u.tries >= kMaxTries) u.st = UP_FAILED;
  logf("UPLOAD: %s: %s", kName[s], gErr[s].c_str());
}

void done(UploadSvc s, Up& u, uint64_t activity, const String& what) {
  u.activity = activity;
  u.st = UP_DONE;
  setErr(s, what + " " + when(u.start));
  logf("UPLOAD: %s: workout %u %s", kName[s], (unsigned)u.start, what.c_str());
}

// Strava: POST /api/v3/uploads, wait for Strava to process it, then set the sport type (TCX says "Running"; slow
// workouts become a Walk). Returns false on a hard stop (rate limit, token): the rest waits for the next run.
bool uploadStrava(Up& u, bool walk) {
  String body;
  bool go;
  int code = postTcx("www.strava.com", "/api/v3/uploads", {"Authorization", bearer(SVC_STRAVA)}, u.start,
                     {{"data_type", "tcx"}, {"trainer", "1"}, {"external_id", "treadmill-bridge-" + std::to_string(u.start)},
                      {"name", workoutName(walk).c_str()}},
                     "file", body);
  if (commonResult(SVC_STRAVA, u, code, body, go)) return go;
  if (code != 201 && code != 200) { failedTry(SVC_STRAVA, u, code, body); return true; }
  String id = jv(body, "id_str");
  if (!id.length()) id = jv(body, "id");
  String err = jv(body, "error"), act = jv(body, "activity_id");
  for (int i = 0; i < 30 && !act.length() && !err.length() && id.length(); i++) {  // Strava processes the file (~60 s max)
    delay(2000);
    if (request("https://www.strava.com/api/v3/uploads/" + id, "GET", "", nullptr, {{"Authorization", bearer(SVC_STRAVA)}}, body) != 200)
      continue;
    err = jv(body, "error");
    act = jv(body, "activity_id");
  }
  uint64_t dup = bridge::stravaDuplicateId(std::string(err.c_str()));
  if (dup) { done(SVC_STRAVA, u, dup, "already on Strava:"); return true; }
  if (err.length() || !act.length()) {
    setErr(SVC_STRAVA, err.length() ? "Strava could not read the workout: " + err : String("Strava is still processing: check Strava"));
    if (err.length() || u.tries >= kMaxTries) u.st = UP_FAILED;
    logf("UPLOAD: Strava: %s", gErr[SVC_STRAVA].c_str());
    return true;
  }
  done(SVC_STRAVA, u, strtoull(act.c_str(), nullptr, 10), "uploaded");
  if (walk) {
    int k = request("https://www.strava.com/api/v3/activities/" + act, "PUT", "sport_type=Walk&trainer=1",
                    "application/x-www-form-urlencoded", {{"Authorization", bearer(SVC_STRAVA)}}, body);
    if (k != 200) logf("UPLOAD: Strava: could not set the sport type: %s", apiError(k, body).c_str());
  }
  return true;
}

// intervals.icu: POST /api/v1/athlete/0/activities ("0" = the athlete of the API key). Duplicates (same file) come
// back with 200 and the existing activity. Slow workouts become a Walk afterwards.
bool uploadIcu(Up& u, bool walk) {
  String body;
  bool go;
  String auth = "Basic " + base64::encode("API_KEY:" + cfg.icuKey);
  String path = "/api/v1/athlete/0/activities?name=" + enc(workoutName(walk)) + "&device_name=" + enc("Treadmill Bridge") +
                "&external_id=treadmill-bridge-" + String(u.start);
  int code = postTcx("intervals.icu", path, {"Authorization", auth}, u.start, {}, "file", body);
  if (commonResult(SVC_ICU, u, code, body, go)) return go;
  String id = jv(body, "id");
  if ((code != 200 && code != 201) || !id.length()) { failedTry(SVC_ICU, u, code, body); return true; }
  done(SVC_ICU, u, strtoull(id.c_str() + (id[0] == 'i' ? 1 : 0), nullptr, 10),
       code == 201 ? "uploaded" : "already on intervals.icu:");
  if (code == 201 && walk) {
    int k = request("https://intervals.icu/api/v1/activity/" + id, "PUT", "{\"type\":\"Walk\",\"trainer\":true}", "application/json",
                    {{"Authorization", auth}}, body);
    if (k != 200) logf("UPLOAD: intervals.icu: could not set the type: %s", apiError(k, body).c_str());
  }
  return true;
}

// Runalyze personal API: POST /api/v1/activities/uploads with the token header; the file is queued at Runalyze
// (no activity id in the answer).
bool uploadRunalyze(Up& u, bool) {
  String body;
  bool go;
  int code = postTcx("runalyze.com", "/api/v1/activities/uploads", {"token", cfg.rnzToken}, u.start, {}, "file", body);
  if (commonResult(SVC_RUNALYZE, u, code, body, go)) return go;
  if (code < 200 || code > 299 || body.indexOf("No valid token") >= 0) { failedTry(SVC_RUNALYZE, u, code, body); return true; }
  done(SVC_RUNALYZE, u, 0, "uploaded");
  return true;
}

// SportTracks: POST /api/v2/fileUpload (format TCX, the file as "data"); the answer lists the new activity's address.
bool uploadSportTracks(Up& u, bool walk) {
  String body;
  bool go;
  int code = postTcx("api.sporttracks.mobi", "/api/v2/fileUpload", {"Authorization", bearer(SVC_SPORTTRACKS)}, u.start,
                     {{"format", "TCX"}, {"name", workoutName(walk).c_str()}}, "data", body);
  if (commonResult(SVC_SPORTTRACKS, u, code, body, go)) return go;
  if (code < 200 || code > 299) { failedTry(SVC_SPORTTRACKS, u, code, body); return true; }
  int p = body.indexOf("fitnessActivity/");
  uint64_t id = p >= 0 ? strtoull(body.c_str() + p + 16, nullptr, 10) : 0;
  done(SVC_SPORTTRACKS, u, id, "uploaded");
  return true;
}

// Smashrun: POST /v1/my/activities/ with the activity as JSON (summary; Smashrun takes runs only).
bool uploadSmashrun(Up& u, bool walk) {
  if (walk) {
    u.st = UP_SKIPPED;
    setErr(SVC_SMASHRUN, "walk of " + when(u.start) + " skipped (Smashrun only takes runs)");
    return true;
  }
  bridge::TcxLap lap;
  if (!statsWorkoutLap(u.start, lap)) { u.st = UP_FAILED; setErr(SVC_SMASHRUN, "workout not found"); return true; }
  String j = "{\"externalId\":\"treadmill-bridge-" + String(u.start) + "\",\"startDateTimeLocal\":\"" + statsIsoTime(u.start) +
             "\",\"distance\":" + String(lap.distM / 1000.0, 3) + ",\"duration\":" + String(lap.timeS) +
             ",\"activityType\":\"running\",\"terrain\":\"treadmill\",\"weatherType\":\"indoor\",\"notes\":\"Treadmill Bridge\"";
  if (lap.avgHr) j += ",\"heartRateAverage\":" + String(lap.avgHr);
  j += "}";
  String body;
  bool go;
  int code = request("https://api.smashrun.com/v1/my/activities/", "POST", j, "application/json",
                     {{"Authorization", bearer(SVC_SMASHRUN)}}, body);
  if (commonResult(SVC_SMASHRUN, u, code, body, go)) return go;
  if (code < 200 || code > 299) { failedTry(SVC_SMASHRUN, u, code, body); return true; }
  uint64_t id = 0;
  for (int i = 0; i < (int)body.length(); i++)
    if (isdigit((unsigned char)body[i])) { id = strtoull(body.c_str() + i, nullptr, 10); break; }
  done(SVC_SMASHRUN, u, id, "uploaded");
  return true;
}

String baseUrl() { return "http://" + WiFi.localIP().toString(); }

bool sendWebhook(Up& u, bool walk) {
  bridge::TcxLap lap;
  if (!statsWorkoutLap(u.start, lap)) { u.st = UP_FAILED; setErr(SVC_WEBHOOK, "workout not found"); return true; }
  std::string j = bridge::workoutJson(lap, walk, statsIsoTime(u.start).c_str(), cfg.bridgeName.c_str(), baseUrl().c_str());
  String body;
  int code = request(cfg.whUrl, "POST", j.c_str(), "application/json", {}, body);
  if (code >= 200 && code <= 299) { done(SVC_WEBHOOK, u, 0, "sent"); return true; }
  if (code < 0) { setErr(SVC_WEBHOOK, "no connection: " + body); return false; }
  failedTry(SVC_WEBHOOK, u, code, body);
  return true;
}

bool sendNotify(Up& u, bool walk) {
  bridge::TcxLap lap;
  if (!statsWorkoutLap(u.start, lap)) { u.st = UP_FAILED; setErr(SVC_NOTIFY, "workout not found"); return true; }
  String text = bridge::workoutText(lap, walk).c_str();
  String body;
  int code;
  bool ok = false;
  if (cfg.ntfType == "ntfy") {
    std::vector<Header> h = {{"Title", "Treadmill Bridge"}, {"Tags", walk ? "walking" : "running"}};
    if (cfg.ntfToken.length()) h.push_back({"Authorization", "Bearer " + cfg.ntfToken});
    code = request(cfg.ntfUrl, "POST", text, "text/plain; charset=utf-8", h, body);
    ok = code == 200;
  } else if (cfg.ntfType == "pushover") {
    code = request("https://api.pushover.net/1/messages.json", "POST",
                   "token=" + enc(cfg.ntfToken) + "&user=" + enc(cfg.ntfUser) + "&title=" + enc("Treadmill Bridge") + "&message=" + enc(text),
                   "application/x-www-form-urlencoded", {}, body);
    ok = code == 200 && jv(body, "status") == "1";
  } else {
    code = request("https://api.telegram.org/bot" + cfg.ntfToken + "/sendMessage", "POST",
                   "chat_id=" + enc(cfg.ntfUser) + "&text=" + enc(text), "application/x-www-form-urlencoded", {}, body);
    ok = code == 200 && jv(body, "ok") == "true";
  }
  if (ok) { done(SVC_NOTIFY, u, 0, "sent"); return true; }
  if (code < 0) { setErr(SVC_NOTIFY, "no connection: " + body); return false; }
  if (code == 429) { u.tries--; setErr(SVC_NOTIFY, "rate limit: trying again later"); return false; }
  failedTry(SVC_NOTIFY, u, code, body);
  return true;
}

enum RunResult { RUN_OK, RUN_FAILED, RUN_NO_ROOM };

// Up to 5 queued workouts of one service, oldest first. RUN_NO_ROOM (in place only): no connection, most likely too
// little RAM next to Bluetooth; that try is not counted and upload mode takes over.
RunResult uploadService(UploadSvc sv) {
  RunResult r = RUN_OK;
  int sent = 0;
  for (int i = gNUps[sv] - 1; i >= 0 && sent < 5; i--) {
    Up& u = gUps[sv][i];
    if (u.st != UP_QUEUED) continue;
    if (oa(sv) && !ensureToken(sv)) return RUN_FAILED;
    u.tries++;  // counted before the attempt: a crash during an upload also counts
    if (u.tries > kMaxTries) { u.st = UP_FAILED; continue; }
    save();
    uint32_t timeS = 0;
    float avg = 0;
    statsWorkoutInfo(u.start, timeS, avg);
    bool walk = strcmp(bridge::stravaSportType(avg), "Walk") == 0;
    gLastCode = 0;
    bool go = true;
    switch (sv) {
      case SVC_STRAVA: go = uploadStrava(u, walk); break;
      case SVC_ICU: go = uploadIcu(u, walk); break;
      case SVC_RUNALYZE: go = uploadRunalyze(u, walk); break;
      case SVC_SPORTTRACKS: go = uploadSportTracks(u, walk); break;
      case SVC_SMASHRUN: go = uploadSmashrun(u, walk); break;
      case SVC_WEBHOOK: go = sendWebhook(u, walk); break;
      case SVC_NOTIFY: go = sendNotify(u, walk); break;
      default: break;
    }
    sent++;
    const bool unreached = gLastCode == HTTPC_ERROR_CONNECTION_REFUSED && u.st == UP_QUEUED;
    if (unreached) u.tries--, gNoNet = true;  // says nothing about this workout: such a try does not count
    if (gInPlace && u.st == UP_QUEUED && gLastCode < 0 && where(sv) == W_LIGHT) {
      if (!unreached) u.tries--;
      save();
      return RUN_NO_ROOM;
    }
    if (u.st != UP_DONE) r = RUN_FAILED;
    if (!go) break;
  }
  return r;
}

// After a run that did not go well: half an hour, or 2 hours when a service was not even reachable (upload mode restarts
// the bridge, and an internet outage can last).
uint32_t retryS() { return gNoNet ? 7200 : 1800; }

// Everything that can go while the bridge keeps running. false: something needs upload mode after all.
bool sendInPlace() {
  bool light = false;
  for (int s = 0; s < SVC_COUNT; s++)
    if (ready((UploadSvc)s) && queued((UploadSvc)s) && where((UploadSvc)s) == W_LIGHT) light = true;
  if (light) {
    uint32_t block = ESP.getMaxAllocHeap();
    if (block < kInPlaceMinBlock) {
      logf("UPLOAD: largest free block %u bytes, too little to upload in place", (unsigned)block);
      return false;
    }
    bleScansPause(true);
    mqttPause(true);
    delay(300);
    logf("UPLOAD: sending in place (free %u, largest block %u)", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
  }
  gInPlace = true;
  gNoNet = false;
  bool failed = false, noRoom = false;
  for (int s = 0; s < SVC_COUNT && !noRoom; s++) {
    UploadSvc sv = (UploadSvc)s;
    if (!ready(sv) || !queued(sv) || where(sv) == W_MODE) continue;
    RunResult r = uploadService(sv);
    if (r == RUN_NO_ROOM) noRoom = true;
    else if (r == RUN_FAILED) failed = true;
  }
  gInPlace = false;
  if (light) {
    mqttPause(false);
    bleScansPause(false);
  }
  if (noRoom) {
    logf("UPLOAD: no connection in place (min free %u), using upload mode", (unsigned)ESP.getMinFreeHeap());
    return false;
  }
  gNext = failed ? (uint32_t)time(nullptr) + retryS() : 0;
  save();
  return true;
}

void requestMode() {
  setRun(true);
  gRestartAt = millis() + 1500;
  logf("UPLOAD: restarting into upload mode (no Bluetooth for about 30 s)");
}

}  // namespace

bool uploadSvcFromName(const String& name, UploadSvc& out) {
  for (int s = 0; s < SVC_COUNT; s++)
    if (name == kId[s]) { out = (UploadSvc)s; return true; }
  return false;
}

void stravaSetup() {
  load();
}

bool stravaModePending() {
  prefs.begin("strava", true);
  uint8_t r = prefs.getUChar("run", 0);
  prefs.end();
  return r != 0;
}

void stravaModeRun() {
  setRun(false);  // first: a crash here must not loop
  load();
  logf("UPLOAD MODE: %s", codePending() ? "connecting" : "sending");
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("treadmill-bridge");
  if (cfg.wifiSsid.length()) WiFi.begin(cfg.wifiSsid.c_str(), cfg.wifiPass.c_str());
  else WiFi.begin();
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 30000) delay(200);
  bool ok = WiFi.status() == WL_CONNECTED;
  String why;
  if (ok) {
    networkClockStart();
    while (time(nullptr) < 1700000000 && millis() - t0 < 45000) delay(200);
    ok = time(nullptr) >= 1700000000;
    if (!ok) why = "clock not set (no NTP)";
  } else {
    why = "no Wi-Fi in upload mode";
  }
  bool failed = !ok;
  if (!ok)
    for (int s = 0; s < SVC_COUNT; s++)
      if (queued((UploadSvc)s)) setErr((UploadSvc)s, why);
  if (ok) {  // until this run ends well: the next automatic try is in 30 min (also after a crash)
    gNext = (uint32_t)time(nullptr) + 1800;
    save();
  }
  for (auto& o : gOa)
    if (ok && o.code.length() && configured(o.svc)) failed |= !exchangeCode(o);
  for (int s = 0; ok && s < SVC_COUNT; s++)
    if (ready((UploadSvc)s) && queued((UploadSvc)s) && uploadService((UploadSvc)s) != RUN_OK) failed = true;
  gNext = failed ? (uint32_t)time(nullptr) + retryS() : 0;
  save();
  logf("UPLOAD MODE: done, restarting");
  delay(500);
  ESP.restart();
  for (;;) delay(1000);
}

void stravaLoop() {
  uint32_t now = millis();
  if (gRestartAt) {
    if ((int32_t)(now - gRestartAt) >= 0) { delay(200); ESP.restart(); }
    return;
  }
  if (!idle(nullptr)) { gQuietSince = now; return; }
  static uint32_t last = 0;
  if (now - last < 5000) return;
  last = now;
  if (WiFi.status() != WL_CONNECTED || !statsClockValid()) return;
  bool code = codePending();
  bool work = code;
  for (int s = 0; s < SVC_COUNT; s++) work |= ready((UploadSvc)s) && queued((UploadSvc)s);
  if (!work) { gUrgent = false; return; }
  // automatic: 2 min after the belt went quiet, and not before the retry time after a failure
  bool autoOk = now - gQuietSince > 120000 && (uint32_t)time(nullptr) >= gNext;
  if (!(gUrgent || code || autoOk)) return;
  bool needMode = code;
  for (int s = 0; s < SVC_COUNT; s++)
    if (ready((UploadSvc)s) && queued((UploadSvc)s) && where((UploadSvc)s) == W_MODE) needMode = true;
  if (!needMode && sendInPlace()) {
    gUrgent = false;
    return;
  }
  requestMode();
}

void stravaWorkoutFinished(uint32_t start, uint32_t timeS) {
  if (!start || timeS < 60) return;
  uint32_t t = 0;
  float avg = 0;
  bool walk = statsWorkoutInfo(start, t, avg) && strcmp(bridge::stravaSportType(avg), "Walk") == 0;
  bool any = false;
  for (int s = 0; s < SVC_COUNT; s++) {
    if (!autoOn((UploadSvc)s) || !ready((UploadSvc)s)) continue;
    if (s == SVC_SMASHRUN && walk) continue;  // takes runs only
    add((UploadSvc)s, start);
    any = true;
  }
  if (!any) return;
  save();
  logf("UPLOAD: workout queued");
}

bool stravaAuthorizeUrl(UploadSvc svc, const String& redirect, String& url, String& error) {
  OAuth* o = oa(svc);
  if (!o) { error = "this service has no Connect"; return false; }
  if (!configured(svc)) { error = "fill in the client id and secret and save first"; return false; }
  if (!redirect.startsWith("http")) { error = "bad return address"; return false; }
  char st[24];
  snprintf(st, sizeof(st), "%d%08lx%08lx", (int)svc, (unsigned long)esp_random(), (unsigned long)esp_random());
  o->authState = st;
  o->redirect = redirect;
  String id = enc(clientId(svc)), ru = enc(redirect);
  if (svc == SVC_STRAVA)
    url = "https://www.strava.com/oauth/authorize?client_id=" + id + "&response_type=code&redirect_uri=" + ru +
          "&approval_prompt=auto&scope=activity:write&state=" + o->authState;
  else if (svc == SVC_SPORTTRACKS)
    url = "https://api.sporttracks.mobi/oauth2/authorize?client_id=" + id + "&redirect_uri=" + ru + "&state=" + o->authState +
          "&response_type=code";
  else
    url = "https://secure.smashrun.com/oauth2/authenticate?client_id=" + id + "&scope=write_activity&redirect_uri=" + ru +
          "&response_type=code&state=" + o->authState;
  return true;
}

bool stravaSetCode(int& svc, const String& in, String& error, bool needState) {
  std::string code, state, scope, err;
  if (!bridge::stravaCodeFrom(std::string(in.c_str()), code, state, scope, err)) { error = err.c_str(); return false; }
  if (svc < 0) {  // from the state: "<service digit><random>"
    if (state.size() && isdigit((unsigned char)state[0])) svc = state[0] - '0';
    else svc = SVC_STRAVA;
  }
  OAuth* o = svc >= 0 && svc < SVC_COUNT ? oa((UploadSvc)svc) : nullptr;
  if (!o) { error = "unknown service"; return false; }
  if (needState && (state.empty() || o->authState.isEmpty())) {
    error = "this approval did not start with Connect on this bridge: click Connect again";
    return false;
  }
  if (state.size() && String(state.c_str()) != o->authState) {
    error = "this approval belongs to an older Connect click: click Connect again";
    return false;
  }
  if (svc == SVC_STRAVA && scope.size() && scope.find("activity:write") == std::string::npos) {
    error = "allow \"Upload your activities\" at Strava (click Connect again)";
    return false;
  }
  if (!configured(o->svc)) { error = "fill in the client id and secret and save first"; return false; }
  if (!idle(&error)) return false;
  o->code = code.c_str();
  o->authState = "";
  setErr(o->svc, "connecting…");
  save();
  gUrgent = true;
  return true;
}

bool stravaUpload(UploadSvc svc, uint32_t start, String& error) {
  if (svc >= SVC_COUNT) { error = "unknown service"; return false; }
  if (!ready(svc)) { error = String("set up ") + kName[svc] + " first (Settings)"; return false; }
  if (!statsClockValid()) { error = "the clock is not set yet"; return false; }
  if (!idle(&error)) return false;
  Up* u = add(svc, start);
  if (!u) { error = "not enough memory"; return false; }
  u->st = UP_QUEUED;
  u->tries = 0;
  save();
  gUrgent = true;
  return true;
}

void stravaDisconnect(UploadSvc svc) {
  OAuth* o = oa(svc);
  if (o) {
    o->refresh = o->access = o->who = o->code = "";
    o->exp = 0;
  }
  for (int i = 0; i < gNUps[svc]; i++)
    if (gUps[svc][i].st == UP_QUEUED) gUps[svc][i].st = UP_FAILED;
  setErr(svc, o ? "not connected" : "");
  save();
  logf("UPLOAD: %s disconnected", kName[svc]);
}

String stravaJson() {
  bool busy = gRestartAt || codePending() || gUrgent;
  String j;
  j.reserve(1200);
  for (int i = 0; i < SVC_COUNT; i++) {
    UploadSvc s = (UploadSvc)i;
    OAuth* o = oa(s);
    if (i) put(j, ",\"%\":", {kId[i]});  // Strava itself: on the top level
    put(j, "{\"configured\":%,\"connected\":%,\"auto\":%,\"queued\":%,\"state\":\"%\",\"in_place\":%",
        {configured(s), connected(s), autoOn(s), queued(s), esc(gErr[s]), where(s) != W_MODE});
    if (o) put(j, ",\"athlete\":\"%\"", {esc(o->who)});
    put(j, i ? "}" : ",\"busy\":%", {busy});
  }
  put(j, "}");
  return j;
}

void stravaForget(uint32_t start) {
  bool any = false;
  for (int s = 0; s < SVC_COUNT; s++)
    for (int i = 0; i < gNUps[s]; i++)
      if (gUps[s][i].start == start) {
        memmove(gUps[s] + i, gUps[s] + i + 1, sizeof(Up) * (gNUps[s] - i - 1));
        gNUps[s]--, i--, any = true;
      }
  if (any) save();
}

String stravaHistoryField(uint32_t start) {
  String o;
  for (int s = 0; s < SVC_CLOUD; s++) {
    const Up* u = find((UploadSvc)s, start);
    if (!u) continue;
    o += String(",\"") + kId[s] + "\":\"";
    if (u->st == UP_DONE) {
      char b[24];
      if (u->activity) snprintf(b, sizeof(b), "%s%llu", s == SVC_ICU ? "i" : "", (unsigned long long)u->activity);
      else strcpy(b, "ok");
      o += b;
    } else {
      o += u->st == UP_QUEUED ? "queued" : u->st == UP_SKIPPED ? "skipped" : "failed";
    }
    o += "\"";
  }
  return o;
}

// Diagnostic: one HTTPS connection (no upload) with Bluetooth running, to see whether uploads could run without the
// restart. Scans and MQTT are paused around it. Reports free heap / largest free block at each step.
bool stravaTlsTest(const String& to, bool allRoots, String& json, String& err) {
  if (allRoots) {  // measured: parsing all of them next to Bluetooth takes the free memory down to ~9 kB
    err = "all roots together do not fit next to Bluetooth (uploads use them only in upload mode)";
    return false;
  }
  if (!idle(&err)) return false;
  if (WiFi.status() != WL_CONNECTED) { err = "no Wi-Fi"; return false; }
  const char* host = to == "icu" ? "intervals.icu" : to == "runalyze" ? "runalyze.com" : to == "ntfy" ? "ntfy.sh" : "www.strava.com";
  const char* path = to == "icu" ? "/api/v1/athlete/0" : to == "runalyze" ? "/api/v1/ping" : to == "ntfy" ? "/v1/health" : "/api/v3/athlete";
  auto snap = [](const char* name) {
    return String("\"") + name + "\":{\"free\":" + String(ESP.getFreeHeap()) + ",\"largest\":" + String(ESP.getMaxAllocHeap()) +
           ",\"min_ever\":" + String(ESP.getMinFreeHeap()) + "}";
  };
  json = "{\"host\":\"" + String(host) + "\",\"roots\":\"own\"," + snap("before");
  bleScansPause(true);
  mqttPause(true);
  delay(500);
  json += "," + snap("paused");
  uint32_t t0 = millis();
  int status = -1;
  String tlsErr;
  {
    WiFiClientSecure c;
    c.setCACert(caFor(host));
    c.setHandshakeTimeout(20);
    c.setTimeout(10);
    if (c.connect(host, 443)) {
      json += "," + snap("connected");
      c.print(String("GET ") + path + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: TreadmillBridge/" FW_VERSION
              "\r\nConnection: close\r\n\r\n");
      String line = c.readStringUntil('\n');  // HTTP/1.1 401 ...
      int sp = line.indexOf(' ');
      if (sp > 0) status = line.substring(sp + 1).toInt();
      json += "," + snap("replied");
      c.stop();
    } else {
      char e[100] = "";
      c.lastError(e, sizeof(e));
      tlsErr = e;
    }
  }
  uint32_t ms = millis() - t0;
  json += "," + snap("closed");
  mqttPause(false);
  bleScansPause(false);
  json += ",\"http_status\":" + String(status) + ",\"ms\":" + String(ms);
  if (tlsErr.length()) json += ",\"tls_error\":\"" + tlsErr + "\"";
  json += "}";
  logf("UPLOAD: TLS test %s", json.c_str());
  return true;
}
