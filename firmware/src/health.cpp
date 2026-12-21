#include "health.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_core_dump.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

#include "log.h"

namespace {
const int kMaxCrashes = 3;                // crashes in a row before going back to the other firmware
const uint32_t kHealthyAfterMs = 120000;  // running this long = this firmware is fine, the count goes back to 0
bool gMarked = false;
}  // namespace

// The last crash, from the dump the ESP32 keeps in its own flash partition (it survives updates and power-off): the
// program addresses, to look up in that version's firmware.elf. "" = none.
String healthLastCrash() {
  if (esp_core_dump_image_check() != ESP_OK) return "";
  auto* s = (esp_core_dump_summary_t*)malloc(sizeof(esp_core_dump_summary_t));
  if (!s) return "";
  String r;
  if (esp_core_dump_get_summary(s) == ESP_OK) {
    char b[24];
    r = "task " + String(s->exc_task) + ", firmware " + String((const char*)s->app_elf_sha256).substring(0, 16);
    snprintf(b, sizeof(b), ", at 0x%08lx", (unsigned long)s->exc_pc);
    r += b;
#if CONFIG_IDF_TARGET_ARCH_XTENSA
    snprintf(b, sizeof(b), ", cause %lu, from", (unsigned long)s->ex_info.exc_cause);
    r += b;
    for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++) {
      snprintf(b, sizeof(b), " 0x%08lx", (unsigned long)s->exc_bt_info.bt[i]);
      r += b;
    }
#else
    snprintf(b, sizeof(b), ", from 0x%08lx", (unsigned long)s->ex_info.ra);
    r += b;
#endif
  }
  free(s);
  return r;
}

const char* healthResetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "software restart (update/restart)";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout (power dip)";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "reset pin";
    default: return "unknown";
  }
}

// At boot: count the crash (panic / watchdog) that caused this start; a normal start or power-on resets the count.
// At kMaxCrashes the other OTA slot (the previous firmware) is made the boot partition and the ESP32 restarts.
void healthSetup() {
  esp_reset_reason_t r = esp_reset_reason();
  logf("start reason: %s", healthResetReason());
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
