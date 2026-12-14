// Run on the laptop: pio test -e native
#include <stdio.h>
#include <string.h>

#include <initializer_list>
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
  TEST_ASSERT_EQUAL_STRING("KingSmith R2", unsupportedBrand("KS-NACH-MXG-1"));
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

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_pitpat_request);
  RUN_TEST(test_pitpat_parse);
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
  return UNITY_END();
}
