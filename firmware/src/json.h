#pragma once
// Text and JSON in one go: put(j, "\"kmh\":%,\"name\":\"%\"", {{speed, 1}, esc(name)}) adds to a String. See
// lib/BridgeUtil/text.h; a TextSink (a web reply in pieces) has the same put().
#include <Arduino.h>

#include "text.h"

using bridge::Arg;
using bridge::esc;
using bridge::TextSink;

inline void put(String& j, const char* fmt, std::initializer_list<Arg> args = {}) {
  bridge::format([](void* c, const char* p, size_t n) { ((String*)c)->concat(p, n); }, &j, fmt, args);
}
