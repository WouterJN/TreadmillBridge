#include "bridge_json.h"

#include <stdlib.h>
#include <string.h>

namespace bridge {

// Reads the string starting at json[p] == '"'. Returns the offset after the closing quote.
static size_t readString(const char* json, size_t p, size_t end, std::string* out) {
  if (out) out->clear();
  for (p++; p < end && json[p] != '"'; p++) {
    char c = json[p];
    if (c == '\\' && p + 1 < end) {
      c = json[++p];
      if (c == 'n') c = '\n';
      else if (c == 't') c = '\t';
      else if (c == 'r') c = '\r';
      else if (c == 'u') {  // \uXXXX: keep ASCII, drop the rest (not used for the values the bridge reads)
        unsigned v = 0;
        if (p + 4 < end) v = (unsigned)strtoul(std::string(json + p + 1, 4).c_str(), nullptr, 16);
        p += 4;
        if (v >= 0x20 && v < 0x7f && out) *out += (char)v;
        continue;
      }
    }
    if (out) *out += c;
  }
  return p < end ? p + 1 : end;
}

static bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

// Reads the value at json[p] (after the colon). Scalars only: objects/arrays give false.
static bool readValue(const char* json, size_t p, size_t end, std::string& out) {
  while (p < end && isSpace(json[p])) p++;
  if (p >= end) return false;
  if (json[p] == '"') {
    readString(json, p, end, &out);
    return true;
  }
  if (json[p] == '{' || json[p] == '[') return false;
  out.clear();
  while (p < end && json[p] != ',' && json[p] != '}' && json[p] != ']' && !isSpace(json[p])) out += json[p++];
  return !out.empty() && out != "null";
}

// Offset of `"key"` (with its quotes) from p on; end when it is not there.
static size_t findKey(const char* json, size_t p, size_t end, const char* key, size_t klen) {
  while (p + klen + 2 <= end) {
    const char* q = (const char*)memchr(json + p, '"', end - p - klen - 1);
    if (!q) break;
    p = (size_t)(q - json);
    if (json[p + klen + 1] == '"' && memcmp(q + 1, key, klen) == 0) return p;
    p++;
  }
  return end;
}

bool jsonValue(const char* json, size_t len, const char* key, std::string& out) {
  const size_t klen = strlen(key);
  for (size_t p = 0; (p = findKey(json, p, len, key, klen)) < len;) {
    size_t q = p + klen + 2;
    while (q < len && isSpace(json[q])) q++;
    if (q >= len || json[q] != ':') { p = q; continue; }  // a string value equal to the key name
    return readValue(json, q + 1, len, out);
  }
  return false;
}

std::vector<std::pair<size_t, size_t>> jsonArrayObjects(const std::string& json) {
  std::vector<std::pair<size_t, size_t>> objs;
  size_t p = json.find('[');
  if (p == std::string::npos) return objs;
  int depth = 0;
  size_t start = 0;
  for (p++; p < json.size(); p++) {
    char c = json[p];
    if (c == '"') { p = readString(json.data(), p, json.size(), nullptr) - 1; continue; }
    if (c == '{' || c == '[') {
      if (depth++ == 0 && c == '{') start = p;
    } else if (c == '}' || c == ']') {
      if (depth == 0) break;  // end of the array
      if (--depth == 0 && c == '}') objs.push_back({start, p + 1});
    }
  }
  return objs;
}

bool jsonTopLevel(const std::string& json, size_t begin, size_t end, const char* key, std::string& out) {
  if (end > json.size()) end = json.size();
  int depth = 0;
  for (size_t p = begin; p < end; p++) {
    char c = json[p];
    if (c == '{' || c == '[') { depth++; continue; }
    if (c == '}' || c == ']') { depth--; continue; }
    if (c != '"') continue;
    std::string s;
    size_t q = readString(json.data(), p, end, &s);
    size_t r = q;
    while (r < end && isSpace(json[r])) r++;
    bool isKey = r < end && json[r] == ':';
    if (isKey && depth == 1 && s == key) return readValue(json.data(), r + 1, end, out);
    p = q - 1;
  }
  return false;
}

}  // namespace bridge
