// SPDX-License-Identifier: Apache-2.0
#include "fsutil.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fsutil {

bool exists(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0;
}

bool isDir(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool isFile(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

uint64_t fileSize(const std::string& path) {
  struct stat st;
  if (stat(path.c_str(), &st) != 0) return 0;
  return (uint64_t)st.st_size;
}

int64_t mtime(const std::string& path) {
  struct stat st;
  if (stat(path.c_str(), &st) != 0) return 0;
  return (int64_t)st.st_mtime;
}

bool mkdirs(const std::string& path) {
  if (path.empty()) return false;
  if (isDir(path)) return true;
  // Walk forward, skipping a device prefix such as "sdmc:/".
  size_t start = 0;
  size_t colon = path.find(":/");
  if (colon != std::string::npos) start = colon + 2;
  else if (path[0] == '/') start = 1;
  for (size_t i = start; i <= path.size(); i++) {
    if (i == path.size() || path[i] == '/') {
      std::string sub = path.substr(0, i);
      if (sub.empty() || isDir(sub)) continue;
      if (mkdir(sub.c_str(), 0777) != 0 && errno != EEXIST) return false;
    }
  }
  return isDir(path);
}

std::vector<Entry> list(const std::string& dir, bool withStat, bool hidden) {
  std::vector<Entry> out;
  DIR* d = opendir(dir.c_str());
  if (!d) return out;
  while (struct dirent* e = readdir(d)) {
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
    if (!hidden && e->d_name[0] == '.') continue;
    Entry en;
    en.name = e->d_name;
    bool known = false;
#ifdef DT_DIR
    if (e->d_type == DT_DIR) { en.isDir = true; known = true; }
    else if (e->d_type == DT_REG) { known = true; }
#endif
    if (!known || withStat) {
      struct stat st;
      if (stat(join(dir, en.name).c_str(), &st) == 0) {
        en.isDir = S_ISDIR(st.st_mode);
        en.size = (uint64_t)st.st_size;
        en.mtime = (int64_t)st.st_mtime;
      }
    }
    out.push_back(std::move(en));
  }
  closedir(d);
  return out;
}

bool readFile(const std::string& path, std::string& out, size_t maxBytes) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  out.clear();
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
    out.append(buf, n);
    if (out.size() > maxBytes) { fclose(f); return false; }
  }
  fclose(f);
  return true;
}

bool readFile(const std::string& path, std::vector<uint8_t>& out, size_t maxBytes) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz < 0 || (size_t)sz > maxBytes) { fclose(f); return false; }
  out.resize((size_t)sz);
  size_t got = sz > 0 ? fread(out.data(), 1, (size_t)sz, f) : 0;
  fclose(f);
  return got == (size_t)sz;
}

bool writeFileAtomic(const std::string& path, const std::string& data) {
  std::string tmp = path + ".tmp";
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
  ok = (fflush(f) == 0) && ok;
  fsync(fileno(f));
  fclose(f);
  if (!ok) { remove(tmp.c_str()); return false; }
  // FAT's rename does not replace an existing file: remove it first. The
  // .tmp file stays on disk until the rename, so the data is never lost.
  remove(path.c_str());
  return rename(tmp.c_str(), path.c_str()) == 0;
}

bool removeTree(const std::string& path) {
  if (!isDir(path)) return remove(path.c_str()) == 0;
  for (auto& e : list(path, false, true)) {
    removeTree(join(path, e.name));
  }
  return rmdir(path.c_str()) == 0;
}

bool renamePath(const std::string& from, const std::string& to) { return rename(from.c_str(), to.c_str()) == 0; }

std::string join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (a.back() == '/') return a + b;
  return a + "/" + b;
}

std::string parent(const std::string& path) {
  std::string p = path;
  while (p.size() > 1 && p.back() == '/') p.pop_back();
  size_t slash = p.find_last_of('/');
  if (slash == std::string::npos) return p;
  // Keep "sdmc:/" as the root.
  if (slash > 0 && p[slash - 1] == ':') return p.substr(0, slash + 1);
  if (slash == 0) return "/";
  return p.substr(0, slash);
}

std::string basename(const std::string& path) {
  std::string p = path;
  while (p.size() > 1 && p.back() == '/') p.pop_back();
  size_t slash = p.find_last_of('/');
  return slash == std::string::npos ? p : p.substr(slash + 1);
}

std::string stem(const std::string& path) {
  std::string b = basename(path);
  size_t dot = b.find_last_of('.');
  if (dot == std::string::npos || dot == 0) return b;
  return b.substr(0, dot);
}

std::string ext(const std::string& path) {
  std::string b = basename(path);
  size_t dot = b.find_last_of('.');
  if (dot == std::string::npos || dot == 0) return "";
  std::string e = b.substr(dot + 1);
  for (auto& c : e) c = (char)tolower((unsigned char)c);
  return e;
}

int naturalCompare(const std::string& a, const std::string& b) {
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[j];
    if (isdigit(ca) && isdigit(cb)) {
      size_t si = i, sj = j;
      while (si < a.size() && a[si] == '0') si++;
      while (sj < b.size() && b[sj] == '0') sj++;
      size_t ei = si, ej = sj;
      while (ei < a.size() && isdigit((unsigned char)a[ei])) ei++;
      while (ej < b.size() && isdigit((unsigned char)b[ej])) ej++;
      size_t la = ei - si, lb = ej - sj;
      if (la != lb) return la < lb ? -1 : 1;
      int c = a.compare(si, la, b, sj, lb);
      if (c != 0) return c < 0 ? -1 : 1;
      i = ei;
      j = ej;
      continue;
    }
    int la = tolower(ca), lb = tolower(cb);
    if (la != lb) return la < lb ? -1 : 1;
    i++;
    j++;
  }
  if (i < a.size()) return 1;
  if (j < b.size()) return -1;
  return 0;
}

bool naturalLess(const std::string& a, const std::string& b) { return naturalCompare(a, b) < 0; }

std::string sanitizeName(const std::string& name) {
  std::string out;
  for (char c : name) {
    if (strchr("<>:\"/\\|?*", c) || (unsigned char)c < 0x20) out += '_';
    else out += c;
  }
  while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  return out;
}

bool isImageExt(const std::string& e) {
  return e == "jpg" || e == "jpeg" || e == "png" || e == "webp" || e == "gif" || e == "bmp" || e == "jfif";
}

}  // namespace fsutil
