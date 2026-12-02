// SPDX-License-Identifier: Apache-2.0
// UDP log mirror (see switch2_internal.h).
#include <switch.h>

#include <arpa/inet.h>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

#include "../../core/fsutil.h"
#include "../../core/log.h"
#include "switch2_internal.h"

namespace {
const unsigned short kPort = 6969;
const size_t kMaxQueue = 2000;
const size_t kMaxDatagram = 1200;

int gSock = -1;
std::atomic<bool> gRunning(false);
std::thread gThread;
std::mutex gLock;
std::condition_variable gCv;
std::deque<std::string> gQueue;
std::vector<sockaddr_in> gDest;
std::string gDataDir;
unsigned long gDropped = 0;

bool parseHost(const char* line, sockaddr_in& out) {
  char buf[128];
  snprintf(buf, sizeof(buf), "%s", line);
  // Trim whitespace and comments.
  char* p = buf;
  while (*p == ' ' || *p == '\t') p++;
  char* end = p + strlen(p);
  while (end > p && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
  if (*p == 0 || *p == '#') return false;
  unsigned port = kPort;
  if (char* colon = strchr(p, ':')) {
    *colon = 0;
    port = (unsigned)atoi(colon + 1);
    if (port == 0 || port > 65535) port = kPort;
  }
  in_addr a;
  if (inet_aton(p, &a) == 0) return false;
  memset(&out, 0, sizeof(out));
  out.sin_family = AF_INET;
  out.sin_port = htons((unsigned short)port);
  out.sin_addr = a;
  return true;
}

void sender() {
  while (gRunning) {
    std::string line;
    {
      std::unique_lock<std::mutex> lk(gLock);
      gCv.wait_for(lk, std::chrono::milliseconds(200), [] { return !gQueue.empty() || !gRunning; });
      if (gQueue.empty()) continue;
      line = std::move(gQueue.front());
      gQueue.pop_front();
    }
    if (line.size() > kMaxDatagram) line.resize(kMaxDatagram);
    for (auto& d : gDest) sendto(gSock, line.data(), line.size(), 0, (sockaddr*)&d, sizeof(d));
  }
}

void mirror(LogLevel, const char* line) {
  if (!gRunning) return;
  std::lock_guard<std::mutex> lk(gLock);
  if (gQueue.size() >= kMaxQueue) {
    gQueue.pop_front();
    gDropped++;
  }
  gQueue.emplace_back(std::string("[TSY] ") + line + "\n");
  gCv.notify_one();
}
}  // namespace

void netlogInit(const std::string& dataDir) {
  if (gRunning) return;
  gDataDir = dataDir;
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) {
    LOGW("netlog: socket() failed; SD log only");
    return;
  }
  int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  gSock = fd;

  gDest.clear();
  sockaddr_in b;
  memset(&b, 0, sizeof(b));
  b.sin_family = AF_INET;
  b.sin_port = htons(kPort);
  b.sin_addr.s_addr = INADDR_BROADCAST;
  gDest.push_back(b);
  if (FILE* f = fopen(fsutil::join(dataDir, "loghost.txt").c_str(), "r")) {
    char line[128];
    while (fgets(line, sizeof(line), f) && gDest.size() < 6) {
      sockaddr_in d;
      if (parseHost(line, d)) gDest.push_back(d);
    }
    fclose(f);
  }
  if (__nxlink_host.s_addr != 0) {
    sockaddr_in d = b;
    d.sin_addr = __nxlink_host;
    gDest.push_back(d);
  }

  gRunning = true;
  gThread = std::thread(sender);
  logSetMirror(mirror);
  for (auto& d : gDest) LOGI("netlog: sending to %s:%u", inet_ntoa(d.sin_addr), (unsigned)ntohs(d.sin_port));
}

void netlogPump() {
  static unsigned long reported = 0;
  if (gDropped != reported) {
    reported = gDropped;
    LOGD("netlog: %lu line(s) dropped (queue full)", reported);
  }
}

void netlogExit() {
  if (!gRunning) return;
  logSetMirror(nullptr);
  gRunning = false;
  gCv.notify_all();
  if (gThread.joinable()) gThread.join();
  if (gSock >= 0) close(gSock);
  gSock = -1;
}

bool netlogActive() { return gRunning; }
