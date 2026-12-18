#pragma once
// The web server: pages (web/*.html), the JSON API (/api/...) and the firmware upload. The route list is in web.cpp.
// Everything needs the admin login except STOP / pause / disarm and the first-start setup.
#include <Arduino.h>
#include <WebServer.h>

#include "json.h"

void webBegin();  // once Wi-Fi or the setup hotspot is up
void webLoop();

// ---- for the handlers (web.cpp, program.cpp) ----

// The server of the Arduino core handles one connection at a time and waits up to 5 s for its request. Browsers also
// open connections in advance, without a request: those kept everybody else waiting. Here a few connections wait side
// by side and the first one with a request is served.
class Web : public WebServer {
 public:
  using WebServer::WebServer;
  void handleClient() override;
  void reply(int code, const char* type, const String& body);  // a small one leaves in one packet
  size_t push(const char* p, size_t n);                        // straight to the browser
  bool chunked() const { return _chunked; }
  void chunksDone() { _chunked = false; }
  // A request argument without the copy that arg() makes (a program upload is up to 16 kB). Looks in the same
  // order as WebServer::arg() of Arduino-ESP32 2.0.17: the body's arguments first, then those of the address.
  const String& argRef(const char* name) const {
    static const String kNone;
    for (int i = 0; i < _postArgsLen; i++)
      if (_postArgs[i].key == name) return _postArgs[i].value;
    for (int i = 0; i < _currentArgCount; i++)
      if (_currentArgs[i].key == name) return _currentArgs[i].value;
    return kNone;
  }

 protected:
  size_t _currentClientWrite(const char* p, size_t n) override { return push(p, n); }
  size_t _currentClientWrite_P(PGM_P p, size_t n) override { return push(p, n); }

 private:
  struct Waiting {
    WiFiClient c;
    uint32_t since = 0;
  };
  Waiting wait_[3];
};
extern Web server;

struct Route {  // the tables are constant: they stay in the flash and cost no memory
  const char* uri;
  HTTPMethod method;
  void (*fn)();
};
extern const Route kProgramRoutes[];  // program.cpp; ends with a null uri

bool requireAuth();  // first line of every protected handler; false: already answered
void sendJson(int code, const String& body);
void sendOk();                                // {"ok":true}
void sendErr(int code, const String& text);   // {"ok":false,"error":"..."}

// A reply of any length in pieces of one network packet. Nothing written = nothing sent.
class Reply : public TextSink {
 public:
  explicit Reply(const char* type, const String& file = "") : type_(type), file_(file) {}  // file: as a download
  ~Reply();
  void write(const char* p, size_t n) override;
  void write(const String& s) { write(s.c_str(), s.length()); }

 private:
  void flush(bool last);
  static constexpr size_t kData = 1424, kHead = 5;  // "590\r\n" + data + "\r\n" + (at the end) "0\r\n\r\n" = 1436 bytes
  const char* type_;
  String file_;
  char* buf_ = nullptr;
  size_t n_ = 0;
  bool begun_ = false;
};
