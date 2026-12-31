// Run on the laptop: pio test -e native
#include <stdio.h>
#include <string.h>

#include <initializer_list>
#include <string>
#include <unity.h>

#include "brands.h"

using namespace brands;

void setUp() {}
void tearDown() {}

// ---------- PitPat ----------

void test_pitpat_request() {
  uint8_t b[9];
  const uint8_t plain[] = {0x6A, 0x05, 0xFD, 0xF8, 0x43};
  TEST_ASSERT_EQUAL(5, pitpat::statusRequest(false, 0, b));
  TEST_ASSERT_EQUAL_MEMORY(plain, b, 5);
  const uint8_t framed[] = {0x4D, 0x00, 0x07, 0x05, 0x6A, 0x05, 0xFD, 0xF8, 0x43};
  TEST_ASSERT_EQUAL(9, pitpat::statusRequest(true, 7, b));
  TEST_ASSERT_EQUAL_MEMORY(framed, b, 9);
}

static void withXor(uint8_t* p) {
  size_t len = p[1];
  uint8_t x = p[1];
  for (size_t i = 2; i < len - 2; i++) x ^= p[i];
  p[len - 2] = x;
  p[len - 1] = 0x43;
}

void test_pitpat_parse() {
  // A frame published in the MIT reference (belt idle): checksum must pass.
  const uint8_t idle[] = {0x68, 0x34, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                          0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2A, 0x1B,
                          0x00, 0x17, 0x70, 0x00, 0x05, 0x00, 0x74, 0x6C, 0x4B, 0x61, 0x31, 0x39, 0x31,
                          0x66, 0x55, 0x70, 0x54, 0x73, 0x73, 0x36, 0x30, 0x33, 0x0E, 0x00, 0x40, 0x43};
  Reading r;
  TEST_ASSERT_TRUE(pitpat::parse(idle, sizeof(idle), r));
  TEST_ASSERT_EQUAL(0, r.state);
  TEST_ASSERT_EQUAL(0, r.speed100);

  // Running at 4.25 km/h, 1234 m, 3 %, hr 120, 2000 steps, 85 kcal, 900 s (firmware 27 -> ms), after a 4-byte header.
  uint8_t n[4 + 52] = {0x4D, 0x00, 0x01, 52};
  uint8_t* p = n + 4;
  p[0] = 0x68;
  p[1] = 52;
  p[3] = 4250 >> 8;
  p[4] = 4250 & 0xFF;
  p[9] = 1234 >> 8;
  p[10] = 1234 & 0xFF;
  p[11] = 3;
  p[13] = 120;
  p[16] = 2000 >> 8;
  p[17] = 2000 & 0xFF;
  p[19] = 85;
  uint32_t ms = 900000;
  p[20] = ms >> 24;
  p[21] = ms >> 16;
  p[22] = ms >> 8;
  p[23] = ms;
  p[25] = 27;
  p[26] = 0x08;  // running
  withXor(p);
  TEST_ASSERT_TRUE(pitpat::parse(n, sizeof(n), r));
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(425, r.speed100);
  TEST_ASSERT_EQUAL(1234, r.distM);
  TEST_ASSERT_EQUAL(3, r.incline);
  TEST_ASSERT_EQUAL(120, r.hr);
  TEST_ASSERT_EQUAL(2000, r.steps);
  TEST_ASSERT_EQUAL(85, r.kcal);
  TEST_ASSERT_EQUAL(900, r.seconds);

  p[25] = 12;  // older firmware: seconds
  p[26] = 0x10;  // paused
  withXor(p);
  TEST_ASSERT_TRUE(pitpat::parse(n, sizeof(n), r));
  TEST_ASSERT_EQUAL(900000, r.seconds);
  TEST_ASSERT_EQUAL(10, r.state);

  p[30] ^= 1;  // broken checksum
  TEST_ASSERT_FALSE(pitpat::parse(n, sizeof(n), r));
  TEST_ASSERT_FALSE(pitpat::parse(n, 20, r));
}

// The reply of a DeerRun BA16-B ("PitPat-T01") to the status request, as captured: 65 bytes, starting with 67.
void test_pitpat_parse_long() {
  uint8_t d[65] = {0x67, 0x41};
  d[25] = 0x25;  // firmware 37
  d[26] = 0x01;  // stopped, Wi-Fi connected
  d[27] = 0x17;  // at most 6.0 km/h
  d[28] = 0x70;
  d[30] = 0x05;
  d[31] = 0x0A;
  d[47] = 0x05;
  d[63] = 0x08;
  d[64] = 0x43;
  Reading r;
  TEST_ASSERT_TRUE(pitpat::parse(d, sizeof(d), r));
  TEST_ASSERT_EQUAL(0, r.state);
  TEST_ASSERT_EQUAL(0, r.speed100);
  TEST_ASSERT_EQUAL(600, r.maxSpeed100);
  TEST_ASSERT_EQUAL(0, r.maxIncline);
  TEST_ASSERT_FALSE(pitpat::parse(d, 64, r));  // cut off
}

// The same treadmill with a moving belt, as captured: 1.5 km/h, 132 m, 10 kcal, 312 s. Its steps are in bytes 43-44.
void test_pitpat_long_steps() {
  const uint8_t seen[45] = {0x67, 0x41, 0x00, 0x05, 0xDC, 0x05, 0xDC, 0x00, 0x00, 0x00, 0x84, 0x00, 0x00, 0x00, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x04, 0xC2, 0xC0, 0x29, 0x25, 0x09, 0x17, 0x70, 0x00,
                            0x05, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x03, 0x1D, 0x01, 0x86};
  uint8_t d[65] = {};
  memcpy(d, seen, sizeof(seen));
  withXor(d);
  Reading r;
  TEST_ASSERT_TRUE(pitpat::parse(d, sizeof(d), r));
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(150, r.speed100);
  TEST_ASSERT_EQUAL(132, r.distM);
  TEST_ASSERT_EQUAL(10, r.kcal);
  TEST_ASSERT_EQUAL(312, r.seconds);
  TEST_ASSERT_EQUAL(390, r.steps);
  d[17] = 7;  // a model that has them in the usual place
  withXor(d);
  TEST_ASSERT_TRUE(pitpat::parse(d, sizeof(d), r));
  TEST_ASSERT_EQUAL(7, r.steps);
}

// What a PitPat treadmill with firmware 37 sends by itself every second: 53 bytes, starting with 66, with its serial number.
static void shortStatus(uint8_t* d, uint16_t mmS, uint32_t m, uint32_t ms) {
  memset(d, 0, 53);
  d[0] = 0x66;
  d[1] = 53;
  d[3] = d[5] = (uint8_t)(mmS >> 8);
  d[4] = d[6] = (uint8_t)mmS;
  for (int i = 0; i < 4; i++) d[7 + i] = (uint8_t)(m >> (24 - 8 * i)), d[20 + i] = (uint8_t)(ms >> (24 - 8 * i));
  d[19] = 12;    // kcal
  d[25] = 37;    // firmware
  d[26] = 0x08;  // running
  d[27] = 0x17;  // at most 6.0 km/h
  d[28] = 0x70;
  memcpy(d + 32, "EXAMPLE123456789", 16);
  for (int i = 1; i < 51; i++) d[51] ^= d[i];
  d[52] = 0x43;
}

void test_pitpat_parse_short() {
  uint8_t d[53], start = 0;
  shortStatus(d, 1500, 171, 413000);
  Reading r;
  TEST_ASSERT_TRUE(pitpat::parse(d, sizeof(d), r, &start));
  TEST_ASSERT_EQUAL_HEX8(pitpat::kStartShort, start);
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(150, r.speed100);
  TEST_ASSERT_EQUAL(171, r.distM);
  TEST_ASSERT_EQUAL(413, r.seconds);
  TEST_ASSERT_EQUAL(12, r.kcal);
  TEST_ASSERT_EQUAL(0, r.steps);  // bytes 43-44 are part of the serial number here
  TEST_ASSERT_EQUAL(600, r.maxSpeed100);
  d[8] ^= 1;  // broken checksum
  TEST_ASSERT_FALSE(pitpat::parse(d, sizeof(d), r));
}

// The serial number does not end up in a log or a report that is posted in public; the rest stays readable.
void test_pitpat_hide_serial() {
  uint8_t d[57], was[53];
  shortStatus(was, 1500, 171, 413000);
  memcpy(d + 4, was, 53);  // also behind the 4-byte header
  d[0] = 0x4D, d[1] = 0x04, d[2] = 1, d[3] = 53;
  pitpat::hideSerial(d, sizeof(d));
  TEST_ASSERT_EQUAL_MEMORY(was, d + 4, 32);
  for (int i = 32; i < 48; i++) TEST_ASSERT_EQUAL_HEX8('*', d[4 + i]);
  TEST_ASSERT_EQUAL_MEMORY(was + 48, d + 4 + 48, 5);
  uint8_t other[60];  // not a PitPat status: left alone
  memset(other, 'A', sizeof(other));
  pitpat::hideSerial(other, sizeof(other));
  for (uint8_t b : other) TEST_ASSERT_EQUAL_HEX8('A', b);
  pitpat::hideSerial(other, 0);
}

// ---------- Sperax ----------

void test_sperax_frame() {
  uint8_t b[32];
  // Speed frames as other projects send them (known-good bytes from real pads).
  const uint8_t d1[] = {0x01, 0x02, 0x00};
  const uint8_t f1[] = {0xF5, 0x0A, 0x00, 0x15, 0x01, 0x02, 0x00, 0xBE, 0x98, 0xFA};
  TEST_ASSERT_EQUAL(sizeof(f1), sperax::frame(0x15, d1, 3, b, sizeof(b)));
  TEST_ASSERT_EQUAL_MEMORY(f1, b, sizeof(f1));
  // CRC high byte F0 is stuffed as F0 00; the length counts the wire bytes.
  const uint8_t d2[] = {0x02, 0x01, 0x00};
  const uint8_t f2[] = {0xF5, 0x0B, 0x00, 0x15, 0x02, 0x01, 0x00, 0x56, 0xF0, 0x00, 0xFA};
  TEST_ASSERT_EQUAL(sizeof(f2), sperax::frame(0x15, d2, 3, b, sizeof(b)));
  TEST_ASSERT_EQUAL_MEMORY(f2, b, sizeof(f2));
  const uint8_t d3[] = {0x01, 0x06, 0x00};
  const uint8_t f3[] = {0xF5, 0x0B, 0x00, 0x15, 0x01, 0x06, 0x00, 0x3B, 0xF0, 0x04, 0xFA};
  TEST_ASSERT_EQUAL(sizeof(f3), sperax::frame(0x15, d3, 3, b, sizeof(b)));
  TEST_ASSERT_EQUAL_MEMORY(f3, b, sizeof(f3));

  // Round trip through the assembler, split over two notifications.
  uint8_t cmd = 0;
  size_t got = 0;
  uint8_t data[16];
  sperax::Assembler a;
  auto cb = [&](uint8_t c, const uint8_t* d, size_t n) {
    cmd = c;
    got = n;
    memcpy(data, d, n);
  };
  a.feed(f2, 4, cb);
  TEST_ASSERT_EQUAL(0, got);
  a.feed(f2 + 4, sizeof(f2) - 4, cb);
  TEST_ASSERT_EQUAL(0x15, cmd);
  TEST_ASSERT_EQUAL(3, got);
  TEST_ASSERT_EQUAL_MEMORY(d2, data, 3);

  // A corrupted frame is dropped.
  uint8_t bad[sizeof(f1)];
  memcpy(bad, f1, sizeof(f1));
  bad[5] = 0x03;
  got = 0;
  a.feed(bad, sizeof(bad), cb);
  TEST_ASSERT_EQUAL(0, got);
}

void test_sperax_telemetry() {
  // 0x19 telemetry: running, 600 s, 520 m, 31 kcal, 812 steps, 3.2 km/h, sent through frame() + assembler.
  uint8_t t[14] = {0};
  t[2] = 0x10;
  t[5] = 600 >> 8;
  t[6] = 600 & 0xFF;
  t[8] = 52;
  t[10] = 31;
  t[11] = 812 >> 8;
  t[12] = 812 & 0xFF;
  t[13] = 32;
  uint8_t w[48];
  size_t wn = sperax::frame(0x19, t, sizeof(t), w, sizeof(w));
  TEST_ASSERT_TRUE(wn > 0);
  Reading r;
  bool ok = false;
  sperax::Assembler a;
  a.feed(w, wn, [&](uint8_t c, const uint8_t* d, size_t n) { ok = sperax::parseTelemetry(c, d, n, r); });
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(600, r.seconds);
  TEST_ASSERT_EQUAL(520, r.distM);
  TEST_ASSERT_EQUAL(31, r.kcal);
  TEST_ASSERT_EQUAL(812, r.steps);
  TEST_ASSERT_EQUAL(320, r.speed100);
  t[2] = 0x12;
  TEST_ASSERT_TRUE(sperax::parseTelemetry(0x19, t, sizeof(t), r));
  TEST_ASSERT_EQUAL(2, r.state);
  TEST_ASSERT_FALSE(sperax::parseTelemetry(0x15, t, sizeof(t), r));
}

void test_names() {
  TEST_ASSERT_TRUE(pitpat::isName("PitPat-T01"));
  TEST_ASSERT_TRUE(pitpat::isName("DeerRun Q1"));
  TEST_ASSERT_FALSE(pitpat::isName("TR200i"));
  TEST_ASSERT_TRUE(sperax::isName("SPERAX_RM01"));
  TEST_ASSERT_TRUE(sperax::isName("Sperax_RM-02"));
  TEST_ASSERT_FALSE(sperax::isName("SPERAX_F1"));  // FTMS model
  TEST_ASSERT_TRUE(domyos::isName("Domyos-TC-1234"));
  TEST_ASSERT_FALSE(domyos::isName("Domyos-Bike-99"));
  TEST_ASSERT_NULL(unsupportedBrand("KS-NACH-MXG-1"));  // supported now
  TEST_ASSERT_NULL(unsupportedBrand("ECH-STRIDE-123"));  // supported now
  TEST_ASSERT_NULL(unsupportedBrand("TR200i"));
  TEST_ASSERT_NULL(unsupportedBrand(nullptr));
}

void test_domyos() {
  uint8_t s[26] = {0xF0, 0xBC};
  s[2] = 1030 >> 8;  // 3.0 %
  s[3] = 1030 & 0xFF;
  s[7] = 85;  // 8.5 km/h
  s[11] = 120;
  s[13] = 25;  // 2.5 km
  s[18] = 140;
  Reading r;
  TEST_ASSERT_TRUE(domyos::parse(s, 26, r));
  TEST_ASSERT_EQUAL(850, r.speed100);
  TEST_ASSERT_EQUAL(3, r.incline);
  TEST_ASSERT_EQUAL(120, r.kcal);
  TEST_ASSERT_EQUAL(2500, r.distM);
  TEST_ASSERT_EQUAL(140, r.hr);
  TEST_ASSERT_EQUAL(3, r.state);
  domyos::Joiner j;
  TEST_ASSERT_FALSE(j.feed(s, 20, r));
  r = Reading();
  TEST_ASSERT_TRUE(j.feed(s + 20, 6, r));
  TEST_ASSERT_EQUAL(850, r.speed100);
  TEST_ASSERT_FALSE(j.feed(s, 10, r));
  TEST_ASSERT_EQUAL(0x9C, (uint8_t)(domyos::kPoll[0] + domyos::kPoll[1]));
}

void test_commands() {
  uint8_t b[32];
  // PitPat start at 1.10 km/h, the example in the MIT reference: 6A 17 00 00 00 00 04 4C 01 00 50 00 04 <id> <xor> 43
  TEST_ASSERT_EQUAL(23, pitpat::command(pitpat::CMD_RUN, 110, 0, true, false, 0, b));
  const uint8_t head[] = {0x6A, 0x17, 0, 0, 0, 0, 0x04, 0x4C, 0x01, 0x00, 0x50, 0x00, 0x04};
  TEST_ASSERT_EQUAL_MEMORY(head, b, sizeof(head));
  uint8_t x = 0;
  for (int i = 1; i <= 20; i++) x ^= b[i];
  TEST_ASSERT_EQUAL_HEX8(x, b[21]);
  TEST_ASSERT_EQUAL_HEX8(0x43, b[22]);
  TEST_ASSERT_EQUAL(27, pitpat::command(pitpat::CMD_STOP, 0, 0, false, true, 9, b));
  const uint8_t wrap[] = {0x4D, 0x00, 0x09, 0x17, 0x6A, 0x17};
  TEST_ASSERT_EQUAL_MEMORY(wrap, b, sizeof(wrap));
  TEST_ASSERT_EQUAL(0, b[4 + 12]);
  TEST_ASSERT_EQUAL(5, pitpat::command(pitpat::CMD_RUN, 300, 2, false, false, 0, b) ? b[8] : 0);  // ramp 5 s

  // Sperax: 0.2 km/h = 15 01 02 00, the known-good frame; 0 = stop 15 00 00 00.
  const uint8_t f02[] = {0xF5, 0x0A, 0x00, 0x15, 0x01, 0x02, 0x00, 0xBE, 0x98, 0xFA};
  TEST_ASSERT_EQUAL(sizeof(f02), sperax::speedFrame(20, b, sizeof(b)));
  TEST_ASSERT_EQUAL_MEMORY(f02, b, sizeof(f02));
  size_t n = sperax::speedFrame(0, b, sizeof(b));
  uint8_t cmd;
  uint8_t d[8];
  size_t dn;
  TEST_ASSERT_TRUE(sperax::Assembler::decode(b, n, cmd, d, sizeof(d), dn));
  TEST_ASSERT_EQUAL(0x15, cmd);
  TEST_ASSERT_EQUAL(3, dn);
  TEST_ASSERT_EQUAL(0, d[0] | d[1] | d[2]);

  // Domyos: the start ends with the speed; the messages known from the console match byte for byte.
  uint8_t si[23];
  domyos::speedIncline(50, 0, si);  // 0.5 km/h, 0 %: the "go" message without its start flag
  TEST_ASSERT_EQUAL_HEX8(0x05, si[5]);
  uint8_t s = 0;
  for (int i = 0; i < 22; i++) s += si[i];
  TEST_ASSERT_EQUAL_HEX8(s, si[22]);
  Write w[24];
  n = domyos::startSequence(250, 2, w, 24);
  TEST_ASSERT_EQUAL(17, n);  // 7 wake-up, speed (2), display (2), go (2), program (2), speed (2)
  const uint8_t wake0[] = {0xF0, 0xC8, 0x01, 0xB9};
  TEST_ASSERT_EQUAL(4, w[0].len);
  TEST_ASSERT_EQUAL_MEMORY(wake0, w[0].data, 4);
  const uint8_t displayTail[] = {0x00, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xB6};
  TEST_ASSERT_EQUAL(7, w[10].len);
  TEST_ASSERT_EQUAL_MEMORY(displayTail, w[10].data, 7);
  const uint8_t goTail[] = {0xFF, 0xFF, 0x94};
  TEST_ASSERT_EQUAL_MEMORY(goTail, w[12].data, 3);
  TEST_ASSERT_EQUAL_HEX8(0xBD, w[14].data[6]);
  TEST_ASSERT_EQUAL_HEX8(25, w[15].data[5]);  // speed 2.5 km/h at the end
}

void test_spirit() {
  spirit::Model m;
  TEST_ASSERT_TRUE(spirit::isName("XT385-1234", m));
  TEST_ASSERT_EQUAL(spirit::XT385, m);
  TEST_ASSERT_TRUE(spirit::isName("XT900", m));
  TEST_ASSERT_EQUAL(spirit::XT_OTHER, m);
  TEST_ASSERT_FALSE(spirit::isName("TR200i", m));
  uint8_t s[18] = {0x5B, 0x10};
  s[4] = 90;    // 90 s
  s[8] = 125;   // 12.5 kcal
  s[10] = 64;   // 6.4 km/h
  s[11] = 25;   // 2.5 %
  Reading r;
  TEST_ASSERT_TRUE(spirit::parse(s, 18, r));
  TEST_ASSERT_EQUAL(90, r.seconds);
  TEST_ASSERT_EQUAL(12, r.kcal);
  TEST_ASSERT_EQUAL(640, r.speed100);
  TEST_ASSERT_EQUAL(2, r.incline);
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_FALSE(spirit::parse(s, 17, r));
  Write w[30];
  // No connect sequence may contain a start command (5B 02 03 03/04 5D).
  for (spirit::Model mm : {spirit::XT385, spirit::XT485, spirit::XT_OTHER}) {
    size_t n = spirit::connectSequence(mm, w, 30);
    TEST_ASSERT_TRUE(n >= 15);
    for (size_t i = 0; i < n; i++) {
      TEST_ASSERT_EQUAL_HEX8(0x5B, w[i].data[0]);
      TEST_ASSERT_EQUAL_HEX8(0x5D, w[i].data[w[i].len - 1]);
      TEST_ASSERT_EQUAL(w[i].data[1] + 3, w[i].len);
      TEST_ASSERT_FALSE(w[i].len == 5 && w[i].data[2] == 0x03 && (w[i].data[3] == 0x03 || w[i].data[3] == 0x04));
    }
  }
  TEST_ASSERT_EQUAL(23, spirit::connectSequence(spirit::XT385, w, 30));
  TEST_ASSERT_EQUAL(15, spirit::connectSequence(spirit::XT485, w, 30));
  TEST_ASSERT_EQUAL(16, spirit::connectSequence(spirit::XT_OTHER, w, 30));
  TEST_ASSERT_EQUAL(2, spirit::start(spirit::XT385, w, 30));
  TEST_ASSERT_EQUAL_HEX8(0x04, w[0].data[3]);
  TEST_ASSERT_EQUAL(0, spirit::start(spirit::XT_OTHER, w, 30));
  TEST_ASSERT_EQUAL(4, spirit::stop(spirit::XT485, w, 30));
  TEST_ASSERT_EQUAL(2, spirit::speedStep(spirit::XT385, true, w, 30));
  TEST_ASSERT_EQUAL(1, spirit::speedStep(spirit::XT_OTHER, false, w, 30));
  TEST_ASSERT_EQUAL_HEX8(0x32, w[0].data[3]);
  TEST_ASSERT_EQUAL(0, spirit::inclineStep(spirit::XT485, true, w, 30));
}

void test_nautilus() {
  TEST_ASSERT_TRUE(nautilus::isName("Schwinn 570T"));
  TEST_ASSERT_TRUE(nautilus::isName("BOWFLEX T22"));
  uint8_t a[12] = {0};
  a[3] = 0xF4;  // 500 = 5.00 mph = 8.05 km/h
  a[4] = 0x01;
  a[6] = 4;
  Reading r;
  TEST_ASSERT_TRUE(nautilus::parse(a, 12, r));
  TEST_ASSERT_EQUAL(805, r.speed100);
  TEST_ASSERT_EQUAL(4, r.incline);
  TEST_ASSERT_FALSE(nautilus::parse(a, 13, r));
}

// ---------- Echelon ----------

static void hexTo(const char* h, uint8_t* o) {
  for (size_t i = 0; h[2 * i]; i++) {
    unsigned v;
    sscanf(h + 2 * i, "%2x", &v);
    o[i] = (uint8_t)v;
  }
}

void test_echelon_unlock() {
  // challenge -> answer pairs (published test vectors of the algorithm)
  const char* v[][2] = {{"f0e0354412468122", "f0e0000063000033"}, {"f0e09c01240d11aa", "f0e00000040000d4"},
                        {"f0e09800013140da", "f0e00000180000e8"}, {"f0e088293570678d", "f0e00000100000e0"},
                        {"f0e0142910648304", "f0e0000066000036"}, {"f0e0270093865060", "f0e00000220000f2"},
                        {"f0e0671654870129", "f0e00000000000d0"}, {"f0e07445488583d9", "f0e0000038000008"}};
  for (auto& p : v) {
    uint8_t c[8], want[8], got[8];
    hexTo(p[0], c);
    hexTo(p[1], want);
    TEST_ASSERT_TRUE_MESSAGE(echelon::unlockAnswer(c, 8, got), p[0]);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(want, got, 8, p[0]);
  }
  uint8_t c[8], got[8];
  hexTo("f0e0fd3e6548d58d", c);  // no decimal digits: no answer
  TEST_ASSERT_FALSE(echelon::unlockAnswer(c, 8, got));
  hexTo("f0e03544124600aa", c);  // divisor 0
  TEST_ASSERT_FALSE(echelon::unlockAnswer(c, 8, got));
  hexTo("f1e0354412468122", c);
  TEST_ASSERT_FALSE(echelon::unlockAnswer(c, 8, got));
}

void test_echelon() {
  bool s4;
  TEST_ASSERT_TRUE(echelon::isName("ECH-STRIDE-1234", s4));
  TEST_ASSERT_FALSE(s4);
  TEST_ASSERT_TRUE(echelon::isName("STRIDE4-ABC", s4));
  TEST_ASSERT_TRUE(s4);
  TEST_ASSERT_FALSE(echelon::isName("TR200i", s4));
  uint8_t b[8];
  const uint8_t sp[] = {0xF0, 0xB2, 0x02, 0x1F, 0x40, 0x03};  // 8.00 km/h = 8000
  TEST_ASSERT_EQUAL(6, echelon::speed(800, b));
  TEST_ASSERT_EQUAL_MEMORY(sp, b, 6);
  const uint8_t in[] = {0xF0, 0xB1, 0x01, 0x05, 0xA7};
  echelon::incline(5, b);
  TEST_ASSERT_EQUAL_MEMORY(in, b, 5);
  const uint8_t po[] = {0xF0, 0xA0, 0x01, 0x07, 0x98};
  echelon::poll(7, b);
  TEST_ASSERT_EQUAL_MEMORY(po, b, 5);
  Write w[12];
  TEST_ASSERT_EQUAL(7, echelon::connectSequence(false, w, 12));
  TEST_ASSERT_EQUAL(9, echelon::connectSequence(true, w, 12));
  TEST_ASSERT_EQUAL(3, echelon::start(false, w, 12));
  const uint8_t go[] = {0xF0, 0xB0, 0x01, 0x01, 0xA2};
  TEST_ASSERT_EQUAL_MEMORY(go, w[0].data, 5);
  // notifications: speed (echoed), incline (echoed), heart rate
  Reading r;
  uint8_t rep[24];
  size_t rn;
  const uint8_t d3[] = {0xF0, 0xD3, 0x02, 0x1A, 0x0A, 0xD7};  // 6.666 km/h
  TEST_ASSERT_TRUE(echelon::handle(d3, sizeof(d3), false, r, rep, rn));
  TEST_ASSERT_EQUAL(667, r.speed100);
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(sizeof(d3), rn);
  TEST_ASSERT_EQUAL_MEMORY(d3, rep, rn);
  const uint8_t d2[] = {0xF0, 0xD2, 0x01, 0x04, 0xC7};
  TEST_ASSERT_TRUE(echelon::handle(d2, sizeof(d2), false, r, rep, rn));
  TEST_ASSERT_EQUAL(4, r.incline);
  uint8_t d1[13] = {0xF0, 0xD1, 0x09};
  d1[11] = 131;
  TEST_ASSERT_TRUE(echelon::handle(d1, sizeof(d1), false, r, rep, rn));
  TEST_ASSERT_EQUAL(131, r.hr);
  TEST_ASSERT_EQUAL(0, rn);
  uint8_t ch[8];
  hexTo("f0e0354412468122", ch);
  TEST_ASSERT_FALSE(echelon::handle(ch, 8, false, r, rep, rn));
  TEST_ASSERT_EQUAL(8, rn);
  TEST_ASSERT_EQUAL_HEX8(0x63, rep[4]);
}

// ---------- Eslinker ----------

void test_eslinker() {
  bool e;
  TEST_ASSERT_TRUE(eslinker::isName("ESANGLINKER-01", e));
  TEST_ASSERT_TRUE(e);
  TEST_ASSERT_TRUE(eslinker::isName("ESLINKER", e));
  TEST_ASSERT_FALSE(e);
  const uint8_t chk[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  TEST_ASSERT_EQUAL_HEX8(0xF4, eslinker::crc8(chk, 9));  // CRC-8 (poly 07) check value
  uint8_t b[8];
  eslinker::speed(800, b);  // 8 km/h = 5.0 mph
  const uint8_t sp[] = {0xA9, 0x01, 0x01, 0x32, 0x9B};
  TEST_ASSERT_EQUAL_MEMORY(sp, b, 5);
  eslinker::handshakeAnswer(0xAD, b);
  TEST_ASSERT_EQUAL_HEX8(eslinker::crc8(b + 3, 1), b[4]);
  eslinker::pairAnswer(8, 3, 5, b);  // 8 % 6 = 2: sum, r1, r2, product
  const uint8_t pa[] = {0xA9, 0x08, 0x04, 8, 3, 5, 15};
  TEST_ASSERT_EQUAL_MEMORY(pa, b, 7);
  TEST_ASSERT_EQUAL_HEX8(eslinker::crc8(b + 3, 4), b[7]);
  Write w[16];
  size_t n = eslinker::connectSequence(true, w, 16);
  TEST_ASSERT_EQUAL(10, n);
  for (size_t i = 0; i < n; i++) {  // every frame has a valid xor and is not the start
    uint8_t x = 0;
    for (size_t k = 0; k + 1 < w[i].len; k++) x ^= w[i].data[k];
    TEST_ASSERT_EQUAL_HEX8(x, w[i].data[w[i].len - 1]);
    TEST_ASSERT_FALSE(w[i].data[1] == 0xA3);
  }
  TEST_ASSERT_EQUAL(13, eslinker::connectSequence(false, w, 16));
  for (size_t i = 0; i < 13; i++) TEST_ASSERT_FALSE(w[i].data[1] == 0x01 && w[i].data[0] == 0xA9);  // no speed
  Reading r;
  uint8_t x = 0;
  const uint8_t hs[] = {0xA9, 0x08, 0x01, 0xFF, 0x5F};
  TEST_ASSERT_EQUAL(2, eslinker::handle(hs, 5, true, r, x));
  const uint8_t pr[] = {0xA9, 0x08, 0x04, 0x11, 0x22, 0x33, 0x44, 0x00};
  TEST_ASSERT_EQUAL(3, eslinker::handle(pr, 8, true, r, x));
  TEST_ASSERT_EQUAL_HEX8(0x11, x);
  const uint8_t st[] = {0xA9, 0xE0, 0x01, 0x1E, 0x00};  // 3.0 mph
  TEST_ASSERT_EQUAL(1, eslinker::handle(st, 5, true, r, x));
  TEST_ASSERT_EQUAL(483, r.speed100);
  uint8_t s17[17] = {0xA9};
  s17[14] = 45, s17[11] = 2;
  TEST_ASSERT_EQUAL(1, eslinker::handle(s17, 17, false, r, x));
  TEST_ASSERT_EQUAL(450, r.speed100);
  TEST_ASSERT_EQUAL(2, r.incline);
}

// ---------- new families (example frames from the protocol write-ups) ----------

// "F5 0A 00 …" -> bytes; returns the count
static size_t hexs(const char* h, uint8_t* o) {
  size_t n = 0;
  unsigned v;
  int used;
  while (sscanf(h, " %2x%n", &v, &used) == 1) o[n++] = (uint8_t)v, h += used;
  return n;
}

static void expectBytes(const char* want, const uint8_t* got, size_t n) {
  uint8_t w[64];
  size_t wn = hexs(want, w);
  TEST_ASSERT_EQUAL_UINT32(wn, n);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(w, got, wn);
}

void test_sperax_p3() {
  uint8_t b[32];
  expectBytes("F5 0A 00 15 01 1E 00 6A D9 FA", b, sperax::runFrame(1, 300, 0, b, sizeof(b)));
  expectBytes("F5 0A 00 15 01 1E 01 9E B7 FA", b, sperax::runFrame(1, 300, 1, b, sizeof(b)));
  expectBytes("F5 0A 00 15 01 1E 02 82 04 FA", b, sperax::runFrame(1, 300, 2, b, sizeof(b)));
  expectBytes("F5 0B 00 15 01 2D 00 38 F0 0F FA", b, sperax::runFrame(1, 450, 0, b, sizeof(b)));  // stuffed CRC
  expectBytes("F5 0B 00 15 01 3C 00 F0 06 E2 FA", b, sperax::runFrame(1, 600, 0, b, sizeof(b)));
  expectBytes("F5 0A 00 15 01 02 00 BE 98 FA", b, sperax::runFrame(1, 20, 0, b, sizeof(b)));
  expectBytes("F5 0A 00 15 02 00 00 C3 19 FA", b, sperax::runFrame(2, 0, 0, b, sizeof(b)));  // stop
  expectBytes("F5 07 00 01 26 D8 FA", b, sperax::frame(0x01, nullptr, 0, b, sizeof(b)));    // hello
  expectBytes("F5 08 00 19 F0 0A 59 FA", b, sperax::frame(0x19, nullptr, 0, b, sizeof(b)));  // poll
  // status "running 3.0 km/h, incline 2" through the assembler
  uint8_t d[17];
  hexs("00 00 10 00 00 00 22 00 02 00 02 00 2D 1E 02 00 00", d);
  size_t n = sperax::frame(0x19, d, 17, b, sizeof(b));
  Reading r;
  bool got = false;
  sperax::Assembler a;
  a.feed(b, n, [&](uint8_t cmd, const uint8_t* x, size_t xn) { got = sperax::parseP3(cmd, x, xn, r); });
  TEST_ASSERT_TRUE(got);
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(300, r.speed100);
  TEST_ASSERT_EQUAL(2, r.incline);
  TEST_ASSERT_EQUAL(34, r.seconds);
  TEST_ASSERT_EQUAL(20, r.distM);
  TEST_ASSERT_EQUAL(45, r.steps);
  TEST_ASSERT_EQUAL(1200, r.maxSpeed100);
  hexs("00 00 0F 00 00 00 2B 00 03 00 02 00 3D 1C 00 00 00", d);  // slowing down
  TEST_ASSERT_TRUE(sperax::parseP3(0x19, d, 17, r));
  TEST_ASSERT_EQUAL(4, r.state);
  TEST_ASSERT_EQUAL(280, r.speed100);
  TEST_ASSERT_TRUE(sperax::isP3Name("SPERAX_P3MAX"));
  TEST_ASSERT_FALSE(sperax::isP3Name("SPERAX_RM-01"));
}

void test_merach() {
  uint8_t b[8];
  expectBytes("02 53 02 28 03 7A 03", b, merach::speedIncline(644, 3, b));  // 4.0 mph, 3 %
  expectBytes("02 53 02 06 00 57 03", b, merach::speedIncline(50, 0, b));   // below its minimum: 0.6 mph
  TEST_ASSERT_EQUAL(0x28, (merach::speedIncline(1800, 0, b), b[3]));     // above: 4.0 mph
  TEST_ASSERT_EQUAL(12, (merach::speedIncline(300, 20, b), b[4]));       // incline max 12
  expectBytes("02 51 51 03", b, merach::frame((const uint8_t[]){0x51}, 1, b, sizeof(b)));
  expectBytes("02 53 01 52 03", merach::kStart, sizeof(merach::kStart));
  expectBytes("02 53 03 50 03", merach::kStop, sizeof(merach::kStop));
}

void test_rz() {
  uint8_t b[16];
  expectBytes("FB 03 A2 01 01 A7 FC", b, rz::start(b, sizeof(b)));
  expectBytes("FB 03 A2 04 01 AA FC", b, rz::stop(b, sizeof(b)));
  expectBytes("FB 07 A1 02 01 1E 02 00 00 CB FC", b, rz::speedIncline(300, 2, b, sizeof(b)));
  TEST_ASSERT_EQUAL(10, (rz::speedIncline(50, 0, b, sizeof(b)), b[5]));    // never below 1.0 km/h
  TEST_ASSERT_EQUAL(22, (rz::speedIncline(500, 40, b, sizeof(b)), b[6]));  // incline max 22
  uint8_t f[18];
  Reading r;
  size_t n = hexs("FD 10 A1 02 1E 1E 02 02 00 01 00 00 03 00 17 00 0E FE", f);
  TEST_ASSERT_TRUE(rz::parse(f, n, r));
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(300, r.speed100);
  TEST_ASSERT_EQUAL(2, r.incline);
  TEST_ASSERT_EQUAL(60, r.seconds);
  TEST_ASSERT_EQUAL(30, r.distM);
  TEST_ASSERT_EQUAL(2, r.kcal);
  f[16] ^= 1;  // bad checksum
  TEST_ASSERT_FALSE(rz::parse(f, n, r));
  n = hexs("FD 05 A1 00 00 A6 FE", f);
  TEST_ASSERT_TRUE(rz::parse(f, n, r));
  TEST_ASSERT_EQUAL(0, r.state);
  n = hexs("FD 05 A1 01 03 AA FE", f);
  TEST_ASSERT_TRUE(rz::parse(f, n, r));
  TEST_ASSERT_EQUAL(2, r.state);
  TEST_ASSERT_TRUE(rz::isName("RZ_TreadMil"));
}

void test_fitime() {
  uint8_t b[9];
  expectBytes("01 00 00 00 00 26 03", b, fitime::controller(1, 0, 0, b));  // GFit start
  expectBytes("02 00 00 00 00 27 04", b, fitime::controller(2, 0, 0, b));  // stop
  expectBytes("05 00 00 00 00 2A 07", b, fitime::controller(5, 0, 0, b));  // pause
  expectBytes("03 5A 00 00 00 82 5B", b, fitime::controller(3, 90, 0, b));  // 9.0 km/h
  expectBytes("03 34 00 00 00 5C 39", b, fitime::controller(3, 52, 0, b));  // 5.2 km/h
  expectBytes("07 00 00 00 00 2C 09", b, fitime::controller(7, 0, 0, b));  // HNK ready
  expectBytes("FA EF 11 00 00 00 1E 11 40", b, fitime::hnkSpeed(300, 0, b));
  uint8_t g[12];
  hexs("4D 6B 49 D6 49 F9 49 55 94 4F 6B 49", g);
  Reading r;
  TEST_ASSERT_TRUE(fitime::parseGfit(g, 12, r));
  TEST_ASSERT_EQUAL(300, r.speed100);
  TEST_ASSERT_EQUAL(141, r.seconds);
  TEST_ASSERT_EQUAL(1760, r.distM);
  TEST_ASSERT_EQUAL(12, r.kcal);
  TEST_ASSERT_EQUAL(71, r.hr);
  TEST_ASSERT_EQUAL(2, r.incline);
  TEST_ASSERT_EQUAL(3, r.state);
  Reading h;
  uint8_t f[10];
  size_t n = hexs("FA EF 92 00 03 00 23 00", f);
  TEST_ASSERT_TRUE(fitime::parseHnk(f, n, h));
  TEST_ASSERT_EQUAL(350, h.speed100);
  TEST_ASSERT_EQUAL(3, h.incline);
  TEST_ASSERT_FALSE(fitime::parseHnk(f, n, h));  // nothing new
  n = hexs("FA EF 91 00 00 00 F3", f);
  TEST_ASSERT_TRUE(fitime::parseHnk(f, n, h));
  TEST_ASSERT_EQUAL(3, h.state);
  n = hexs("FA EF 95 00 3C 00 05 00 07", f);
  TEST_ASSERT_TRUE(fitime::parseHnk(f, n, h));
  TEST_ASSERT_EQUAL(60, h.seconds);
  TEST_ASSERT_EQUAL(50, h.distM);
  TEST_ASSERT_EQUAL(7, h.kcal);
  TEST_ASSERT_TRUE(fitime::isHnkName("LJJ-sports"));
}

void test_sole() {
  uint8_t f[24], rep[24];
  size_t rn = 0;
  Reading r;
  sole::Info info;
  size_t n = hexs("5B 08 F0 92 00 01 78 05 0F 12 5D", f);  // device info: F80, imperial, 12.0 mph, incline 15
  TEST_ASSERT_EQUAL(2, sole::handle(f, n, r, info, rep, rn));
  TEST_ASSERT_EQUAL(0, rn);
  TEST_ASSERT_TRUE(info.imperial);
  TEST_ASSERT_EQUAL(0x92, info.model);
  n = hexs("5B 02 03 04 5D", f);  // workout mode: running -> echoed
  TEST_ASSERT_EQUAL(1, sole::handle(f, n, r, info, rep, rn));
  TEST_ASSERT_EQUAL(3, r.state);
  expectBytes("5B 02 03 04 5D", rep, rn);
  // workout data: 2:05, 1.50 miles, 120 kcal, hr 95, 3.0 mph, incline 4
  n = hexs("5B 0F 06 02 05 00 96 00 78 5F 1E 04 00 00 00 00 00 5D", f);
  TEST_ASSERT_EQUAL(1, sole::handle(f, n, r, info, rep, rn));
  expectBytes("5B 04 00 06 4F 4B 5D", rep, rn);
  TEST_ASSERT_EQUAL(125, r.seconds);
  TEST_ASSERT_EQUAL(2414, r.distM);
  TEST_ASSERT_EQUAL(120, r.kcal);
  TEST_ASSERT_EQUAL(95, r.hr);
  TEST_ASSERT_EQUAL(483, r.speed100);  // 3.0 mph
  TEST_ASSERT_EQUAL(4, r.incline);
  TEST_ASSERT_EQUAL(1931, r.maxSpeed100);  // 12.0 mph
  n = hexs("5B 04 00 09 4F 4B 5D", f);  // an ack: never acknowledged back
  sole::handle(f, n, r, info, rep, rn);
  TEST_ASSERT_EQUAL(0, rn);
  n = hexs("5B 02 03 06 5D", f);  // paused
  sole::handle(f, n, r, info, rep, rn);
  TEST_ASSERT_EQUAL(10, r.state);
  TEST_ASSERT_EQUAL(0, r.speed100);
  n = hexs("5B 05 03 04 5D", f);  // length byte wrong: ignored
  TEST_ASSERT_EQUAL(0, sole::handle(f, n, r, info, rep, rn));
  Write w[6];
  TEST_ASSERT_EQUAL(4, sole::startSequence(w, 6));
  expectBytes("5B 06 07 01 23 00 9B 43 5D", w[0].data, w[0].len);
  expectBytes("5B 02 02 02 5D", w[3].data, w[3].len);
  expectBytes("5B 02 F1 02 5D", f, sole::step(true, f));
  TEST_ASSERT_TRUE(sole::isName("F80"));
  TEST_ASSERT_TRUE(sole::isName("SOLE BT"));
  TEST_ASSERT_TRUE(sole::isName("t3"));
  TEST_ASSERT_FALSE(sole::isName("T30"));
  TEST_ASSERT_FALSE(sole::isName("SOLE BTX"));
}

void test_ks1234() {
  uint8_t w[128];
  const char* lines[] = {"shake", "props CurrentSpeed 3.2", "servers getProp 1 3 7 8 9 16 17 18 19 21 22 23 24 13 15",
                         "props runState 1 CurrentSpeed 3.2 RunningTotalTime 41 RunningDistance 20 BurnCalories 1250"};
  for (const char* l : lines) {  // round trip, fed in 20-byte notifications with a binary frame in between
    size_t n = ks1234::encode(l, w, sizeof(w));
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_EQUAL('\r', w[n - 1]);
    ks1234::Lines lr;
    std::string got;
    const uint8_t bin[] = {0x13, 0x05, 0xFA, 0x5F, 0x65, 0x0A, 0x00};
    for (size_t i = 0; i < n; i += 20) {
      lr.feed(w + i, n - i < 20 ? n - i : 20, [&](const char* t) { got = t; });
      if (!i) lr.feed(bin, sizeof(bin), [&](const char* t) { got = t; });
    }
    TEST_ASSERT_EQUAL_STRING(l, got.c_str());
  }
  // the alphabet: "shake" in KingSmith's base64 differs from the standard "c2hha2U="
  size_t n = ks1234::encode("shake", w, sizeof(w));
  TEST_ASSERT_FALSE(memcmp(w, "c2hha2U=", 8) == 0);
  Reading r;
  ks1234::State st;
  TEST_ASSERT_TRUE(ks1234::parseProps(lines[3], r, st));
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_EQUAL(320, r.speed100);
  TEST_ASSERT_EQUAL(41, r.seconds);
  TEST_ASSERT_EQUAL(20, r.distM);
  TEST_ASSERT_EQUAL(1, r.kcal);
  TEST_ASSERT_TRUE(ks1234::parseProps("props RunningSteps 3", r, st));  // partial: the rest stays
  TEST_ASSERT_EQUAL(3, r.steps);
  TEST_ASSERT_EQUAL(320, r.speed100);
  TEST_ASSERT_TRUE(ks1234::parseProps("props Error ErrorCode -5000", r, st));
  TEST_ASSERT_EQUAL(-5000, st.error);
  TEST_ASSERT_TRUE(ks1234::parseProps("props ControlMode 2 ChildLockSwitch 0 runState 0 Max 6.0", r, st));
  TEST_ASSERT_EQUAL(2, st.controlMode);
  TEST_ASSERT_EQUAL(0, r.state);
  TEST_ASSERT_EQUAL(600, r.maxSpeed100);
  TEST_ASSERT_FALSE(ks1234::parseProps("servers 0", r, st));
  // another firmware's alphabet: read right once the bridge uses it
  for (int t = 0; t < ks1234::kTables; t++) {
    ks1234::Lines lt;
    lt.setTable(t);
    std::string got;
    size_t m = ks1234::encode("props runState 1 CurrentSpeed 3.2", w, sizeof(w), t);
    lt.feed(w, m, [&](const char* l) { got = l; });
    TEST_ASSERT_EQUAL_STRING("props runState 1 CurrentSpeed 3.2", got.c_str());
    TEST_ASSERT_EQUAL(t, lt.table());
  }
  int tb = -1;
  TEST_ASSERT_TRUE(ks1234::isName("KS-NACH-MXG", tb));
  TEST_ASSERT_EQUAL(6, tb);
  TEST_ASSERT_TRUE(ks1234::isName("KS-NGCH-G1C", tb));
  TEST_ASSERT_EQUAL(5, tb);
  TEST_ASSERT_TRUE(ks1234::isName("KS-HC-R1AC", tb));
  TEST_ASSERT_EQUAL(0, tb);
  TEST_ASSERT_FALSE(ks1234::isName("KS-H1", tb));
  (void)n;
}

void test_more_brands1() {
  uint8_t b[24];
  Reading r;
  // True
  truetm::Kind k;
  TEST_ASSERT_TRUE(truetm::isName("TRUE TPS900", k));
  TEST_ASSERT_EQUAL(truetm::TRUE_, k);
  TEST_ASSERT_FALSE(truetm::isName("TRUE TREADMILL 0123", k));
  TEST_ASSERT_TRUE(truetm::isName("WdWay179", k));
  TEST_ASSERT_EQUAL(truetm::WDWAY, k);
  TEST_ASSERT_TRUE(truetm::isName("Assault Treadmill 12", k));
  uint8_t t[16] = {};
  t[6] = 0x2C, t[7] = 0x01, t[14] = 25;  // 3.00 km/h, 2.5 %
  TEST_ASSERT_TRUE(truetm::parse(t, 16, truetm::TRUE_, r));
  TEST_ASSERT_EQUAL(300, r.speed100);
  TEST_ASSERT_EQUAL(3, r.incline);
  TEST_ASSERT_EQUAL(3, r.state);
  TEST_ASSERT_FALSE(truetm::parse(t, 17, truetm::TRUE_, r));
  // LifeSpan
  expectBytes("A1 82 00 00 00", b, lifespan::query(lifespan::Q_SPEED, b));
  expectBytes("D0 02 32 00 00", b, lifespan::speed(250, b));
  uint8_t a[16];
  size_t n = hexs("A1 AA 01 3C 00 00", a);  // 1.60 km/h (captured answer)
  TEST_ASSERT_TRUE(lifespan::parse(a, n, lifespan::Q_SPEED, r));
  TEST_ASSERT_EQUAL(160, r.speed100);
  n = hexs("A1 AA 01 B5 00 00", a);  // 437 steps
  TEST_ASSERT_TRUE(lifespan::parse(a, n, lifespan::Q_STEPS, r));
  TEST_ASSERT_EQUAL(437, r.steps);
  n = hexs("A1 AA 00 0C 1E 00", a);  // 0:12:30
  TEST_ASSERT_TRUE(lifespan::parse(a, n, lifespan::Q_TIME, r));
  TEST_ASSERT_EQUAL(750, r.seconds);
  TEST_ASSERT_FALSE(lifespan::parse(a, n, lifespan::Q_NONE, r));
  Write w[12];
  TEST_ASSERT_EQUAL(4, lifespan::connectSequence(w, 12));
  expectBytes("E4 00 F4 00 00", w[3].data, w[3].len);
  // Focus: the frames its own app sends
  expectBytes("F0 C3 03 00 00 00 B6", b, focus::control(0, 0, 0, b));
  expectBytes("F0 C3 03 01 00 00 B7", b, focus::control(1, 0, 0, b));
  expectBytes("F0 C3 03 02 00 00 B8", b, focus::control(2, 0, 0, b));
  expectBytes("F0 C3 03 03 1E 00 D7", b, focus::control(3, 300, 0, b));
  n = focus::connectSequence(w, 12);
  TEST_ASSERT_EQUAL(8, n);
  expectBytes("F0 C0 00 B0", w[0].data, w[0].len);
  expectBytes("F0 C1 02 00 00 B3", w[1].data, w[1].len);
  expectBytes("F0 C5 0A 00 00 00 00 00 00 00 00 00 00 BF", w[3].data, w[3].len);
  expectBytes("F0 C4 05 00 3A 01 AF 4D F0", w[4].data, w[4].len);
  expectBytes("F0 C6 01 01 B8", w[6].data, w[6].len);
  uint8_t f[20] = {};
  f[10] = 35, f[11] = 4;
  TEST_ASSERT_TRUE(focus::parse(f, 20, r));
  TEST_ASSERT_EQUAL(350, r.speed100);
  TEST_ASSERT_EQUAL(4, r.incline);
  TEST_ASSERT_TRUE(focus::isName("EW-TM-1234"));
  // Pafers
  expectBytes("55 0F 02 03 32", b, pafers::speed(350, b));
  expectBytes("55 11 01 06", b, pafers::incline(6, b));
  n = pafers::connectSequence(w, 12);
  TEST_ASSERT_EQUAL(11, n);
  for (size_t i = 0; i < n; i++)  // never a start or stop while connecting
    TEST_ASSERT_FALSE(w[i].data[1] == 0x0A);
  uint8_t p[13] = {0x55};
  p[9] = 1, p[10] = 0;  // its "1 km/h while standing still"
  TEST_ASSERT_TRUE(pafers::parse(p, 13, r));
  TEST_ASSERT_EQUAL(0, r.state);
  p[9] = 4, p[10] = 50, p[11] = 3;
  TEST_ASSERT_TRUE(pafers::parse(p, 13, r));
  TEST_ASSERT_EQUAL(450, r.speed100);
  TEST_ASSERT_EQUAL(3, r.incline);
  TEST_ASSERT_EQUAL(3, r.state);
  n = hexs("55 09 01 00", a);
  TEST_ASSERT_TRUE(pafers::parse(a, n, r));
  TEST_ASSERT_EQUAL(0, r.state);
  // KICKR RUN
  expectBytes("02 35 B7 0C 00 FF", b, kickrun::speed(300, true, b));  // 3.0 km/h = 833333 um/s
  expectBytes("02 00 00 00 00 0A", b, kickrun::speed(0, false, b));
  uint8_t rp[8];
  size_t rl = 0;
  n = hexs("FE 86 01 11 22 33 44 00", a);
  TEST_ASSERT_EQUAL(3, kickrun::handle(a, n, rp, rl));
  expectBytes("87 11 22 33 44", rp, rl);
  n = hexs("FD E0 01 AB CD", a);
  TEST_ASSERT_EQUAL(1, kickrun::handle(a, n, rp, rl));
  expectBytes("E0 AB CD", rp, rl);
  n = hexs("FD E0 02 00 00", a);
  TEST_ASSERT_EQUAL(2, kickrun::handle(a, n, rp, rl));
  TEST_ASSERT_EQUAL(0, rl);
  TEST_ASSERT_TRUE(kickrun::isName("KICKR RUN 1A2B"));
  // Octane: the connect frames follow its checksum rule; a frame with cadence 90 and pace 6:00 /km, in two pieces
  for (const uint8_t* f : {octane::kInit1, octane::kInit2}) {
    uint8_t sm = 0;
    for (int i = 2; i < 6; i++) sm += f[i];
    TEST_ASSERT_EQUAL(0, sm);
  }
  uint8_t o[12] = {0xA5, 0x08, 0x3A, 90, 0x00, 0x23, 0x68, 0x01, 0x01, 0};
  uint8_t sm = 0;
  for (int i = 2; i < 9; i++) sm += o[i];
  o[9] = (uint8_t)(0x100 - sm);
  octane::Assembler as;
  Reading q;
  TEST_ASSERT_FALSE(as.feed(o, 5, q));
  TEST_ASSERT_TRUE(as.feed(o + 5, 5, q));
  TEST_ASSERT_EQUAL(1000, q.speed100);  // 360 s/km = 10 km/h
  TEST_ASSERT_EQUAL(3, q.state);
  o[9] ^= 1;
  TEST_ASSERT_FALSE(octane::parseFrame(o, 10, q));
  TEST_ASSERT_TRUE(octane::isName("ZR8 1234"));
  // iFit Wi-Fi console
  {
    const char* m = "{\"type\":\"stats\",\"values\":{\"Current KPH\":\"8.5\",\"KPH\":\"9.0\",\"Incline\":\"2.5\","
                    "\"Kilometers\":\"1.25\",\"Chest Pulse\":\"131\",\"Maximum KPH\":\"19.3\"}}";
    ifit::Values v;
    TEST_ASSERT_TRUE(ifit::parse(m, strlen(m), v));
    TEST_ASSERT_FLOAT_WITHIN(0.01, 8.5, v.kph);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 2.5, v.incline);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 1.25, v.km);
    TEST_ASSERT_EQUAL(131, v.hr);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 19.3, v.maxKph);
    const char* mph = "{\"values\":{\"MPH\":5}}";
    TEST_ASSERT_TRUE(ifit::parse(mph, strlen(mph), v));
    TEST_ASSERT_FLOAT_WITHIN(0.01, 8.05, v.kph);
    TEST_ASSERT_FALSE(v.hasIncline);
    const char* none = "{\"values\":{\"Fan\":\"1\"}}";
    TEST_ASSERT_FALSE(ifit::parse(none, strlen(none), v));
    char o[80];
    ifit::setSpeed(8.04f, o, sizeof(o));
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"set\",\"values\":{\"KPH\":\"8.0\"}}", o);
    ifit::setIncline(2.3f, o, sizeof(o));
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"set\",\"values\":{\"Incline\":\"2.5\"}}", o);
    ifit::setIncline(-1.0f, o, sizeof(o));
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"set\",\"values\":{\"Incline\":\"-1.0\"}}", o);
  }
  // Bowflex: T216 20-byte status, 6.0 mph at [6..7], incline 3 at [4]
  uint8_t bf[20] = {0};
  bf[4] = 3;
  bf[6] = 0x58;
  bf[7] = 0x02;
  brands::Reading br;
  TEST_ASSERT_TRUE(bowflex::isName("BOWFLEX T216"));
  TEST_ASSERT_FALSE(bowflex::parse(bowflex::T216, false, bf, 20, br));  // other characteristic
  TEST_ASSERT_TRUE(bowflex::parse(bowflex::T216, true, bf, 20, br));
  TEST_ASSERT_EQUAL(966, br.speed100);
  TEST_ASSERT_EQUAL(3, br.incline);
  TEST_ASSERT_EQUAL(3, br.state);
  TEST_ASSERT_FALSE(bowflex::parse(bowflex::T8J, true, bf, 20, br));
  brands::Write bw[6];
  TEST_ASSERT_EQUAL(5, bowflex::initSequence(bw, 6));
  TEST_ASSERT_EQUAL(7, bw[3].len);
  // foot sensor: 3.0 m/s (10.8 km/h), cadence 172, stride 105 cm, 1234.5 m, running
  uint8_t pd[12] = {0x07, 0x00, 0x03, 172, 105, 0, 0x39, 0x30, 0, 0};
  rsc::Data rd;
  TEST_ASSERT_TRUE(rsc::parse(pd, 10, rd));
  TEST_ASSERT_EQUAL(1080, rd.speed100);
  TEST_ASSERT_EQUAL(172, rd.cadence);
  TEST_ASSERT_EQUAL(105, rd.strideCm);
  TEST_ASSERT_EQUAL(12345, rd.distDm);
  TEST_ASSERT_TRUE(rd.running);
  TEST_ASSERT_FALSE(rsc::parse(pd, 7, rd));  // says stride + distance, too short
  pd[0] = 0;
  TEST_ASSERT_TRUE(rsc::parse(pd, 4, rd));
  TEST_ASSERT_FALSE(rd.hasDistance);
  const uint8_t pw[4] = {0x00, 0x00, 0x2C, 0x01};
  int16_t watts = 0;
  TEST_ASSERT_TRUE(rsc::parsePower(pw, 4, watts));
  TEST_ASSERT_EQUAL(300, watts);
}

void test_longest_command_fits_in_the_queue() {
  uint8_t b[64];
  const size_t n = pitpat::command(pitpat::CMD_RUN, 1000, 5, true, true, 1, b);
  TEST_ASSERT_EQUAL_UINT(27, n);
  TEST_ASSERT_LESS_OR_EQUAL(sizeof(Write::data), n);
  for (int v = 0; v <= 2200; v += 10)
    for (int i = 0; i <= 15; i++) {
      TEST_ASSERT_LESS_OR_EQUAL(sizeof(Write::data), sperax::runFrame(1, v, i, b, sizeof(b)));
      TEST_ASSERT_LESS_OR_EQUAL(sizeof(Write::data), sperax::speedFrame(v, b, sizeof(b)));
    }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_pitpat_request);
  RUN_TEST(test_pitpat_parse);
  RUN_TEST(test_pitpat_parse_long);
  RUN_TEST(test_pitpat_long_steps);
  RUN_TEST(test_pitpat_parse_short);
  RUN_TEST(test_pitpat_hide_serial);
  RUN_TEST(test_sperax_frame);
  RUN_TEST(test_sperax_telemetry);
  RUN_TEST(test_names);
  RUN_TEST(test_domyos);
  RUN_TEST(test_commands);
  RUN_TEST(test_spirit);
  RUN_TEST(test_nautilus);
  RUN_TEST(test_echelon_unlock);
  RUN_TEST(test_echelon);
  RUN_TEST(test_eslinker);
  RUN_TEST(test_sperax_p3);
  RUN_TEST(test_merach);
  RUN_TEST(test_rz);
  RUN_TEST(test_fitime);
  RUN_TEST(test_sole);
  RUN_TEST(test_ks1234);
  RUN_TEST(test_more_brands1);
  RUN_TEST(test_longest_command_fits_in_the_queue);
  return UNITY_END();
}
