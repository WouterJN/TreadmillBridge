#pragma once
// Copy this file to secrets.h (git-ignored) and fill in your values.

#define WIFI_SSID      "your-wifi"
#define WIFI_PASSWORD  "your-wifi-password"

// Protects Wi-Fi firmware updates (espota and the /update web page).
// Web page login: user "admin" with this password.
#define OTA_PASSWORD   "change-me"

// Optional: lock onto one treadmill once you know its address (see the log).
// Example: #define TREADMILL_ADDRESS "aa:bb:cc:dd:ee:ff"
// #define TREADMILL_ADDRESS ""

// Optional: override test-control safety limits (defaults in config.h)
// #define TEST_MAX_SPEED_KMH 3.0f
// #define TEST_MAX_RUN_S 300

// Optional: Home Assistant via MQTT (Mosquitto app). Leave MQTT_HOST out to disable.
// #define MQTT_HOST     "192.168.1.10"
// #define MQTT_USER     "treadmill"
// #define MQTT_PASSWORD "a-long-random-password"
