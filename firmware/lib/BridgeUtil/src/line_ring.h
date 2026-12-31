#pragma once
// The last lines of a log in a fixed block of memory: a byte ring, so short lines take little room. Each line has a
// sequence number (from 0, or from startAt()). When it is full the oldest lines go.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace bridge {

template <size_t N>
class LineRing {
 public:
  // Adds one line (without '\n'; a '\n' inside becomes a space). Longer than half the ring: cut.
  void add(const char* s) {
    size_t n = strlen(s);
    if (n > N / 2) n = N / 2;
    while (N - used_ < n + 1) dropOldest();
    for (size_t i = 0; i < n; i++) push(s[i] == '\n' ? ' ' : s[i]);
    push('\n');
    count_++;
    seq_++;
  }
  // The number of the first line, before anything is added. Different at every start of the device: a page that still
  // asks for "the lines from 57 on" then gets everything, instead of missing the first lines of the new log.
  void startAt(uint32_t seq) {
    if (!count_) seq_ = seq;
  }
  uint32_t next() const { return seq_; }             // number of the next line
  uint32_t oldest() const { return seq_ - count_; }  // number of the oldest line still here
  size_t count() const { return count_; }

  // Whole lines from number `since` on (older ones are gone: from the oldest), up to about maxBytes (always at least
  // one line). Calls reserve(bytes) first; when that is false nothing is read. Returns the number to go on from.
  template <class Reserve, class Put>
  uint32_t read(uint32_t since, size_t maxBytes, Reserve reserve, Put put) const {
    if (since < oldest() || since > seq_) since = oldest();
    if (since == seq_) return since;
    size_t at = 0;  // offset from the oldest byte
    for (uint32_t skip = since - oldest(); skip; at++)
      if (get(at) == '\n') skip--;
    size_t end = at;
    uint32_t to = since;
    while (end < used_) {
      size_t e = end;
      while (get(e) != '\n') e++;
      e++;
      if (to != since && e - at > maxBytes) break;
      end = e;
      to++;
    }
    if (!reserve(end - at)) return since;
    for (; at < end; at++) put(get(at));
    return to;
  }

 private:
  char get(size_t i) const { return buf_[(tail_ + i) % N]; }
  void push(char c) {
    buf_[(tail_ + used_) % N] = c;
    used_++;
  }
  void dropOldest() {
    bool end = false;
    while (used_ && !end) {
      end = buf_[tail_] == '\n';
      tail_ = (tail_ + 1) % N;
      used_--;
    }
    if (count_) count_--;
  }
  char buf_[N] = {};
  size_t tail_ = 0, used_ = 0, count_ = 0;
  uint32_t seq_ = 0;
};

}  // namespace bridge
