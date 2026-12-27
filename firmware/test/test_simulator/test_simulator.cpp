#include <unity.h>

#include <initializer_list>

#include "simulator.h"

using simulator::Treadmill;
void setUp() {}
void tearDown() {}

static void run(Treadmill& t, int seconds) { for (int i = 0; i < seconds * 5; i++) t.tick(200); }
static bool send(Treadmill& t, uint8_t sub, uint8_t a = 0, uint8_t b = 0) {
  const uint8_t p[] = {0x53, sub, a, b};
  return t.control(p, sizeof(p));
}
static Treadmill started() {
  Treadmill t;
  send(t, 1);
  run(t, 4);
  return t;
}

void test_countdown_then_runs() {
  Treadmill t;
  TEST_ASSERT_TRUE(send(t, 1));
  run(t, 2);
  TEST_ASSERT_EQUAL(2, t.state);
  TEST_ASSERT_EQUAL_FLOAT(0, t.kmh);
  send(t, 2, 100, 0);  // ignored during the countdown
  run(t, 3);
  TEST_ASSERT_EQUAL(3, t.state);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, t.kmh);
}
void test_ramps_to_target() {
  Treadmill t = started();
  send(t, 2, 110, 3);
  run(t, 2);
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 3.0f, t.kmh);
  run(t, 20);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 11.0f, t.kmh);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 3.0f, t.incline);
  float m = t.meters;
  run(t, 60);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 11000 / 60.0f, t.meters - m);
  TEST_ASSERT_TRUE(t.hr > 140 && t.hr < 190);
}
void test_limits() {
  Treadmill t = started();
  send(t, 2, 255, 100);
  run(t, 60);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, simulator::kMaxKmh, t.kmh);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, simulator::kMaxIncline, t.incline);
  send(t, 2, 0, 0xFF);  // below the minimum, incline -1
  run(t, 60);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, simulator::kMinKmh, t.kmh);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0, t.incline);
}
void test_stop_slows_down_and_resets() {
  for (uint8_t sub : {(uint8_t)0x03, (uint8_t)0x0A}) {  // no pause of its own
    Treadmill t = started();
    send(t, 2, 130, 0);
    run(t, 20);
    send(t, sub);
    run(t, 10);
    TEST_ASSERT_EQUAL(4, t.state);
    TEST_ASSERT_TRUE(t.kmh > 5 && t.kmh < 7);
    send(t, 2, 130, 0);  // no speed change while stopping
    run(t, 10);
    TEST_ASSERT_EQUAL(0, t.state);
    TEST_ASSERT_EQUAL_FLOAT(0, t.kmh);
    TEST_ASSERT_EQUAL_FLOAT(0, t.meters);
  }
}
void test_real_pause_keeps_the_counters() {
  for (bool twice : {false, true}) {
    Treadmill t = started();
    t.realPause = true;
    send(t, 2, 100, 0);
    run(t, 60);
    send(t, 0x0A);
    run(t, 2);
    if (twice) send(t, 0x0A);
    run(t, 30);
    TEST_ASSERT_EQUAL(twice ? 0 : 10, t.state);
    TEST_ASSERT_EQUAL_FLOAT(0, t.kmh);
    if (twice) { TEST_ASSERT_EQUAL_FLOAT(0, t.meters); continue; }
    const float m = t.meters;
    TEST_ASSERT_TRUE(m > 100);
    send(t, 1);
    run(t, 10);
    TEST_ASSERT_EQUAL(3, t.state);
    TEST_ASSERT_TRUE(t.meters > m && t.meters < m + 5);
    send(t, 3);
    run(t, 10);
    TEST_ASSERT_EQUAL_FLOAT(0, t.meters);
  }
}
void test_stop_in_countdown() {
  Treadmill t;
  send(t, 1);
  run(t, 1);
  send(t, 3);
  run(t, 5);
  TEST_ASSERT_EQUAL(0, t.state);
}
void test_console_buttons() {
  Treadmill t;
  TEST_ASSERT_TRUE(t.button("faster"));  // nothing happens while it stands still
  TEST_ASSERT_TRUE(t.button("start"));
  run(t, 5);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, t.kmh);
  t.button("faster"), t.button("faster"), t.button("faster"), t.button("slower"), t.button("up"), t.button("up"), t.button("down");
  run(t, 5);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.0f, t.kmh);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, t.incline);
  TEST_ASSERT_TRUE(t.button("stop"));
  TEST_ASSERT_EQUAL(4, t.state);
  TEST_ASSERT_FALSE(t.button("jump"));
}
void test_bad_payloads() {
  Treadmill t = started();
  const uint8_t other[] = {0x51, 0x03}, cut[] = {0x53, 0x02, 50};
  TEST_ASSERT_FALSE(t.control(other, 2));
  TEST_ASSERT_FALSE(t.control(cut, 3));
  TEST_ASSERT_FALSE(t.control(cut, 1));
  TEST_ASSERT_FALSE(send(t, 0x77));
  TEST_ASSERT_EQUAL(3, t.state);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_countdown_then_runs);
  RUN_TEST(test_ramps_to_target);
  RUN_TEST(test_limits);
  RUN_TEST(test_stop_slows_down_and_resets);
  RUN_TEST(test_real_pause_keeps_the_counters);
  RUN_TEST(test_stop_in_countdown);
  RUN_TEST(test_console_buttons);
  RUN_TEST(test_bad_payloads);
  return UNITY_END();
}
