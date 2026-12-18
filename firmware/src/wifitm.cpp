#include "wifitm.h"

#include <WiFi.h>
#include <esp_random.h>
#include <mbedtls/base64.h>

#include "log.h"

namespace {

enum class St : uint8_t { Off, Idle, Handshake, Open };
St gSt = St::Off;
WiFiClient gC;
String gHost;
uint16_t gPort = 80;
WifiTmMessage gOnMsg = nullptr;
uint32_t gNextTry = 0, gStepAt = 0, gLastRx = 0, gLastPing = 0;
String gHdr;              // handshake answer so far
uint8_t gHead[14];        // frame header being read
size_t gHeadLen = 0, gHeadNeed = 2;
uint64_t gPayLen = 0, gPayGot = 0;
uint8_t gCtlOp = 0, gMask[4];  // gCtlOp: the control frame being read (0 = a data frame)
bool gMasked = false, gFin = false;
constexpr size_t kMaxMsg = 2048;
char* gMsg = nullptr;     // message (fragments joined); only with a Wi-Fi treadmill
size_t gMsgLen = 0;
bool gMsgTooBig = false;
uint8_t gCtl[126];        // control frame payload
String gLastError = "";

// Closes the socket and schedules a new attempt in 5 s.
void closeConn(const char* why) {
  if (gSt == St::Open || gSt == St::Handshake) logf("Wi-Fi treadmill: connection closed (%s)", why);
  gLastError = why;
  gC.stop();
  gSt = St::Idle;
  gNextTry = millis() + 5000;
}

// One WebSocket frame to the console: FIN + opcode, length (7 or 16 bits) and a random mask, as RFC 6455 requires
// for a client. Our messages are small: at most 256 bytes with the header.
bool sendFrame(uint8_t op, const uint8_t* d, size_t n) {
  if (gSt != St::Open || n > 65535) return false;
  uint8_t h[8];
  size_t hl = 0;
  h[hl++] = 0x80 | op;
  if (n < 126) {
    h[hl++] = 0x80 | (uint8_t)n;
  } else {
    h[hl++] = 0x80 | 126;
    h[hl++] = (uint8_t)(n >> 8);
    h[hl++] = (uint8_t)n;
  }
  uint32_t r = esp_random();
  uint8_t m[4] = {(uint8_t)r, (uint8_t)(r >> 8), (uint8_t)(r >> 16), (uint8_t)(r >> 24)};
  memcpy(h + hl, m, 4);
  hl += 4;
  uint8_t buf[256];
  if (hl + n > sizeof(buf)) return false;  // our messages are small
  memcpy(buf, h, hl);
  for (size_t i = 0; i < n; i++) buf[hl + i] = d[i] ^ m[i & 3];
  return gC.write(buf, hl + n) == hl + n;
}

// TCP connect (max 3 s) and the HTTP upgrade request to ws://host[:port]/control; the reply is checked in the loop.
void startConnect() {
  gHeadLen = 0;
  gHeadNeed = 2;
  gMsgLen = 0;
  gMsgTooBig = false;
  gHdr = "";
  if (WiFi.status() != WL_CONNECTED) {
    gNextTry = millis() + 5000;
    return;
  }
  if (!gC.connect(gHost.c_str(), gPort, 3000)) {
    gLastError = "no answer from " + gHost;
    gNextTry = millis() + 10000;
    return;
  }
  gC.setNoDelay(true);
  uint8_t key[16];
  for (int i = 0; i < 16; i += 4) {
    uint32_t r = esp_random();
    memcpy(key + i, &r, 4);
  }
  unsigned char k64[32];
  size_t kl = 0;
  mbedtls_base64_encode(k64, sizeof(k64), &kl, key, sizeof(key));
  String req = "GET /control HTTP/1.1\r\nHost: " + gHost + (gPort != 80 ? ":" + String(gPort) : "") +
               "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + String((const char*)k64).substring(0, kl) +
               "\r\nSec-WebSocket-Version: 13\r\n\r\n";
  gC.print(req);
  gSt = St::Handshake;
  gStepAt = millis();
}

// A whole frame is in: answer ping / close, or hand a complete (last fragment) text message to the callback.
void onFrameDone() {
  uint8_t op = gCtlOp;
  if (op) {  // control frame (payload in gCtl)
    size_t n = (size_t)gPayLen;
    if (op == 0x8) {
      closeConn("closed by the console");
    } else if (op == 0x9) {
      sendFrame(0xA, gCtl, n);  // pong
    }
    return;
  }
  if (!gFin) return;  // more fragments follow
  if (!gMsgTooBig && gMsg && gOnMsg) {
    gMsg[gMsgLen] = 0;
    gOnMsg(gMsg, gMsgLen);
  }
  gMsgLen = 0;
  gMsgTooBig = false;
}

// Parses incoming frames byte by byte as they arrive (never waits for more): first the 2..14 header bytes
// (gHead), then the payload, into gCtl for control frames or gMsg for data. At most 4096 bytes per loop.
void readFrames() {
  int budget = 4096;  // per loop
  while (gC.available() && budget-- > 0) {
    if (gHeadLen < gHeadNeed) {
      int b = gC.read();
      if (b < 0) return;
      gHead[gHeadLen++] = (uint8_t)b;
      if (gHeadLen == 2) {
        uint8_t l = gHead[1] & 0x7F;
        gMasked = gHead[1] & 0x80;
        gHeadNeed = 2 + (l == 126 ? 2 : l == 127 ? 8 : 0) + (gMasked ? 4 : 0);
      }
      if (gHeadLen < gHeadNeed) continue;
      gFin = gHead[0] & 0x80;
      uint8_t op = gHead[0] & 0x0F;
      uint8_t l = gHead[1] & 0x7F;
      size_t p = 2;
      if (l == 126) gPayLen = (uint64_t)gHead[2] << 8 | gHead[3], p = 4;
      else if (l == 127) {
        gPayLen = 0;
        for (int i = 0; i < 8; i++) gPayLen = gPayLen << 8 | gHead[2 + i];
        p = 10;
      } else gPayLen = l;
      if (gMasked) memcpy(gMask, gHead + p, 4);
      if (op >= 0x8 && gPayLen > sizeof(gCtl)) return closeConn("bad control frame");
      gCtlOp = op >= 0x8 ? op : 0;  // a control frame may come between the fragments of a message
      if (op == 0x1 || op == 0x2) gMsgLen = 0, gMsgTooBig = false;
      gPayGot = 0;
      if (gPayLen == 0) {
        onFrameDone();
        gHeadLen = 0;
        gHeadNeed = 2;
      }
      continue;
    }
    int b = gC.read();
    if (b < 0) return;
    uint8_t v = (uint8_t)b ^ (gMasked ? gMask[gPayGot & 3] : 0);
    if (gCtlOp) gCtl[gPayGot] = v;
    else if (gMsg && gMsgLen < kMaxMsg - 1) gMsg[gMsgLen++] = (char)v;
    else gMsgTooBig = true;
    if (++gPayGot == gPayLen) {
      onFrameDone();
      gHeadLen = 0;
      gHeadNeed = 2;
      if (gSt != St::Open) return;
    }
  }
}

}  // namespace

void wifiTmBegin(const String& host, WifiTmMessage onMessage) {
  gOnMsg = onMessage;
  gHost = host;
  gPort = 80;
  int c = host.lastIndexOf(':');
  if (c > 0) {
    gHost = host.substring(0, c);
    long p = host.substring(c + 1).toInt();
    if (p > 0 && p < 65536) gPort = (uint16_t)p;
  }
  if (!gMsg) gMsg = (char*)malloc(kMaxMsg);
  gSt = gHost.length() ? St::Idle : St::Off;
  gNextTry = millis() + 3000;  // after Wi-Fi is up
}

void wifiTmLoop() {
  uint32_t now = millis();
  switch (gSt) {
    case St::Off:
      return;
    case St::Idle:
      if ((int32_t)(now - gNextTry) >= 0) startConnect();
      return;
    case St::Handshake:
      while (gC.available() && gHdr.length() < 1024) {
        gHdr += (char)gC.read();
        if (gHdr.endsWith("\r\n\r\n")) {
          if (gHdr.startsWith("HTTP/1.1 101") || gHdr.startsWith("HTTP/1.0 101")) {
            gSt = St::Open;
            gLastRx = gLastPing = now;
            gLastError = "";
            logf("Wi-Fi treadmill: connected to ws://%s:%u/control", gHost.c_str(), gPort);
          } else {
            closeConn("the console refused the connection");
          }
          return;
        }
      }
      if (!gC.connected() || now - gStepAt > 5000) closeConn("no WebSocket answer");
      return;
    case St::Open:
      if (gC.available()) gLastRx = now;
      readFrames();
      if (gSt != St::Open) return;
      if (!gC.connected()) return closeConn("connection lost");
      if (now - gLastPing > 15000) {
        gLastPing = now;
        sendFrame(0x9, nullptr, 0);
      }
      if (now - gLastRx > 45000) closeConn("no data for 45 s");
      return;
  }
}

bool wifiTmConnected() { return gSt == St::Open; }

bool wifiTmSendText(const char* text, size_t len) { return sendFrame(0x1, (const uint8_t*)text, len); }

String wifiTmStateText() {
  switch (gSt) {
    case St::Off: return "off";
    case St::Open: return "connected to ws://" + gHost + (gPort != 80 ? ":" + String(gPort) : "") + "/control";
    case St::Handshake: return "connecting to " + gHost;
    default: return "waiting for " + gHost + (gLastError.length() ? " (" + gLastError + ")" : "");
  }
}
