// SPDX-License-Identifier: Apache-2.0
// Small filesystem helpers. Paths are plain strings ("sdmc:/..." on the
// console, normal POSIX paths on the desktop build).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace fsutil {

struct Entry {
  std::string name;
  bool isDir = false;
  uint64_t size = 0;
  int64_t mtime = 0;
};

bool exists(const std::string& path);
bool isDir(const std::string& path);
bool isFile(const std::string& path);
uint64_t fileSize(const std::string& path);
int64_t mtime(const std::string& path);

/// Creates every missing directory in `path`. True if it exists afterwards.
bool mkdirs(const std::string& path);

/// Lists a directory (no "." / ".."). `withStat` fills size/mtime (slower on
/// the SD card: one service call per entry). Hidden files (leading '.') are
/// skipped unless `hidden`.
std::vector<Entry> list(const std::string& dir, bool withStat = false, bool hidden = false);

bool readFile(const std::string& path, std::string& out, size_t maxBytes = 64u * 1024u * 1024u);
bool readFile(const std::string& path, std::vector<uint8_t>& out, size_t maxBytes = 256u * 1024u * 1024u);
/// Writes to path.tmp, flushes, then renames over `path`, so a crash or
/// power loss mid-write never leaves a truncated file behind.
bool writeFileAtomic(const std::string& path, const std::string& data);

bool removeTree(const std::string& path);
bool renamePath(const std::string& from, const std::string& to);

std::string join(const std::string& a, const std::string& b);
std::string parent(const std::string& path);
std::string basename(const std::string& path);
/// File name without its last extension.
std::string stem(const std::string& path);
/// Lower-case extension without the dot ("" when none).
std::string ext(const std::string& path);

/// Natural ("human") ordering, case-insensitive: "page 2" < "page 10".
bool naturalLess(const std::string& a, const std::string& b);
int naturalCompare(const std::string& a, const std::string& b);

/// Strips characters that FAT/exFAT reject from a single path component.
std::string sanitizeName(const std::string& name);

bool isImageExt(const std::string& ext);

}  // namespace fsutil
