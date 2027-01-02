#pragma once
#include <Arduino.h>
#include <WiFiClient.h>

// Wi-Fi (station, setup hotspot, roaming), mDNS (<hostname>.local, default treadmill-bridge.local) and OTA from
// PlatformIO. Starts the web server (web.h) once there is a connection.
void networkSetup();
void networkLoop();
const char* networkHostname();
void networkHostnameChanged();
void networkWifiJson(String& j);  // Wi-Fi + hotspot state
bool networkHotspotOn();
// Over the setup hotspot, which is open: such a request always needs the password, also with the web login off.
bool networkFromHotspot(const WiFiClient& c);
void networkClockStart();  // time zone + time servers (the internet's, then the router)
void networkOtaStart();  // once an admin password exists
