// Run on the laptop: pio test -e native
#include <string.h>

#include <unity.h>

#include "dircon_proto.h"

using namespace dircon;

void setUp() {}
void tearDown() {}

static std::vector<Service> table() {
  return {{0x1826, {{0x2ACC, PROP_READ}, {0x2ACD, PROP_NOTIFY}, {0x2AD9, PROP_WRITE | PROP_INDICATE}}}};
}

static const uint8_t kFtmsUuid[16] = {0x00, 0x00, 0x18, 0x26, 0x00, 0x00, 0x10, 0x00,
                                      0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB};

void test_take_and_encode() {
  const uint8_t two[] = {0x01, 0x01, 0x05, 0x00, 0x00, 0x00, 0x01, 0x03, 0x06, 0x00, 0x00, 0x10};
  Packet p;
  TEST_ASSERT_EQUAL(6, take(two, sizeof(two), p));
  TEST_ASSERT_EQUAL(MSG_DISCOVER_SERVICES, p.msg);
  TEST_ASSERT_EQUAL(5, p.seq);
  TEST_ASSERT_EQUAL(0, p.body.size());
  TEST_ASSERT_EQUAL(0, take(two + 6, 6, p));  // announces 16 bytes, has 0: wait
  std::vector<uint8_t> e = encode(p);
  TEST_ASSERT_EQUAL(6, e.size());
  TEST_ASSERT_EQUAL_HEX8(0x01, e[0]);
}

void test_discover() {
  Packet req;
  req.msg = MSG_DISCOVER_SERVICES;
  req.seq = 7;
  Packet r = respond(req, table(), Handlers{});
  TEST_ASSERT_EQUAL(RESP_OK, r.resp);
  TEST_ASSERT_EQUAL(7, r.seq);
  TEST_ASSERT_EQUAL(16, r.body.size());
  TEST_ASSERT_EQUAL_MEMORY(kFtmsUuid, r.body.data(), 16);

  req.msg = MSG_DISCOVER_CHARACTERISTICS;
  putUuid(req.body, 0x1826);
  r = respond(req, table(), Handlers{});
  TEST_ASSERT_EQUAL(16 + 3 * 17, r.body.size());
  uint16_t u;
  TEST_ASSERT_TRUE(uuidAt(r.body, 16 + 17, u));
  TEST_ASSERT_EQUAL_HEX16(0x2ACD, u);
  TEST_ASSERT_EQUAL(PROP_NOTIFY, r.body[16 + 17 + 16]);
  std::vector<uint8_t> wire = encode(r);
  TEST_ASSERT_EQUAL_HEX8(0x00, wire[4]);
  TEST_ASSERT_EQUAL_HEX8(67, wire[5]);

  req.body.clear();
  putUuid(req.body, 0x1818);
  r = respond(req, table(), Handlers{});
  TEST_ASSERT_EQUAL(RESP_SERVICE_NOT_FOUND, r.resp);
  TEST_ASSERT_EQUAL(0, r.body.size());
}

void test_read_write_notify() {
  uint16_t wrote = 0, sub = 0;
  bool subOn = false;
  std::vector<uint8_t> data;
  Handlers h;
  h.read = [](uint16_t u, std::string& v) {
    if (u != 0x2ACC) return false;
    v.assign("\x0C\x16\x00\x00", 4);
    return true;
  };
  h.write = [&](uint16_t u, const uint8_t* d, size_t n, std::vector<uint8_t>& reply) {
    wrote = u;
    data.assign(d, d + n);
    reply = {0x80, d[0], 0x01};
  };
  h.subscribe = [&](uint16_t u, bool on) { sub = u; subOn = on; };

  Packet req;
  req.msg = MSG_READ;
  putUuid(req.body, 0x2ACC);
  Packet r = respond(req, table(), h);
  TEST_ASSERT_EQUAL(RESP_OK, r.resp);
  TEST_ASSERT_EQUAL(20, r.body.size());
  TEST_ASSERT_EQUAL_HEX8(0x16, r.body[17]);

  req.body.clear();
  putUuid(req.body, 0x2ACD);  // notify only: not readable
  TEST_ASSERT_EQUAL(RESP_NOT_SUPPORTED, respond(req, table(), h).resp);

  req.msg = MSG_WRITE;
  req.body.clear();
  putUuid(req.body, 0x2AD9);
  req.body.push_back(0x00);
  r = respond(req, table(), h);
  TEST_ASSERT_EQUAL(RESP_OK, r.resp);
  TEST_ASSERT_EQUAL_HEX16(0x2AD9, wrote);
  TEST_ASSERT_EQUAL(1, data.size());
  TEST_ASSERT_EQUAL(19, r.body.size());
  TEST_ASSERT_EQUAL_HEX8(0x80, r.body[16]);

  req.msg = MSG_ENABLE_NOTIFICATIONS;
  req.body.clear();
  putUuid(req.body, 0x2ACD);
  req.body.push_back(0x01);
  r = respond(req, table(), h);
  TEST_ASSERT_EQUAL(RESP_OK, r.resp);
  TEST_ASSERT_EQUAL(16, r.body.size());
  TEST_ASSERT_EQUAL_HEX16(0x2ACD, sub);
  TEST_ASSERT_TRUE(subOn);

  req.msg = 0x42;
  TEST_ASSERT_EQUAL(RESP_UNKNOWN_MESSAGE, respond(req, table(), h).resp);
  req.msg = MSG_UNKNOWN_07;
  req.body.clear();
  r = respond(req, table(), h);
  TEST_ASSERT_EQUAL(RESP_OK, r.resp);
  TEST_ASSERT_EQUAL(0, r.body.size());

  const uint8_t d[] = {1, 2, 3};
  Packet n = notification(0x2ACD, d, 3);
  std::vector<uint8_t> w = encode(n);
  TEST_ASSERT_EQUAL(6 + 19, w.size());
  TEST_ASSERT_EQUAL_HEX8(MSG_NOTIFICATION, w[1]);
  TEST_ASSERT_EQUAL_HEX8(0, w[2]);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_take_and_encode);
  RUN_TEST(test_discover);
  RUN_TEST(test_read_write_notify);
  return UNITY_END();
}
