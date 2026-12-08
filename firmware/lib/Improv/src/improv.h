#pragma once
// Improv Wi-Fi serial protocol (https://www.improv-wifi.com/serial/): lets the browser installer
// (ESP Web Tools) send the Wi-Fi network over USB right after flashing. Pure C++, no Arduino: unit-tested on the laptop.
//
// Packet: "IMPROV" | version 1 | type | length | data[length] | checksum (sum of all previous bytes, mod 256)
// The bridge adds '\n' after each packet it sends, so log lines stay readable.
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace improv {

enum Type : uint8_t { kCurrentState = 0x01, kErrorState = 0x02, kRpcCommand = 0x03, kRpcResult = 0x04 };
enum State : uint8_t { kStopped = 0x00, kReady = 0x02, kProvisioning = 0x03, kProvisioned = 0x04 };
enum Error : uint8_t { kNoError = 0x00, kInvalidRpc = 0x01, kUnknownRpc = 0x02, kUnableToConnect = 0x03, kUnknown = 0xFF };
enum Command : uint8_t { kWifiSettings = 0x01, kGetState = 0x02, kGetInfo = 0x03, kGetNetworks = 0x04 };

// Byte-by-byte parser. Bytes that are not part of a packet are skipped.
class Parser {
 public:
  // Returns true when a complete packet with a valid checksum has been received: type()/data() then hold it.
  bool feed(uint8_t b);
  uint8_t type() const { return type_; }
  const std::vector<uint8_t>& data() const { return data_; }

 private:
  std::vector<uint8_t> buf_;
  uint8_t type_ = 0;
  std::vector<uint8_t> data_;
};

struct Rpc {
  uint8_t command = 0;
  std::string ssid, password;  // only for kWifiSettings
};

// Decodes the data of an RPC command packet. False if malformed.
bool parseRpc(const std::vector<uint8_t>& data, Rpc& out);

// Builds a whole packet (with checksum and trailing '\n').
std::vector<uint8_t> packet(uint8_t type, const std::vector<uint8_t>& data);
std::vector<uint8_t> statePacket(State s);
std::vector<uint8_t> errorPacket(Error e);
std::vector<uint8_t> resultPacket(uint8_t command, const std::vector<std::string>& strings);

}  // namespace improv
