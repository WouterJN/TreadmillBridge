// The settings (src/settings.cpp): what an update, the page and a backup make of "After a program".
// Run on the laptop: pio test -e native -f test_settings
#include <ctype.h>
#include <esp_system.h>
#include <math.h>
#include <unity.h>

#include "Arduino.h"
#include "../../src/settings.cpp"

uint32_t gNow = 5000;
void logf(const char*, ...) {}
void treadmillSettingsChanged() {}
void liveCloseAll() {}

static Preferences flash;
static bool restartNeeded;
static String err;
static bool save(const char* json) { return settingsFromJson(json, restartNeeded, err); }

void setUp() {
  flash.begin("tb");
  flash.clear();
}
void tearDown() {}

void test_new_bridge_pauses() {
  settingsLoad();
  TEST_ASSERT_EQUAL(PROG_PAUSE, cfg.progEnd);
  TEST_ASSERT_EQUAL_FLOAT(5, cfg.progEndKmh);
}

void test_update_from_the_old_switch() {
  flash.putBool("progstop", false);  // "Stop after a program" off: the belt runs on, also after the update
  settingsLoad();
  TEST_ASSERT_EQUAL(PROG_RUN, cfg.progEnd);
  TEST_ASSERT_TRUE(save("{\"max_speed\":12}"));  // saving something else changes nothing
  settingsLoad();
  TEST_ASSERT_EQUAL(PROG_RUN, cfg.progEnd);
  TEST_ASSERT_TRUE(save("{\"prog_end\":\"pause\"}"));
  settingsLoad();
  TEST_ASSERT_EQUAL(PROG_PAUSE, cfg.progEnd);

  setUp();
  flash.putBool("progstop", true);  // on: now a pause
  settingsLoad();
  TEST_ASSERT_EQUAL(PROG_PAUSE, cfg.progEnd);
}

void test_every_choice_is_kept() {
  settingsLoad();
  for (const char* v : {"stop", "run", "pause", "stop"}) {
    TEST_ASSERT_TRUE(save((std::string("{\"prog_end\":\"") + v + "\"}").c_str()));
    settingsLoad();
    String j;
    settingsJson(j);
    TEST_ASSERT_TRUE(j.indexOf((std::string("\"prog_end\":\"") + v + "\"").c_str()) >= 0);
    TEST_ASSERT_TRUE(j.indexOf("\"ftms_mode\":\"auto\"") >= 0);
  }
  TEST_ASSERT_FALSE(save("{\"prog_end\":\"jump\"}"));
  TEST_ASSERT_EQUAL(PROG_STOP, cfg.progEnd);
  TEST_ASSERT_TRUE(save("{\"ftms_mode\":\"translate\"}"));
  String j;
  settingsJson(j);
  TEST_ASSERT_TRUE(j.indexOf("\"ftms_mode\":\"translate\"") >= 0);
  TEST_ASSERT_TRUE(j.indexOf("\"prog_end\":\"stop\"") >= 0);
}

void test_incline_choices() {
  settingsLoad();
  TEST_ASSERT_EQUAL(INC_AUTO, cfg.inclineMode);
  const char* names[] = {"motor", "hand", "none", "auto"};
  const uint8_t modes[] = {INC_MOTOR, INC_HAND, INC_NONE, INC_AUTO};
  for (int k = 0; k < 4; k++) {
    TEST_ASSERT_TRUE(save((std::string("{\"incline_mode\":\"") + names[k] + "\"}").c_str()));
    TEST_ASSERT_FALSE(restartNeeded);
    settingsLoad();
    TEST_ASSERT_EQUAL(modes[k], cfg.inclineMode);
    String j;
    settingsJson(j);
    TEST_ASSERT_TRUE(j.indexOf((std::string("\"incline_mode\":\"") + names[k] + "\"").c_str()) >= 0);
  }
  TEST_ASSERT_FALSE(save("{\"incline_mode\":\"up\"}"));
  TEST_ASSERT_EQUAL(INC_AUTO, cfg.inclineMode);
}

void test_old_backup() {
  settingsLoad();
  TEST_ASSERT_TRUE(save("{\"prog_stop\":false}"));
  TEST_ASSERT_EQUAL(PROG_RUN, cfg.progEnd);
  TEST_ASSERT_TRUE(save("{\"prog_stop\":true}"));
  TEST_ASSERT_EQUAL(PROG_PAUSE, cfg.progEnd);
  TEST_ASSERT_TRUE(save("{\"prog_end\":\"stop\"}"));
  TEST_ASSERT_TRUE(save("{\"prog_stop\":true}"));  // already stops: stays
  TEST_ASSERT_EQUAL(PROG_STOP, cfg.progEnd);
}

void test_hostname() {
  settingsLoad();
  TEST_ASSERT_EQUAL_STRING("treadmill-bridge", cfg.hostname.c_str());

  TEST_ASSERT_TRUE(save("{\"hostname\":\"  Gym-1.LOCAL \"}"));
  TEST_ASSERT_TRUE(restartNeeded);
  TEST_ASSERT_EQUAL_STRING("gym-1", cfg.hostname.c_str());

  TEST_ASSERT_TRUE(save("{\"hostname\":\"gym-1\"}"));
  TEST_ASSERT_FALSE(restartNeeded);

  for (const char* bad : {".local", "-bad", "bad-", "a.b", "has space", "under_score",
                          "abcdefghijklmnopqrstuvwxyz0123456"}) {
    TEST_ASSERT_FALSE(save((std::string("{\"hostname\":\"") + bad + "\"}").c_str()));
    TEST_ASSERT_EQUAL_STRING("gym-1", cfg.hostname.c_str());
  }

  TEST_ASSERT_TRUE(save("{\"hostname\":\"abcdefghijklmnopqrstuvwxyz012345\"}"));
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmnopqrstuvwxyz012345", cfg.hostname.c_str());

  String j, b;
  settingsJson(j);
  settingsBackupJson(b);
  TEST_ASSERT_TRUE(j.indexOf("\"hostname\":\"abcdefghijklmnopqrstuvwxyz012345\"") >= 0);
  TEST_ASSERT_TRUE(b.indexOf("\"hostname\":\"abcdefghijklmnopqrstuvwxyz012345\"") >= 0);

  TEST_ASSERT_TRUE(save("{\"hostname\":\"\"}"));
  TEST_ASSERT_TRUE(restartNeeded);
  TEST_ASSERT_EQUAL_STRING("treadmill-bridge", cfg.hostname.c_str());

  TEST_ASSERT_TRUE(settingsFromJson(b, restartNeeded, err));
  TEST_ASSERT_TRUE(restartNeeded);
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmnopqrstuvwxyz012345", cfg.hostname.c_str());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_new_bridge_pauses);
  RUN_TEST(test_update_from_the_old_switch);
  RUN_TEST(test_every_choice_is_kept);
  RUN_TEST(test_old_backup);
  RUN_TEST(test_incline_choices);
  RUN_TEST(test_hostname);
  return UNITY_END();
}
