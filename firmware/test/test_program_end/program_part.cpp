#include <math.h>
#include <time.h>
#include "../../src/program.cpp"
// What POST /api/program/start does with a saved program.
bool startProgram(const char* text, String& err) {
  std::string e;
  if (!workout::parse(text, cfg.thresholdKmh, gProg, e)) return err = e.c_str(), false;
  return start(err);
}
