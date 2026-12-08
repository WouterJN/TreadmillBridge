#include "improv_serial.h"

#include <WiFi.h>

#include "config.h"
#include "improv.h"
#include "log.h"
#include "settings.h"

static improv::Parser gParser;
static uint32_t gConnectDeadline = 0;  // != 0 while connecting with credentials received over Improv

static void sendPacket(const std::vector<uint8_t>& p) { Serial.write(p.data(), p.size()); }

static std::string bridgeUrl() {
  String u = "http://" + WiFi.localIP().toString() + (cfg.adminPass.length() ? "/" : "/setup");
  return std::string(u.c_str());
}

static void sendProvisioned() {
  sendPacket(improv::statePacket(improv::kProvisioned));
  sendPacket(improv::resultPacket(improv::kWifiSettings, {bridgeUrl()}));
}

static void sendNetworks() {
  if (WiFi.scanComplete() == WIFI_SCAN_RUNNING) {  // a scan from the setup page or roaming is still busy
    uint32_t t0 = millis();
    while (WiFi.scanComplete() == WIFI_SCAN_RUNNING && millis() - t0 < 10000) delay(50);
  }
  WiFi.scanDelete();
  int n = WiFi.scanNetworks(false);
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    bool dup = false;
    for (int k = 0; k < i; k++) dup |= WiFi.SSID(k) == ssid;
    if (dup) continue;
    sendPacket(improv::resultPacket(improv::kGetNetworks,
                                    {ssid.c_str(), String(WiFi.RSSI(i)).c_str(),
                                     WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"}));
  }
  WiFi.scanDelete();
  sendPacket(improv::resultPacket(improv::kGetNetworks, {}));
}

static void handleRpc(const std::vector<uint8_t>& data) {
  improv::Rpc rpc;
  if (!improv::parseRpc(data, rpc)) return sendPacket(improv::errorPacket(improv::kInvalidRpc));
  switch (rpc.command) {
    case improv::kGetState:
      if (WiFi.status() == WL_CONNECTED && !gConnectDeadline) sendProvisioned();
      else sendPacket(improv::statePacket(gConnectDeadline ? improv::kProvisioning : improv::kReady));
      break;
    case improv::kGetInfo:
      sendPacket(improv::resultPacket(improv::kGetInfo, {"Treadmill Bridge", FW_VERSION, CHIP_NAME, "Treadmill Bridge"}));
      break;
    case improv::kGetNetworks:
      sendNetworks();
      break;
    case improv::kWifiSettings:
      if (rpc.ssid.size() > 32 || rpc.password.size() > 63 || (rpc.password.size() && rpc.password.size() < 8))
        return sendPacket(improv::errorPacket(improv::kUnableToConnect));
      sendPacket(improv::errorPacket(improv::kNoError));
      sendPacket(improv::statePacket(improv::kProvisioning));
      settingsSetWifi(rpc.ssid.c_str(), rpc.password.c_str());
      WiFi.disconnect(false);
      WiFi.begin(rpc.ssid.c_str(), rpc.password.c_str());
      logf("Wi-Fi: connecting to '%s' (from the USB installer)", rpc.ssid.c_str());
      gConnectDeadline = millis() + 30000;
      if (!gConnectDeadline) gConnectDeadline = 1;
      break;
    default:
      sendPacket(improv::errorPacket(improv::kUnknownRpc));
  }
}

void improvLoop() {
  int budget = 256;  // never spend long here
  while (Serial.available() && budget--) {
    if (gParser.feed((uint8_t)Serial.read()) && gParser.type() == improv::kRpcCommand) handleRpc(gParser.data());
  }
  if (gConnectDeadline) {
    if (WiFi.status() == WL_CONNECTED) {
      gConnectDeadline = 0;
      sendProvisioned();
    } else if ((int32_t)(millis() - gConnectDeadline) > 0) {
      gConnectDeadline = 0;
      logf("Wi-Fi: could not connect with the network from the USB installer");
      sendPacket(improv::errorPacket(improv::kUnableToConnect));
      sendPacket(improv::statePacket(improv::kReady));
    }
  }
}
