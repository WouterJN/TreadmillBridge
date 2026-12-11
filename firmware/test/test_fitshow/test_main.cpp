// Run on the laptop: pio test -e native
#include <string.h>
#include <unity.h>

#include "fitshow.h"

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

void test_start_frame_matches_qdomyos() {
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

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_status_poll_frame);
  RUN_TEST(test_start_frame_matches_qdomyos);
  RUN_TEST(test_speed_8kmh_incline_2);
  RUN_TEST(test_rejects_bad_frames);
  RUN_TEST(test_read_only_commands);
  RUN_TEST(test_parse_status);
  RUN_TEST(test_set_heart_rate);
  RUN_TEST(test_parse_short_status);
  RUN_TEST(test_assembler_split_and_noise);
  RUN_TEST(test_hex_helpers);
  RUN_TEST(test_pause_codes);
  return UNITY_END();
}
