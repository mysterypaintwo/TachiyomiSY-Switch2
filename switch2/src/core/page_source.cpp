// SPDX-License-Identifier: Apache-2.0
#include "page_source.h"

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <cstring>
#include <map>

#include "fsutil.h"
#include "log.h"

namespace {

bool imageName(const std::string& n) {
  if (n.empty() || n.back() == '/') return false;
  // macOS resource forks and hidden files are not pages.
  if (n.find("__MACOSX/") != std::string::npos) return false;
  std::string base = fsutil::basename(n);
  if (base.empty() || base[0] == '.') return false;
  return fsutil::isImageExt(fsutil::ext(base));
}

class DirSource : public PageSource {
 public:
  bool open(const std::string& path, std::string& err) {
    path_ = path;
    for (auto& e : fsutil::list(path, false, false)) {
      if (!e.isDir && imageName(e.name)) names_.push_back(e.name);
    }
    std::sort(names_.begin(), names_.end(), fsutil::naturalLess);
    if (names_.empty()) {
      err = "No images in this folder";
      return false;
    }
    return true;
  }
  bool read(int i, std::vector<uint8_t>& out, std::string& err) override {
    if (i < 0 || i >= count()) return false;
    if (!fsutil::readFile(fsutil::join(path_, names_[i]), out)) {
      err = "Could not read " + names_[i];
      return false;
    }
    return true;
  }
};

struct archive* openArchive(const std::string& path) {
  struct archive* a = archive_read_new();
  archive_read_support_filter_all(a);
  archive_read_support_format_zip(a);
  archive_read_support_format_rar(a);
  archive_read_support_format_rar5(a);
  archive_read_support_format_7zip(a);
  archive_read_support_format_tar(a);
  if (archive_read_open_filename(a, path.c_str(), 256 * 1024) != ARCHIVE_OK) {
    LOGW("archive: open %s: %s", path.c_str(), archive_error_string(a));
    archive_read_free(a);
    return nullptr;
  }
  return a;
}

bool readEntry(struct archive* a, int64_t size, std::vector<uint8_t>& out) {
  out.clear();
  if (size > 0 && size < 512ll * 1024 * 1024) out.reserve((size_t)size);
  uint8_t buf[64 * 1024];
  la_ssize_t n;
  while ((n = archive_read_data(a, buf, sizeof(buf))) > 0) out.insert(out.end(), buf, buf + n);
  return n == 0;
}

class ArchiveSource : public PageSource {
 public:
  bool open(const std::string& path, std::string& err) {
    path_ = path;
    std::string ex = fsutil::ext(path);
    // Zip is read per page (libarchive seeks through the central directory).
    // Solid formats (rar, 7z) and tar must be decompressed in order, so they
    // are read into memory once when small enough; otherwise per page.
    bool zipLike = ex == "zip" || ex == "cbz" || ex == "epub";
    uint64_t size = fsutil::fileSize(path);
    bool preload = !zipLike && size < 200ull * 1024 * 1024;
    struct archive* a = openArchive(path);
    if (!a) {
      err = "Not a supported archive";
      return false;
    }
    struct archive_entry* e;
    std::vector<std::pair<std::string, std::vector<uint8_t>>> loaded;
    int rc;
    while ((rc = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
      const char* nm = archive_entry_pathname_utf8(e);
      if (!nm) nm = archive_entry_pathname(e);
      if (!nm || archive_entry_filetype(e) != AE_IFREG) continue;
      std::string name = nm;
      if (!imageName(name)) continue;
      if (archive_entry_is_encrypted(e)) {
        err = "Encrypted archives are not supported";
        archive_read_free(a);
        return false;
      }
      names_.push_back(name);
      if (preload) {
        std::vector<uint8_t> data;
        if (readEntry(a, archive_entry_size(e), data)) loaded.emplace_back(name, std::move(data));
      }
    }
    if (rc != ARCHIVE_EOF) LOGW("archive: %s: stopped early: %s", path.c_str(), archive_error_string(a));
    archive_read_free(a);
    std::sort(names_.begin(), names_.end(), fsutil::naturalLess);
    if (names_.empty()) {
      err = "No images in this archive";
      return false;
    }
    if (preload) {
      for (auto& kv : loaded) cache_[kv.first] = std::move(kv.second);
      LOGD("archive: %s preloaded (%zu pages)", fsutil::basename(path).c_str(), cache_.size());
    }
    return true;
  }

  bool read(int i, std::vector<uint8_t>& out, std::string& err) override {
    if (i < 0 || i >= count()) return false;
    const std::string& want = names_[i];
    {
      std::lock_guard<std::mutex> lk(lock_);
      auto it = cache_.find(want);
      if (it != cache_.end()) {
        out = it->second;
        return true;
      }
    }
    struct archive* a = openArchive(path_);
    if (!a) {
      err = "Could not open the archive";
      return false;
    }
    struct archive_entry* e;
    bool ok = false;
    while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
      const char* nm = archive_entry_pathname_utf8(e);
      if (!nm) nm = archive_entry_pathname(e);
      if (nm && want == nm) {
        ok = readEntry(a, archive_entry_size(e), out);
        if (!ok) err = std::string("Read error: ") + (archive_error_string(a) ? archive_error_string(a) : "?");
        break;
      }
    }
    if (!ok && err.empty()) err = "Page not found in the archive";
    archive_read_free(a);
    return ok;
  }

 private:
  std::mutex lock_;
  std::map<std::string, std::vector<uint8_t>> cache_;
};

}  // namespace

std::shared_ptr<PageSource> openPageSource(const std::string& path, std::string& err) {
  if (fsutil::isDir(path)) {
    auto s = std::make_shared<DirSource>();
    if (!s->open(path, err)) return nullptr;
    return s;
  }
  if (!fsutil::isFile(path)) {
    err = "File not found";
    return nullptr;
  }
  auto s = std::make_shared<ArchiveSource>();
  if (!s->open(path, err)) return nullptr;
  return s;
}

bool readFirstPage(const std::string& path, std::vector<uint8_t>& out, std::string& err) {
  if (fsutil::isDir(path)) {
    std::vector<std::string> names;
    for (auto& e : fsutil::list(path, false, false))
      if (!e.isDir && imageName(e.name)) names.push_back(e.name);
    if (names.empty()) {
      err = "No images";
      return false;
    }
    std::sort(names.begin(), names.end(), fsutil::naturalLess);
    return fsutil::readFile(fsutil::join(path, names[0]), out);
  }
  // For an archive, take the first page in name order. Listing names is
  // cheap; then read only that entry.
  std::string e2;
  auto src = openPageSource(path, e2);
  if (!src) {
    err = e2;
    return false;
  }
  return src->read(0, out, err);
}
