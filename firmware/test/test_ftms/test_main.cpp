// Run on the laptop: pio test -e native
#include <string.h>
#include <unity.h>

#include "ftms.h"

using namespace ftms;

void setUp() {}
void tearDown() {}

void test_speed_only() {
  // flags 0x0000 -> speed present; 0x0320 = 800 -> 8.00 km/h
  const uint8_t d[] = {0x00, 0x00, 0x20, 0x03};
  TreadmillData t;
  TEST_ASSERT_TRUE(parseTreadmillData(d, sizeof(d), t));
  TEST_ASSERT_TRUE(t.hasSpeed);
  TEST_ASSERT_EQUAL_FLOAT(8.0f, t.speedKmh);
  TEST_ASSERT_FALSE(t.hasDistance);
}

void test_more_data_bit_means_no_speed() {
  // flags bit0 set (more data) + bit10 elapsed time
  const uint8_t d[] = {0x01, 0x04, 0x2C, 0x01};
  TreadmillData t;
  TEST_ASSERT_TRUE(parseTreadmillData(d, sizeof(d), t));
  TEST_ASSERT_FALSE(t.hasSpeed);
  TEST_ASSERT_TRUE(t.hasElapsed);
  TEST_ASSERT_EQUAL_UINT16(300, t.elapsedS);
}

void test_typical_treadmill_packet() {
  // flags: distance(2) incline(3) energy(7) HR(8) elapsed(10) = 0x058C
  const uint8_t d[] = {
      0x8C, 0x05,              // flags
      0x20, 0x03,              // speed 8.00 km/h
      0xE8, 0x03, 0x00,        // distance 1000 m
      0x14, 0x00, 0xF6, 0xFF,  // incline 2.0 %, ramp -1.0 deg
      0x2D, 0x00,              // 45 kcal total
      0x58, 0x02,              // 600 kcal/h
      0x0A,                    // 10 kcal/min
      0x78,                    // HR 120
      0x08, 0x07,              // elapsed 1800 s
  };
  TreadmillData t;
  TEST_ASSERT_TRUE(parseTreadmillData(d, sizeof(d), t));
  TEST_ASSERT_EQUAL_FLOAT(8.0f, t.speedKmh);
  TEST_ASSERT_EQUAL_UINT32(1000, t.distanceM);
  TEST_ASSERT_EQUAL_FLOAT(2.0f, t.inclinePct);
  TEST_ASSERT_EQUAL_FLOAT(-1.0f, t.rampDeg);
  TEST_ASSERT_EQUAL_UINT16(45, t.kcalTotal);
  TEST_ASSERT_EQUAL_UINT16(600, t.kcalPerHour);
  TEST_ASSERT_EQUAL_UINT8(10, t.kcalPerMin);
  TEST_ASSERT_EQUAL_UINT8(120, t.heartRate);
  TEST_ASSERT_EQUAL_UINT16(1800, t.elapsedS);

  char s[160];
  formatTreadmillData(t, s, sizeof(s));
  TEST_ASSERT_NOT_NULL(strstr(s, "8.00 km/h"));
  TEST_ASSERT_NOT_NULL(strstr(s, "HR 120"));
}

void test_truncated_packet_rejected() {
  const uint8_t d[] = {0x04, 0x00, 0x20, 0x03, 0xE8};  // says distance, too short
  TreadmillData t;
  TEST_ASSERT_FALSE(parseTreadmillData(d, sizeof(d), t));
}

void test_ranges_and_features() {
  const uint8_t speed[] = {0x64, 0x00, 0x40, 0x06, 0x0A, 0x00};  // 1.00 .. 16.00 step 0.10
  float lo, hi, step;
  TEST_ASSERT_TRUE(parseSpeedRange(speed, sizeof(speed), lo, hi, step));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, lo);
  TEST_ASSERT_EQUAL_FLOAT(16.0f, hi);
  TEST_ASSERT_EQUAL_FLOAT(0.1f, step);

  const uint8_t incl[] = {0x00, 0x00, 0x96, 0x00, 0x0A, 0x00};  // 0 .. 15.0 % step 1.0
  TEST_ASSERT_TRUE(parseInclineRange(incl, sizeof(incl), lo, hi, step));
  TEST_ASSERT_EQUAL_FLOAT(15.0f, hi);

  const uint8_t feat[] = {0x0C, 0x14, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00};
  Features f;
  TEST_ASSERT_TRUE(parseFeatures(feat, sizeof(feat), f));
  TEST_ASSERT_TRUE(f.canSetSpeed());
  TEST_ASSERT_TRUE(f.canSetIncline());
}

void test_status_names() {
  TEST_ASSERT_EQUAL_STRING("stopped by safety key", machineStatusName(0x03));
  TEST_ASSERT_EQUAL_STRING("manual mode", trainingStatusName(0x0D));
}

void test_with_heart_rate() {
  // speed 5.00, distance 300 m, incline 2.0 / ramp, energy 20, HR 0, elapsed 120 (flags 0x058C)
  const uint8_t a[] = {0x8C, 0x05, 0xF4, 0x01, 0x2C, 0x01, 0x00, 0x14, 0x00, 0x00, 0x00,
                       0x14, 0x00, 0xFF, 0xFF, 0xFF, 0x00, 0x78, 0x00};
  uint8_t out[24];
  size_t n = withHeartRate(a, sizeof(a), 123, out, 20);
  TEST_ASSERT_EQUAL(sizeof(a), n);
  TreadmillData t;
  TEST_ASSERT_TRUE(parseTreadmillData(out, n, t));
  TEST_ASSERT_EQUAL(123, t.heartRate);
  TEST_ASSERT_EQUAL(120, t.elapsedS);
  // without HR (flags 0x048C): inserted
  const uint8_t b[] = {0x8C, 0x04, 0xF4, 0x01, 0x2C, 0x01, 0x00, 0x14, 0x00, 0x00, 0x00,
                       0x14, 0x00, 0xFF, 0xFF, 0xFF, 0x78, 0x00};
  n = withHeartRate(b, sizeof(b), 99, out, 20);
  TEST_ASSERT_EQUAL(sizeof(b) + 1, n);
  TEST_ASSERT_TRUE(parseTreadmillData(out, n, t));
  TEST_ASSERT_TRUE(t.hasHeartRate);
  TEST_ASSERT_EQUAL(99, t.heartRate);
  TEST_ASSERT_EQUAL(120, t.elapsedS);
  TEST_ASSERT_EQUAL_FLOAT(5.0f, t.speedKmh);
  TEST_ASSERT_EQUAL(0, withHeartRate(b, sizeof(b), 99, out, 18));  // would not fit
}

void test_with_incline() {
  // speed 8.00 km/h + distance 1000 m, NO incline (flags 0x0004)
  const uint8_t a[] = {0x04, 0x00, 0x20, 0x03, 0xE8, 0x03, 0x00};
  uint8_t out[24];
  size_t n = withIncline(a, sizeof(a), 6.0f, out, 20);
  TEST_ASSERT_EQUAL(sizeof(a) + 4, n);
  TreadmillData t;
  TEST_ASSERT_TRUE(parseTreadmillData(out, n, t));
  TEST_ASSERT_TRUE(t.hasIncline);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6.0f, t.inclinePct);
  TEST_ASSERT_FLOAT_WITHIN(0.15f, 3.4f, t.rampDeg);
  TEST_ASSERT_EQUAL_FLOAT(8.0f, t.speedKmh);
  TEST_ASSERT_EQUAL_UINT32(1000, t.distanceM);
  TEST_ASSERT_EQUAL(0, withIncline(a, sizeof(a), 6.0f, out, sizeof(a) + 3));  // would not fit

  // overwrite existing incline (in-place)
  TEST_ASSERT_EQUAL(n, withIncline(out, n, 12.5f, out, sizeof(out)));
  TEST_ASSERT_TRUE(parseTreadmillData(out, n, t));
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 12.5f, t.inclinePct);
  TEST_ASSERT_FLOAT_WITHIN(0.15f, 7.1f, t.rampDeg);
  TEST_ASSERT_EQUAL_UINT32(1000, t.distanceM);

  // insert in-place + chain withHeartRate and withPower
  memcpy(out, a, sizeof(a));
  n = withIncline(out, sizeof(a), 6.0f, out, sizeof(out));
  TEST_ASSERT_EQUAL(sizeof(a) + 4, n);
  n = withHeartRate(out, n, 132, out, sizeof(out));
  TEST_ASSERT_TRUE(n > 0);
  n = withPower(out, n, 80, 180, out, sizeof(out));
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_TRUE(parseTreadmillData(out, n, t));
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 6.0f, t.inclinePct);
  TEST_ASSERT_EQUAL_UINT8(132, t.heartRate);
  TEST_ASSERT_EQUAL(180, t.powerW);
  TEST_ASSERT_EQUAL_UINT32(1000, t.distanceM);
}

void test_with_power() {
  // speed 10.00 km/h + distance 1234 m + incline 2.0 % / ramp: flags 0x000C
  const uint8_t a[] = {0x0C, 0x00, 0xE8, 0x03, 0xD2, 0x04, 0x00, 0x14, 0x00, 0x00, 0x00};
  uint8_t out[24];
  size_t n = withPower(a, sizeof(a), 78, 217, out, 20);
  TEST_ASSERT_EQUAL(15, n);
  TreadmillData t;
  TEST_ASSERT_TRUE(parseTreadmillData(out, n, t));
  TEST_ASSERT_TRUE(t.hasForcePower);
  TEST_ASSERT_EQUAL(78, t.forceN);
  TEST_ASSERT_EQUAL(217, t.powerW);
  TEST_ASSERT_EQUAL_FLOAT(10.0, t.speedKmh);
  TEST_ASSERT_EQUAL(1234, t.distanceM);
  TEST_ASSERT_EQUAL(0, withPower(a, sizeof(a), 78, 217, out, 14));    // would not fit
  TEST_ASSERT_EQUAL(0, withPower(out, n, 1, 2, out + 0, 24));         // already has power
}

// Speed in one packet; incline, distance, energy and time in the other.
void test_data_split_over_two_packets() {
  Merger m;
  TreadmillData sp, rest;
  sp.hasSpeed = true, sp.speedKmh = 6;
  rest.hasIncline = true, rest.inclinePct = 2;
  rest.hasElapsed = true, rest.elapsedS = 10;
  TEST_ASSERT_FALSE(m.feed(sp, 1000).hasElapsed);
  for (uint32_t t = 1100; t < 20000; t += 500) {
    rest.elapsedS++;
    TreadmillData r = m.feed(rest, t);
    TEST_ASSERT_TRUE(r.hasSpeed && r.hasIncline);
    TEST_ASSERT_EQUAL_FLOAT(6, r.speedKmh);
    TEST_ASSERT_EQUAL_UINT16(rest.elapsedS, r.elapsedS);
    r = m.feed(sp, t + 50);
    TEST_ASSERT_TRUE(r.hasSpeed && r.hasIncline && r.hasElapsed);
    TEST_ASSERT_EQUAL_UINT16(rest.elapsedS, r.elapsedS);
  }
  TEST_ASSERT_FALSE(m.feed(rest, 40000).hasSpeed);  // the speed is too old by now
  m.reset();
  TEST_ASSERT_FALSE(m.feed(sp, 40100).hasIncline);
}

void test_energy_not_available() {
  const uint8_t d[] = {0x80, 0x00, 0x20, 0x03, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  TreadmillData t;
  TEST_ASSERT_TRUE(parseTreadmillData(d, sizeof(d), t));
  TEST_ASSERT_TRUE(t.hasSpeed);
  TEST_ASSERT_FALSE(t.hasEnergy);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_speed_only);
  RUN_TEST(test_more_data_bit_means_no_speed);
  RUN_TEST(test_typical_treadmill_packet);
  RUN_TEST(test_truncated_packet_rejected);
  RUN_TEST(test_ranges_and_features);
  RUN_TEST(test_status_names);
  RUN_TEST(test_with_heart_rate);
  RUN_TEST(test_with_incline);
  RUN_TEST(test_with_power);
  RUN_TEST(test_data_split_over_two_packets);
  RUN_TEST(test_energy_not_available);
  return UNITY_END();
}
