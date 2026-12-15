#include "health.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

#include "log.h"

namespace {
const int kMaxCrashes = 3;                // crashes in a row before going back to the other firmware
const uint32_t kHealthyAfterMs = 120000;  // running this long = this firmware is fine, the count goes back to 0
bool gMarked = false;
}  // namespace

// At boot: count the crash (panic / watchdog) that caused this start; a normal start or power-on resets the count.
// At kMaxCrashes the other OTA slot (the previous firmware) is made the boot partition and the ESP32 restarts.
void healthSetup() {
  esp_reset_reason_t r = esp_reset_reason();
  bool crash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
  Preferences p;
  p.begin("health", false);
  int n = crash ? p.getInt("crashes", 0) + 1 : 0;
  p.putInt("crashes", n);
  p.end();
  if (!crash) return;
  logf("HEALTH: crashed at the last start (%d of %d in a row)", n, kMaxCrashes);
  if (n < kMaxCrashes) return;

  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  esp_app_desc_t desc;
  if (other && esp_ota_get_partition_description(other, &desc) == ESP_OK) {
    logf("HEALTH: going back to the previous firmware %s in %s", desc.version, other->label);
    p.begin("health", false);
    p.putInt("crashes", 0);
    p.end();
    if (esp_ota_set_boot_partition(other) == ESP_OK) {
      delay(200);
      ESP.restart();
    }
  }
  logf("HEALTH: no previous firmware to go back to");
}

// Once, after kHealthyAfterMs: the firmware survived, so earlier crashes no longer count.
void healthLoop() {
  if (gMarked || millis() < kHealthyAfterMs) return;
  gMarked = true;
  Preferences p;
  p.begin("health", false);
  if (p.getInt("crashes", 0) != 0) p.putInt("crashes", 0);
  p.end();
}
