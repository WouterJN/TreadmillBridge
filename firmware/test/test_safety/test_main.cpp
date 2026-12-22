#include <unity.h>

#include "safety.h"

using namespace safety;

void setUp() {}
void tearDown() {}

static RunState running() {
  RunState s;
  s.msInPhase = s.msRunning = 60000;
  s.msSinceHeartbeat = 1000;
  s.fresh = true;
  s.speedKmh = 8;
  return s;
}

void test_keeps_running() { TEST_ASSERT_NULL(stopReason(running())); }

void test_heartbeat() {
  RunState s = running();
  s.msSinceHeartbeat = 20000;
  TEST_ASSERT_NULL(stopReason(s));  // exactly the limit: still fine
  s.msSinceHeartbeat = 20001;
  TEST_ASSERT_EQUAL_STRING("heartbeat lost", stopReason(s));
  s.autoStop = false;  // setting off: no heartbeat needed
  TEST_ASSERT_NULL(stopReason(s));
  s.autoStop = true;
  s.heartbeatS = 120;
  TEST_ASSERT_NULL(stopReason(s));
}

void test_max_run_time() {
  RunState s = running();
  s.maxRunMin = 1;
  s.msRunning = 60001;
  TEST_ASSERT_EQUAL_STRING("max run time", stopReason(s));
  s.starting = true;  // counts only once running
  s.msInPhase = 5000;
  TEST_ASSERT_NULL(stopReason(s));
  s.starting = false;
  s.maxRunMin = 0;  // no limit
  s.msRunning = 10 * 3600000UL;
  TEST_ASSERT_NULL(stopReason(s));
}

void test_overspeed() {
  RunState s = running();
  s.maxSpeedKmh = 10;
  s.speedKmh = 11.0f;  // max + margin: allowed
  TEST_ASSERT_NULL(stopReason(s));
  s.speedKmh = 11.1f;
  TEST_ASSERT_EQUAL_STRING("overspeed reported by treadmill", stopReason(s));
  s.fresh = false;  // an old report does not count
  TEST_ASSERT_NULL(stopReason(s));
}

void test_start_timeout() {
  RunState s = running();
  s.starting = true;
  s.msInPhase = 20000;
  TEST_ASSERT_NULL(stopReason(s));
  s.msInPhase = 20001;
  TEST_ASSERT_NOT_NULL(stopReason(s));
}

void test_heartbeat_wins() {  // several reasons: the heartbeat is reported first
  RunState s = running();
  s.msSinceHeartbeat = 99999;
  s.speedKmh = 99;
  TEST_ASSERT_EQUAL_STRING("heartbeat lost", stopReason(s));
}

// The program sent 8 km/h / incline 2 at t=0; ticks every 250 ms like programLoop().
static uint8_t run(ConsoleWatch& w, uint32_t from, uint32_t to, float spd, int inc, bool hs = false, bool hi = false) {
  uint8_t r = 0;
  for (uint32_t t = from; t <= to; t += 250) r |= w.tick(t, spd, inc, 8.0f, 2, 0, hs, hi);
  return r;
}

void test_console_speed_change() {
  ConsoleWatch w;
  TEST_ASSERT_EQUAL(0, run(w, 0, 6000, 8.0f, 2));            // at the program's values
  TEST_ASSERT_EQUAL(0, run(w, 6250, 8000, 9.5f, 2));         // changed, not settled 3 s yet
  TEST_ASSERT_EQUAL(ConsoleWatch::SPEED, run(w, 8250, 10000, 9.5f, 2));
  TEST_ASSERT_EQUAL(0, run(w, 10250, 20000, 9.5f, 2, true));  // held: not reported again
}

void test_console_incline_change() {
  ConsoleWatch w;
  run(w, 0, 6000, 8.0f, 2);
  TEST_ASSERT_EQUAL(0, run(w, 6250, 10000, 8.0f, 5));  // 4 s still needed
  TEST_ASSERT_EQUAL(ConsoleWatch::INCLINE, run(w, 10250, 11000, 8.0f, 5));
}

void test_not_right_after_a_send() {
  ConsoleWatch w;
  uint8_t r = 0;
  for (uint32_t t = 0; t <= 3750; t += 250) r |= w.tick(t, t < 500 ? 8.0f : 9.5f, 2, 8.0f, 2, 0, false, false);
  TEST_ASSERT_EQUAL(0, r);  // within 4 s of the last send
}

void test_slow_motor_is_not_a_change() {
  // The incline motor stops 5 s at 1 % on its way from 0 to 2 %: the belt never reached 2 yet.
  ConsoleWatch w;
  TEST_ASSERT_EQUAL(0, run(w, 0, 3000, 8.0f, 0));
  TEST_ASSERT_EQUAL(0, run(w, 3250, 12000, 8.0f, 1));
  TEST_ASSERT_EQUAL(0, run(w, 12250, 20000, 8.0f, 2));
}

void test_treadmill_cannot_reach() {
  // No incline motor: always reports 0. Never "your incline 0 % holds".
  ConsoleWatch w;
  TEST_ASSERT_EQUAL(0, run(w, 0, 60000, 8.0f, 0));
}

void test_new_target_needs_reaching_again() {
  ConsoleWatch w;
  run(w, 0, 6000, 8.0f, 2);
  w.sentIncline();  // the program sends incline 2 again for a new step (same number)
  TEST_ASSERT_EQUAL(0, run(w, 6250, 7000, 8.0f, 0));  // on its way: not yet reached
  w.reset();
  TEST_ASSERT_EQUAL(0, run(w, 7250, 30000, 8.0f, 0));
}

void test_stopped_belt_is_not_a_speed_change() {
  ConsoleWatch w;
  run(w, 0, 6000, 8.0f, 2);
  TEST_ASSERT_EQUAL(0, run(w, 6250, 20000, 0.0f, 2));
}

// The bridge set 8 km/h / 2 % at t=0; one tick every 250 ms.
static void own(OwnValues& o, uint32_t from, uint32_t to, float spd, int inc, float tSpd = 8.0f, int tInc = 2) {
  for (uint32_t t = from; t <= to; t += 250) o.tick(t, spd, inc, tSpd, tInc);
}

void test_own_incline_from_the_treadmill() {
  OwnValues o;
  o.reset(0);
  own(o, 0, 6000, 8.0f, 2);
  own(o, 6250, 6250, 8.0f, 5);
  TEST_ASSERT_EQUAL(5, o.incline(2));  // reached before, so this is a change on the treadmill: at once
  TEST_ASSERT_EQUAL(2, o.settledIncline(2));
  own(o, 6500, 11000, 8.0f, 5);
  TEST_ASSERT_EQUAL(5, o.settledIncline(2));
  TEST_ASSERT_EQUAL(5, o.incline(2));
  TEST_ASSERT_EQUAL_FLOAT(8.0f, o.speed(8.0f));
  o.sent(11000, 8.5f, 5, 8.0f, 2);     // a speed tap takes it over as the target
  TEST_ASSERT_EQUAL(5, o.incline(5));
}

void test_own_speed_from_the_treadmill() {  // slowed down on the treadmill: an incline change must not speed it up
  OwnValues o;
  o.reset(0);
  own(o, 0, 6000, 8.0f, 2);
  own(o, 6250, 10000, 5.0f, 2);
  TEST_ASSERT_EQUAL_FLOAT(5.0f, o.speed(8.0f));
  own(o, 10250, 11000, 0.0f, 2);  // standing still: not a speed
  TEST_ASSERT_EQUAL_FLOAT(5.0f, o.speed(8.0f));
  own(o, 11250, 12000, 8.0f, 2);
  TEST_ASSERT_EQUAL_FLOAT(8.0f, o.speed(8.0f));
}

void test_own_speed_also_before_the_target_was_reached() {
  OwnValues o;
  o.reset(0);
  own(o, 0, 2000, 6.0f, 2);
  own(o, 2250, 8000, 4.0f, 2);  // slowed down on the way to 8
  TEST_ASSERT_EQUAL_FLOAT(4.0f, o.speed(8.0f));
}

void test_new_target_is_not_an_own_value() {  // steady for minutes, then a program step to 6 %: the motor starts late
  OwnValues o;
  o.reset(0);
  own(o, 0, 180000, 8.0f, 2);
  o.sent(180000, 8.0f, 6, 8.0f, 2);
  own(o, 180250, 200000, 8.0f, 2, 8.0f, 6);
  TEST_ASSERT_EQUAL(6, o.incline(6));
}

void test_incline_not_reported() {  // always 0: never "set to 0 on the treadmill"
  OwnValues o;
  o.reset(0);
  own(o, 0, 10000, 8.0f, 0, 8.0f, 0);
  o.sent(10000, 8.0f, 5, 8.0f, 0);
  own(o, 10250, 60000, 8.0f, 0, 8.0f, 5);
  TEST_ASSERT_EQUAL(5, o.incline(5));
}

void test_slowing_down_on_the_treadmill_counts_at_once() {
  OwnValues o;
  o.reset(0);
  own(o, 0, 6000, 8.0f, 2);
  own(o, 6250, 6500, 7.0f, 2);
  TEST_ASSERT_EQUAL_FLOAT(8.0f, o.speed(8.0f));  // a dip of half a second is not a change
  own(o, 6750, 7250, 6.0f, 2);
  TEST_ASSERT_EQUAL_FLOAT(6.0f, o.speed(8.0f));  // never back up to 8 with an incline change
}

void test_way_to_a_new_target_is_not_an_own_value() {  // also a very slow belt: 0.01 km/h units, 0.2 km/h per second
  OwnValues o;
  o.reset(0);
  own(o, 0, 6000, 5.0f, 2, 5.0f);
  o.sent(6000, 10.0f, 2, 5.0f, 2);
  uint32_t t = 6250;
  for (float v = 5.0f; v < 10.0f; v += 0.05f, t += 250) {
    o.tick(t, v, 2, 10.0f, 2);
    TEST_ASSERT_EQUAL_FLOAT(10.0f, o.speed(10.0f));
  }
}

void test_slow_ramp_on_the_treadmill_is_not_held_halfway() {
  ConsoleWatch w;
  run(w, 0, 8000, 8.0f, 2);
  uint32_t t = 8250;
  for (float v = 8.0f; v < 12.0f; v += 0.04f, t += 250)
    TEST_ASSERT_EQUAL(ConsoleWatch::NONE, w.tick(t, v, 2, 8.0f, 2, 0, false, false));
}

void test_pause_at_the_treadmill_keeps_the_speed_before_it() {
  OwnValues o;
  o.reset(0);
  own(o, 0, 6000, 8.0f, 2);
  own(o, 6250, 12000, 5.0f, 3);  // your own speed and incline
  uint32_t t = 12250;
  for (float v = 4.8f; v > 0; v -= 0.2f, t += 250) o.tick(t, v, 3, 8.0f, 2);  // it slows down to its pause
  own(o, t, t + 3000, 0.0f, 0);
  TEST_ASSERT_EQUAL_FLOAT(5.0f, o.settledSpeed(8.0f));
  TEST_ASSERT_EQUAL(3, o.settledIncline(2));
}

void test_settled_is_the_target_without_a_change() {
  OwnValues o;
  o.reset(0);
  own(o, 0, 9000, 7.9f, 0);  // measured just below the target; the incline is not reported
  TEST_ASSERT_EQUAL_FLOAT(8.0f, o.settledSpeed(8.0f));
  TEST_ASSERT_EQUAL(2, o.settledIncline(2));
  o.sent(9000, 10.0f, 2, 8.0f, 2);
  TEST_ASSERT_EQUAL_FLOAT(10.0f, o.settledSpeed(10.0f));
}

void test_zwift_incline() {
  TEST_ASSERT_EQUAL(4, zwiftIncline(430, 100, 15));    // 4.3 % -> 4
  TEST_ASSERT_EQUAL(5, zwiftIncline(450, 100, 15));    // rounds half up
  TEST_ASSERT_EQUAL(0, zwiftIncline(-800, 100, 15));   // downhill stays flat
  TEST_ASSERT_EQUAL(15, zwiftIncline(2000, 100, 15));  // never above the limit
  TEST_ASSERT_EQUAL(0, zwiftIncline(1000, 100, 0));    // treadmill without incline
  TEST_ASSERT_EQUAL(5, zwiftIncline(1000, 50, 15));    // hill strength 50 %
  TEST_ASSERT_EQUAL(0, zwiftIncline(1000, 0, 15));
  TEST_ASSERT_EQUAL(15, zwiftIncline(1000, 200, 15));
  TEST_ASSERT_EQUAL(15, zwiftIncline(32767, 200, 15));  // extremes do not overflow
  TEST_ASSERT_EQUAL(0, zwiftIncline(-32768, 200, 15));
  TEST_ASSERT_EQUAL(0, zwiftIncline(500, 100, -3));
}

void test_same_site() {
  TEST_ASSERT_TRUE(sameSite(nullptr, "192.168.1.20"));  // curl, Home Assistant
  TEST_ASSERT_TRUE(sameSite("", "192.168.1.20"));
  TEST_ASSERT_TRUE(sameSite("http://192.168.1.20", "192.168.1.20"));
  TEST_ASSERT_TRUE(sameSite("http://192.168.1.20/", "192.168.1.20"));  // a Referer
  TEST_ASSERT_TRUE(sameSite("http://treadmill-bridge.local/#settings", "treadmill-bridge.local"));
  TEST_ASSERT_TRUE(sameSite("http://Treadmill-Bridge.local", "treadmill-bridge.local"));
  TEST_ASSERT_TRUE(sameSite("http://192.168.1.20:8080", "192.168.1.20:8080"));
  TEST_ASSERT_FALSE(sameSite("https://evil.example", "192.168.1.20"));
  TEST_ASSERT_FALSE(sameSite("http://192.168.1.20.evil.example", "192.168.1.20"));
  TEST_ASSERT_FALSE(sameSite("http://192.168.1.2", "192.168.1.20"));
  TEST_ASSERT_FALSE(sameSite("http://192.168.1.20:81", "192.168.1.20"));
  TEST_ASSERT_FALSE(sameSite("null", "192.168.1.20"));
  TEST_ASSERT_FALSE(sameSite("http://", "192.168.1.20"));
  TEST_ASSERT_FALSE(sameSite("http://192.168.1.20", nullptr));
  TEST_ASSERT_FALSE(sameSite("http://192.168.1.20", ""));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_keeps_running);
  RUN_TEST(test_heartbeat);
  RUN_TEST(test_max_run_time);
  RUN_TEST(test_overspeed);
  RUN_TEST(test_start_timeout);
  RUN_TEST(test_heartbeat_wins);
  RUN_TEST(test_console_speed_change);
  RUN_TEST(test_console_incline_change);
  RUN_TEST(test_not_right_after_a_send);
  RUN_TEST(test_slow_motor_is_not_a_change);
  RUN_TEST(test_treadmill_cannot_reach);
  RUN_TEST(test_new_target_needs_reaching_again);
  RUN_TEST(test_stopped_belt_is_not_a_speed_change);
  RUN_TEST(test_own_incline_from_the_treadmill);
  RUN_TEST(test_own_speed_from_the_treadmill);
  RUN_TEST(test_own_speed_also_before_the_target_was_reached);
  RUN_TEST(test_new_target_is_not_an_own_value);
  RUN_TEST(test_incline_not_reported);
  RUN_TEST(test_slowing_down_on_the_treadmill_counts_at_once);
  RUN_TEST(test_way_to_a_new_target_is_not_an_own_value);
  RUN_TEST(test_slow_ramp_on_the_treadmill_is_not_held_halfway);
  RUN_TEST(test_pause_at_the_treadmill_keeps_the_speed_before_it);
  RUN_TEST(test_settled_is_the_target_without_a_change);
  RUN_TEST(test_zwift_incline);
  RUN_TEST(test_same_site);
  return UNITY_END();
}
