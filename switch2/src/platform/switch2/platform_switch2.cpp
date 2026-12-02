// SPDX-License-Identifier: Apache-2.0
// Switch 2 platform layer (libounce).
//
// HOME menu and sleep follow OpenHCL-Switch2's approach, which is known good
// on hardware:
//  - appletSetFocusHandlingMode(NoSuspend) keeps our threads alive while the
//    HOME menu is open, so a "Close Software" from HOME reaches our clean
//    exit path instead of killing a suspended process mid-write;
//  - an applet hook flips inBackground() on focus changes; the app then stops
//    drawing/decoding and saves its state;
//  - we never call appletMainLoop() ourselves: SDL's Switch video backend
//    already calls it inside SDL_PollEvent and turns an exit into SDL_QUIT.
//    Driving it twice crashes on exit.
//  - shutdown order: SDL_Quit first, then appletUnhook and the services.
#include "../platform.h"

#include <switch.h>

#include <SDL2/SDL.h>
#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>
#include <unistd.h>

#include "../../core/fsutil.h"
#include "../../core/log.h"
#include "switch2_internal.h"

#include "../../core/version.h"

namespace {
std::string gDataDir = "sdmc:/switch/TachiyomiSY";
std::string gStorageDir = "sdmc:/Tachiyomi";
std::string gFsRoot = "sdmc:/";

volatile bool gExitRequested = false;
volatile bool gInBackground = false;
volatile bool gResumePending = false;
AppletHookCookie gCookie;
bool gHooked = false;
bool gRomfs = false;
bool gHid = false;
bool gPl = false;
bool gPsm = false;
bool gNifm = false;
bool gSockets = false;
bool gKeepAwake = false;
u64 gTextBase = 0;
u64 gTextSize = 0;

void onApplet(AppletHookType hook, void*) {
  switch (hook) {
    case AppletHookType_OnExitRequest:
      // Do not log from here with heavy work; just flag it.
      gExitRequested = true;
      logWrite(LOG_INFO, "applet: exit requested by the system");
      break;
    case AppletHookType_OnFocusState:
    case AppletHookType_OnResume: {
      AppletFocusState st = appletGetFocusState();
      if (st == AppletFocusState_Background) {
        if (!gInBackground) {
          gInBackground = true;
          logStage("background");
          logWrite(LOG_INFO, "applet: entered background (HOME menu or sleep)");
        }
      } else if (st == AppletFocusState_InFocus) {
        if (gInBackground) {
          gInBackground = false;
          gResumePending = true;
          logStage("foreground");
          logWrite(LOG_INFO, "applet: back in focus%s", hook == AppletHookType_OnResume ? " (woke from sleep)" : "");
        }
      }
      // OutOfFocus = a library applet (keyboard, error) is on top: keep the
      // current state so we do not unfreeze behind it.
      break;
    }
    case AppletHookType_OnOperationMode:
      logWrite(LOG_INFO, "applet: operation mode %s",
               appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld");
      break;
    case AppletHookType_OnPerformanceMode:
      logWrite(LOG_DEBUG, "applet: performance mode changed");
      break;
    default:
      break;
  }
}

bool markerExists(const char* name) { return fsutil::exists(fsutil::join(gDataDir, name)); }

void findTextSegment() {
  MemoryInfo info;
  u32 page = 0;
  if (R_SUCCEEDED(svcQueryMemory(&info, &page, (u64)(uintptr_t)&findTextSegment))) {
    gTextBase = info.addr;
    gTextSize = info.size;
  }
}
}  // namespace

// ---------------------------------------------------------------------------
// Crash handler. libounce calls __libnx_exception_handler on a CPU exception
// (bad pointer, misaligned access, abort). We write a report to
// <data>/logs/crash-<time>.txt with the registers and a frame-pointer
// backtrace, as offsets into the NRO's .text, so
// scripts/symbolize-crash.py can turn them into file:line with the ELF.
// It uses the raw FS service, not stdio: the crash may have happened while
// newlib held its locks.
extern "C" {
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

static char gCrashBuf[8192];

static void crashAppend(size_t* len, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void crashAppend(size_t* len, const char* fmt, ...) {
  if (*len >= sizeof(gCrashBuf) - 1) return;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(gCrashBuf + *len, sizeof(gCrashBuf) - *len, fmt, ap);
  va_end(ap);
  if (n > 0) *len += (size_t)n;
  if (*len > sizeof(gCrashBuf) - 1) *len = sizeof(gCrashBuf) - 1;
}

static bool inText(u64 a) { return gTextBase && a >= gTextBase && a < gTextBase + gTextSize; }

void __libnx_exception_handler(ThreadExceptionDump* ctx) {
  size_t len = 0;
  const char* desc = "unknown";
  switch (ctx->error_desc) {
    case ThreadExceptionDesc_InstructionAbort: desc = "instruction abort"; break;
    case ThreadExceptionDesc_MisalignedPC: desc = "misaligned PC"; break;
    case ThreadExceptionDesc_MisalignedSP: desc = "misaligned SP"; break;
    case ThreadExceptionDesc_SError: desc = "SError"; break;
    case ThreadExceptionDesc_BadSVC: desc = "bad SVC"; break;
    case ThreadExceptionDesc_Trap: desc = "trap"; break;
    case ThreadExceptionDesc_Other: desc = "data abort / other"; break;
  }
  crashAppend(&len, "TachiyomiSY Switch 2 crash report\nversion %s built %s %s\n", TSY_VERSION, __DATE__, __TIME__);
  crashAppend(&len, "exception: 0x%x (%s)\n", ctx->error_desc, desc);
  crashAppend(&len, "text base: 0x%016lx size 0x%lx\n", (unsigned long)gTextBase, (unsigned long)gTextSize);
  u64 pc = ctx->pc.x, lr = ctx->lr.x;
  crashAppend(&len, "pc: 0x%016lx%s", (unsigned long)pc, inText(pc) ? "" : " (outside .text)");
  if (inText(pc)) crashAppend(&len, "  [text+0x%lx]", (unsigned long)(pc - gTextBase));
  crashAppend(&len, "\nlr: 0x%016lx", (unsigned long)lr);
  if (inText(lr)) crashAppend(&len, "  [text+0x%lx]", (unsigned long)(lr - gTextBase));
  crashAppend(&len, "\nsp: 0x%016lx  fp: 0x%016lx\nfar: 0x%016lx  esr: 0x%08x\n", (unsigned long)ctx->sp.x,
              (unsigned long)ctx->fp.x, (unsigned long)ctx->far.x, ctx->esr);
  for (int i = 0; i < 29; i++) {
    crashAppend(&len, "x%-2d 0x%016lx%s", i, (unsigned long)ctx->cpu_gprs[i].x, (i % 3 == 2) ? "\n" : "  ");
  }
  crashAppend(&len, "\nbacktrace (frame pointers):\n");
  if (inText(pc)) crashAppend(&len, "  #0 text+0x%lx\n", (unsigned long)(pc - gTextBase));
  if (inText(lr)) crashAppend(&len, "  #1 text+0x%lx\n", (unsigned long)(lr - gTextBase));
  u64 fp = ctx->fp.x;
  u64 sp = ctx->sp.x;
  for (int depth = 2; depth < 40; depth++) {
    // Only follow frames that look like they are on this thread's stack.
    if (fp == 0 || (fp & 0xf) != 0 || fp < sp || fp > sp + 0x200000) break;
    u64* frame = (u64*)(uintptr_t)fp;
    u64 next = frame[0];
    u64 ret = frame[1];
    if (inText(ret)) crashAppend(&len, "  #%d text+0x%lx\n", depth, (unsigned long)(ret - gTextBase));
    else crashAppend(&len, "  #%d 0x%016lx\n", depth, (unsigned long)ret);
    if (next <= fp) break;
    fp = next;
  }
  crashAppend(&len, "\nThe session log (logs/tachiyomi.log) ends at the last line before the crash.\n");

  FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
  if (fs) {
    char path[160];
    snprintf(path, sizeof(path), "/switch/TachiyomiSY/logs/crash-%lu.txt", (unsigned long)time(nullptr));
    fsFsCreateFile(fs, path, 0, 0);
    FsFile f;
    if (R_SUCCEEDED(fsFsOpenFile(fs, path, FsOpenMode_Write | FsOpenMode_Append, &f))) {
      fsFileWrite(&f, 0, gCrashBuf, len, FsWriteOption_Flush);
      fsFileClose(&f);
    }
    // Also a fixed name, so "the last crash" is always in the same place.
    const char* last = "/switch/TachiyomiSY/logs/last-crash.txt";
    fsFsDeleteFile(fs, last);
    fsFsCreateFile(fs, last, 0, 0);
    if (R_SUCCEEDED(fsFsOpenFile(fs, last, FsOpenMode_Write | FsOpenMode_Append, &f))) {
      fsFileWrite(&f, 0, gCrashBuf, len, FsWriteOption_Flush);
      fsFileClose(&f);
    }
    fsFsCommit(fs);
  }
}
}  // extern "C"

namespace platform {

void earlyInit(int, char**) {
  findTextSegment();
  fsutil::mkdirs(gDataDir);
  std::string logs = fsutil::join(gDataDir, "logs");
  logInit(logs);
  if (markerExists("debug.txt")) {
    logSetLevel(LOG_TRACE);
    LOGI("debug.txt found: trace logging enabled");
  } else {
    logSetLevel(LOG_DEBUG);
  }
  LOGI("TachiyomiSY Switch 2 %s (built %s %s)", TSY_VERSION, __DATE__, __TIME__);
  LOGI("text segment 0x%lx (+0x%lx)", (unsigned long)gTextBase, (unsigned long)gTextSize);
  logStage("early-init");

  // running.flag survives only when the previous session never reached its
  // clean exit (crash, hang, power loss).
  std::string flag = fsutil::join(gDataDir, "running.flag");
  if (fsutil::exists(flag)) {
    std::string unclean = fsutil::join(logs, "unclean-exit.txt");
    remove(unclean.c_str());
    rename(flag.c_str(), unclean.c_str());
    LOGW("previous session did not exit cleanly; see logs/tachiyomi.log.prev and any crash-*.txt");
  }
  if (FILE* f = fopen(flag.c_str(), "w")) {
    fputs("running\n", f);
    fclose(f);
  }

  Result rc = romfsInit();
  gRomfs = R_SUCCEEDED(rc);
  if (!gRomfs) LOGW("romfsInit failed (0x%x)", rc);

  fsutil::mkdirs(gStorageDir);
  fsutil::mkdirs(fsutil::join(gStorageDir, "local"));
  fsutil::mkdirs(fsutil::join(gStorageDir, "downloads"));
  fsutil::mkdirs(fsutil::join(gStorageDir, "autobackup"));

  // devkitPro's SDL touch driver divides by a hard-coded 1280x720, and the
  // Switch 2 panel is 1080p. Pin HID's touch output range to 1280x720 before
  // SDL initializes the touch screen, or every tap lands in the wrong place
  // (found by the Furnace port).
  gHid = R_SUCCEEDED(hidInitialize());
  rc = hidSetTouchScreenOutputRanges(1280, 720);
  if (R_FAILED(rc)) LOGW("hidSetTouchScreenOutputRanges failed (0x%x)", rc);

  gPl = R_SUCCEEDED(plInitialize(PlServiceType_User));
  if (!gPl) LOGW("plInitialize failed: system fonts unavailable");
  gPsm = R_SUCCEEDED(psmInitialize());
  gNifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));

  // One owner for the BSD socket layer: the log mirror, ftpd and any future
  // HTTP client share it. Buffer sizes are ftpd's.
  static const SocketInitConfig cfg = {
      .tcp_tx_buf_size = 8 * 0x8000,
      .tcp_rx_buf_size = 8 * 0x8000,
      .tcp_tx_buf_max_size = 16 * 0x8000,
      .tcp_rx_buf_max_size = 16 * 0x8000,
      .udp_tx_buf_size = 0x2400,
      .udp_rx_buf_size = 0xA500,
      .sb_efficiency = 8,
      .num_bsd_sessions = 3,
      .bsd_service_type = BsdServiceType_User,
  };
  rc = socketInitialize(&cfg);
  gSockets = R_SUCCEEDED(rc);
  if (!gSockets) LOGW("socketInitialize failed (0x%x): network features disabled", rc);
  if (gSockets && !markerExists("nonet.txt")) netlogInit(gDataDir);

  logMemory("early-init");
}

void postVideoInit() {
  s32 w = 0, h = 0;
  appletGetDefaultDisplayResolution(&w, &h);
  LOGI("applet type %d, operation mode %s, focus %d, display %dx%d", (int)appletGetAppletType(),
       appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld", (int)appletGetFocusState(), w,
       h);
  if (appletGetAppletType() != AppletType_Application && appletGetAppletType() != AppletType_SystemApplication) {
    LOGW("running as an applet (album/hbmenu applet mode): memory is limited; launch through a title for more");
  }
  if (markerExists("nohook.txt")) {
    LOGI("nohook.txt: standard suspend on HOME (no focus hook)");
    return;
  }
  Result rc = appletSetFocusHandlingMode(AppletFocusHandlingMode_NoSuspend);
  LOGI("focus handling NoSuspend rc=0x%x", rc);
  appletHook(&gCookie, onApplet, nullptr);
  gHooked = true;
  logStage("running");
}

void pump() {
  netlogPump();
  static u64 last = 0;
  static unsigned long frames = 0;
  frames++;
  u64 now = armGetSystemTick();
  u64 freq = armGetSystemTickFreq();
  if (last == 0) last = now;
  // A heartbeat in the log every 60 s: proves the main loop was alive and
  // shows memory use creeping up over a long reading session.
  if (now - last >= freq * 60ull) {
    last = now;
    u64 used = 0, total = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    LOGD("alive frames=%lu mem=%lluMB/%lluMB bg=%d", frames, (unsigned long long)(used >> 20),
         (unsigned long long)(total >> 20), (int)gInBackground);
  }
}

bool exitRequested() { return gExitRequested; }
bool inBackground() { return gInBackground; }
bool takeResume() {
  if (!gResumePending) return false;
  gResumePending = false;
  return true;
}

void shutdown() {
  logStage("shutdown");
  LOGI("platform shutdown");
  if (gKeepAwake) setKeepAwake(false);
  ftpStop();
  mtpStop();
  if (gHooked) {
    appletUnhook(&gCookie);
    gHooked = false;
  }
  netlogExit();
  if (gSockets) socketExit();
  if (gNifm) nifmExit();
  if (gPsm) psmExit();
  if (gPl) plExit();
  if (gHid) hidExit();
  if (gRomfs) romfsExit();
  remove(fsutil::join(gDataDir, "running.flag").c_str());
  LOGI("clean exit");
  logStage("exited cleanly");
  logShutdown();
}

const std::string& dataDir() { return gDataDir; }
const std::string& defaultStorageDir() { return gStorageDir; }
const std::string& fsRoot() { return gFsRoot; }

bool showKeyboard(const char* header, const std::string& initial, std::string& out, size_t maxLen) {
  SwkbdConfig cfg;
  Result rc = swkbdCreate(&cfg, 0);
  if (R_FAILED(rc)) {
    LOGW("swkbdCreate failed (0x%x)", rc);
    return false;
  }
  swkbdConfigMakePresetDefault(&cfg);
  swkbdConfigSetType(&cfg, SwkbdType_Normal);
  if (header && *header) {
    swkbdConfigSetHeaderText(&cfg, header);
    swkbdConfigSetGuideText(&cfg, header);
  }
  swkbdConfigSetInitialText(&cfg, initial.c_str());
  swkbdConfigSetStringLenMax(&cfg, (u32)maxLen);
  swkbdConfigSetBlurBackground(&cfg, 1);
  std::vector<char> buf(maxLen * 4 + 4, 0);
  LOGD("keyboard open (%s)", header ? header : "");
  rc = swkbdShow(&cfg, buf.data(), buf.size());
  swkbdClose(&cfg);
  // The keyboard applet can leave the display in its dimmed state (seen in
  // the Furnace port); reset the window brightness.
  if (SDL_Window* w = SDL_GL_GetCurrentWindow()) SDL_SetWindowBrightness(w, 1.0f);
  if (R_FAILED(rc)) {
    LOGD("keyboard cancelled (0x%x)", rc);
    return false;
  }
  out = buf.data();
  return true;
}

void setKeepAwake(bool on) {
  if (on == gKeepAwake) return;
  gKeepAwake = on;
  Result rc = appletSetMediaPlaybackState(on);
  LOGD("keep awake %s (0x%x)", on ? "on" : "off", rc);
}

void logMemory(const char* tag) {
  u64 used = 0, total = 0;
  svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
  svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
  LOGI("mem %s: used %llu MB of %llu MB", tag, (unsigned long long)(used >> 20), (unsigned long long)(total >> 20));
}

std::vector<FontBlob> uiFonts() {
  std::vector<FontBlob> out;
  // A font dropped into the data folder wins (e.g. a font with full CJK
  // coverage in one file).
  static std::vector<uint8_t> custom;
  std::string customPath = fsutil::join(gDataDir, "font.ttf");
  if (custom.empty() && fsutil::isFile(customPath)) fsutil::readFile(customPath, custom);
  if (!custom.empty()) out.push_back({custom.data(), custom.size(), "font.ttf", 0});
  if (!gPl) return out;
  const struct {
    PlSharedFontType type;
    const char* name;
  } order[] = {
      {PlSharedFontType_Standard, "standard"},
      {PlSharedFontType_ChineseSimplified, "zh-hans"},
      {PlSharedFontType_ExtChineseSimplified, "zh-hans-ext"},
      {PlSharedFontType_ChineseTraditional, "zh-hant"},
      {PlSharedFontType_KO, "ko"},
      {PlSharedFontType_NintendoExt, "nintendo-ext"},
  };
  for (auto& o : order) {
    PlFontData fd;
    if (R_SUCCEEDED(plGetSharedFontByType(&fd, o.type)) && fd.address && fd.size) {
      out.push_back({fd.address, fd.size, o.name, 0});
    }
  }
  return out;
}

int batteryPercent() {
  u32 p = 0;
  if (!gPsm || R_FAILED(psmGetBatteryChargePercentage(&p))) return -1;
  return (int)p;
}

bool charging() {
  PsmChargerType t;
  if (!gPsm || R_FAILED(psmGetChargerType(&t))) return false;
  return t != PsmChargerType_Unconnected;
}

bool docked() { return appletGetOperationMode() == AppletOperationMode_Console; }

std::string ipAddress() {
  u32 addr = 0;
  if (gNifm && R_SUCCEEDED(nifmGetCurrentIpAddress(&addr)) && addr != 0) {
    struct in_addr a;
    a.s_addr = addr;
    return inet_ntoa(a);
  }
  return "";
}

int wifiStrength() {
  if (!gNifm) return -1;
  NifmInternetConnectionType type;
  u32 strength = 0;
  NifmInternetConnectionStatus status;
  if (R_FAILED(nifmGetInternetConnectionStatus(&type, &strength, &status))) return -1;
  if (status != NifmInternetConnectionStatus_Connected) return -1;
  if (type == NifmInternetConnectionType_Ethernet) return 3;
  return (int)(strength > 3 ? 3 : strength);
}

bool netLogActive() { return netlogActive(); }

const char* name() { return "Switch 2"; }

}  // namespace platform
