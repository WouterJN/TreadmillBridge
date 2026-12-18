#include "live.h"

#include <WiFi.h>
#include <lwip/sockets.h>
#include <string>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>

#include "control.h"
#include "log.h"

namespace {

constexpr int kMaxClients = 3;
constexpr uint32_t kTokenMs = 30000;
constexpr uint32_t kStatusEveryMs = 1000;
constexpr size_t kMaxQueued = 8192;   // never more than this waits for one client
constexpr uint32_t kStalledMs = 10000; // a client that takes nothing this long (phone locked) is dropped
constexpr size_t kKeepFree = 12288;   // below this largest free block the live data waits: the rest goes first

struct Token {
  String value;
  uint32_t at = 0;
};
Token gTokens[4];

struct LiveClient {
  WiFiClient c;
  bool open = false;     // handshake done
  String req;            // handshake request so far
  uint32_t since = 0;    // connect time (handshake timeout)
  uint32_t logNext = 0;  // next log line to send
  uint8_t rx[128];       // a small incoming frame
  size_t rxLen = 0;
  std::string out;       // bytes waiting for the socket (sent without blocking)
  uint32_t sentAt = 0;   // last time the socket took something, or nothing was waiting
};
LiveClient gClients[kMaxClients];

WiFiServer* gServer = nullptr;
void (*gStatus)(String& j) = nullptr;
uint32_t gLastStatus = 0;

bool useToken(const String& t) {
  if (t.length() < 16) return false;
  for (Token& k : gTokens)
    if (k.value == t && millis() - k.at < kTokenMs) {
      k.value = "";
      return true;
    }
  return false;
}

String acceptKey(const String& key) {
  String s = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  uint8_t sha[20];
  mbedtls_sha1((const unsigned char*)s.c_str(), s.length(), sha);
  unsigned char out[40];
  size_t n = 0;
  mbedtls_base64_encode(out, sizeof(out), &n, sha, sizeof(sha));
  return String((const char*)out).substring(0, n);
}

void drop(LiveClient& k) {
  k.c.stop();
  k.open = false;
  k.out.clear();
  k.out.shrink_to_fit();
  k.req = "";
  k.rxLen = 0;
}

// Sends what is queued without ever waiting: the main loop (with the safety checks) must not stall on a slow or
// vanished client. False when the client is gone.
bool flush(LiveClient& k) {
  int fd = k.c.fd();
  if (fd < 0) return false;
  while (!k.out.empty()) {
    int r = ::send(fd, k.out.data(), k.out.size(), MSG_DONTWAIT);
    if (r > 0) {
      k.out.erase(0, (size_t)r);
      k.sentAt = millis();
      continue;
    }
    if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;  // try again next loop
    return false;
  }
  k.sentAt = millis();
  if (k.out.capacity() > 64) std::string().swap(k.out);  // nothing waits: give the memory back
  return true;
}

// Room for n more bytes? std::string ends the program when it cannot get memory, so ask first.
bool room(LiveClient& k, size_t n) {
  size_t need = k.out.size() + n;
  if (need > kMaxQueued) return false;
  if (need <= k.out.capacity()) return true;
  if (ESP.getMaxAllocHeap() < need + 1024) return false;
  k.out.reserve(need);
  return true;
}

bool queue(LiveClient& k, const char* data, size_t n) {
  if (!room(k, n)) return false;
  k.out.append(data, n);
  return flush(k);
}

// Ready for new data: everything before it is gone. A slow client just skips updates instead of piling them up.
bool ready(LiveClient& k) { return k.open && k.out.empty(); }

// One unmasked server frame (text 0x1, pong 0xA, close 0x8), queued: pre + data. False if the client cannot take it.
bool sendFrame(LiveClient& k, uint8_t op, const char* data, size_t len, const char* pre = "") {
  size_t pl = strlen(pre), n = pl + len;
  if (n > 0xFFFF) return false;
  char h[4];
  size_t hl = 2;
  h[0] = (char)(0x80 | op);
  if (n < 126) {
    h[1] = (char)n;
  } else {
    h[1] = 126;
    h[2] = (char)(n >> 8);
    h[3] = (char)n;
    hl = 4;
  }
  if (!room(k, hl + n)) return false;
  k.out.append(h, hl);  // header and data straight into the queue: no extra copy
  k.out.append(pre, pl);
  if (len) k.out.append(data, len);
  return flush(k);
}

bool sendText(LiveClient& k, const char* pre, const String& s) { return sendFrame(k, 0x1, s.c_str(), s.length(), pre); }

void handshake(LiveClient& k) {
  while (k.c.available() && k.req.length() < 1024) k.req += (char)k.c.read();
  if (k.req.indexOf("\r\n\r\n") < 0) {
    if (millis() - k.since > 3000 || k.req.length() >= 1024) drop(k);
    return;
  }
  String path = k.req.substring(k.req.indexOf(' ') + 1);
  path = path.substring(0, path.indexOf(' '));
  int ki = k.req.indexOf("Sec-WebSocket-Key:");
  if (ki < 0) ki = k.req.indexOf("sec-websocket-key:");
  int t = path.indexOf("t=");
  String token = t >= 0 ? path.substring(t + 2) : "";
  int amp = token.indexOf('&');
  if (amp >= 0) token = token.substring(0, amp);
  if (ki < 0 || !useToken(token)) {
    static const char kNo[] = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    queue(k, kNo, sizeof(kNo) - 1);
    drop(k);
    return;
  }
  String key = k.req.substring(ki + 18);
  key = key.substring(0, key.indexOf("\r\n"));
  key.trim();
  String ok = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
              acceptKey(key) + "\r\n\r\n";
  if (!queue(k, ok.c_str(), ok.length())) return drop(k);
  int si = path.indexOf("s=");
  k.logNext = si >= 0 ? (uint32_t)path.substring(si + 2).toInt() : 0;  // the page already has the lines before this
  k.req = "";
  k.open = true;
  k.sentAt = millis();
  String s;
  if (gStatus) gStatus(s);
  if (!sendText(k, "S", s)) drop(k);
}

// Frames from the page: "hb" (heartbeat), ping, close. Small and masked (client frames always are).
void receive(LiveClient& k) {
  while (k.c.available() && k.rxLen < sizeof(k.rx)) k.rx[k.rxLen++] = (uint8_t)k.c.read();
  while (k.rxLen >= 2) {
    uint8_t op = k.rx[0] & 0x0F;
    size_t len = k.rx[1] & 0x7F;
    bool masked = k.rx[1] & 0x80;
    if (len >= 126 || !masked) return drop(k);  // the page never sends long or unmasked frames
    size_t total = 2 + 4 + len;
    if (k.rxLen < total) return;
    uint8_t* m = k.rx + 2;
    char data[126];
    for (size_t i = 0; i < len; i++) data[i] = (char)(k.rx[6 + i] ^ m[i & 3]);
    data[len] = 0;
    if (op == 0x8) {
      sendFrame(k, 0x8, nullptr, 0);
      return drop(k);
    }
    if (op == 0x9) sendFrame(k, 0xA, data, len);
    if (op == 0x1 && len == 2 && data[0] == 'h' && data[1] == 'b') controlHeartbeat();
    memmove(k.rx, k.rx + total, k.rxLen - total);
    k.rxLen -= total;
  }
}

}  // namespace

void liveBegin(void (*statusJson)(String& j)) {
  gStatus = statusJson;
  if (gServer) return;
  gServer = new WiFiServer(kLivePort);
  gServer->begin();
  gServer->setNoDelay(true);
}

String liveNewToken() {
  Token* slot = &gTokens[0];
  for (Token& k : gTokens)
    if (k.value.isEmpty() || millis() - k.at >= kTokenMs) slot = &k;
  char b[33];
  for (int i = 0; i < 4; i++) snprintf(b + i * 8, 9, "%08lx", (unsigned long)esp_random());
  slot->value = b;
  slot->at = millis();
  return slot->value;
}

void liveCloseAll() {
  for (Token& t : gTokens) t.value = "";
  for (LiveClient& k : gClients)
    if (k.open || k.req.length()) drop(k);
}

int liveClients() {
  int n = 0;
  for (LiveClient& k : gClients) n += k.open;
  return n;
}

void liveLoop() {
  if (!gServer) return;
  WiFiClient nc = gServer->available();
  if (nc) {
    LiveClient* slot = nullptr;
    for (LiveClient& k : gClients)
      if (!k.c.connected()) {
        if (k.open || k.req.length()) drop(k);
        slot = &k;
        break;
      }
    if (slot) {
      slot->c = nc;
      slot->c.setNoDelay(true);
      slot->open = false;
      slot->req = "";
      slot->rxLen = 0;
      slot->out.clear();
      slot->since = millis();
    } else {
      nc.stop();  // full: that page keeps polling
    }
  }
  bool any = false;
  for (LiveClient& k : gClients) {
    if (!k.c.connected()) {
      if (k.open || k.req.length()) drop(k);
      continue;
    }
    if (!k.open) {
      handshake(k);
      continue;
    }
    if (!flush(k) || millis() - k.sentAt > kStalledMs) {
      drop(k);
      continue;
    }
    receive(k);
    any |= k.open;
  }
  if (!any || ESP.getMaxAllocHeap() < kKeepFree) return;
  uint32_t now = millis();
  static uint32_t lastLog = 0;
  if (now - lastLog >= 500) {  // new log lines, per client
    lastLog = now;
    for (LiveClient& k : gClients) {
      if (!ready(k)) continue;
      uint32_t next = 0;
      String text = logSince(k.logNext, next);
      if (next == k.logNext && text.isEmpty()) continue;
      k.logNext = next;
      char pre[16];
      snprintf(pre, sizeof(pre), "L%lu\n", (unsigned long)next);
      if (!sendText(k, pre, text)) drop(k);
    }
  }
  if (now - gLastStatus >= kStatusEveryMs && gStatus) {
    gLastStatus = now;
    bool want = false;
    for (LiveClient& k : gClients) want |= ready(k);
    if (!want) return;
    String s;
    gStatus(s);
    for (LiveClient& k : gClients)
      if (ready(k) && !sendText(k, "S", s)) drop(k);
  }
}
