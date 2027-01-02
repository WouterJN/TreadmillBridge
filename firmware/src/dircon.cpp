#include "dircon.h"

#include <ESPmDNS.h>
#include <WiFi.h>
#include <lwip/sockets.h>

#include "dircon_proto.h"
#include "log.h"
#include "network.h"
#include "relay.h"
#include "settings.h"

namespace {

constexpr int kMaxClients = 2;

struct DcClient {
  WiFiClient sock;
  std::vector<uint8_t> buf;
  std::vector<uint16_t> subs;
  bool used = false;
};

WiFiServer* gServer = nullptr;
DcClient gClients[kMaxClients];
bool gStarted = false;
uint32_t gRx = 0, gTx = 0;

const std::vector<dircon::Service>& services() {
  using namespace dircon;
  static const std::vector<Service> s = {
      {0x1826,
       {{0x2ACC, PROP_READ},
        {0x2ACD, PROP_NOTIFY},
        {0x2AD3, PROP_READ | PROP_NOTIFY},
        {0x2AD4, PROP_READ},
        {0x2AD5, PROP_READ},
        {0x2AD9, PROP_WRITE | PROP_INDICATE},
        {0x2ADA, PROP_NOTIFY}}}};
  return s;
}

void sendTo(DcClient& c, const dircon::Packet& p) {
  std::vector<uint8_t> w = dircon::encode(p);
  if (c.sock.connected()) c.sock.write(w.data(), w.size());
  gTx++;
}

void handle(DcClient& c, const dircon::Packet& req) {
  dircon::Handlers h;
  h.read = [](uint16_t u, std::string& v) { return relayReadValue(u, v); };
  h.write = [](uint16_t u, const uint8_t* d, size_t n, std::vector<uint8_t>& reply) {
    if (u != 0x2AD9 || !n) return;
    relayDirconWrite(d, n);
    reply = {0x80, d[0], 0x01};  // the treadmill's own answer follows as an indication
  };
  h.subscribe = [&c](uint16_t u, bool on) {
    auto it = std::find(c.subs.begin(), c.subs.end(), u);
    if (on && it == c.subs.end()) c.subs.push_back(u);
    if (!on && it != c.subs.end()) c.subs.erase(it);
  };
  gRx++;
  sendTo(c, dircon::respond(req, services(), h));
}

}  // namespace

void dirconSetup() {
  if (!cfg.dircon) return;
  gServer = new WiFiServer(dircon::kPort);
}

void dirconAdvertiseMdns() {
  if (!gStarted) return;
  // The instance name is the host name, so apps that match the two (MyWhoosh) find it.
  MDNS.addService("_wahoo-fitness-tnp", "_tcp", dircon::kPort);
  MDNS.addServiceTxt("_wahoo-fitness-tnp", "_tcp", "ble-service-uuids", "0x1826");
  MDNS.addServiceTxt("_wahoo-fitness-tnp", "_tcp", "mac-address", WiFi.macAddress());
  MDNS.addServiceTxt("_wahoo-fitness-tnp", "_tcp", "serial-number", String((uint32_t)ESP.getEfuseMac(), HEX));
}

void dirconStartServices() {
  if (!gServer || gStarted) return;
  gServer->begin();
  gServer->setNoDelay(true);
  gStarted = true;
  dirconAdvertiseMdns();
  logf("DIRCON: Zwift & co. can connect over Wi-Fi (port %u)", (unsigned)dircon::kPort);
}

void dirconLoop() {
  if (!gStarted) return;
  WiFiClient n = gServer->available();
  if (n) {
    DcClient* slot = nullptr;
    for (auto& c : gClients)
      if (!c.used) { slot = &c; break; }
    if (networkFromHotspot(n)) {  // open to everyone, and there is no login here
      logf("DIRCON: refused %s (setup hotspot)", n.remoteIP().toString().c_str());
      n.stop();
    } else if (!slot) {
      logf("DIRCON: refused %s (already %d apps)", n.remoteIP().toString().c_str(), kMaxClients);
      n.stop();
    } else {
      slot->sock = n;
      slot->sock.setNoDelay(true);
      // An app that is gone without closing (phone away, dead Wi-Fi) counts as connected for at most a minute, not for
      // the default 2 hours: the Wi-Fi repair and the access point check (network.cpp) wait for it.
      int idleS = 30, everyS = 10, tries = 3;
      if (slot->sock.setOption(TCP_KEEPIDLE, &idleS) < 0 || slot->sock.setOption(TCP_KEEPINTVL, &everyS) < 0 ||
          slot->sock.setOption(TCP_KEEPCNT, &tries) < 0)
        logf("DIRCON: keep-alive not set");
      slot->buf.clear();
      slot->subs.clear();
      slot->used = true;
      logf("DIRCON: app connected (%s)", n.remoteIP().toString().c_str());
    }
  }
  for (auto& c : gClients) {
    if (!c.used) continue;
    if (!c.sock.connected()) {
      c.used = false;
      c.sock.stop();
      logf("DIRCON: app disconnected");
      continue;
    }
    uint8_t tmp[128];
    int avail;
    while ((avail = c.sock.available()) > 0) {
      int r = c.sock.read(tmp, avail < (int)sizeof(tmp) ? avail : (int)sizeof(tmp));
      if (r <= 0) break;
      if (c.buf.size() + r > 1024) c.buf.clear();  // junk: start over
      c.buf.insert(c.buf.end(), tmp, tmp + r);
    }
    dircon::Packet p;
    size_t used;
    while ((used = dircon::take(c.buf.data(), c.buf.size(), p)) > 0) {
      c.buf.erase(c.buf.begin(), c.buf.begin() + used);
      handle(c, p);
    }
  }
}

bool dirconConnected() {
  for (auto& c : gClients)
    if (c.used) return true;
  return false;
}

void dirconNotify(uint16_t uuid16, const uint8_t* data, size_t len) {
  if (!gStarted) return;
  dircon::Packet p;
  bool built = false;
  for (auto& c : gClients) {
    if (!c.used || std::find(c.subs.begin(), c.subs.end(), uuid16) == c.subs.end()) continue;
    if (!built) p = dircon::notification(uuid16, data, len), built = true;
    sendTo(c, p);
  }
}

String dirconStateText() {
  if (!cfg.dircon) return "off";
  if (!gStarted) return "waiting for Wi-Fi";
  int n = 0;
  for (auto& c : gClients) n += c.used;
  return String(n ? String(n) + (n > 1 ? " apps" : " app") + " connected" : "waiting for an app") + " on port " +
         String(dircon::kPort) + ", requests " + String(gRx) + ", sent " + String(gTx);
}
