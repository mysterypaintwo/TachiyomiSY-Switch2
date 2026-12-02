// SPDX-License-Identifier: Apache-2.0
// The pages of one chapter: a folder of images, or an archive
// (zip/cbz/rar/cbr/7z/cb7/tar/cbt) or epub read with libarchive. Pages are
// in natural name order, like the Android local source.
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class PageSource {
 public:
  virtual ~PageSource() = default;
  int count() const { return (int)names_.size(); }
  const std::string& name(int i) const { return names_[i]; }
  /// Reads the encoded image bytes of page i. Thread-safe.
  virtual bool read(int i, std::vector<uint8_t>& out, std::string& err) = 0;
  const std::string& path() const { return path_; }

 protected:
  std::string path_;
  std::vector<std::string> names_;
};

/// Opens `path` (folder, archive or epub). Lists pages only; images are read
/// on demand. Returns null with `err` set on failure.
std::shared_ptr<PageSource> openPageSource(const std::string& path, std::string& err);

/// Reads the first image of a chapter (used as the cover when a manga folder
/// has no cover.jpg).
bool readFirstPage(const std::string& path, std::vector<uint8_t>& out, std::string& err);
