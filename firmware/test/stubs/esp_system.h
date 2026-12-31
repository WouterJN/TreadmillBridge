#pragma once
// Stand-in for the start of the ESP32: always "power on".
enum esp_reset_reason_t { ESP_RST_UNKNOWN, ESP_RST_POWERON };
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }
