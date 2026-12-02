// SPDX-License-Identifier: Apache-2.0
// In-app FTP server (mtheall's ftpd, public domain, as modified for
// OunceShell) and MTP responder (OunceMTP, ISC). Both serve sdmc:/ and run on
// worker threads, so the UI keeps drawing. The approach - one socket owner,
// ftpd restarted when the network drops, MTP over usb:ds - follows the
// Furnace Switch 2 port.
#include <switch.h>

#include <arpa/inet.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <unistd.h>

#include "../../core/log.h"
#include "../platform.h"
#include "ftpd/ftp.h"
#include "mtp/mtp.h"
#include "mtp/status.h"
#include "mtp/transport.h"

namespace {
// ---- FTP ------------------------------------------------------------------
std::thread gFtpThread;
std::atomic<bool> gFtpStop(false);
std::atomic<int> gFtpState((int)platform::ServiceState::Off);
std::mutex gFtpLock;
std::string gFtpAddr;
std::string gFtpErr;

void ftpSetError(const char* e) {
  std::lock_guard<std::mutex> lk(gFtpLock);
  gFtpErr = e;
  gFtpState = (int)platform::ServiceState::Error;
  LOGW("ftp: %s", e);
}

void ftpMain() {
  std::string ip = platform::ipAddress();
  if (ip.empty()) {
    ftpSetError("Not connected to a network. Connect to Wi-Fi in System Settings.");
    return;
  }
  if (ftp_init() != 0) {
    ftpSetError("Could not start the FTP server (port 1337 in use?)");
    return;
  }
  {
    std::lock_guard<std::mutex> lk(gFtpLock);
    gFtpAddr = "ftp://" + ip + ":" + std::to_string(FTP_LISTEN_PORT);
    gFtpErr.clear();
  }
  gFtpState = (int)platform::ServiceState::Running;
  LOGI("ftp: listening on %s:%d", ip.c_str(), FTP_LISTEN_PORT);
  while (!gFtpStop) {
    loop_status_t st = ftp_loop();
    if (st == LOOP_EXIT) break;
    if (st == LOOP_RESTART) {
      // Wi-Fi dropped (or the console slept). Wait for an address, rebind.
      LOGW("ftp: network lost; waiting to restart");
      ftp_exit();
      gFtpState = (int)platform::ServiceState::Starting;
      while (!gFtpStop && platform::ipAddress().empty()) usleep(500000);
      if (gFtpStop) break;
      if (ftp_init() != 0) {
        usleep(1000000);
        continue;
      }
      std::string nip = platform::ipAddress();
      {
        std::lock_guard<std::mutex> lk(gFtpLock);
        gFtpAddr = "ftp://" + nip + ":" + std::to_string(FTP_LISTEN_PORT);
      }
      gFtpState = (int)platform::ServiceState::Running;
      LOGI("ftp: restarted on %s", nip.c_str());
    }
    usleep(1000);
  }
  ftp_exit();
  if (gFtpState != (int)platform::ServiceState::Error) gFtpState = (int)platform::ServiceState::Off;
  LOGI("ftp: stopped");
}

// ---- MTP ------------------------------------------------------------------
std::thread gMtpThread;
volatile int gMtpStopFlag = 0;
std::atomic<bool> gMtpRunning(false);
std::atomic<bool> gMtpLive(false);
bool gMtpStatusReady = false;
std::string gMtpErr;

void mtpMain() {
  mtp_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.root_path = "sdmc:/";
  cfg.storage_desc = "SD Card";
  cfg.manufacturer = "TachiyomiSY";
  cfg.model = "Nintendo Switch 2";
  cfg.friendly_name = "Nintendo Switch 2";
  cfg.version = "1.0";
  cfg.serial = "TACHIYOMISY2";
  cfg.stop = &gMtpStopFlag;
  tp_set_stop_flag(&gMtpStopFlag);
  if (!mtp_init(&cfg)) {
    gMtpErr = "Not enough memory for the MTP buffers";
    status_set_error("%s", gMtpErr.c_str());
    gMtpLive = false;
    return;
  }
  tp_set_serial("TACHIYOMISY2");
  int r = tp_init();
  if (r != TP_OK) {
    char buf[160];
    snprintf(buf, sizeof(buf), "USB setup failed (%s, %04x-%04x)", tp_last_step(),
             (unsigned)(tp_last_result() >> 16), (unsigned)(tp_last_result() & 0xffff));
    gMtpErr = buf;
    status_set_error("%s", buf);
    LOGW("mtp: %s", buf);
    mtp_exit();
    gMtpLive = false;
    return;
  }
  gMtpRunning = true;
  LOGI("mtp: responder started");
  mtp_run();
  LOGI("mtp: responder stopped");
  tp_exit();
  mtp_exit();
  gMtpRunning = false;
  gMtpLive = false;
}
}  // namespace

namespace platform {

bool ftpSupported() { return true; }

bool ftpStart() {
  auto st = (ServiceState)gFtpState.load();
  if (st == ServiceState::Running || st == ServiceState::Starting) return true;
  if (gFtpThread.joinable()) gFtpThread.join();
  gFtpStop = false;
  gFtpState = (int)ServiceState::Starting;
  gFtpThread = std::thread(ftpMain);
  return true;
}

void ftpStop() {
  if (!gFtpThread.joinable()) return;
  gFtpStop = true;
  gFtpThread.join();
  gFtpStop = false;
  if (gFtpState != (int)ServiceState::Error) gFtpState = (int)ServiceState::Off;
}

ServiceState ftpState() { return (ServiceState)gFtpState.load(); }

std::string ftpAddress() {
  std::lock_guard<std::mutex> lk(gFtpLock);
  return gFtpAddr;
}

std::string ftpError() {
  std::lock_guard<std::mutex> lk(gFtpLock);
  return gFtpErr;
}

bool mtpSupported() { return true; }

bool mtpStart() {
  if (gMtpRunning || gMtpLive) return true;
  if (gMtpThread.joinable()) gMtpThread.join();
  if (!gMtpStatusReady) {
    status_init();
    gMtpStatusReady = true;
  }
  gMtpErr.clear();
  gMtpStopFlag = 0;
  gMtpLive = true;
  gMtpThread = std::thread(mtpMain);
  return true;
}

void mtpStop() {
  gMtpStopFlag = 1;
  if (gMtpThread.joinable()) gMtpThread.join();
  gMtpRunning = false;
  gMtpLive = false;
}

MtpStatus mtpStatus() {
  MtpStatus out;
  if (!gMtpStatusReady) return out;
  app_status_t s;
  status_snapshot(&s);
  if (!gMtpLive && !gMtpRunning) {
    out.state = gMtpErr.empty() ? ServiceState::Off : ServiceState::Error;
  } else {
    out.state = s.state == ST_ERROR ? ServiceState::Error
                : s.state == ST_STARTING ? ServiceState::Starting
                                         : ServiceState::Running;
  }
  switch (s.state) {
    case ST_STARTING: out.stateText = "Starting"; break;
    case ST_WAITING_CABLE: out.stateText = "Waiting for a USB cable / computer"; break;
    case ST_CONNECTED: out.stateText = "Connected"; break;
    case ST_SESSION: out.stateText = "Connected - idle"; break;
    case ST_TRANSFER: out.stateText = "Transferring"; break;
    case ST_ERROR: out.stateText = "Error"; break;
  }
  out.error = s.error[0] ? s.error : gMtpErr;
  out.currentFile = s.name;
  out.toPc = s.dir == DIR_TO_PC;
  out.done = s.done;
  out.total = s.total;
  out.bytesToPc = s.bytes_to_pc;
  out.bytesToSwitch = s.bytes_to_switch;
  out.filesToPc = s.files_to_pc;
  out.filesToSwitch = s.files_to_switch;
  out.usbSpeedMbps = s.usb_speed_mps;
  uint32_t n = s.log_head < STATUS_LOG_LINES ? s.log_head : STATUS_LOG_LINES;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t idx = (s.log_head - n + i) % STATUS_LOG_LINES;
    out.recent.push_back(s.log[idx]);
  }
  return out;
}

}  // namespace platform

// ftpd's console hooks: there is no text console, so route to the log.
extern "C" void console_init(void) {}
extern "C" void console_set_status(const char*, ...) {}
extern "C" void console_print(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  char buf[512];
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  // Strip ANSI colour codes ftpd adds.
  std::string s;
  for (const char* p = buf; *p; p++) {
    if (*p == '\x1b') {
      while (*p && *p != 'm') p++;
      if (!*p) break;
      continue;
    }
    if (*p != '\n') s += *p;
  }
  if (!s.empty()) logWrite(LOG_TRACE, "ftpd: %s", s.c_str());
}
extern "C" void debug_print(const char*, ...) {}
extern "C" void console_render(void) {}
