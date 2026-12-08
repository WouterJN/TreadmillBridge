#pragma once
#include <Arduino.h>

// Improv Wi-Fi over the USB serial port: the browser installer (ESP Web Tools) can send the Wi-Fi network right
// after flashing and then opens the bridge's setup page. Same effect as the setup page of the hotspot.
// The admin password is never set this way: the setup page asks for it on first start.
void improvLoop();  // call after networkSetup(), also during setup() so the installer gets an answer quickly
