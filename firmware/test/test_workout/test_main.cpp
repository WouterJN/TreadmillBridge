// Run on the laptop: pio test -e native
#include <string.h>

#include <string>
#include <unity.h>

#include "fit.h"
#include "fit_workout.h"
#include "workout.h"

using namespace workout;

void setUp() {}
void tearDown() {}

void test_text_basic() {
  Program p;
  std::string err;
  const char* t =
      "name: Test run\n"
      "# warm up\n"
      "5:00 6\n"
      "10:00 8.5 2   # steady\n"
      "2:00 6-9\n"
      "400m 12km/h 1%\n"
      "1.5km - 3.5\n"
      "90s 5\n"
      "1:00:00 hr 140 max 9\n";
  TEST_ASSERT_TRUE_MESSAGE(parseText(t, p, err), err.c_str());
  TEST_ASSERT_EQUAL_STRING("Test run", p.name.c_str());
  TEST_ASSERT_EQUAL(7, p.steps.size());
  TEST_ASSERT_EQUAL(300, p.steps[0].durS);
  TEST_ASSERT_EQUAL_FLOAT(6, p.steps[0].speed0);
  TEST_ASSERT_EQUAL_FLOAT(kKeep, p.steps[0].incl0);
  TEST_ASSERT_EQUAL_FLOAT(2, p.steps[1].incl0);
  TEST_ASSERT_EQUAL_FLOAT(9, p.steps[2].speed1);
  TEST_ASSERT_EQUAL(400, p.steps[3].distM);
  TEST_ASSERT_EQUAL_FLOAT(12, p.steps[3].speed0);
  TEST_ASSERT_EQUAL(1500, p.steps[4].distM);
  TEST_ASSERT_EQUAL_FLOAT(kKeep, p.steps[4].speed0);
  TEST_ASSERT_EQUAL_FLOAT(3.5, p.steps[4].incl0);
  TEST_ASSERT_EQUAL(90, p.steps[5].durS);
  TEST_ASSERT_EQUAL(3600, p.steps[6].durS);
  TEST_ASSERT_EQUAL(140, p.steps[6].hr);
  TEST_ASSERT_EQUAL_FLOAT(9, p.steps[6].hrMax);
  TEST_ASSERT_EQUAL(300 + 600 + 120 + 90 + 3600, p.totalS);
  TEST_ASSERT_EQUAL(1900, p.totalM);
}

void test_text_repeat() {
  Program p;
  std::string err;
  TEST_ASSERT_TRUE_MESSAGE(parseText("5:00 6\nrepeat 3\n 1:00 10\n 4x\n  10s 12\n end\n 2:00 6\nend\n5:00 5", p, err), err.c_str());
  // 1 + 3 * (1 + 4 + 1) + 1
  TEST_ASSERT_EQUAL(20, p.steps.size());
  TEST_ASSERT_EQUAL_FLOAT(12, p.steps[2].speed0);
  TEST_ASSERT_EQUAL_FLOAT(6, p.steps[6].speed0);
  TEST_ASSERT_EQUAL_FLOAT(10, p.steps[7].speed0);
}

void test_text_errors() {
  Program p;
  std::string err;
  TEST_ASSERT_FALSE(parseText("", p, err));
  TEST_ASSERT_FALSE(parseText("5:00", p, err));
  TEST_ASSERT_EQUAL_STRING("line 1: speed missing (a number, a ramp like 6-9, '-' or 'hr 140')", err.c_str());
  TEST_ASSERT_FALSE(parseText("5:00 6\nfoo 6", p, err));
  TEST_ASSERT_EQUAL_STRING("line 2: 'foo' is not a length (5:00, 90s, 5min, 400m, 1.5km)", err.c_str());
  TEST_ASSERT_FALSE(parseText("repeat 2\n5:00 6", p, err));
  TEST_ASSERT_FALSE(parseText("5:00 6\nend", p, err));
  TEST_ASSERT_FALSE(parseText("5:00 40", p, err));
  TEST_ASSERT_FALSE(parseText("5:00 hr 20", p, err));
  TEST_ASSERT_FALSE(parseText("5:00 6 2 7", p, err));
  TEST_ASSERT_FALSE(parseText("repeat 100\nrepeat 100\n1s 5\nend\nend", p, err));  // too many steps
}

// The name element in capitals (and mixed case) is found too, without changing the case of the name itself.
void test_zwo_name_case() {
  const char* x =
      "<workout_file><NAME>Hill Run</NAME><sportType>run</sportType><workout>\n"
      "<SteadyState Duration=\"300\" Power=\"0.75\"/>\n"
      "</workout></workout_file>";
  Program p;
  std::string err;
  TEST_ASSERT_TRUE_MESSAGE(parse(x, 12, p, err), err.c_str());
  TEST_ASSERT_EQUAL_STRING("Hill Run", p.name.c_str());
  const char* y = "<workout_file><Name>A</Name><workout><SteadyState Duration=\"60\" Power=\"0.7\"/></workout></workout_file>";
  TEST_ASSERT_TRUE_MESSAGE(parse(y, 12, p, err), err.c_str());
  TEST_ASSERT_EQUAL_STRING("A", p.name.c_str());
}

void test_zwo() {
  const char* x =
      "<workout_file><author>me</author><name>Run 5x1</name><sportType>run</sportType><workout>\n"
      "<Warmup Duration=\"600\" PowerLow=\"0.5\" PowerHigh=\"0.8\"/>\n"
      "<SteadyState Duration=\"300\" Power=\"0.75\"><textevent timeoffset=\"0\" message=\"go\"/></SteadyState>\n"
      "<IntervalsT Repeat=\"5\" OnDuration=\"60\" OffDuration=\"120\" OnPower=\"1.1\" OffPower=\"0.6\"/>\n"
      "<FreeRun Duration=\"120\"/>\n"
      "<Cooldown Duration=\"300\" PowerLow=\"0.7\" PowerHigh=\"0.4\"/>\n"
      "</workout></workout_file>";
  Program p;
  std::string err;
  TEST_ASSERT_TRUE_MESSAGE(parse(x, 12, p, err), err.c_str());
  TEST_ASSERT_EQUAL_STRING("Run 5x1", p.name.c_str());
  TEST_ASSERT_EQUAL(1 + 1 + 10 + 1 + 1, p.steps.size());
  TEST_ASSERT_EQUAL_FLOAT(6.0, p.steps[0].speed0);
  TEST_ASSERT_EQUAL_FLOAT(9.6, p.steps[0].speed1);
  TEST_ASSERT_EQUAL_FLOAT(9.0, p.steps[1].speed0);
  TEST_ASSERT_EQUAL_FLOAT(13.2, p.steps[2].speed0);
  TEST_ASSERT_EQUAL(60, p.steps[2].durS);
  TEST_ASSERT_EQUAL_FLOAT(7.2, p.steps[3].speed0);
  TEST_ASSERT_EQUAL_FLOAT(kKeep, p.steps[12].speed0);
  TEST_ASSERT_EQUAL_FLOAT(8.4, p.steps[13].speed0);
  TEST_ASSERT_EQUAL_FLOAT(4.8, p.steps[13].speed1);
  TEST_ASSERT_EQUAL(600 + 300 + 5 * 180 + 120 + 300, p.totalS);
}

void test_rows() {
  Program p;
  std::string err;
  TEST_ASSERT_TRUE_MESSAGE(parse("<rows><row duration=\"00:05:00\" speed=\"8\" inclination=\"1.5\"/>"
                                 "<row duration=\"00:01:00\" speed=\"10\"/></rows>", 10, p, err), err.c_str());
  TEST_ASSERT_EQUAL(2, p.steps.size());
  TEST_ASSERT_EQUAL(300, p.steps[0].durS);
  TEST_ASSERT_EQUAL_FLOAT(1.5, p.steps[0].incl0);
  TEST_ASSERT_EQUAL_FLOAT(kKeep, p.steps[1].incl0);
}

void test_runner() {
  Program p;
  std::string err;
  TEST_ASSERT_TRUE(parseText("10s 6-8 0-2\n100m 10\n5s - 3", p, err));
  Runner r;
  r.begin(&p, 3, 0);
  TEST_ASSERT_EQUAL_FLOAT(6, r.speed());
  TEST_ASSERT_EQUAL(10, r.stepLeftS());
  for (int i = 0; i < 5; i++) r.tick(1000, 6, 0, 18);
  TEST_ASSERT_EQUAL_FLOAT(7, r.speed());
  TEST_ASSERT_EQUAL_FLOAT(1, r.incline());
  for (int i = 0; i < 5; i++) r.tick(1000, 7, 0, 18);
  TEST_ASSERT_EQUAL(1, r.index());
  TEST_ASSERT_EQUAL_FLOAT(10, r.speed());
  TEST_ASSERT_EQUAL_FLOAT(2, r.incline());  // kept from the ramp
  TEST_ASSERT_EQUAL(100, r.stepLeftM());
  for (int i = 0; i < 36; i++) r.tick(1000, 10, 0, 18);  // 100 m at 10 km/h = 36 s
  TEST_ASSERT_EQUAL(2, r.index());
  TEST_ASSERT_EQUAL_FLOAT(10, r.speed());  // kept
  TEST_ASSERT_EQUAL_FLOAT(3, r.incline());
  r.skip();
  TEST_ASSERT_TRUE(r.done());
}

void test_hr() {
  TEST_ASSERT_EQUAL_FLOAT(6.4, hrNextSpeed(6, 120, 140, 18));
  TEST_ASSERT_EQUAL_FLOAT(6.2, hrNextSpeed(6, 130, 140, 18));
  TEST_ASSERT_EQUAL_FLOAT(6.0, hrNextSpeed(6, 138, 140, 18));
  TEST_ASSERT_EQUAL_FLOAT(5.8, hrNextSpeed(6, 150, 140, 18));
  TEST_ASSERT_EQUAL_FLOAT(5.5, hrNextSpeed(6, 160, 140, 18));
  TEST_ASSERT_EQUAL_FLOAT(6.0, hrNextSpeed(6, 0, 140, 18));  // no heart rate: hold
  TEST_ASSERT_EQUAL_FLOAT(7.0, hrNextSpeed(7, 100, 140, 7));  // capped
  Program p;
  std::string err;
  TEST_ASSERT_TRUE(parseText("10:00 hr 140 max 6.5", p, err));
  Runner r;
  r.begin(&p, 6, 0);
  for (int i = 0; i < 10; i++) r.tick(1000, 6, 120, 18);
  TEST_ASSERT_EQUAL_FLOAT(6.4, r.speed());
  for (int i = 0; i < 10; i++) r.tick(1000, 6.4, 120, 18);
  TEST_ASSERT_EQUAL_FLOAT(6.5, r.speed());  // step max
  TEST_ASSERT_TRUE(r.hrMode());
}

void test_power() {
  TEST_ASSERT_EQUAL_FLOAT(0, runningPowerW(0, 0, 75));
  float flat = runningPowerW(10, 0, 75);  // 75 kg x 2.78 m/s x 1.04 = 217 W
  TEST_ASSERT_FLOAT_WITHIN(2, 216.7, flat);
  TEST_ASSERT_FLOAT_WITHIN(2, 216.7 + 75 * 2.778 * 9.81 * 0.05, runningPowerW(10, 5, 75));
  TEST_ASSERT_TRUE(runningPowerW(4, 0, 75) < runningPowerW(6, 0, 75));
  TEST_ASSERT_EQUAL_FLOAT(runningPowerW(4, 0, 75), runningPowerW(4, -3, 75));
}

void test_fit_workout() {
  workout::Program p;
  std::string e;
  TEST_ASSERT_TRUE(workout::parseText("name: Intervals\n5:00 5 1\nrepeat 6\n 1:00 9\n 2:00 5.5\nend\n1km 7 2-4\n10:00 hr 130\n5:00 4.5 0\n", p, e));
  std::vector<uint8_t> f;
  TEST_ASSERT_TRUE(bridge::fitWorkout(p, 1797000000, f, e));
  TEST_ASSERT_EQUAL_UINT8(14, f[0]);
  TEST_ASSERT_EQUAL_MEMORY(".FIT", &f[8], 4);
  uint32_t data = f[4] | f[5] << 8 | f[6] << 16 | (uint32_t)f[7] << 24;
  TEST_ASSERT_EQUAL_UINT32(f.size() - 16, data);
  TEST_ASSERT_EQUAL_HEX16(0, bridge::fitCrc(0, f.data(), f.size()));  // CRC over everything incl. the CRC = 0
  TEST_ASSERT_EQUAL_HEX16(0, bridge::fitCrc(0, f.data(), 14));
  // 1 + (2 + repeat) + 3 = 7 steps in the file instead of 16
  std::string s(f.begin(), f.end());
  TEST_ASSERT_TRUE(s.find("Intervals") != std::string::npos);
  TEST_ASSERT_TRUE(s.find("incline 2-4%") != std::string::npos);
  size_t wkt = s.find("Intervals");
  TEST_ASSERT_EQUAL_UINT8(7, (uint8_t)f[wkt - 2]);  // num_valid_steps just before the name
  // file_id time_created (header 14 + definition 21 + record header, type, manufacturer, product, serial)
  auto created = [&]() { return f[45] | f[46] << 8 | f[47] << 16 | (uint32_t)f[48] << 24; };
  TEST_ASSERT_EQUAL_UINT32(1797000000u - 631065600u, created());
  TEST_ASSERT_TRUE(bridge::fitWorkout(p, 0, f, e));  // clock not set yet
  TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, created());
  // too many different steps
  std::string big = "name: GPX\n";
  for (int i = 0; i < 150; i++) big += "100m - " + std::to_string(i % 13) + "\n";
  TEST_ASSERT_TRUE(workout::parseText(big, p, e));
  TEST_ASSERT_FALSE(bridge::fitWorkout(p, 1797000000, f, e));
  TEST_ASSERT_TRUE(e.find("too many steps") != std::string::npos);
}

// Long programs: the step list never asks for more than kMaxSteps at once, and a "no memory" answer is an error.
// A line of only commas (or commas and spaces) is empty, not a crash.
void test_comma_line() {
  Program p;
  std::string e;
  TEST_ASSERT_TRUE(parseText(",,,\n5:00 6\n , ,\n", p, e));
  TEST_ASSERT_EQUAL(1, p.steps.size());
  TEST_ASSERT_FALSE(parseText(",", p, e));  // nothing else: no steps
}

// A long program gets its steps in one block (as many as lines): one request for memory, no growing.
void test_steps_one_block() {
  std::string t = "name: one block\n";
  for (int i = 0; i < 300; i++) t += "0:30 6\n";
  static int asks = 0;
  static size_t asked = 0;
  roomFor = [](size_t n) { asks++; asked = n; return true; };
  Program p;
  std::string e;
  TEST_ASSERT_TRUE(parseText(t, p, e));
  roomFor = nullptr;
  TEST_ASSERT_EQUAL(300, p.steps.size());
  TEST_ASSERT_EQUAL(1, asks);
  TEST_ASSERT_EQUAL(302 * sizeof(Step), asked);  // 302 lines: the name, 300 steps and the empty one after the last \n
  TEST_ASSERT_EQUAL(302, p.steps.capacity());
}

void test_step_memory() {
  std::string t = "name: long\n";
  for (size_t i = 0; i < kMaxSteps; i++) t += "0:30 6\n";
  Program p;
  std::string e;
  TEST_ASSERT_TRUE(parseText(t, p, e));
  TEST_ASSERT_EQUAL(kMaxSteps, p.steps.size());
  TEST_ASSERT_TRUE(p.steps.capacity() <= kMaxSteps);
  static size_t asked = 0;
  roomFor = [](size_t n) { asked = n > asked ? n : asked; return n < 100 * sizeof(Step); };
  TEST_ASSERT_FALSE(parseText(t, p, e));
  TEST_ASSERT_TRUE(e.find("not enough memory") != std::string::npos);
  roomFor = [](size_t n) { asked = n > asked ? n : asked; return true; };
  asked = 0;
  TEST_ASSERT_TRUE(parseText(t, p, e));
  TEST_ASSERT_EQUAL(kMaxSteps * sizeof(Step), asked);
  roomFor = nullptr;
}

void test_long_name_is_cut_between_letters() {
  Program p;
  std::string e, name;
  for (int i = 0; i < 40; i++) name += "\xD0\xB6";  // 2 bytes each
  TEST_ASSERT_TRUE(parseText("name: x" + name + "\n5:00 5\n", p, e));
  TEST_ASSERT_EQUAL_UINT(59, p.name.size());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_text_basic);
  RUN_TEST(test_text_repeat);
  RUN_TEST(test_text_errors);
  RUN_TEST(test_comma_line);
  RUN_TEST(test_steps_one_block);
  RUN_TEST(test_step_memory);
  RUN_TEST(test_zwo_name_case);
  RUN_TEST(test_zwo);
  RUN_TEST(test_rows);
  RUN_TEST(test_runner);
  RUN_TEST(test_hr);
  RUN_TEST(test_power);
  RUN_TEST(test_fit_workout);
  RUN_TEST(test_long_name_is_cut_between_letters);
  return UNITY_END();
}
