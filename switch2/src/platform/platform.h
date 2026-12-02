// SPDX-License-Identifier: Apache-2.0
// Platform layer. platform_switch2.cpp implements it for the console;
// platform_host.cpp implements it for the desktop development build.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace platform {

/// Before SDL starts: RomFS, the data directory tree, the log file, the crash
/// handler, the touch output range and the socket layer.
void earlyInit(int argc, char** argv);

/// After the SDL window exists: HOME/sleep hooks (NoSuspend focus handling),
/// diagnostics banner.
void postVideoInit();

/// Once per frame, before SDL_PollEvent: heartbeat, network log retries.
void pump();

/// True once the system asked the app to close (HOME -> Close, power off).
bool exitRequested();
/// While the HOME menu is open or the console sleeps. The app stops drawing,
/// stops decoding, and saves its state when this turns true.
bool inBackground();
/// Consumes the "came back from HOME/sleep" event.
bool takeResume();

/// Releases everything earlyInit/postVideoInit acquired. Call after SDL_Quit.
void shutdown();

/// sdmc:/switch/TachiyomiSY - settings, library, logs.
const std::string& dataDir();
/// Default manga storage root (sdmc:/Tachiyomi), same layout as Android's
/// Tachiyomi folder: local/, downloads/, autobackup/.
const std::string& defaultStorageDir();
/// Root shown by the file browser ("sdmc:/").
const std::string& fsRoot();

/// Blocking system keyboard. Returns false when cancelled.
bool showKeyboard(const char* header, const std::string& initial, std::string& out, size_t maxLen = 256);

/// Disables auto-dim/auto-sleep while reading when `on`.
void setKeepAwake(bool on);

void logMemory(const char* tag);

struct FontBlob {
  const void* data = nullptr;
  size_t size = 0;
  std::string name;
  int faceIndex = 0;
};
/// UI fonts in fallback order (latin+JP first, then CJK/KR, then symbols).
std::vector<FontBlob> uiFonts();

// --- status bar ---------------------------------------------------------
int batteryPercent();  ///< -1 when unknown
bool charging();
bool docked();
/// IPv4 address of the console on the LAN, "" when not connected.
std::string ipAddress();
/// 0..3 Wi-Fi bars, -1 when offline.
int wifiStrength();

// --- file transfer ------------------------------------------------------
enum class ServiceState { Off, Starting, Running, Error };

bool ftpSupported();
bool ftpStart();
void ftpStop();
ServiceState ftpState();
std::string ftpAddress();  ///< "ftp://192.168.1.5:1337"
std::string ftpError();

struct MtpStatus {
  ServiceState state = ServiceState::Off;
  std::string stateText;
  std::string error;
  std::string currentFile;
  bool toPc = false;
  uint64_t done = 0, total = 0;
  uint64_t bytesToPc = 0, bytesToSwitch = 0;
  uint32_t filesToPc = 0, filesToSwitch = 0;
  uint32_t usbSpeedMbps = 0;
  std::vector<std::string> recent;
};
bool mtpSupported();
bool mtpStart();
void mtpStop();
MtpStatus mtpStatus();

/// True while the UDP log mirror is sending.
bool netLogActive();

/// "Switch 2" or "Desktop".
const char* name();

}  // namespace platform
