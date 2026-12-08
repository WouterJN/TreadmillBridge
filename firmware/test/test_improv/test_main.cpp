// Run on the laptop: pio test -e native
#include <string.h>
#include <unity.h>

#include "improv.h"

using namespace improv;

void setUp() {}
void tearDown() {}

static bool feedAll(Parser& p, const std::vector<uint8_t>& bytes) {
  bool done = false;
  for (uint8_t b : bytes) done = p.feed(b) || done;
  return done;
}

void test_wifi_settings_example() {
  // Example from the spec: SSID "MyWirelessAP", password "mysecurepassword"
  std::vector<uint8_t> d{0x01, 0x1E, 0x0C};
  for (char c : std::string("MyWirelessAP")) d.push_back(c);
  d.push_back(0x10);
  for (char c : std::string("mysecurepassword")) d.push_back(c);
  auto pkt = packet(kRpcCommand, d);
  Parser p;
  // log noise before the packet, and an "I" that is not a header
  TEST_ASSERT_FALSE(feedAll(p, {'l', 'o', 'g', 'I', 'M', 'x', '\n'}));
  TEST_ASSERT_TRUE(feedAll(p, pkt));
  TEST_ASSERT_EQUAL(kRpcCommand, p.type());
  Rpc r;
  TEST_ASSERT_TRUE(parseRpc(p.data(), r));
  TEST_ASSERT_EQUAL(kWifiSettings, r.command);
  TEST_ASSERT_EQUAL_STRING("MyWirelessAP", r.ssid.c_str());
  TEST_ASSERT_EQUAL_STRING("mysecurepassword", r.password.c_str());
}

void test_bad_checksum_rejected() {
  auto pkt = packet(kRpcCommand, {kGetState, 0});
  pkt[pkt.size() - 2] ^= 1;  // checksum is before the '\n'
  Parser p;
  TEST_ASSERT_FALSE(feedAll(p, pkt));
  // a good packet right after still works
  TEST_ASSERT_TRUE(feedAll(p, packet(kRpcCommand, {kGetInfo, 0})));
  Rpc r;
  TEST_ASSERT_TRUE(parseRpc(p.data(), r));
  TEST_ASSERT_EQUAL(kGetInfo, r.command);
}

void test_malformed_rpc() {
  Rpc r;
  TEST_ASSERT_FALSE(parseRpc({0x01}, r));
  TEST_ASSERT_FALSE(parseRpc({0x02, 0x01}, r));                 // length says 1, no data
  TEST_ASSERT_FALSE(parseRpc({0x01, 0x03, 0x05, 'a', 'b'}, r));  // SSID longer than the data
  TEST_ASSERT_FALSE(parseRpc({0x01, 0x02, 0x00, 0x00}, r));      // empty SSID
  TEST_ASSERT_TRUE(parseRpc({0x01, 0x03, 0x01, 'x', 0x00}, r));  // open network
  TEST_ASSERT_EQUAL_STRING("x", r.ssid.c_str());
  TEST_ASSERT_EQUAL(0, r.password.size());
}

void test_build_packets() {
  auto s = statePacket(kReady);
  const uint8_t exp[] = {'I', 'M', 'P', 'R', 'O', 'V', 1, 0x01, 1, 0x02};
  TEST_ASSERT_EQUAL(12, s.size());
  TEST_ASSERT_EQUAL_MEMORY(exp, s.data(), sizeof(exp));
  uint8_t sum = 0;
  for (size_t i = 0; i < 10; i++) sum += s[i];
  TEST_ASSERT_EQUAL(sum, s[10]);
  TEST_ASSERT_EQUAL('\n', s[11]);

  auto r = resultPacket(kWifiSettings, {"http://x/"});
  // data: cmd, total len, strlen, string
  TEST_ASSERT_EQUAL(kRpcResult, r[7]);
  TEST_ASSERT_EQUAL(2 + 1 + 9, r[8]);
  TEST_ASSERT_EQUAL(kWifiSettings, r[9]);
  TEST_ASSERT_EQUAL(10, r[10]);
  TEST_ASSERT_EQUAL(9, r[11]);
  auto e = resultPacket(kGetNetworks, {});
  TEST_ASSERT_EQUAL(2, e[8]);
  TEST_ASSERT_EQUAL(0, e[10]);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_wifi_settings_example);
  RUN_TEST(test_bad_checksum_rejected);
  RUN_TEST(test_malformed_rpc);
  RUN_TEST(test_build_packets);
  return UNITY_END();
}
