// Run on the laptop: pio test -e native
#include <string.h>
#include <unity.h>

#include "walkingpad.h"

using namespace walkingpad;

void setUp() {}
void tearDown() {}

void test_commands() {
  uint8_t b[6];
  // ask status: F7 A2 00 00 A2 FD (the well-known fixed frame)
  TEST_ASSERT_EQUAL(6, buildCommand(CMD_STATUS, 0, b));
  const uint8_t ask[] = {0xF7, 0xA2, 0x00, 0x00, 0xA2, 0xFD};
  TEST_ASSERT_EQUAL_MEMORY(ask, b, 6);
  buildCommand(CMD_SPEED, 35, b);  // 3.5 km/h
  const uint8_t sp[] = {0xF7, 0xA2, 0x01, 35, (uint8_t)(0xA2 + 0x01 + 35), 0xFD};
  TEST_ASSERT_EQUAL_MEMORY(sp, b, 6);
  buildCommand(CMD_START, 1, b);
  TEST_ASSERT_EQUAL(0xA7, b[4]);
  buildCommand(CMD_MODE, MODE_MANUAL, b);
  TEST_ASSERT_EQUAL(0xA5, b[4]);
}

static void withCrc(uint8_t* d, size_t len) {
  uint8_t s = 0;
  for (size_t i = 1; i < len - 2; i++) s += d[i];
  d[len - 2] = s;
}

void test_status() {
  // running at 4.0 km/h, manual, 125 s, 230 m (23 x 10 m), 300 steps
  uint8_t d[] = {0xF8, 0xA2, 0x01, 40, 0x01, 0x00, 0x00, 125, 0x00, 0x00, 23, 0x00, 0x01, 0x2C,
                 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD};
  withCrc(d, sizeof(d));
  Status s;
  TEST_ASSERT_TRUE(parseStatus(d, sizeof(d), s));
  TEST_ASSERT_EQUAL(BELT_RUNNING, s.belt);
  TEST_ASSERT_EQUAL(40, s.speed10);
  TEST_ASSERT_EQUAL(MODE_MANUAL, s.mode);
  TEST_ASSERT_EQUAL(125, s.seconds);
  TEST_ASSERT_EQUAL(230, s.distanceM);
  TEST_ASSERT_EQUAL(300, s.steps);
  TEST_ASSERT_TRUE(s.running());
  // big values use all three bytes
  d[5] = 0x01; d[6] = 0x00; d[7] = 0x00;  // 65536 s
  withCrc(d, sizeof(d));
  TEST_ASSERT_TRUE(parseStatus(d, sizeof(d), s));
  TEST_ASSERT_EQUAL(65536, s.seconds);
}

void test_status_rejected() {
  uint8_t d[] = {0xF8, 0xA2, 0x00, 0, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0xFD};
  withCrc(d, sizeof(d));
  Status s;
  TEST_ASSERT_TRUE(parseStatus(d, sizeof(d), s));
  TEST_ASSERT_FALSE(s.running());
  d[3] = 10;  // changed without fixing the checksum
  TEST_ASSERT_FALSE(parseStatus(d, sizeof(d), s));
  d[0] = 0xF7;
  withCrc(d, sizeof(d));
  TEST_ASSERT_FALSE(parseStatus(d, sizeof(d), s));  // a command, not a status
  uint8_t record[] = {0xF8, 0xA7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0xFD};  // last-record message
  withCrc(record, sizeof(record));
  TEST_ASSERT_FALSE(parseStatus(record, sizeof(record), s));
  TEST_ASSERT_FALSE(parseStatus(d, 6, s));
}

void test_names() {
  TEST_ASSERT_TRUE(isWalkingPadName("WalkingPad"));
  TEST_ASSERT_TRUE(isWalkingPadName("walkingpad A1"));
  TEST_ASSERT_TRUE(isWalkingPadName("KS-ST-A1P"));
  TEST_ASSERT_FALSE(isWalkingPadName("FS-1A2B3C"));
  TEST_ASSERT_FALSE(isWalkingPadName(""));
  TEST_ASSERT_FALSE(isWalkingPadName(nullptr));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_commands);
  RUN_TEST(test_status);
  RUN_TEST(test_status_rejected);
  RUN_TEST(test_names);
  return UNITY_END();
}
