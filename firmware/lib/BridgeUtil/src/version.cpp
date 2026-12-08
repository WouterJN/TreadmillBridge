#include "version.h"

#include <ctype.h>
#include <stdlib.h>

#include <vector>

namespace bridge {

namespace {
struct Parsed {
  long num[3] = {0, 0, 0};
  std::vector<std::string> pre;  // empty = release
};

Parsed parse(const std::string& v) {
  Parsed r;
  size_t p = (!v.empty() && (v[0] == 'v' || v[0] == 'V')) ? 1 : 0;
  for (int i = 0; i < 3 && p < v.size(); i++) {
    r.num[i] = strtol(v.c_str() + p, nullptr, 10);
    while (p < v.size() && isdigit((unsigned char)v[p])) p++;
    if (p < v.size() && v[p] == '.') p++;
    else break;
  }
  size_t dash = v.find('-', p > 0 ? p - 1 : 0);
  if (dash != std::string::npos) {
    std::string pre = v.substr(dash + 1);
    size_t plus = pre.find('+');  // build metadata is ignored
    if (plus != std::string::npos) pre.resize(plus);
    size_t s = 0;
    while (s <= pre.size()) {
      size_t e = pre.find('.', s);
      if (e == std::string::npos) e = pre.size();
      r.pre.push_back(pre.substr(s, e - s));
      s = e + 1;
    }
  }
  return r;
}

bool numeric(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s)
    if (!isdigit((unsigned char)c)) return false;
  return true;
}
}  // namespace

int versionCompare(const std::string& a, const std::string& b) {
  Parsed x = parse(a), y = parse(b);
  for (int i = 0; i < 3; i++)
    if (x.num[i] != y.num[i]) return x.num[i] < y.num[i] ? -1 : 1;
  if (x.pre.empty() && y.pre.empty()) return 0;
  if (x.pre.empty() || y.pre.empty()) return x.pre.empty() ? 1 : -1;  // a release is higher than its pre-release
  for (size_t i = 0; i < x.pre.size() && i < y.pre.size(); i++) {
    const std::string &p = x.pre[i], &q = y.pre[i];
    bool pn = numeric(p), qn = numeric(q);
    if (pn && qn) {
      long u = atol(p.c_str()), w = atol(q.c_str());
      if (u != w) return u < w ? -1 : 1;
    } else if (pn != qn) {
      return pn ? -1 : 1;  // numbers sort before words
    } else if (p != q) {
      return p < q ? -1 : 1;
    }
  }
  if (x.pre.size() != y.pre.size()) return x.pre.size() < y.pre.size() ? -1 : 1;
  return 0;
}

bool versionIsPrerelease(const std::string& v) { return !parse(v).pre.empty(); }

}  // namespace bridge
