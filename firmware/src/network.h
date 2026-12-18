#pragma once
#include <Arduino.h>

// Wi-Fi (station, setup hotspot, roaming), mDNS (treadmill-bridge.local) and OTA from PlatformIO. Starts the web
// server (web.h) once there is a connection.
void networkSetup();
void networkLoop();
void networkWifiJson(String& j);  // Wi-Fi + hotspot state
bool networkHotspotOn();
void networkOtaStart();  // once an admin password exists
