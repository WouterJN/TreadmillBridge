#pragma once
// Live push to the web page: a small WebSocket server (port 81) that sends the status every second and new log
// lines as they come, so the page does not have to poll. Login: a one-time token from GET /api/live/token (which
// needs the normal web login). The page sends "hb" as its heartbeat for the auto-stop. Read-only otherwise: all
// control stays on the HTTP API (control.cpp).
#include <Arduino.h>
#include <WebServer.h>

constexpr uint16_t kLivePort = 81;

void liveBegin(String (*statusJson)());
void liveLoop();
String liveNewToken();  // for /api/live/token
int liveClients();
void liveCloseAll();  // after a login change: open pages must log in again

