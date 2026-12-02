// SPDX-License-Identifier: Apache-2.0
#include "log.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>

#include "fsutil.h"

namespace {
std::recursive_mutex gLock;
FILE* gFile = nullptr;
std::string gPath;
std::string gDir;
LogLevel gLevel = LOG_INFO;
LogMirror gMirror = nullptr;
std::deque<std::string> gRing;
std::vector<std::string> gPending;  // before logInit
unsigned long gSerial = 0;
size_t gBytes = 0;
unsigned long gStartMs = 0;

const size_t kRingMax = 600;
// Past this size the file is rotated to tachiyomi.log.1 and a new one
// started, so a long session cannot fill the SD card.
const size_t kMaxFileBytes = 4u * 1024u * 1024u;

char levelChar(LogLevel l) {
  switch (l) {
    case LOG_TRACE: return 'T';
    case LOG_DEBUG: return 'D';
    case LOG_INFO: return 'I';
    case LOG_WARN: return 'W';
    default: return 'E';
  }
}

unsigned long nowMs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (unsigned long)ts.tv_sec * 1000ul + (unsigned long)(ts.tv_nsec / 1000000);
}

void writeLine(const std::string& line) {
  if (!gFile) {
    if (gPending.size() < 2000) gPending.push_back(line);
    return;
  }
  fputs(line.c_str(), gFile);
  fputc('\n', gFile);
  fflush(gFile);
  gBytes += line.size() + 1;
  if (gBytes > kMaxFileBytes) {
    fclose(gFile);
    std::string old = gPath + ".1";
    remove(old.c_str());
    rename(gPath.c_str(), old.c_str());
    gFile = fopen(gPath.c_str(), "w");
    gBytes = 0;
    if (gFile) {
      fputs("(log rotated: earlier lines are in tachiyomi.log.1)\n", gFile);
      fflush(gFile);
    }
  }
}
}  // namespace

void logInit(const std::string& dir) {
  std::lock_guard<std::recursive_mutex> lk(gLock);
  if (gFile) return;
  if (gStartMs == 0) gStartMs = nowMs();
  gDir = dir;
  fsutil::mkdirs(dir);
  gPath = dir + "/tachiyomi.log";
  std::string prev = gPath + ".prev";
  remove(prev.c_str());
  rename(gPath.c_str(), prev.c_str());
  gFile = fopen(gPath.c_str(), "w");
  gBytes = 0;
  if (gFile) {
    for (auto& l : gPending) writeLine(l);
  }
  gPending.clear();
}

void logShutdown() {
  std::lock_guard<std::recursive_mutex> lk(gLock);
  if (gFile) {
    fflush(gFile);
    fsync(fileno(gFile));
    fclose(gFile);
    gFile = nullptr;
  }
}

void logSetLevel(LogLevel level) { gLevel = level; }
LogLevel logGetLevel() { return gLevel; }

void logWriteV(LogLevel level, const char* fmt, va_list ap) {
  if (level < gLevel) return;
  char msg[1200];
  vsnprintf(msg, sizeof(msg), fmt, ap);

  std::lock_guard<std::recursive_mutex> lk(gLock);
  if (gStartMs == 0) gStartMs = nowMs();
  unsigned long t = nowMs() - gStartMs;

  time_t wall = time(nullptr);
  struct tm tmv;
  localtime_r(&wall, &tmv);

  char line[1300];
  snprintf(line, sizeof(line), "%02d:%02d:%02d +%lu.%03lus [%c] %s", tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
           t / 1000, t % 1000, levelChar(level), msg);
  writeLine(line);

  gRing.emplace_back(line);
  while (gRing.size() > kRingMax) gRing.pop_front();
  gSerial++;

  if (gMirror) gMirror(level, line);
}

void logWrite(LogLevel level, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  logWriteV(level, fmt, ap);
  va_end(ap);
}

std::vector<std::string> logRecent(size_t max) {
  std::lock_guard<std::recursive_mutex> lk(gLock);
  std::vector<std::string> out;
  size_t start = gRing.size() > max ? gRing.size() - max : 0;
  for (size_t i = start; i < gRing.size(); i++) out.push_back(gRing[i]);
  return out;
}

unsigned long logSerial() { return gSerial; }

void logStage(const char* stage) {
  if (gDir.empty()) return;
  std::string p = gDir + "/stage.txt";
  FILE* f = fopen(p.c_str(), "w");
  if (!f) return;
  fprintf(f, "%s\n", stage);
  fflush(f);
  fsync(fileno(f));
  fclose(f);
}

void logSetMirror(LogMirror mirror) {
  std::lock_guard<std::recursive_mutex> lk(gLock);
  gMirror = mirror;
}

const std::string& logPath() { return gPath; }
const std::string& logDir() { return gDir; }
