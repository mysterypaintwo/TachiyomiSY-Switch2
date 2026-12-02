// SPDX-License-Identifier: Apache-2.0
#include "library.h"

#include <jansson.h>

#include <algorithm>
#include <cstring>
#include <ctime>

#include "chapter_recognition.h"
#include "fsutil.h"
#include "log.h"
#include "settings.h"

Library gLibrary;

namespace {
int64_t now() { return (int64_t)time(nullptr); }
unsigned long monoMs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (unsigned long)ts.tv_sec * 1000ul + (unsigned long)(ts.tv_nsec / 1000000);
}

std::string xmlDecode(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] != '&') {
      o += s[i];
      continue;
    }
    size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) {
      o += s[i];
      continue;
    }
    std::string ent = s.substr(i + 1, semi - i - 1);
    if (ent == "amp") o += '&';
    else if (ent == "lt") o += '<';
    else if (ent == "gt") o += '>';
    else if (ent == "quot") o += '"';
    else if (ent == "apos") o += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      uint32_t cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? (uint32_t)strtoul(ent.c_str() + 2, nullptr, 16)
                                                                      : (uint32_t)strtoul(ent.c_str() + 1, nullptr, 10);
      // inline UTF-8 append
      if (cp < 0x80) o += (char)cp;
      else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
      else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
      else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    } else {
      o += s.substr(i, semi - i + 1);
    }
    i = semi;
  }
  return o;
}

/// Text of the first <tag>...</tag> (namespace prefixes allowed: <ty:Tag>).
std::string xmlTag(const std::string& xml, const char* tag) {
  std::string open = std::string("<") + tag;
  size_t pos = 0;
  while (true) {
    size_t a = xml.find(open, pos);
    // also match "<ns:Tag"
    size_t colonForm = std::string::npos;
    {
      std::string suffix = std::string(":") + tag;
      size_t b = xml.find(suffix, pos);
      while (b != std::string::npos) {
        size_t lt = xml.rfind('<', b);
        if (lt != std::string::npos && xml.find_first_of(" >/", lt) > b && xml[lt + 1] != '/') {
          colonForm = lt;
          break;
        }
        b = xml.find(suffix, b + 1);
      }
    }
    if (colonForm != std::string::npos && (a == std::string::npos || colonForm < a)) a = colonForm;
    if (a == std::string::npos) return "";
    size_t gt = xml.find('>', a);
    if (gt == std::string::npos) return "";
    char after = xml[a + open.size()];
    if (a != colonForm && after != '>' && after != ' ' && after != '/') {
      pos = a + 1;
      continue;
    }
    if (xml[gt - 1] == '/') return "";
    size_t close = xml.find("</", gt);
    if (close == std::string::npos) return "";
    std::string v = xml.substr(gt + 1, close - gt - 1);
    // trim
    size_t s0 = v.find_first_not_of(" \t\r\n");
    size_t s1 = v.find_last_not_of(" \t\r\n");
    if (s0 == std::string::npos) return "";
    return xmlDecode(v.substr(s0, s1 - s0 + 1));
  }
}

std::vector<std::string> splitList(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (c == ',' || c == ';') {
      size_t a = cur.find_first_not_of(' '), b = cur.find_last_not_of(' ');
      if (a != std::string::npos) out.push_back(cur.substr(a, b - a + 1));
      cur.clear();
    } else {
      cur += c;
    }
  }
  size_t a = cur.find_first_not_of(' '), b = cur.find_last_not_of(' ');
  if (a != std::string::npos) out.push_back(cur.substr(a, b - a + 1));
  return out;
}

void readDetailsJson(Manga& m, const std::string& path) {
  json_error_t err;
  json_t* root = json_load_file(path.c_str(), 0, &err);
  if (!root) {
    LOGW("local: bad %s: %s", path.c_str(), err.text);
    return;
  }
  auto str = [&](const char* k) -> std::string {
    json_t* v = json_object_get(root, k);
    return json_is_string(v) ? json_string_value(v) : "";
  };
  if (!str("title").empty()) m.title = str("title");
  if (!str("author").empty()) m.author = str("author");
  if (!str("artist").empty()) m.artist = str("artist");
  if (!str("description").empty()) m.description = str("description");
  json_t* g = json_object_get(root, "genre");
  if (json_is_array(g)) {
    m.genres.clear();
    size_t i;
    json_t* v;
    json_array_foreach(g, i, v) if (json_is_string(v)) m.genres.push_back(json_string_value(v));
  } else if (json_is_string(g)) {
    m.genres = splitList(json_string_value(g));
  }
  json_t* st = json_object_get(root, "status");
  if (json_is_string(st)) m.status = atoi(json_string_value(st));
  else if (json_is_integer(st)) m.status = (int)json_integer_value(st);
  json_decref(root);
}

void readComicInfo(Manga& m, const std::string& path) {
  std::string xml;
  if (!fsutil::readFile(path, xml, 1024 * 1024)) return;
  std::string series = xmlTag(xml, "Series");
  if (!series.empty()) m.title = series;
  std::string v;
  if (!(v = xmlTag(xml, "Writer")).empty()) m.author = v;
  if (!(v = xmlTag(xml, "Penciller")).empty()) m.artist = v;
  if (!(v = xmlTag(xml, "Summary")).empty()) m.description = v;
  std::vector<std::string> g = splitList(xmlTag(xml, "Genre"));
  std::vector<std::string> t = splitList(xmlTag(xml, "Tags"));
  if (!g.empty() || !t.empty()) {
    m.genres = g;
    m.genres.insert(m.genres.end(), t.begin(), t.end());
  }
  std::string status = xmlTag(xml, "PublishingStatusTachiyomi");
  if (!status.empty()) {
    std::string s = status;
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    if (s == "ongoing") m.status = STATUS_ONGOING;
    else if (s == "completed") m.status = STATUS_COMPLETED;
    else if (s == "licensed") m.status = STATUS_LICENSED;
    else if (s == "publishing finished") m.status = STATUS_PUBLISHING_FINISHED;
    else if (s == "cancelled") m.status = STATUS_CANCELLED;
    else if (s == "on hiatus") m.status = STATUS_ON_HIATUS;
  }
}
}  // namespace

bool isChapterArchive(const std::string& e) {
  return e == "zip" || e == "cbz" || e == "rar" || e == "cbr" || e == "7z" || e == "cb7" || e == "tar" || e == "cbt";
}

const char* statusName(int s) {
  switch (s) {
    case STATUS_ONGOING: return "Ongoing";
    case STATUS_COMPLETED: return "Completed";
    case STATUS_LICENSED: return "Licensed";
    case STATUS_PUBLISHING_FINISHED: return "Publishing finished";
    case STATUS_CANCELLED: return "Cancelled";
    case STATUS_ON_HIATUS: return "On hiatus";
  }
  return "Unknown";
}

std::vector<Chapter> listChapters(const std::string& dir, const std::string& title) {
  std::vector<Chapter> out;
  for (auto& e : fsutil::list(dir, true, gSettings.showHiddenFiles)) {
    Chapter c;
    c.key = e.name;
    c.path = fsutil::join(dir, e.name);
    c.mtime = e.mtime;
    if (e.isDir) {
      c.kind = CHAPTER_DIR;
      c.name = e.name;
    } else {
      std::string ex = fsutil::ext(e.name);
      if (isChapterArchive(ex)) c.kind = CHAPTER_ARCHIVE;
      else if (ex == "epub") c.kind = CHAPTER_EPUB;
      else continue;
      c.name = fsutil::stem(e.name);
    }
    c.number = chapter_recognition::parseChapterNumber(title, c.name);
    c.volume = chapter_recognition::parseVolume(c.name);
    out.push_back(std::move(c));
  }
  // Reading order: by number where both are known, otherwise by name.
  std::sort(out.begin(), out.end(), [](const Chapter& a, const Chapter& b) {
    if (a.volume >= 0 && b.volume >= 0 && a.volume != b.volume) return a.volume < b.volume;
    if (a.number >= 0 && b.number >= 0 && a.number != b.number) return a.number < b.number;
    return fsutil::naturalLess(a.name, b.name);
  });
  return out;
}

void scanMangaFolder(Manga& m) {
  m.title = fsutil::basename(m.dir);
  auto files = fsutil::list(m.dir, false, true);
  std::string details, comicInfo;
  m.coverPath.clear();
  for (auto& f : files) {
    if (f.isDir) continue;
    std::string lower = f.name;
    for (auto& c : lower) c = (char)tolower((unsigned char)c);
    if (lower == "comicinfo.xml") comicInfo = fsutil::join(m.dir, f.name);
    else if (fsutil::ext(lower) == "json" && details.empty()) details = fsutil::join(m.dir, f.name);
    else if (fsutil::stem(lower) == "cover" && fsutil::isImageExt(fsutil::ext(lower))) m.coverPath = fsutil::join(m.dir, f.name);
  }
  // Same precedence as the Android local source: ComicInfo.xml, then the
  // legacy details.json.
  if (!comicInfo.empty()) readComicInfo(m, comicInfo);
  else if (!details.empty()) readDetailsJson(m, details);
  m.chapters = listChapters(m.dir, m.title);
}

// ---- Manga ----------------------------------------------------------------

int Manga::unreadCount() const {
  int n = 0;
  for (auto& c : chapters) {
    auto it = progress.find(c.key);
    if (it == progress.end() || !it->second.read) n++;
  }
  return n;
}

const ChapterState* Manga::state(const std::string& k) const {
  auto it = progress.find(k);
  return it == progress.end() ? nullptr : &it->second;
}

ChapterState& Manga::stateMut(const std::string& k) { return progress[k]; }

int Manga::continueIndex() const {
  if (chapters.empty()) return -1;
  if (!lastChapterKey.empty()) {
    for (size_t i = 0; i < chapters.size(); i++) {
      if (chapters[i].key != lastChapterKey) continue;
      const ChapterState* s = state(chapters[i].key);
      if (!s || !s->read) return (int)i;
      break;
    }
  }
  for (size_t i = 0; i < chapters.size(); i++) {
    const ChapterState* s = state(chapters[i].key);
    if (!s || !s->read) return (int)i;
  }
  return -1;
}

// ---- Library --------------------------------------------------------------

Library::~Library() {
  if (thread_.joinable()) thread_.join();
}

bool Library::load(const std::string& path) {
  path_ = path;
  json_error_t err;
  json_t* root = json_load_file(path.c_str(), 0, &err);
  if (!root) {
    if (fsutil::exists(path)) {
      LOGE("library: %s line %d: %s", path.c_str(), err.line, err.text);
      // Keep the broken file for inspection instead of overwriting it.
      std::string bad = path + ".broken";
      remove(bad.c_str());
      rename(path.c_str(), bad.c_str());
    }
    return false;
  }
  json_t* cats = json_object_get(root, "categories");
  size_t i;
  json_t* v;
  if (json_is_array(cats)) json_array_foreach(cats, i, v) if (json_is_string(v)) categories.push_back(json_string_value(v));
  json_t* arr = json_object_get(root, "manga");
  if (json_is_array(arr)) {
    json_array_foreach(arr, i, v) {
      auto m = std::make_unique<Manga>();
      auto s = [&](const char* k) -> std::string {
        json_t* x = json_object_get(v, k);
        return json_is_string(x) ? json_string_value(x) : "";
      };
      m->key = s("key");
      if (m->key.empty()) continue;
      m->source = s("source").empty() ? "local" : s("source");
      m->title = s("title");
      m->dir = s("dir");
      m->favorite = json_is_true(json_object_get(v, "favorite"));
      m->dateAdded = json_integer_value(json_object_get(v, "dateAdded"));
      m->lastRead = json_integer_value(json_object_get(v, "lastRead"));
      m->lastChapterKey = s("lastChapter");
      json_t* rm = json_object_get(v, "readerMode");
      m->readerMode = json_is_integer(rm) ? (int)json_integer_value(rm) : -1;
      json_t* mc = json_object_get(v, "categories");
      size_t j;
      json_t* c;
      if (json_is_array(mc)) json_array_foreach(mc, j, c) if (json_is_string(c)) m->categories.push_back(json_string_value(c));
      json_t* prog = json_object_get(v, "chapters");
      const char* ck;
      json_t* cv;
      if (json_is_object(prog)) {
        json_object_foreach(prog, ck, cv) {
          ChapterState st;
          st.read = json_is_true(json_object_get(cv, "read"));
          st.bookmark = json_is_true(json_object_get(cv, "bookmark"));
          st.lastPage = (int)json_integer_value(json_object_get(cv, "page"));
          st.pageCount = (int)json_integer_value(json_object_get(cv, "pages"));
          st.lastRead = json_integer_value(json_object_get(cv, "time"));
          m->progress[ck] = st;
        }
      }
      // Until the scan confirms it, show what we know.
      if (m->title.empty()) m->title = fsutil::basename(m->dir);
      manga_.push_back(std::move(m));
    }
  }
  json_decref(root);
  LOGI("library: loaded %zu entries, %zu categories", manga_.size(), categories.size());
  return true;
}

bool Library::save() {
  if (path_.empty()) return false;
  json_t* root = json_object();
  json_object_set_new(root, "version", json_integer(1));
  json_t* cats = json_array();
  for (auto& c : categories) json_array_append_new(cats, json_string(c.c_str()));
  json_object_set_new(root, "categories", cats);
  json_t* arr = json_array();
  for (auto& mp : manga_) {
    Manga& m = *mp;
    // Only what matters: favorites and anything with reading progress.
    if (!m.favorite && m.progress.empty() && m.categories.empty()) continue;
    json_t* o = json_object();
    json_object_set_new(o, "key", json_string(m.key.c_str()));
    json_object_set_new(o, "source", json_string(m.source.c_str()));
    json_object_set_new(o, "title", json_string(m.title.c_str()));
    json_object_set_new(o, "dir", json_string(m.dir.c_str()));
    json_object_set_new(o, "favorite", json_boolean(m.favorite));
    json_object_set_new(o, "dateAdded", json_integer(m.dateAdded));
    json_object_set_new(o, "lastRead", json_integer(m.lastRead));
    json_object_set_new(o, "lastChapter", json_string(m.lastChapterKey.c_str()));
    if (m.readerMode >= 0) json_object_set_new(o, "readerMode", json_integer(m.readerMode));
    json_t* mc = json_array();
    for (auto& c : m.categories) json_array_append_new(mc, json_string(c.c_str()));
    json_object_set_new(o, "categories", mc);
    json_t* prog = json_object();
    for (auto& kv : m.progress) {
      json_t* c = json_object();
      if (kv.second.read) json_object_set_new(c, "read", json_true());
      if (kv.second.bookmark) json_object_set_new(c, "bookmark", json_true());
      json_object_set_new(c, "page", json_integer(kv.second.lastPage));
      json_object_set_new(c, "pages", json_integer(kv.second.pageCount));
      json_object_set_new(c, "time", json_integer(kv.second.lastRead));
      json_object_set_new(prog, kv.first.c_str(), c);
    }
    json_object_set_new(o, "chapters", prog);
    json_array_append_new(arr, o);
  }
  json_object_set_new(root, "manga", arr);
  char* s = json_dumps(root, JSON_INDENT(1));
  json_decref(root);
  if (!s) return false;
  bool ok = fsutil::writeFileAtomic(path_, s);
  free(s);
  if (ok) dirty_ = false;
  else LOGE("library: could not write %s", path_.c_str());
  return ok;
}

void Library::saveIfDirty() {
  if (dirty_) save();
}

std::string Library::scanStatus() const {
  std::lock_guard<std::mutex> lk(scanLock_);
  return scanStatus_;
}

void Library::startScan() {
  if (scanning_) return;
  if (thread_.joinable()) thread_.join();
  scanning_ = true;
  scanDone_ = false;
  scanProgress_ = 0;
  thread_ = std::thread(&Library::scanThread, this, localDir());
}

void Library::scanThread(std::string root) {
  unsigned long t0 = monoMs();
  std::vector<std::unique_ptr<Manga>> out;
  auto dirs = fsutil::list(root, false, gSettings.showHiddenFiles);
  std::sort(dirs.begin(), dirs.end(), [](const fsutil::Entry& a, const fsutil::Entry& b) { return fsutil::naturalLess(a.name, b.name); });
  size_t n = 0, total = dirs.size();
  for (auto& d : dirs) {
    n++;
    scanProgress_ = total ? (float)n / total : 1.0f;
    if (!d.isDir) continue;
    {
      std::lock_guard<std::mutex> lk(scanLock_);
      scanStatus_ = d.name;
    }
    auto m = std::make_unique<Manga>();
    m->key = "local/" + d.name;
    m->dir = fsutil::join(root, d.name);
    scanMangaFolder(*m);
    out.push_back(std::move(m));
  }
  LOGI("library: scanned %zu manga in %s (%lu ms)", out.size(), root.c_str(), monoMs() - t0);
  {
    std::lock_guard<std::mutex> lk(scanLock_);
    scanned_ = std::move(out);
  }
  scanDone_ = true;
}

bool Library::pollScan() {
  if (!scanning_ || !scanDone_) return false;
  if (thread_.joinable()) thread_.join();
  std::vector<std::unique_ptr<Manga>> got;
  {
    std::lock_guard<std::mutex> lk(scanLock_);
    got = std::move(scanned_);
  }
  merge(got);
  scanning_ = false;
  scanDone_ = false;
  return true;
}

void Library::merge(std::vector<std::unique_ptr<Manga>>& scanned) {
  std::map<std::string, Manga*> byKey;
  for (auto& m : manga_) byKey[m->key] = m.get();
  int added = 0;
  std::map<std::string, bool> seen;
  for (auto& s : scanned) {
    seen[s->key] = true;
    auto it = byKey.find(s->key);
    if (it != byKey.end()) {
      Manga& m = *it->second;
      m.title = s->title;
      m.author = s->author;
      m.artist = s->artist;
      m.description = s->description;
      m.genres = s->genres;
      m.status = s->status;
      m.dir = s->dir;
      m.coverPath = s->coverPath;
      m.chapters = std::move(s->chapters);
      m.missing = false;
      m.scanned = true;
    } else {
      if (gSettings.autoAddLocal) {
        s->favorite = true;
        s->dateAdded = now();
        added++;
        dirty_ = true;
      }
      s->scanned = true;
      byKey[s->key] = s.get();
      manga_.push_back(std::move(s));
    }
  }
  for (auto& m : manga_) {
    if (m->source == "local" && m->key.rfind("local/", 0) == 0 && !seen.count(m->key)) m->missing = true;
  }
  if (added) LOGI("library: %d new local manga added", added);
}

void Library::refreshManga(Manga& m) {
  if (m.dir.empty()) return;
  Manga tmp;
  tmp.dir = m.dir;
  if (m.key.rfind("local/", 0) == 0) {
    scanMangaFolder(tmp);
    m.title = tmp.title;
    m.author = tmp.author;
    m.artist = tmp.artist;
    m.description = tmp.description;
    m.genres = tmp.genres;
    m.status = tmp.status;
    m.coverPath = tmp.coverPath;
  }
  m.chapters = listChapters(m.dir, m.title);
  m.missing = !fsutil::isDir(m.dir);
  m.scanned = true;
}

Manga* Library::find(const std::string& key) {
  for (auto& m : manga_)
    if (m->key == key) return m.get();
  return nullptr;
}

std::vector<Manga*> Library::favorites(const std::string& category) {
  std::vector<Manga*> out;
  for (auto& m : manga_) {
    if (!m->favorite) continue;
    if (!category.empty()) {
      if (std::find(m->categories.begin(), m->categories.end(), category) == m->categories.end()) continue;
    }
    out.push_back(m.get());
  }
  return out;
}

std::vector<Manga*> Library::all() {
  std::vector<Manga*> out;
  for (auto& m : manga_)
    if (m->key.rfind("local/", 0) == 0 && !m->missing) out.push_back(m.get());
  std::sort(out.begin(), out.end(), [](Manga* a, Manga* b) { return fsutil::naturalLess(a->title, b->title); });
  return out;
}

std::vector<Manga*> Library::history() {
  std::vector<Manga*> out;
  for (auto& m : manga_)
    if (m->lastRead > 0) out.push_back(m.get());
  std::sort(out.begin(), out.end(), [](Manga* a, Manga* b) { return a->lastRead > b->lastRead; });
  return out;
}

void Library::setFavorite(Manga& m, bool fav) {
  if (m.favorite == fav) return;
  m.favorite = fav;
  if (fav) m.dateAdded = now();
  dirty_ = true;
}

void Library::markChapterRead(Manga& m, const std::string& key, bool read) {
  ChapterState& s = m.stateMut(key);
  s.read = read;
  if (!read) s.lastPage = 0;
  dirty_ = true;
}

void Library::setProgress(Manga& m, const Chapter& ch, int page, int pageCount) {
  ChapterState& s = m.stateMut(ch.key);
  s.lastPage = page;
  if (pageCount > 0) s.pageCount = pageCount;
  s.lastRead = now();
  if (pageCount > 0 && page >= pageCount - 1) s.read = true;
  m.lastRead = s.lastRead;
  m.lastChapterKey = ch.key;
  dirty_ = true;
}

void Library::clearHistory(Manga& m) {
  m.lastRead = 0;
  m.lastChapterKey.clear();
  for (auto& kv : m.progress) kv.second.lastRead = 0;
  dirty_ = true;
}

void Library::addCategory(const std::string& name) {
  if (name.empty()) return;
  if (std::find(categories.begin(), categories.end(), name) != categories.end()) return;
  categories.push_back(name);
  dirty_ = true;
}

void Library::removeCategory(const std::string& name) {
  categories.erase(std::remove(categories.begin(), categories.end(), name), categories.end());
  for (auto& m : manga_) m->categories.erase(std::remove(m->categories.begin(), m->categories.end(), name), m->categories.end());
  dirty_ = true;
}

Manga* Library::adHoc(const std::string& path) {
  // A folder of chapters opened from the file browser (the folder that holds
  // the chapter folders/archives).
  std::string key = "path/" + path;
  Manga* m = find(key);
  if (!m) {
    auto nm = std::make_unique<Manga>();
    nm->key = key;
    nm->source = "file";
    m = nm.get();
    manga_.push_back(std::move(nm));
  }
  m->dir = path;
  m->title = fsutil::basename(m->dir);
  m->chapters = listChapters(m->dir, m->title);
  m->missing = false;
  m->scanned = true;
  return m;
}
