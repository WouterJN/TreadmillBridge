#pragma once
// Wahoo Direct Connect ("DIRCON"): Bluetooth GATT carried over TCP, so Zwift, Rouvy, MyWhoosh & co. can use the
// bridge over Wi-Fi. Found with mDNS (_wahoo-fitness-tnp._tcp, port 36866). Plain C++, unit-tested.
//
// Every message: version 1, message id, sequence number, response code, length (2 bytes, big endian), body.
// UUIDs are 16 bytes (Bluetooth base UUID with the 16-bit id in bytes 2..3).
#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace dircon {

constexpr uint16_t kPort = 36866;

enum Msg : uint8_t {
  MSG_DISCOVER_SERVICES = 0x01,
  MSG_DISCOVER_CHARACTERISTICS = 0x02,
  MSG_READ = 0x03,
  MSG_WRITE = 0x04,
  MSG_ENABLE_NOTIFICATIONS = 0x05,
  MSG_NOTIFICATION = 0x06,
  MSG_UNKNOWN_07 = 0x07,  // sent by some apps; answered with an empty success
};
enum Resp : uint8_t {
  RESP_OK = 0x00,
  RESP_UNKNOWN_MESSAGE = 0x01,
  RESP_UNEXPECTED = 0x02,
  RESP_SERVICE_NOT_FOUND = 0x03,
  RESP_CHARACTERISTIC_NOT_FOUND = 0x04,
  RESP_NOT_SUPPORTED = 0x05,
};
enum Prop : uint8_t { PROP_READ = 0x01, PROP_WRITE = 0x02, PROP_NOTIFY = 0x04, PROP_INDICATE = 0x08 };

struct Packet {
  uint8_t msg = 0, seq = 0, resp = 0;
  std::vector<uint8_t> body;
};

// Takes one complete packet from the front of buf. Returns the bytes used, 0 if more data is needed.
size_t take(const uint8_t* buf, size_t len, Packet& out);
std::vector<uint8_t> encode(const Packet& p);
void putUuid(std::vector<uint8_t>& out, uint16_t uuid16);
// 16-bit id of the 16-byte UUID at body[off]; false if the body is too short.
bool uuidAt(const std::vector<uint8_t>& body, size_t off, uint16_t& uuid16);

struct Characteristic {
  uint16_t uuid;
  uint8_t props;
};
struct Service {
  uint16_t uuid;
  std::vector<Characteristic> chars;
};

// What the server does with the app's requests (the firmware fills these in).
struct Handlers {
  std::function<bool(uint16_t uuid, std::string& value)> read;                    // false = not available
  std::function<void(uint16_t uuid, const uint8_t* d, size_t n, std::vector<uint8_t>& reply)> write;
  std::function<void(uint16_t uuid, bool on)> subscribe;
};

// The answer to one request (same message id and sequence number).
Packet respond(const Packet& req, const std::vector<Service>& services, const Handlers& h);
// An unsolicited notification of a characteristic value.
Packet notification(uint16_t uuid16, const uint8_t* data, size_t len);

}  // namespace dircon
