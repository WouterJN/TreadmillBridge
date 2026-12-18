#pragma once
// Walks through the fields of a Bluetooth advertisement (with its scan response behind it).
#include <stddef.h>
#include <stdint.h>

namespace bridge {

struct AdvField {
  uint8_t type = 0;
  const uint8_t* data = nullptr;
  size_t len = 0;
};

class AdvReader {
 public:
  AdvReader(const uint8_t* p, size_t n) : p_(p), end_(p + n) {}
  bool next(AdvField& f) {
    while (p_ < end_ && *p_ == 0) p_++;  // padding between the two parts
    if (end_ - p_ < 2 || end_ - p_ < 1 + *p_) return false;  // the rest is cut off
    f.type = p_[1];
    f.data = p_ + 2;
    f.len = *p_ - 1u;
    p_ += 1 + *p_;
    return true;
  }

 private:
  const uint8_t *p_, *end_;
};

// Size of the UUIDs in a list field / service data field; 0 = another kind of field.
inline size_t advUuidSize(uint8_t type) {
  return type == 0x02 || type == 0x03 ? 2 : type == 0x04 || type == 0x05 ? 4 : type == 0x06 || type == 0x07 ? 16 : 0;
}
inline size_t advServiceDataSize(uint8_t type) { return type == 0x16 ? 2 : type == 0x20 ? 4 : type == 0x21 ? 16 : 0; }
inline bool advIsName(uint8_t type) { return type == 0x08 || type == 0x09; }

}  // namespace bridge
