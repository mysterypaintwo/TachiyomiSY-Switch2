// SPDX-License-Identifier: Apache-2.0
// The library: every known manga (from the local source scan), which ones are
// favorites, categories, and per-chapter reading progress. Persisted as
// <data>/library.json.
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

enum ChapterKind { CHAPTER_DIR = 0, CHAPTER_ARCHIVE = 1, CHAPTER_EPUB = 2 };

struct ChapterState {
  bool read = false;
  bool bookmark = false;
  int lastPage = 0;    // 0-based page the reader was on
  int pageCount = 0;   // known after the chapter was opened once
  int64_t lastRead = 0;  // unix time
};

struct Chapter {
  std::string key;   // file or folder name inside the manga folder
  std::string name;  // display name
  std::string path;  // full path
  double number = -1;
  double volume = -1;
  int kind = CHAPTER_DIR;
  int64_t mtime = 0;
};

enum MangaStatus { STATUS_UNKNOWN = 0, STATUS_ONGOING = 1, STATUS_COMPLETED = 2, STATUS_LICENSED = 3,
                   STATUS_PUBLISHING_FINISHED = 4, STATUS_CANCELLED = 5, STATUS_ON_HIATUS = 6 };

struct Manga {
  std::string key;  // "local/<folder name>"
  std::string source = "local";
  std::string title;
  std::string author, artist, description;
  std::vector<std::string> genres;
  int status = STATUS_UNKNOWN;
  std::string dir;        // manga folder
  std::string coverPath;  // cover.* in the folder, "" when none (first page is used)

  bool favorite = false;
  bool missing = false;  // in library.json but its folder is gone
  bool scanned = false;  // details/chapters come from a scan (not just library.json)
  int64_t dateAdded = 0;
  int64_t lastRead = 0;
  std::string lastChapterKey;
  std::vector<std::string> categories;
  int readerMode = -1;  // per-series override, -1 = default
  std::map<std::string, ChapterState> progress;

  // From the last scan (not persisted).
  std::vector<Chapter> chapters;

  int unreadCount() const;
  const ChapterState* state(const std::string& chapterKey) const;
  ChapterState& stateMut(const std::string& chapterKey);
  /// The chapter to resume: the last read one if unfinished, else the next
  /// unread one in reading order. -1 when everything is read.
  int continueIndex() const;
};

class Library {
 public:
  bool load(const std::string& path);
  bool save();
  /// Saves only if something changed since the last save.
  void saveIfDirty();
  void markDirty() { dirty_ = true; }

  /// Starts scanning <storage>/local on a worker thread. The result is merged
  /// on the main thread by pollScan().
  void startScan();
  bool scanning() const { return scanning_; }
  /// Waits for a running scan (shutdown).
  void stopScan() {
    if (thread_.joinable()) thread_.join();
  }
  /// Returns true once when a scan finished and was merged.
  bool pollScan();
  float scanProgress() const { return scanProgress_; }
  std::string scanStatus() const;

  /// Rescans one manga folder synchronously (details, cover, chapters).
  void refreshManga(Manga& m);

  Manga* find(const std::string& key);
  std::vector<Manga*> favorites(const std::string& category = "") ;
  std::vector<Manga*> all();
  /// Manga with reading history, most recent first.
  std::vector<Manga*> history();

  void setFavorite(Manga& m, bool fav);
  void markChapterRead(Manga& m, const std::string& chapterKey, bool read);
  void setProgress(Manga& m, const Chapter& ch, int page, int pageCount);
  void clearHistory(Manga& m);

  std::vector<std::string> categories;
  void addCategory(const std::string& name);
  void removeCategory(const std::string& name);

  /// Opens a folder/archive outside the local source (file browser). It gets
  /// an entry keyed by its path so progress is remembered.
  Manga* adHoc(const std::string& path);

  ~Library();

 private:
  struct ScanResult;
  void scanThread(std::string root);
  void merge(std::vector<std::unique_ptr<Manga>>& scanned);

  std::string path_;
  std::vector<std::unique_ptr<Manga>> manga_;
  bool dirty_ = false;

  std::thread thread_;
  std::atomic<bool> scanning_{false};
  std::atomic<bool> scanDone_{false};
  std::atomic<float> scanProgress_{0};
  mutable std::mutex scanLock_;
  std::string scanStatus_;
  std::vector<std::unique_ptr<Manga>> scanned_;
};

extern Library gLibrary;

/// Scans one manga folder: details.json / ComicInfo.xml, cover, chapters.
void scanMangaFolder(Manga& m);
/// Lists the chapters of a manga folder, sorted in reading order.
std::vector<Chapter> listChapters(const std::string& dir, const std::string& title);
bool isChapterArchive(const std::string& ext);
const char* statusName(int status);
