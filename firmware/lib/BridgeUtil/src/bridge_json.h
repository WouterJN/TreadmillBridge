#pragma once
// Small JSON helpers for the bridge's own files (backup) and the GitHub releases API. Not a full JSON parser:
// they find values by key and skip strings correctly. Pure C++, unit-tested on the laptop.
#include <stddef.h>

#include <string>
#include <utility>
#include <vector>

namespace bridge {

// Value of "key" anywhere in a flat JSON object: strings unescaped, numbers/true/false as text.
// False when missing or null.
bool jsonValue(const char* json, size_t len, const char* key, std::string& out);
inline bool jsonValue(const std::string& json, const char* key, std::string& out) {
  return jsonValue(json.data(), json.size(), key, out);
}

// The top-level objects of a JSON array, as [begin, end) offsets into json.
std::vector<std::pair<size_t, size_t>> jsonArrayObjects(const std::string& json);

// Value of "key" directly in the object json[begin, end) (not in nested objects or arrays).
bool jsonTopLevel(const std::string& json, size_t begin, size_t end, const char* key, std::string& out);

}  // namespace bridge
