#pragma once
#include <Arduino.h>

// Minimal WebSocket client for treadmills reached over Wi-Fi (iFit Wi-Fi consoles: ws://<host>/control).
// Polled from the loop, never blocks for long. Text and binary messages go to the callback.
typedef void (*WifiTmMessage)(const char* text, size_t len);
void wifiTmBegin(const String& host, WifiTmMessage onMessage);  // "192.168.1.50" or "host:port"
void wifiTmLoop();
bool wifiTmConnected();
bool wifiTmSendText(const char* text, size_t len);
String wifiTmStateText();
