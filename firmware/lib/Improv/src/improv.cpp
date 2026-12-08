#include "improv.h"

namespace improv {

static const char kHeader[] = "IMPROV";
static const uint8_t kVersion = 1;

bool Parser::feed(uint8_t b) {
  size_t pos = buf_.size();
  if (pos < 6) {
    if (b == (uint8_t)kHeader[pos]) {
      buf_.push_back(b);
    } else {
      buf_.clear();
      if (b == (uint8_t)kHeader[0]) buf_.push_back(b);  // could be the start of a new header
    }
    return false;
  }
  if (pos == 6 && b != kVersion) {
    buf_.clear();
    return false;
  }
  buf_.push_back(b);
  if (buf_.size() < 9) return false;  // header + version + type + length
  size_t len = buf_[8];
  if (buf_.size() < 9 + len + 1) return false;
  uint8_t sum = 0;
  for (size_t i = 0; i < 9 + len; i++) sum += buf_[i];
  bool ok = sum == buf_.back();
  if (ok) {
    type_ = buf_[7];
    data_.assign(buf_.begin() + 9, buf_.begin() + 9 + len);
  }
  buf_.clear();
  return ok;
}

bool parseRpc(const std::vector<uint8_t>& d, Rpc& out) {
  if (d.size() < 2 || d[1] != d.size() - 2) return false;
  out = Rpc();
  out.command = d[0];
  if (out.command != kWifiSettings) return true;
  size_t p = 2;
  if (p >= d.size()) return false;
  size_t sl = d[p++];
  if (p + sl > d.size()) return false;
  out.ssid.assign(d.begin() + p, d.begin() + p + sl);
  p += sl;
  if (p >= d.size()) return false;
  size_t pl = d[p++];
  if (p + pl != d.size()) return false;
  out.password.assign(d.begin() + p, d.end());
  return !out.ssid.empty();
}

std::vector<uint8_t> packet(uint8_t type, const std::vector<uint8_t>& data) {
  std::vector<uint8_t> out(kHeader, kHeader + 6);
  out.push_back(kVersion);
  out.push_back(type);
  out.push_back((uint8_t)data.size());
  out.insert(out.end(), data.begin(), data.end());
  uint8_t sum = 0;
  for (uint8_t b : out) sum += b;
  out.push_back(sum);
  out.push_back('\n');
  return out;
}

std::vector<uint8_t> statePacket(State s) { return packet(kCurrentState, {(uint8_t)s}); }
std::vector<uint8_t> errorPacket(Error e) { return packet(kErrorState, {(uint8_t)e}); }

std::vector<uint8_t> resultPacket(uint8_t command, const std::vector<std::string>& strings) {
  std::vector<uint8_t> d{command, 0};
  for (const auto& s : strings) {
    size_t n = s.size() > 255 ? 255 : s.size();
    d.push_back((uint8_t)n);
    d.insert(d.end(), s.begin(), s.begin() + n);
  }
  d[1] = (uint8_t)(d.size() - 2);
  return packet(kRpcResult, d);
}

}  // namespace improv
