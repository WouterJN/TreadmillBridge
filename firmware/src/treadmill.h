#pragma once
#include <Arduino.h>

#include "fitshow.h"
#include "ftms.h"

// Treadmill side (BLE client, or the iFit Wi-Fi console): find the treadmill, connect, and read it.
// Protocols: FitShow (FFF0/FFE0/AE00, polled every second), FTMS (0x1826, notifications), WalkingPad (FE00) and the
// own-protocol brands of lib/Brands. Whatever the treadmill speaks, its status ends up as one FitShow status
// (treadmillLastStatus), which statistics, Home Assistant, the web page and the FTMS translation for apps read.
// Choice: the address picked in the settings, else automatically the best treadmill seen (the one from before,
// else the strongest). See the overview at the top of treadmill.cpp.
// The bridge moves the belt only through control.cpp (safety limits, STOP always, heartbeat auto-stop).

// Where a treadmill notification came from (treadmill.cpp queues them, relayFromTreadmill gets the first five).
enum TreadmillSource : uint8_t {
  SRC_FITSHOW, SRC_FTMS_DATA, SRC_FTMS_MACHINE, SRC_FTMS_TRAINING, SRC_FTMS_CONTROL, SRC_WALKINGPAD, SRC_BRAND,
  SRC_BRAND_MAIN  // a brand's main status characteristic (Bowflex)
};

void treadmillSetup();
void treadmillSettingsChanged();  // after cfg changed: copies what the Bluetooth task compares against
void treadmillLoop();

// Debug (/send, setting "debug"): frames and sends a FitShow payload (e.g. {0x50, 0x02}). Only read-only
// commands are accepted. Returns false if not connected or refused.
bool treadmillSendPayload(const uint8_t* payload, size_t len, String& error);

String treadmillStateText();   // "scanning", "connected to FS-xxxx (aa:bb..)"
String treadmillServices();    // GATT dump made at connect time
bool treadmillLastStatus(fitshow::Status& out, uint32_t& ageMs);
int treadmillOwnIncline();  // the incline the treadmill itself reported last, also when it is set by hand
bool treadmillLastFtms(ftms::TreadmillData& out, uint32_t& ageMs);  // standard FTMS data

// ---- Low-level control: the bridge's own control ONLY through control.cpp (safety limits); relay.cpp also uses
// treadmillFitshowControl for apps whose FTMS commands it translates. ----
bool treadmillConnected();
bool treadmillSimulated();  // setting "simulator": a simulated treadmill instead of a real one
bool treadmillSimButton(const String& name);  // its console: start, stop, faster, slower, up, down; "lost" = no connection for 10 s
// No new Bluetooth scans (treadmill search, heart-rate strap) while on: frees RAM for an HTTPS connection.
void bleScansPause(bool on);
bool bleScansPaused();
void bleScanStart(uint32_t ms);  // the only way to start a scan (safe with the BLE task); nothing if one runs already
bool treadmillHasFitshow();
bool treadmillHasFtmsControl();
bool treadmillHasFtms();  // treadmill offers FTMS (0x1826) itself
bool treadmillIsWalkingPad();  // KingSmith WalkingPad (own protocol, translated to/from FitShow)
const char* treadmillBrand();  // own-protocol brand ("PitPat", "Bowflex", ...; translated like the WalkingPad), or ""
// What STOP from the bridge does on this treadmill: "bridge" = it stops the belt, "paddle" = after a push on the
// treadmill's paddle (KICKR RUN), "console" = nothing, it can only be stopped on the treadmill itself.
const char* treadmillStopBy();
bool treadmillFitshowControl(const uint8_t* payload, size_t len);  // no read-only check
bool treadmillFtmsControl(const uint8_t* data, size_t len);        // writes the FTMS control point
bool treadmillFtmsLastResponse(uint8_t& op, uint8_t& result, uint32_t& ageMs);

// ---- Setup helpers ----
String treadmillCandidatesJson();                          // treadmills seen while scanning (for the picker)

// ---- Treadmill report (to add support for an unknown treadmill) ----
String treadmillReport();       // plain text: state, services, last data, nearby devices (addresses half masked)
String treadmillNearbyJson();   // all devices seen while scanning + state of the "look inside" check
bool treadmillInspect(const String& address, String& error);  // connect to one device, list services, listen 6 s
bool treadmillRange(float& maxSpeedKmh, int& maxIncline);       // the treadmill's own maximums, if known
bool treadmillFtmsStatus(String& machine, String& training);  // last FTMS machine / training status events

// ---- Relay: raw writes from apps (relay.cpp), passed on unchanged ----
bool treadmillRelayWriteFitshow(const uint8_t* data, size_t len);
bool treadmillRelayWriteFtmsCp(const uint8_t* data, size_t len);
