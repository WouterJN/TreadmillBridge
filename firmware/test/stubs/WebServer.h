#pragma once
// Stand-in for the web server: no requests ever come in.
#include "Arduino.h"

enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST };
typedef const char* PGM_P;
struct WiFiClient {};
class WebServer {
 public:
  virtual ~WebServer() {}
  virtual void handleClient() {}
  bool hasArg(const char*) const { return false; }
  String arg(const char*) const { return String(); }
  void sendHeader(const char*, const String&) {}
  void send_P(int, const char*, const char*, size_t) {}

 protected:
  struct Argument {
    String key, value;
  };
  virtual size_t _currentClientWrite(const char*, size_t n) { return n; }
  virtual size_t _currentClientWrite_P(PGM_P, size_t n) { return n; }
  Argument *_postArgs = nullptr, *_currentArgs = nullptr;
  int _postArgsLen = 0, _currentArgCount = 0;
  bool _chunked = false;
};
