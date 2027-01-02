#pragma once
// secrets.h is OPTIONAL: without it the bridge starts a Wi-Fi setup hotspot and asks for a password on first start.
#if __has_include("secrets.h")
#include "secrets.h"  // so overrides in secrets.h win
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD ""
#endif
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""  // empty = set the admin password on first start (/setup)
#endif
// Control limits (web page, API, Home Assistant). Override any of these in secrets.h.
// Defaults: speed/incline up to the treadmill's own range, no max run time (all adjustable in the web settings).
// Kept on purpose (safety switches, not limits): arm before start, heartbeat stop, STOP always allowed.

#ifndef TEST_MAX_SPEED_KMH
#define TEST_MAX_SPEED_KMH 18.0f  // = treadmill maximum (FitShow 50 02 / FTMS 2AD4)
#endif
#ifndef TEST_START_SPEED_KMH
#define TEST_START_SPEED_KMH 1.0f // speed set after the start countdown
#endif
#ifndef TEST_MAX_INCLINE
#define TEST_MAX_INCLINE 15       // = treadmill maximum (FitShow incline steps / FTMS percent)
#endif
#ifndef TEST_MAX_RUN_S
#define TEST_MAX_RUN_S 0          // 0 = no maximum run time
#endif
#ifndef TEST_HEARTBEAT_S
#define TEST_HEARTBEAT_S 20       // auto-stop if the controlling page/script goes silent
#endif
#ifndef PAUSE_MAX_MIN
#define PAUSE_MAX_MIN 30         // a pause longer than this becomes a stop (the workout ends)
#endif
#ifndef PROGRAM_PAUSE_MIN
#define PROGRAM_PAUSE_MIN 10     // the pause after a program: shorter, as you may just have walked away
#endif

#ifndef TEST_ARM_S
#define TEST_ARM_S 600            // a START must come within 10 min of arming; a running belt is NOT stopped when it expires
#endif
#ifndef TEST_OVERSPEED_MARGIN_KMH
#define TEST_OVERSPEED_MARGIN_KMH 1.0f  // stop if the treadmill reports more than max + margin
#endif

// ---- Relay (stage 2): the bridge poses as the treadmill for the FitShow app ----
#ifndef RELAY_ENABLED
#define RELAY_ENABLED 1
#endif
#ifndef BRIDGE_NAME
#define BRIDGE_NAME "TR200i Bridge"  // shown in the FitShow app; max 29 characters
#endif
#ifndef BRIDGE_HOSTNAME
#define BRIDGE_HOSTNAME "treadmill-bridge"
#endif

// ---- Home Assistant via MQTT (set these in secrets.h). Empty host = MQTT off. ----
#ifndef MQTT_HOST
#define MQTT_HOST ""
#endif
#ifndef MQTT_PORT
#define MQTT_PORT 1883
#endif
#ifndef MQTT_USER
#define MQTT_USER ""
#endif
#ifndef MQTT_PASSWORD
#define MQTT_PASSWORD ""
#endif

// ---- Firmware updates ----
// GitHub repository whose latest release the bridge checks (Settings → "Check for updates"). Its release must have
// an asset named treadmill-bridge-ota.bin.
// Release file with the update for this chip (set per chip in platformio.ini; the classic ESP32 keeps the old name).
#ifndef OTA_ASSET
#define OTA_ASSET "treadmill-bridge-ota.bin"
#endif
// Chip name, as the web installer and the Bridge tab show it.
#if __has_include(<sdkconfig.h>)
#include <sdkconfig.h>
#endif
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#define CHIP_NAME "ESP32-S3"
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#define CHIP_NAME "ESP32-C3"
#else
#define CHIP_NAME "ESP32"
#endif
#ifndef UPDATE_REPO
#define UPDATE_REPO "WouterJN/TreadmillBridge"
#endif
