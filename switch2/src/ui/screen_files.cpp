// SPDX-License-Identifier: Apache-2.0
// SD card browser: navigate folders, open a folder of images or an archive
// directly in the reader, create / rename / delete folders, and add a folder
// of chapters to the library.
#include <algorithm>

#include "../core/fsutil.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/page_source.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include "screens.h"

namespace {

enum EntryKind { E_UP, E_DIR, E_ARCHIVE, E_IMAGE, E_OTHER };

struct FileEntry {
  std::string name;
  EntryKind kind;
  uint64_t size = 0;
  int64_t mtime = 0;
};

class FileBrowser : public Screen {
 public:
  explicit FileBrowser(const std::string& dir) {
    list_.itemH = 62;
    open(fsutil::isDir(dir) ? dir : platform::fsRoot());
  }

  std::string title() const override { return "SD card"; }

  bool atRoot() const {
    std::string r = platform::fsRoot();
    std::string d = dir_;
    while (r.size() > 1 && r.back() == '/') r.pop_back();
    while (d.size() > 1 && d.back() == '/') d.pop_back();
    return d == r || d + "/" == platform::fsRoot() || d.empty();
  }

  void open(const std::string& dir, const std::string& select = "") {
    dir_ = dir;
    entries_.clear();
    if (!atRoot()) entries_.push_back({"..", E_UP});
    auto raw = fsutil::list(dir, true, gSettings.showHiddenFiles);
    std::sort(raw.begin(), raw.end(), [](const fsutil::Entry& a, const fsutil::Entry& b) {
      if (a.isDir != b.isDir) return a.isDir;
      return fsutil::naturalLess(a.name, b.name);
    });
    imageCount_ = 0;
    for (auto& e : raw) {
      FileEntry f;
      f.name = e.name;
      f.size = e.size;
      f.mtime = e.mtime;
      std::string ex = fsutil::ext(e.name);
      if (e.isDir) f.kind = E_DIR;
      else if (isChapterArchive(ex) || ex == "epub") f.kind = E_ARCHIVE;
      else if (fsutil::isImageExt(ex)) {
        f.kind = E_IMAGE;
        imageCount_++;
      } else f.kind = E_OTHER;
      entries_.push_back(f);
    }
    list_.count = (int)entries_.size();
    list_.selected = 0;
    list_.scroll = list_.target = 0;
    if (!select.empty()) {
      for (size_t i = 0; i < entries_.size(); i++)
        if (entries_[i].name == select) list_.selected = (int)i;
      pendingEnsure_ = true;
    }
    LOGD("files: %s (%zu entries)", dir.c_str(), entries_.size());
  }

  Rect area() const {
    Rect c = gApp.contentRect();
    return Rect(c.x, c.y + 50, c.w, c.h - 50);
  }

  void up() {
    if (atRoot()) {
      gApp.pop();
      return;
    }
    std::string name = fsutil::basename(dir_);
    open(fsutil::parent(dir_), name);
  }

  void activate(const FileEntry& e) {
    std::string path = fsutil::join(dir_, e.name);
    switch (e.kind) {
      case E_UP: up(); break;
      case E_DIR: open(path); break;
      case E_ARCHIVE: readChapter(path); break;
      case E_IMAGE: readChapter(dir_); break;  // the folder is the chapter
      default: gApp.toast("Not a supported file"); break;
    }
  }

  /// Opens one chapter (a folder of images or an archive). Its parent
  /// folder becomes the series, so next/previous chapter work.
  void readChapter(const std::string& path) {
    std::string parent = fsutil::parent(path);
    Manga* m = nullptr;
    // Prefer the library entry when the chapter is inside local/.
    std::string local = localDir();
    if (parent.rfind(local, 0) == 0 && fsutil::parent(parent) == local) {
      m = gLibrary.find("local/" + fsutil::basename(parent));
      if (m) gLibrary.refreshManga(*m);
    }
    if (!m) m = gLibrary.adHoc(parent);
    std::string key = fsutil::basename(path);
    for (size_t i = 0; i < m->chapters.size(); i++) {
      if (m->chapters[i].key == key) {
        openReader(*m, (int)i);
        return;
      }
    }
    gApp.toast("Could not open " + key);
  }

  void update(float) override {
    Rect a = area();
    if (pendingEnsure_) {
      list_.ensureVisible(a);
      list_.scroll = list_.target;
      pendingEnsure_ = false;
    }
    if (gInput.pressed(BTN_B)) {
      up();
      return;
    }
    if (gInput.pressed(BTN_PLUS)) {
      gApp.pop();
      return;
    }
    int lp = -1;
    int act = list_.update(a, true, &lp);
    if (act >= 0) {
      activate(entries_[act]);
      return;
    }
    if (gInput.pressed(BTN_Y)) newFolder();
    if ((gInput.pressed(BTN_X) || lp >= 0) && !entries_.empty()) entryMenu(entries_[list_.selected]);
    if (gInput.pressed(BTN_MINUS)) folderMenu();
  }

  void newFolder() {
    std::string name;
    if (!platform::showKeyboard("New folder name", "", name, 128)) return;
    name = fsutil::sanitizeName(name);
    if (name.empty()) return;
    std::string path = fsutil::join(dir_, name);
    if (fsutil::exists(path)) {
      gApp.toast("\"" + name + "\" already exists");
      return;
    }
    if (fsutil::mkdirs(path)) {
      LOGI("files: created %s", path.c_str());
      open(dir_, name);
      gApp.toast("Folder created");
    } else {
      LOGW("files: mkdir %s failed", path.c_str());
      gApp.toast("Could not create the folder");
    }
  }

  void entryMenu(const FileEntry& e) {
    if (e.kind == E_UP) return;
    std::string path = fsutil::join(dir_, e.name);
    std::vector<MenuItem> it;
    std::vector<int> ids;
    auto add = [&](const std::string& l, int id) {
      it.push_back({l});
      ids.push_back(id);
    };
    if (e.kind == E_DIR) {
      add("Open", 0);
      add("Read as a chapter", 1);
      add("Open as a series (chapters inside)", 2);
      add("Use as manga storage folder", 3);
    } else if (e.kind == E_ARCHIVE) {
      add("Read", 1);
    }
    add("Rename", 4);
    add("Delete", 5);
    gApp.menu(e.name, it, [this, path, ids, e](int i) {
      switch (ids[i]) {
        case 0: open(path); break;
        case 1: readChapter(path); break;
        case 2: {
          Manga* m = gLibrary.adHoc(path);
          if (m->chapters.empty()) gApp.toast("No chapters (folders or archives) inside");
          else openManga(*m);
          break;
        }
        case 3:
          gSettings.storageDir = path;
          gSettings.save(fsutil::join(platform::dataDir(), "settings.json"));
          fsutil::mkdirs(fsutil::join(path, "local"));
          gLibrary.startScan();
          gApp.toast("Storage folder: " + path);
          break;
        case 4: {
          std::string nn;
          if (!platform::showKeyboard("Rename", e.name, nn, 128)) return;
          nn = fsutil::sanitizeName(nn);
          if (nn.empty() || nn == e.name) return;
          std::string to = fsutil::join(dir_, nn);
          if (fsutil::exists(to)) {
            gApp.toast("\"" + nn + "\" already exists");
            return;
          }
          if (fsutil::renamePath(path, to)) {
            LOGI("files: renamed %s -> %s", path.c_str(), to.c_str());
            open(dir_, nn);
          } else {
            gApp.toast("Rename failed");
          }
          break;
        }
        case 5: {
          bool dir = e.kind == E_DIR;
          gApp.confirm(dir ? "Delete folder?" : "Delete file?",
                       "\"" + e.name + "\"" + (dir ? " and everything in it" : "") +
                           " will be permanently deleted from the SD card.",
                       "Delete",
                       [this, path] {
                         bool ok = fsutil::removeTree(path);
                         LOGI("files: delete %s: %s", path.c_str(), ok ? "ok" : "failed");
                         gApp.toast(ok ? "Deleted" : "Could not delete everything");
                         open(dir_);
                       },
                       true);
          break;
        }
      }
    });
  }

  void folderMenu() {
    std::vector<MenuItem> it = {{"New folder"}, {"Go to manga storage", storageRoot()}, {"Go to local source", localDir()},
                                {"Go to SD card root"}};
    MenuItem hid;
    hid.label = "Show hidden files";
    hid.checked = gSettings.showHiddenFiles;
    it.push_back(hid);
    gApp.menu(dir_, it, [this](int i) {
      switch (i) {
        case 0: newFolder(); break;
        case 1: open(storageRoot()); break;
        case 2: open(localDir()); break;
        case 3: open(platform::fsRoot()); break;
        case 4:
          gSettings.showHiddenFiles = !gSettings.showHiddenFiles;
          gSettings.save(fsutil::join(platform::dataDir(), "settings.json"));
          open(dir_);
          break;
      }
    });
  }

  void draw() override {
    const Theme& t = gfx.theme;
    Rect c = gApp.contentRect();
    // Breadcrumb
    gfx.fillRoundRect(Rect(24, c.y + 6, c.w - 48, 38), 10, t.surface);
    gfx.icon(Gfx::ICON_SD, 48, c.y + 25, 20, t.accent);
    gfx.drawTextFit(dir_, 68, c.y + 25 - gfx.lineHeight(18) / 2, 18, c.w - 260, t.text);
    if (imageCount_ > 0) {
      gfx.drawText(std::to_string(imageCount_) + " images: press A on one to read this folder", c.w - 36,
                   c.y + 25 - gfx.lineHeight(15) / 2, 15, t.accent, ALIGN_RIGHT);
    }
    Rect a = area();
    if (entries_.empty()) {
      gfx.drawText("This folder is empty", a.x + a.w / 2, a.y + 80, 22, t.textDim, ALIGN_CENTER);
      gfx.drawText("Press Y to create a folder", a.x + a.w / 2, a.y + 116, 18, t.textFaint, ALIGN_CENTER);
      return;
    }
    gfx.setClip(&a);
    for (int i = 0; i < list_.count; i++) {
      if (!list_.visible(a, i)) continue;
      Rect r = list_.row(a, i).inset(3);
      r.x += 20;
      r.w -= 40;
      const FileEntry& e = entries_[i];
      if (i == list_.selected) gfx.fillRoundRect(r, 10, t.surface2);
      Gfx::Icon ic = e.kind == E_UP || e.kind == E_DIR ? Gfx::ICON_FOLDER
                     : e.kind == E_ARCHIVE              ? Gfx::ICON_ARCHIVE
                     : e.kind == E_IMAGE                ? Gfx::ICON_BOOK
                                                        : Gfx::ICON_FILE;
      Color ic_c = e.kind == E_OTHER ? t.textFaint : e.kind == E_ARCHIVE ? t.accent : t.textDim;
      gfx.icon(ic, r.x + 32, r.y + r.h / 2, 24, ic_c);
      std::string label = e.kind == E_UP ? ".. (up)" : e.name;
      gfx.drawTextFit(label, r.x + 62, r.y + r.h / 2 - gfx.lineHeight(19) / 2, 19, r.w - 300,
                      e.kind == E_OTHER ? t.textDim : t.text);
      std::string meta;
      if (e.kind == E_DIR) meta = "Folder";
      else if (e.kind != E_UP) meta = formatBytes(e.size);
      gfx.drawText(meta, r.right() - 20, r.y + r.h / 2 - gfx.lineHeight(16) / 2, 16, t.textFaint, ALIGN_RIGHT);
    }
    gfx.setClip(nullptr);
    list_.drawScrollbar(a);
  }

  void hints(std::vector<Hint>& h) override {
    h.push_back({"+", "Close"});
    h.push_back({"-", "Folder"});
    h.push_back({"X", "Options"});
    h.push_back({"Y", "New folder"});
    h.push_back({"B", "Up"});
    h.push_back({"A", "Open"});
  }

 private:
  std::string dir_;
  std::vector<FileEntry> entries_;
  ListView list_;
  int imageCount_ = 0;
  bool pendingEnsure_ = false;
};

}  // namespace

std::unique_ptr<Screen> makeFileBrowser(const std::string& startDir) { return std::make_unique<FileBrowser>(startDir); }
