// SPDX-License-Identifier: Apache-2.0
// TachiyomiSY for Nintendo Switch 2 - logging.
//
// Every line goes to <data>/logs/tachiyomi.log on the SD card and is flushed
// immediately, so the file is complete up to the last line before a crash.
// The previous session's file is kept as tachiyomi.log.prev. Lines are also
// kept in a small in-memory ring for the in-app log viewer and can be
// mirrored to the network (see platform.h).
#pragma once

#include <cstdarg>
#include <string>
#include <vector>

enum LogLevel {
  LOG_TRACE = 0,
  LOG_DEBUG = 1,
  LOG_INFO = 2,
  LOG_WARN = 3,
  LOG_ERROR = 4,
};

/// Opens the log file in `dir` (created if missing). Rotates the previous
/// session's log to .prev first. Safe to call once; lines logged before it
/// are buffered and written when the file opens.
void logInit(const std::string& dir);
void logShutdown();

void logSetLevel(LogLevel level);
LogLevel logGetLevel();

void logWrite(LogLevel level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void logWriteV(LogLevel level, const char* fmt, va_list ap);

/// The last `max` formatted lines, oldest first.
std::vector<std::string> logRecent(size_t max);
/// Bumps whenever a line is added (lets the log viewer refresh cheaply).
unsigned long logSerial();

/// Writes a one-line breadcrumb to <data>/logs/stage.txt with fsync. Used
/// around risky steps (startup, shutdown, applet transitions) so the last
/// stage reached survives a hard hang.
void logStage(const char* stage);

/// Optional mirror for every line (network log). Called with the formatted
/// line, without the trailing newline. Must not call logWrite itself.
typedef void (*LogMirror)(LogLevel level, const char* line);
void logSetMirror(LogMirror mirror);

/// Path of the current log file (empty before logInit).
const std::string& logPath();
const std::string& logDir();

#define LOGT(...) logWrite(LOG_TRACE, __VA_ARGS__)
#define LOGD(...) logWrite(LOG_DEBUG, __VA_ARGS__)
#define LOGI(...) logWrite(LOG_INFO, __VA_ARGS__)
#define LOGW(...) logWrite(LOG_WARN, __VA_ARGS__)
#define LOGE(...) logWrite(LOG_ERROR, __VA_ARGS__)
