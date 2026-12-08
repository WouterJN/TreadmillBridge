#pragma once
// The web pages live in web/ (index.html = dashboard, setup.html = Wi-Fi setup). scripts/embed_web.py gzips them
// into src/generated/webui_gz.h before every build; the browser unpacks them (Content-Encoding: gzip).
#include "generated/webui_gz.h"
