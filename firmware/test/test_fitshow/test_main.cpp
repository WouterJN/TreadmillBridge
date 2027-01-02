// Run on the laptop: pio test -e native
#include <string.h>
#include <unity.h>

#include <initializer_list>
#include <string>

#include "fitshow.h"
#include "fitshow_sw.h"

using namespace fitshow;

void setUp() {}
void tearDown() {}

static void assertFrame(const uint8_t* payload, size_t plen, const uint8_t* expected, size_t elen) {
  uint8_t out[kMaxFrame];
  size_t n = buildFrame(payload, plen, out, sizeof(out));
  TEST_ASSERT_EQUAL_UINT(elen, n);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, out, elen);
  TEST_ASSERT_TRUE(isValidFrame(out, n));
}

void test_status_poll_frame() {
  const uint8_t p[] = {0x51};
  const uint8_t e[] = {0x02, 0x51, 0x51, 0x03};
  assertFrame(p, sizeof(p), e, sizeof(e));
}

void test_start_frame() {
  const uint8_t p[] = {0x53, 0x01, 0, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t e[] = {0x02, 0x53, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0x52, 0x03};
  assertFrame(p, sizeof(p), e, sizeof(e));
}

void test_speed_8kmh_incline_2() {
  const uint8_t p[] = {0x53, 0x02, 0x50, 0x02};
  const uint8_t e[] = {0x02, 0x53, 0x02, 0x50, 0x02, 0x03, 0x03};
  assertFrame(p, sizeof(p), e, sizeof(e));
}

void test_rejects_bad_frames() {
  const uint8_t badSum[] = {0x02, 0x51, 0x50, 0x03};
  const uint8_t noEtx[] = {0x02, 0x51, 0x51, 0x04};
  const uint8_t tooShort[] = {0x02, 0x03};
  TEST_ASSERT_FALSE(isValidFrame(badSum, sizeof(badSum)));
  TEST_ASSERT_FALSE(isValidFrame(noEtx, sizeof(noEtx)));
  TEST_ASSERT_FALSE(isValidFrame(tooShort, sizeof(tooShort)));
}

void test_read_only_commands() {
  TEST_ASSERT_TRUE(isReadOnlyCommand(CMD_INFO));
  TEST_ASSERT_TRUE(isReadOnlyCommand(CMD_STATUS));
  TEST_ASSERT_TRUE(isReadOnlyCommand(CMD_DATA));
  TEST_ASSERT_FALSE(isReadOnlyCommand(CMD_CONTROL));
  TEST_ASSERT_FALSE(isReadOnlyCommand(CMD_KEY));
}

// Synthetic status reply: running, 8.0 km/h, incline 2, 300 s, dist 10,
// 15 kcal, 200 steps, HR 120. Note it contains 0x03 inside the data.
static size_t makeStatus(uint8_t* out) {
  const uint8_t p[] = {0x51, 0x03, 0x50, 0x02, 0x2C, 0x01, 0x0A, 0x00,
                       0x0F, 0x00, 0xC8, 0x00, 0x78};
  return buildFrame(p, sizeof(p), out, kMaxFrame);
}

void test_pause_codes() {
  // as the FitShow app 5.6 sends them: 53 0A pause, 53 01 start/resume, 53 03 stop; state 10 = paused
  TEST_ASSERT_EQUAL_HEX8(0x0A, CTRL_PAUSE);
  TEST_ASSERT_EQUAL_HEX8(0x01, CTRL_START);
  TEST_ASSERT_EQUAL_HEX8(0x03, CTRL_STOP);
  TEST_ASSERT_EQUAL_STRING("paused", stateName(STATE_PAUSED));
  TEST_ASSERT_FALSE(isReadOnlyCommand(CMD_CONTROL));
}

void test_parse_status() {
  uint8_t f[kMaxFrame];
  size_t n = makeStatus(f);
  TEST_ASSERT_EQUAL_UINT(16, n);
  Status s;
  TEST_ASSERT_TRUE(parseStatus(f, n, s));
  TEST_ASSERT_TRUE(s.hasMetrics);
  TEST_ASSERT_EQUAL_UINT8(3, s.state);
  TEST_ASSERT_EQUAL_STRING("running", stateName(s.state));
  TEST_ASSERT_EQUAL_FLOAT(8.0f, s.speedKmh());
  TEST_ASSERT_EQUAL_INT8(2, s.incline);
  TEST_ASSERT_EQUAL_UINT16(300, s.seconds);
  TEST_ASSERT_EQUAL_UINT16(10, s.distanceRaw);
  TEST_ASSERT_EQUAL_UINT16(15, s.kcal);
  TEST_ASSERT_EQUAL_UINT16(200, s.steps);
  TEST_ASSERT_EQUAL_UINT8(120, s.heartRate);
}

void test_set_heart_rate() {
  uint8_t f[kMaxFrame];
  size_t n = makeStatus(f);
  TEST_ASSERT_TRUE(setStatusHeartRate(f, n, 141));
  TEST_ASSERT_TRUE(isValidFrame(f, n));
  Status s;
  TEST_ASSERT_TRUE(parseStatus(f, n, s));
  TEST_ASSERT_EQUAL_UINT8(141, s.heartRate);
  TEST_ASSERT_EQUAL_UINT16(200, s.steps);
  const uint8_t p[] = {0x51, 0x00};
  n = buildFrame(p, sizeof(p), f, sizeof(f));
  TEST_ASSERT_FALSE(setStatusHeartRate(f, n, 141));  // idle frame: no metrics
}

void test_set_incline() {
  uint8_t f[kMaxFrame];
  size_t n = makeStatus(f);
  TEST_ASSERT_TRUE(setStatusIncline(f, n, 6));
  TEST_ASSERT_TRUE(isValidFrame(f, n));
  Status s;
  TEST_ASSERT_TRUE(parseStatus(f, n, s));
  TEST_ASSERT_EQUAL_INT8(6, s.incline);
  TEST_ASSERT_EQUAL_FLOAT(8.0f, s.speedKmh());
  TEST_ASSERT_EQUAL_UINT8(120, s.heartRate);
  const uint8_t p[] = {0x51, 0x00};
  n = buildFrame(p, sizeof(p), f, sizeof(f));
  TEST_ASSERT_FALSE(setStatusIncline(f, n, 6));  // idle frame: no metrics
}

void test_set_target_incline() {
  const uint8_t p[] = {CMD_CONTROL, 0x02, 70, 9};
  uint8_t f[kMaxFrame];
  size_t n = buildFrame(p, sizeof(p), f, sizeof(f));
  TEST_ASSERT_TRUE(setTargetIncline(f, n, 4));
  TEST_ASSERT_TRUE(isValidFrame(f, n));
  TEST_ASSERT_EQUAL_UINT8(70, f[3]);
  TEST_ASSERT_EQUAL_UINT8(4, f[4]);
  f[4] = 9;  // wrong checksum: left alone
  TEST_ASSERT_FALSE(setTargetIncline(f, n, 4));
  const uint8_t stop[] = {CMD_CONTROL, 0x03}, start[] = {CMD_CONTROL, 0x01, 0, 0, 0, 0, 0, 0, 0, 0};
  TEST_ASSERT_FALSE(setTargetIncline(f, buildFrame(stop, sizeof(stop), f, sizeof(f)), 4));
  TEST_ASSERT_FALSE(setTargetIncline(f, buildFrame(start, sizeof(start), f, sizeof(f)), 4));
  TEST_ASSERT_FALSE(setTargetIncline(f, makeStatus(f), 4));
}

void test_parse_short_status() {
  const uint8_t p[] = {0x51, 0x00};
  uint8_t f[kMaxFrame];
  size_t n = buildFrame(p, sizeof(p), f, sizeof(f));
  Status s;
  TEST_ASSERT_TRUE(parseStatus(f, n, s));
  TEST_ASSERT_FALSE(s.hasMetrics);
  TEST_ASSERT_EQUAL_UINT8(0, s.state);
}

static int gFrames;
static size_t gLastLen;
static void onFrame(const uint8_t*, size_t len, void*) {
  gFrames++;
  gLastLen = len;
}

void test_assembler_split_and_noise() {
  uint8_t f[kMaxFrame];
  size_t n = makeStatus(f);
  uint8_t stream[64];
  size_t s = 0;
  stream[s++] = 0xFF;  // noise before the frame
  stream[s++] = 0x00;
  memcpy(stream + s, f, n);
  s += n;
  const uint8_t poll[] = {0x02, 0x51, 0x51, 0x03};
  memcpy(stream + s, poll, sizeof(poll));
  s += sizeof(poll);

  gFrames = 0;
  FrameAssembler a;
  a.feed(stream, 5, onFrame, nullptr);  // split in odd chunks
  a.feed(stream + 5, 7, onFrame, nullptr);
  a.feed(stream + 12, s - 12, onFrame, nullptr);
  TEST_ASSERT_EQUAL_INT(2, gFrames);
  TEST_ASSERT_EQUAL_UINT(4, gLastLen);
}

void test_hex_helpers() {
  uint8_t b[8];
  TEST_ASSERT_EQUAL_UINT(4, parseHex("02 51 51 03", b, sizeof(b)));
  TEST_ASSERT_EQUAL_HEX8(0x51, b[1]);
  TEST_ASSERT_EQUAL_UINT(2, parseHex("5000", b, sizeof(b)));
  TEST_ASSERT_EQUAL_UINT(0, parseHex("5", b, sizeof(b)));
  TEST_ASSERT_EQUAL_UINT(0, parseHex("zz", b, sizeof(b)));
  char s[16];
  const uint8_t d[] = {0x02, 0xAB};
  toHex(d, 2, s, sizeof(s));
  TEST_ASSERT_EQUAL_STRING("02 AB", s);
}

static int gWithValues, gWithout;
static void onStatus(const uint8_t* f, size_t n, void*) {
  Status s;
  if (parseStatus(f, n, s)) (s.hasMetrics ? gWithValues : gWithout)++;
}

// The counters pass through every value, also 0x03 (the end mark) right behind a byte that is the checksum so far.
// Every speed and incline, at the moments in a workout where that happens; whole frames, and cut into two parts.
void test_status_is_never_cut_short() {
  for (int part : {0, 1, 2})
    for (int v = 10; v <= 180; v++)
      for (int inc = 0; inc <= 15; inc++) {
        FrameAssembler a;
        gWithValues = gWithout = 0;
        int sent = 0;
        for (int t = 1; t < 1200; t += t < 760 ? 1 + v % 7 : 1) {
          const unsigned d = t * v / 36, k = t * v / 500, st = t * 2;
          const uint8_t p[] = {0x51, 3, (uint8_t)v, (uint8_t)inc, (uint8_t)t, (uint8_t)(t >> 8), (uint8_t)d, (uint8_t)(d >> 8),
                               (uint8_t)k, (uint8_t)(k >> 8), (uint8_t)st, (uint8_t)(st >> 8), 0, 0};
          uint8_t f[2 * kMaxFrame];
          size_t n = buildFrame(p, sizeof(p), f, kMaxFrame);
          sent++;
          if (part == 0) {
            a.feed(f, n, onStatus, nullptr);
          } else if (part == 1) {  // two frames in one notification
            n += buildFrame(p, sizeof(p), f + n, kMaxFrame);
            sent++;
            a.feed(f, n, onStatus, nullptr);
          } else {  // the rest of the frame later, after something that is not a frame
            const uint8_t noise[] = {0x00, 0xFF};
            a.feed(noise, 2, onStatus, nullptr);
            a.feed(f, n - 1, onStatus, nullptr);
            a.feed(f + n - 1, 1, onStatus, nullptr);
          }
        }
        TEST_ASSERT_EQUAL_INT(0, gWithout);
        TEST_ASSERT_EQUAL_INT(sent, gWithValues);
      }
}

void test_short_status_frames() {  // stopped, countdown, and a "running" that carries no values
  FrameAssembler a;
  for (uint8_t state : {0, 1, 2, 3, 4, 5, 6, 10}) {
    const uint8_t p[] = {0x51, state};
    uint8_t f[kMaxFrame + 2];
    const size_t n = buildFrame(p, 2, f, kMaxFrame);
    gWithValues = gWithout = 0;
    a.feed(f, n, onStatus, nullptr);
    TEST_ASSERT_EQUAL_INT(1, gWithout);
  }
  const uint8_t padded[] = {0x02, 0x51, 0x00, 0x51, 0x03, 0x00, 0x00};
  gWithout = 0;
  a.feed(padded, sizeof(padded), onStatus, nullptr);
  TEST_ASSERT_EQUAL_INT(1, gWithout);
}

// ---- "SW" modules ----
// Frames of a SW5101CAI-2082, measured by GitHub user ilsalgo: countdown, then 1.0 to 8.0 km/h in 56 s.
static const struct { uint32_t ms; const char* hex; } kSwLog[] = {
    {0, "02 51 02 01 52 03"},
    {1000, "02 51 03 0a 00 00 00 00 00 00 00 00 00 00 01 59 03"},
    {2000, "02 51 03 0a 00 00 01 00 00 00 00 00 00 00 01 58 03"},
    {3000, "02 51 03 0a 00 00 02 00 00 00 00 00 00 00 01 5b 03"},
    {4300, "02 51 03 0c 00 00 03 00 00 00 00 00 00 00 01 5c 03"},
    {6000, "02 51 03 14 00 00 05 00 00 00 01 00 00 00 01 43 03"},
    {8000, "02 51 03 29 00 00 07 00 00 00 01 00 00 00 01 7c 03"},
    {11000, "02 51 03 32 00 00 0a 00 00 00 01 00 00 00 01 6a 03"},
    {13000, "02 51 03 32 00 00 0c 00 00 00 02 00 00 00 01 6f 03"},
    {17000, "02 51 03 32 00 00 10 00 00 00 02 00 00 00 01 73 03"},
    {21000, "02 51 03 32 00 00 14 00 00 00 02 00 00 00 01 77 03"},
    {26000, "02 51 03 32 00 00 19 00 00 00 03 00 00 00 01 7b 03"},
    {30000, "02 51 03 32 00 00 1d 00 00 00 03 00 00 00 01 7f 03"},
    {34000, "02 51 03 32 00 00 21 00 00 00 03 00 00 00 01 43 03"},
    {38000, "02 51 03 32 00 00 25 00 00 00 03 00 00 00 01 47 03"},
    {41000, "02 51 03 50 00 00 28 00 00 00 04 00 00 00 01 2f 03"},
    {45000, "02 51 03 50 00 00 2c 00 00 00 05 00 00 00 01 2a 03"},
    {49000, "02 51 03 50 00 00 30 00 00 00 05 00 00 00 01 36 03"},
    {53000, "02 51 03 50 00 00 34 00 00 00 06 00 00 00 01 31 03"},
    {57000, "02 51 03 50 00 00 38 00 00 00 07 00 00 00 01 3c 03"},
};

static Status swStatus(SwModule& m, const uint8_t* f, size_t n, uint32_t ms) {
  Status s;
  TEST_ASSERT_TRUE(parseStatus(f, n, s));
  m.apply(f, n, ms, s);
  return s;
}

void test_sw_values() {
  SwModule m;
  Status s;
  for (auto& l : kSwLog) {
    uint8_t f[kMaxFrame];
    const size_t n = parseHex(l.hex, f, sizeof(f));
    s = swStatus(m, f, n, l.ms);
  }
  TEST_ASSERT_EQUAL_UINT8(3, s.state);
  TEST_ASSERT_EQUAL_FLOAT(8, s.speedKmh());
  TEST_ASSERT_EQUAL_UINT16(56, s.seconds);
  TEST_ASSERT_EQUAL_UINT16(7, s.kcal);
  TEST_ASSERT_EQUAL_UINT16(0, s.steps);
  TEST_ASSERT_UINT16_WITHIN(12, 85, s.distanceRaw);
}

static Status swRun(SwModule& m, uint8_t speed10, unsigned seconds, uint32_t ms) {
  const uint8_t p[] = {0x51, 3, speed10, 0, (uint8_t)(seconds / 60), (uint8_t)(seconds % 60), 0, 0, 0, 9, 0, 0, 0, 1};
  uint8_t f[kMaxFrame];
  const size_t n = buildFrame(p, sizeof(p), f, sizeof(f));
  return swStatus(m, f, n, ms);
}

void test_sw_time_and_distance() {
  SwModule m;
  Status s;
  unsigned t = 1;
  for (; t <= 1800; t++) s = swRun(m, 60, t, t * 1000);  // half an hour at 6 km/h
  TEST_ASSERT_EQUAL_UINT16(1800, s.seconds);
  TEST_ASSERT_UINT16_WITHIN(5, 3000, s.distanceRaw);
  m.connected();  // Bluetooth was away for 30 s, the belt went on
  s = swRun(m, 60, 1830, 1830 * 1000);
  TEST_ASSERT_UINT16_WITHIN(5, 3050, s.distanceRaw);
  s = swRun(m, 60, 1, 3600 * 1000);  // another workout
  TEST_ASSERT_EQUAL_UINT16(0, s.distanceRaw);
}

void test_sw_registration() {
  SwModule m;
  uint8_t p[8], f[kMaxFrame];
  std::string sent, last;
  auto run = [&](uint32_t from, uint32_t to, uint8_t state) {
    int polls = 0;
    sent = "";
    for (uint32_t t = from; t < to; t += 10) {
      const size_t n = m.next(t, state, p);
      if (!n) continue;
      if (n == 1) {
        TEST_ASSERT_EQUAL_HEX8(CMD_STATUS, p[0]);
        polls++;
        continue;
      }
      char h[60];
      toHex(f, buildFrame(p, n, f, sizeof(f)), h, sizeof(h));
      if (last != h || sent.empty()) sent += std::string(h) + "|";
      last = h;
    }
    return polls;
  };
  TEST_ASSERT_FALSE(m.registered());
  TEST_ASSERT_GREATER_THAN(10, run(1000, 15000, 0));
  TEST_ASSERT_EQUAL_STRING("02 50 05 55 03|02 52 01 AA 13 00 00 EA 03|", sent.c_str());
  TEST_ASSERT_TRUE(m.registered());
  TEST_ASSERT_INT_WITHIN(1, 10, run(15000, 25000, 0));  // ready: only the status, once a second
  TEST_ASSERT_EQUAL_STRING("", sent.c_str());
  run(25000, 26000, 2);  // countdown
  TEST_ASSERT_EQUAL_STRING("02 52 02 00 50 03|02 53 00 AA 13 5A 19 4B AF 4D 03|", sent.c_str());
  TEST_ASSERT_INT_WITHIN(2, 20, run(26000, 36000, 3));
  TEST_ASSERT_EQUAL_STRING("", sent.c_str());
  run(36000, 50000, 0);  // stopped: again, for the next workout
  TEST_ASSERT_TRUE(m.registered());
  TEST_ASSERT_EQUAL_STRING("02 50 05 55 03|02 52 01 AA 13 00 00 EA 03|", sent.c_str());
}

void test_sw_names() {
  for (const char* n : {"SW5101CAI-2082", "SW6741CAI-0714", "sw5101cai-2082"}) TEST_ASSERT_TRUE(isSwName(n, true));
  TEST_ASSERT_TRUE(isSwName("SW-ABCDEFGHIJK", false));
  for (const char* n : {"SW-ABCDEFGHIJK", "SWITCHBOARD-01", "SW5101CAI-208", "FS-12345678901", ""})
    TEST_ASSERT_FALSE(isSwName(n, true));
  TEST_ASSERT_FALSE(isSwName(nullptr, false));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_status_poll_frame);
  RUN_TEST(test_start_frame);
  RUN_TEST(test_speed_8kmh_incline_2);
  RUN_TEST(test_rejects_bad_frames);
  RUN_TEST(test_read_only_commands);
  RUN_TEST(test_parse_status);
  RUN_TEST(test_set_heart_rate);
  RUN_TEST(test_set_incline);
  RUN_TEST(test_set_target_incline);
  RUN_TEST(test_parse_short_status);
  RUN_TEST(test_assembler_split_and_noise);
  RUN_TEST(test_status_is_never_cut_short);
  RUN_TEST(test_short_status_frames);
  RUN_TEST(test_hex_helpers);
  RUN_TEST(test_pause_codes);
  RUN_TEST(test_sw_values);
  RUN_TEST(test_sw_time_and_distance);
  RUN_TEST(test_sw_registration);
  RUN_TEST(test_sw_names);
  return UNITY_END();
}
