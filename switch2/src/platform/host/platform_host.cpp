// SPDX-License-Identifier: Apache-2.0
// Desktop development build of the platform layer. The SD card is emulated
// by ./sdmc next to the working directory (override with TSY_SDMC). FTP/MTP
// are console-only.
#include "../platform.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <signal.h>

#include "../../core/fsutil.h"
#include "../../core/log.h"

namespace {
std::string gRoot;
std::string gDataDir;
std::string gStorage;
volatile bool gExit = false;
std::vector<std::vector<uint8_t>> gFontData;

void onSignal(int) { gExit = true; }
}  // namespace

namespace platform {

void earlyInit(int, char**) {
  const char* env = getenv("TSY_SDMC");
  gRoot = env ? env : "sdmc";
  if (!gRoot.empty() && gRoot.back() != '/') gRoot += "/";
  gDataDir = gRoot + "switch/TachiyomiSY";
  gStorage = gRoot + "Tachiyomi";
  fsutil::mkdirs(gDataDir);
  logInit(fsutil::join(gDataDir, "logs"));
  logSetLevel(fsutil::exists(fsutil::join(gDataDir, "debug.txt")) ? LOG_TRACE : LOG_DEBUG);
  LOGI("TachiyomiSY desktop build, SD root %s", gRoot.c_str());
  fsutil::mkdirs(fsutil::join(gStorage, "local"));
  fsutil::mkdirs(fsutil::join(gStorage, "downloads"));
  fsutil::mkdirs(fsutil::join(gStorage, "autobackup"));
  signal(SIGINT, onSignal);
}

void postVideoInit() {}
void pump() {}
bool exitRequested() { return gExit; }
bool inBackground() { return false; }
bool takeResume() { return false; }

void shutdown() {
  LOGI("clean exit");
  logShutdown();
}

const std::string& dataDir() { return gDataDir; }
const std::string& defaultStorageDir() { return gStorage; }
const std::string& fsRoot() { return gRoot; }

bool showKeyboard(const char* header, const std::string& initial, std::string& out, size_t) {
  // No system keyboard on the desktop: read a line from the terminal when
  // one is attached, otherwise auto-fill.
  if (getenv("TSY_KEYBOARD_STDIN")) {
    fprintf(stderr, "%s [%s]: ", header ? header : "Input", initial.c_str());
    char buf[512];
    if (!fgets(buf, sizeof(buf), stdin)) return false;
    std::string s = buf;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    out = s.empty() ? initial : s;
    return true;
  }
  static int n = 1;
  out = initial.empty() ? "New folder " + std::to_string(n++) : initial;
  return true;
}

void setKeepAwake(bool on) { SDL_EnableScreenSaver(); if (on) SDL_DisableScreenSaver(); }
void logMemory(const char* tag) { LOGD("mem %s: (not tracked on desktop)", tag); }

std::vector<FontBlob> uiFonts() {
  std::vector<FontBlob> out;
  if (gFontData.empty()) {
    std::vector<std::string> candidates;
    if (const char* f = getenv("TSY_FONT")) candidates.push_back(f);
    candidates.push_back(fsutil::join(gDataDir, "font.ttf"));
    candidates.push_back("/System/Library/Fonts/Supplemental/Arial Unicode.ttf");
    candidates.push_back("/System/Library/Fonts/Helvetica.ttc");
    candidates.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/TTF/DejaVuSans.ttf");
    candidates.push_back("/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc");
    candidates.push_back("/System/Library/Fonts/AppleSDGothicNeo.ttc");
    for (auto& c : candidates) {
      std::vector<uint8_t> d;
      if (fsutil::isFile(c) && fsutil::readFile(c, d)) gFontData.push_back(std::move(d));
    }
  }
  for (auto& d : gFontData) out.push_back({d.data(), d.size(), "host", 0});
  return out;
}

int batteryPercent() {
  int pct = -1;
  SDL_GetPowerInfo(nullptr, &pct);
  return pct;
}
bool charging() {
  SDL_PowerState s = SDL_GetPowerInfo(nullptr, nullptr);
  return s == SDL_POWERSTATE_CHARGING || s == SDL_POWERSTATE_CHARGED;
}
bool docked() { return true; }
std::string ipAddress() { return ""; }
int wifiStrength() { return 3; }

bool ftpSupported() { return false; }
bool ftpStart() { return false; }
void ftpStop() {}
ServiceState ftpState() { return ServiceState::Off; }
std::string ftpAddress() { return ""; }
std::string ftpError() { return "FTP runs on the console only."; }

bool mtpSupported() { return false; }
bool mtpStart() { return false; }
void mtpStop() {}
MtpStatus mtpStatus() {
  MtpStatus s;
  s.error = "MTP runs on the console only.";
  return s;
}

bool netLogActive() { return false; }
const char* name() { return "Desktop"; }

}  // namespace platform
