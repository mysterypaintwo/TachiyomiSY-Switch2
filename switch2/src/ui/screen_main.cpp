// SPDX-License-Identifier: Apache-2.0
// Main screen: Library / History / Browse / More tabs (L and R switch tabs).
#include <algorithm>
#include <cmath>

#include "../core/fsutil.h"
#include "../core/version.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include "images.h"
#include "screens.h"

namespace {

enum Tab { TAB_LIBRARY, TAB_HISTORY, TAB_BROWSE, TAB_MORE, TAB_COUNT };
const char* kTabNames[] = {"Library", "History", "Browse", "More"};
const Gfx::Icon kTabIcons[] = {Gfx::ICON_LIBRARY, Gfx::ICON_HISTORY, Gfx::ICON_BROWSE, Gfx::ICON_MORE};

void sortManga(std::vector<Manga*>& v) {
  int mode = gSettings.librarySort;
  bool desc = gSettings.librarySortDesc;
  std::stable_sort(v.begin(), v.end(), [&](Manga* a, Manga* b) {
    bool less;
    switch (mode) {
      case SORT_LAST_READ:
        if (a->lastRead != b->lastRead) return desc ? a->lastRead < b->lastRead : a->lastRead > b->lastRead;
        less = fsutil::naturalLess(a->title, b->title);
        return less;
      case SORT_DATE_ADDED:
        if (a->dateAdded != b->dateAdded) return desc ? a->dateAdded < b->dateAdded : a->dateAdded > b->dateAdded;
        return fsutil::naturalLess(a->title, b->title);
      case SORT_UNREAD: {
        int ua = a->unreadCount(), ub = b->unreadCount();
        if (ua != ub) return desc ? ua < ub : ua > ub;
        return fsutil::naturalLess(a->title, b->title);
      }
      default:
        less = fsutil::naturalCompare(a->title, b->title) < 0;
        if (fsutil::naturalCompare(a->title, b->title) == 0) return false;
        return desc ? !less : less;
    }
  });
}

/// Draws a cover cell with title, unread badge and continue button.
void drawMangaCell(Manga& m, const Rect& c, bool focused, bool showFavorite, int priority) {
  const Theme& t = gfx.theme;
  float coverH = c.h - 54;
  Rect cr(c.x, c.y, c.w, coverH);
  drawCover(m, cr, 10, priority);
  if (gSettings.showUnreadBadge && !m.chapters.empty()) {
    int unread = m.unreadCount();
    if (unread > 0) {
      std::string s = std::to_string(unread);
      float w = std::max(30.0f, gfx.textWidth(s, 16, true) + 16);
      Rect b(cr.x + 8, cr.y + 8, w, 26);
      gfx.fillRoundRect(b, 8, t.accent);
      gfx.drawText(s, b.x + w / 2, b.y + 13 - gfx.lineHeight(16) / 2, 16, t.accentText, ALIGN_CENTER, true);
    }
  }
  if (showFavorite && m.favorite) {
    Rect b(cr.right() - 38, cr.y + 8, 30, 26);
    gfx.fillRoundRect(b, 8, Color(0, 0, 0, 150));
    gfx.icon(Gfx::ICON_HEART_FILL, b.x + 15, b.y + 13, 16, t.accent);
  }
  if (m.missing) {
    gfx.fillRect(cr, Color(0, 0, 0, 150));
    gfx.drawText("Missing", cr.x + cr.w / 2, cr.y + cr.h / 2 - 12, 18, t.danger, ALIGN_CENTER, true);
  }
  gfx.drawParagraph(m.title, c.x + 2, cr.bottom() + 6, 17, c.w - 4, focused ? t.text : t.textDim, 2, focused);
  if (focused) drawFocus(cr, 10);
}

// ------------------------------------------------------------- library tab --

class LibraryTab {
 public:
  GridView grid;
  std::vector<Manga*> items;
  int category = 0;  // 0 = All / Default
  std::string filter;
  bool dirty = true;

  std::vector<std::string> categoryTabs() {
    std::vector<std::string> v;
    v.push_back("All");
    for (auto& c : gLibrary.categories) v.push_back(c);
    return v;
  }

  void rebuild() {
    auto cats = categoryTabs();
    if (category >= (int)cats.size()) category = 0;
    items = gLibrary.favorites(category == 0 ? "" : cats[category]);
    if (!filter.empty()) {
      std::string f = filter;
      for (auto& ch : f) ch = (char)tolower((unsigned char)ch);
      items.erase(std::remove_if(items.begin(), items.end(),
                                 [&](Manga* m) {
                                   std::string tl = m->title;
                                   for (auto& ch : tl) ch = (char)tolower((unsigned char)ch);
                                   return tl.find(f) == std::string::npos;
                                 }),
                  items.end());
    }
    sortManga(items);
    grid.count = (int)items.size();
    dirty = false;
  }

  Rect gridArea(const Rect& a) {
    float top = categoryTabs().size() > 1 || !filter.empty() ? 50 : 0;
    return Rect(a.x + 12, a.y + top, a.w - 24, a.h - top);
  }

  void update(const Rect& a, bool active) {
    if (dirty) rebuild();
    Rect g = gridArea(a);
    grid.layout(g, gSettings.gridColumns, 1.42f, 54);
    auto cats = categoryTabs();
    if (active && cats.size() > 1) {
      if (gInput.pressed(BTN_ZR) && gInput.held(BTN_MINUS)) {}
    }
    int lp = -1;
    int act = grid.update(g, active, &lp);
    if (act >= 0 && act < (int)items.size()) openManga(*items[act]);
    if (!active) return;
    if (gInput.pressed(BTN_Y) && grid.selected < (int)items.size()) {
      // Resume reading straight from the library.
      Manga& m = *items[grid.selected];
      int ci = m.continueIndex();
      if (ci >= 0) openReader(m, ci);
      else gApp.toast("No unread chapters");
    }
    if ((gInput.pressed(BTN_X) || lp >= 0) && grid.selected < (int)items.size()) itemMenu(*items[grid.selected]);
    if (gInput.pressed(BTN_MINUS)) optionsMenu();
    // Category tabs: tap
    if (cats.size() > 1 && gInput.pointer.tapped) {
      float x = a.x + 24;
      for (size_t i = 0; i < cats.size(); i++) {
        float w = gfx.textWidth(cats[i], 18, true) + 32;
        if (Rect(x, a.y + 6, w, 36).contains(gInput.pointer.x, gInput.pointer.y)) {
          category = (int)i;
          dirty = true;
          grid.selected = 0;
          grid.scroll = grid.target = 0;
        }
        x += w + 8;
      }
    }
  }

  void cycleCategory(int d) {
    auto cats = categoryTabs();
    if (cats.size() <= 1) return;
    category = (category + d + (int)cats.size()) % (int)cats.size();
    dirty = true;
    grid.selected = 0;
    grid.scroll = grid.target = 0;
  }

  void itemMenu(Manga& m) {
    Manga* mp = &m;
    std::vector<MenuItem> it = {{"Open"}, {"Continue reading"}, {"Mark all chapters read"}, {"Mark all chapters unread"},
                                {"Edit categories"}, {"Remove from library"}};
    gApp.menu(m.title, it, [this, mp](int i) {
      switch (i) {
        case 0: openManga(*mp); break;
        case 1: {
          int ci = mp->continueIndex();
          if (ci >= 0) openReader(*mp, ci);
          else gApp.toast("No unread chapters");
          break;
        }
        case 2:
        case 3:
          for (auto& c : mp->chapters) gLibrary.markChapterRead(*mp, c.key, i == 2);
          gLibrary.save();
          break;
        case 4: editCategories(*mp); break;
        case 5:
          gApp.confirm("Remove from library?", mp->title + "\n\nReading progress is kept. The files on the SD card are not touched.",
                       "Remove", [this, mp] {
                         gLibrary.setFavorite(*mp, false);
                         gLibrary.save();
                         dirty = true;
                       });
          break;
      }
    });
  }

  void editCategories(Manga& m) {
    Manga* mp = &m;
    std::vector<MenuItem> it;
    for (auto& c : gLibrary.categories) {
      MenuItem mi;
      mi.label = c;
      mi.checked = std::find(m.categories.begin(), m.categories.end(), c) != m.categories.end();
      it.push_back(mi);
    }
    MenuItem add;
    add.label = "New category...";
    add.separatorAbove = !it.empty();
    it.push_back(add);
    gApp.menu("Categories", it, [this, mp](int i) {
      if (i == (int)gLibrary.categories.size()) {
        std::string name;
        if (platform::showKeyboard("Category name", "", name, 48) && !name.empty()) {
          gLibrary.addCategory(name);
          mp->categories.push_back(name);
        }
      } else {
        const std::string& c = gLibrary.categories[i];
        auto pos = std::find(mp->categories.begin(), mp->categories.end(), c);
        if (pos == mp->categories.end()) mp->categories.push_back(c);
        else mp->categories.erase(pos);
      }
      gLibrary.markDirty();
      gLibrary.save();
      dirty = true;
      editCategories(*mp);
    });
  }

  void optionsMenu() {
    static const char* sorts[] = {"Title", "Last read", "Date added", "Unread count"};
    std::vector<MenuItem> it;
    for (int i = 0; i < 4; i++) {
      MenuItem m;
      m.label = std::string("Sort: ") + sorts[i];
      m.checked = gSettings.librarySort == i;
      if (m.checked) m.value = gSettings.librarySortDesc ? "Descending" : "Ascending";
      it.push_back(m);
    }
    MenuItem cols;
    cols.label = "Grid columns";
    cols.value = gSettings.gridColumns == 0 ? "Auto" : std::to_string(gSettings.gridColumns);
    cols.separatorAbove = true;
    it.push_back(cols);
    MenuItem badge;
    badge.label = "Unread badges";
    badge.checked = gSettings.showUnreadBadge;
    it.push_back(badge);
    MenuItem search;
    search.label = filter.empty() ? "Search library..." : "Clear search (" + filter + ")";
    it.push_back(search);
    MenuItem cat;
    cat.label = "Manage categories...";
    it.push_back(cat);
    MenuItem rescan;
    rescan.label = "Rescan local folder";
    it.push_back(rescan);
    gApp.menu("Library", it, [this](int i) {
      if (i < 4) {
        if (gSettings.librarySort == i) gSettings.librarySortDesc = !gSettings.librarySortDesc;
        else {
          gSettings.librarySort = i;
          gSettings.librarySortDesc = false;
        }
      } else if (i == 4) {
        gSettings.gridColumns = gSettings.gridColumns == 0 ? 3 : gSettings.gridColumns >= 8 ? 0 : gSettings.gridColumns + 1;
      } else if (i == 5) {
        gSettings.showUnreadBadge = !gSettings.showUnreadBadge;
      } else if (i == 6) {
        if (!filter.empty()) filter.clear();
        else {
          std::string q;
          if (platform::showKeyboard("Search library", "", q, 64)) filter = q;
        }
        grid.selected = 0;
      } else if (i == 7) {
        manageCategories();
        return;
      } else if (i == 8) {
        gLibrary.startScan();
        gApp.toast("Scanning " + localDir());
      }
      gSettings.save(fsutil::join(platform::dataDir(), "settings.json"));
      dirty = true;
      if (i < 6) optionsMenu();
    });
  }

  void manageCategories() {
    std::vector<MenuItem> it;
    for (auto& c : gLibrary.categories) it.push_back({c, "Delete"});
    MenuItem add;
    add.label = "Add category...";
    add.separatorAbove = !it.empty();
    it.push_back(add);
    gApp.menu("Categories", it, [this](int i) {
      if (i == (int)gLibrary.categories.size()) {
        std::string name;
        if (platform::showKeyboard("Category name", "", name, 48) && !name.empty()) gLibrary.addCategory(name);
        gLibrary.save();
        dirty = true;
        manageCategories();
      } else {
        std::string c = gLibrary.categories[i];
        gApp.confirm("Delete category?", "\"" + c + "\" will be removed. Manga in it stay in the library.", "Delete",
                     [this, c] {
                       gLibrary.removeCategory(c);
                       gLibrary.save();
                       category = 0;
                       dirty = true;
                     }, true);
      }
    });
  }

  void draw(const Rect& a) {
    const Theme& t = gfx.theme;
    auto cats = categoryTabs();
    if (cats.size() > 1 || !filter.empty()) {
      float x = a.x + 24;
      for (size_t i = 0; i < cats.size(); i++) {
        float w = gfx.textWidth(cats[i], 18, true) + 32;
        Rect r(x, a.y + 6, w, 36);
        bool on = (int)i == category;
        gfx.fillRoundRect(r, 18, on ? t.accent : t.surface2);
        gfx.drawText(cats[i], r.x + w / 2, r.y + 18 - gfx.lineHeight(18) / 2, 18, on ? t.accentText : t.textDim,
                     ALIGN_CENTER, true);
        x += w + 8;
      }
      if (cats.size() > 1) {
        gfx.drawButtonHint("-", "", x + 6, a.y + 11, t.textFaint);
      }
      if (!filter.empty()) {
        float fw = gfx.textWidth("Search: " + filter, 17) + 24;
        Rect fr(a.right() - 24 - fw, a.y + 8, fw, 32);
        gfx.fillRoundRect(fr, 16, t.surface2);
        gfx.drawText("Search: " + filter, fr.x + 12, fr.y + 16 - gfx.lineHeight(17) / 2, 17, t.text);
      }
    }
    Rect g = gridArea(a);
    if (items.empty()) {
      std::string msg = gLibrary.scanning() ? "Scanning your manga..."
                        : !filter.empty()   ? "Nothing matches \"" + filter + "\""
                                            : "Your library is empty";
      gfx.drawText(msg, a.x + a.w / 2, a.y + a.h / 2 - 50, 26, t.text, ALIGN_CENTER, true);
      if (filter.empty() && !gLibrary.scanning()) {
        gfx.drawParagraph("Put manga folders or .cbz/.zip/.cbr/.rar/.7z/.epub files in " + localDir() +
                              " (one folder per series), then rescan. Use More > File transfer to copy them over Wi-Fi (FTP) or USB (MTP).",
                          a.x + a.w / 2 - 380, a.y + a.h / 2, 19, 760, t.textDim);
      }
      return;
    }
    gfx.setClip(&g);
    for (int i = 0; i < grid.count; i++) {
      if (!grid.visible(g, i)) continue;
      drawMangaCell(*items[i], grid.cell(g, i), i == grid.selected && !gInput.usingTouch(), false,
                    std::abs(i - grid.selected));
    }
    gfx.setClip(nullptr);
    grid.drawScrollbar(g);
  }
};

// ------------------------------------------------------------- history tab --

class HistoryTab {
 public:
  ListView list;
  std::vector<Manga*> items;

  void rebuild() {
    items = gLibrary.history();
    list.count = (int)items.size();
    list.itemH = 112;
  }

  void update(const Rect& a, bool active) {
    rebuild();
    int lp = -1;
    int act = list.update(a, active, &lp);
    if (act >= 0) resume(*items[act]);
    if (!active || items.empty()) return;
    Manga& m = *items[list.selected];
    if (gInput.pressed(BTN_Y)) openManga(m);
    if (gInput.pressed(BTN_X) || lp >= 0) {
      Manga* mp = &m;
      gApp.menu(m.title, {{"Resume"}, {"Open series"}, {"Remove from history"}}, [this, mp](int i) {
        if (i == 0) resume(*mp);
        else if (i == 1) openManga(*mp);
        else {
          gLibrary.clearHistory(*mp);
          gLibrary.save();
        }
      });
    }
  }

  void resume(Manga& m) {
    if (m.chapters.empty()) gLibrary.refreshManga(m);
    for (size_t i = 0; i < m.chapters.size(); i++) {
      if (m.chapters[i].key == m.lastChapterKey) {
        const ChapterState* s = m.state(m.chapters[i].key);
        // A finished chapter resumes at the next one.
        if (s && s->read && i + 1 < m.chapters.size()) openReader(m, (int)i + 1, 0);
        else openReader(m, (int)i);
        return;
      }
    }
    int ci = m.continueIndex();
    if (ci >= 0) openReader(m, ci);
    else openManga(m);
  }

  void draw(const Rect& a) {
    const Theme& t = gfx.theme;
    if (items.empty()) {
      gfx.drawText("Nothing read yet", a.x + a.w / 2, a.y + a.h / 2 - 20, 26, t.text, ALIGN_CENTER, true);
      return;
    }
    gfx.setClip(&a);
    for (int i = 0; i < list.count; i++) {
      if (!list.visible(a, i)) continue;
      Rect r = list.row(a, i).inset(6);
      r.x += 18;
      r.w -= 36;
      Manga& m = *items[i];
      bool sel = i == list.selected;
      if (sel) gfx.fillRoundRect(r, 14, t.surface2);
      Rect cover(r.x + 10, r.y + 8, (r.h - 16) / 1.42f, r.h - 16);
      drawCover(m, cover, 6, std::abs(i - list.selected));
      float tx = cover.right() + 20;
      gfx.drawTextFit(m.title, tx, r.y + 14, 21, r.right() - tx - 200, t.text, ALIGN_LEFT, true);
      std::string chName = m.lastChapterKey;
      int page = 0, pages = 0;
      for (auto& c : m.chapters)
        if (c.key == m.lastChapterKey) chName = c.name;
      if (const ChapterState* s = m.state(m.lastChapterKey)) {
        page = s->lastPage;
        pages = s->pageCount;
      }
      std::string detail = chName;
      if (pages > 0) detail += "  -  page " + std::to_string(page + 1) + " / " + std::to_string(pages);
      gfx.drawTextFit(detail, tx, r.y + 50, 18, r.right() - tx - 200, t.textDim);
      gfx.drawText(relativeTime(m.lastRead), r.right() - 20, r.y + 16, 17, t.textFaint, ALIGN_RIGHT);
      if (pages > 0) {
        Rect bar(tx, r.bottom() - 22, r.right() - tx - 30, 5);
        gfx.fillRoundRect(bar, 2.5f, t.surfaceHi);
        gfx.fillRoundRect(Rect(bar.x, bar.y, bar.w * (page + 1) / pages, bar.h), 2.5f, t.accent);
      }
    }
    gfx.setClip(nullptr);
    list.drawScrollbar(a);
  }
};

// -------------------------------------------------------------- browse tab --

struct BrowseItem {
  Gfx::Icon icon;
  std::string title, subtitle;
};

class BrowseTab {
 public:
  ListView list;
  std::vector<BrowseItem> items() {
    return {
        {Gfx::ICON_FOLDER, "Local source", "Manga in " + localDir()},
        {Gfx::ICON_SD, "SD card", "Browse any folder, open archives directly, create folders"},
        {Gfx::ICON_UPDATE, "Rescan local folder", gLibrary.scanning() ? "Scanning..." : "Pick up new or changed series"},
    };
  }
  void update(const Rect& a, bool active) {
    auto it = items();
    list.count = (int)it.size();
    list.itemH = 96;
    int act = list.update(a, active);
    if (act == 0) gApp.push(makeLocalSourceScreen());
    else if (act == 1) gApp.push(makeFileBrowser(storageRoot()));
    else if (act == 2) {
      gLibrary.startScan();
      gApp.toast("Scanning " + localDir());
    }
  }
  void draw(const Rect& a) {
    const Theme& t = gfx.theme;
    auto it = items();
    gfx.drawText("Sources", a.x + 40, a.y + 10, 18, t.textFaint, ALIGN_LEFT, true);
    Rect la(a.x, a.y + 40, a.w, a.h - 40);
    for (int i = 0; i < (int)it.size(); i++) {
      Rect r = list.row(a, i).inset(6);
      r.y += 40;
      r.x += 18;
      r.w -= 36;
      if (i == list.selected) gfx.fillRoundRect(r, 14, t.surface2);
      gfx.fillRoundRect(Rect(r.x + 18, r.y + 14, r.h - 28, r.h - 28), 12, t.surfaceHi);
      gfx.icon(it[i].icon, r.x + 18 + (r.h - 28) / 2, r.y + r.h / 2, 30, t.accent);
      gfx.drawText(it[i].title, r.x + r.h + 14, r.y + 16, 22, t.text, ALIGN_LEFT, true);
      gfx.drawTextFit(it[i].subtitle, r.x + r.h + 14, r.y + 50, 18, r.w - r.h - 40, t.textDim);
    }
    (void)la;
    gfx.drawParagraph(
        "Online sources (extensions) are not available on Switch 2 yet: Tachiyomi extensions are Android code. "
        "Copy manga to the SD card with FTP or MTP (More > File transfer).",
        a.x + 40, a.y + 40 + 3 * 96 + 24, 17, a.w - 80, t.textFaint);
  }
};

// ---------------------------------------------------------------- more tab --

class MoreTab {
 public:
  ListView list;
  struct Item {
    Gfx::Icon icon;
    std::string title, sub;
  };
  std::vector<Item> items() {
    std::string ftp = platform::ftpState() == platform::ServiceState::Running ? "FTP on - " + platform::ftpAddress() : "FTP off";
    std::string mtp = platform::mtpStatus().state == platform::ServiceState::Running ? "MTP on" : "MTP off";
    return {
        {Gfx::ICON_WIFI, "File transfer", ftp + "  |  " + mtp},
        {Gfx::ICON_SETTINGS, "Settings", "Reader, library, appearance, storage"},
        {Gfx::ICON_LOG, "Logs", "View the debug log (also on the SD card)"},
        {Gfx::ICON_INFO, "About", std::string("TachiyomiSY for ") + platform::name()},
    };
  }
  void update(const Rect& a, bool active) {
    auto it = items();
    list.count = (int)it.size();
    list.itemH = 96;
    int act = list.update(a, active);
    if (act == 0) gApp.push(makeTransferScreen());
    else if (act == 1) gApp.push(makeSettingsScreen());
    else if (act == 2) gApp.push(makeLogScreen());
    else if (act == 3) {
      gApp.info("TachiyomiSY for Switch 2",
                std::string("Version ") + TSY_VERSION +
                    "\nA native port of TachiyomiSY's library and reader for Nintendo Switch 2 homebrew.\n\n"
                    "Data: " + platform::dataDir() + "\nManga: " + storageRoot() +
                    "\n\nTachiyomiSY is licensed under Apache 2.0. Uses ftpd (public domain), OunceMTP (ISC), SDL2, "
                    "libarchive, jansson.");
    }
  }
  void draw(const Rect& a) {
    const Theme& t = gfx.theme;
    auto it = items();
    for (int i = 0; i < (int)it.size(); i++) {
      Rect r = list.row(a, i).inset(6);
      r.x += 18;
      r.w -= 36;
      if (i == list.selected) gfx.fillRoundRect(r, 14, t.surface2);
      gfx.fillRoundRect(Rect(r.x + 18, r.y + 14, r.h - 28, r.h - 28), 12, t.surfaceHi);
      gfx.icon(it[i].icon, r.x + 18 + (r.h - 28) / 2, r.y + r.h / 2, 30, t.accent);
      gfx.drawText(it[i].title, r.x + r.h + 14, r.y + 16, 22, t.text, ALIGN_LEFT, true);
      gfx.drawTextFit(it[i].sub, r.x + r.h + 14, r.y + 50, 18, r.w - r.h - 40, t.textDim);
    }
  }
};

// ------------------------------------------------------------- main screen --

class MainScreen : public Screen {
 public:
  int tab = TAB_LIBRARY;
  float tabAnim = 0;
  LibraryTab library;
  HistoryTab history;
  BrowseTab browse;
  MoreTab more;

  std::string title() const override { return "TachiyomiSY"; }

  Rect tabBar() const { return Rect(0, App::kStatusH, gfx.width(), 58); }
  Rect area() const {
    Rect c = gApp.contentRect();
    return Rect(c.x, c.y + 58, c.w, c.h - 58);
  }

  void update(float dt) override {
    if (gLibrary.pollScan()) {
      library.dirty = true;
      gImages.dropFailed("cover:");
    }
    if (gInput.pressed(BTN_L) || gInput.pressed(BTN_R)) {
      tab = (tab + (gInput.pressed(BTN_L) ? TAB_COUNT - 1 : 1)) % TAB_COUNT;
      gInput.consume(BTN_L);
      gInput.consume(BTN_R);
    }
    if (tab == TAB_LIBRARY && gInput.pressed(BTN_ZL) && gInput.held(BTN_MINUS)) library.cycleCategory(-1);
    // Tab bar taps
    Pointer& p = gInput.pointer;
    if (p.tapped && tabBar().contains(p.x, p.y)) {
      float w = 190, x0 = (gfx.width() - w * TAB_COUNT) / 2;
      int i = (int)((p.x - x0) / w);
      if (i >= 0 && i < TAB_COUNT) tab = i;
      gInput.consumeAll();
    }
    tabAnim += (tab - tabAnim) * std::min(1.0f, dt * 14);
    Rect a = area();
    switch (tab) {
      case TAB_LIBRARY:
        if (gInput.pressed(BTN_PLUS)) library.cycleCategory(1);
        library.update(a, true);
        break;
      case TAB_HISTORY: history.update(a, true); break;
      case TAB_BROWSE: browse.update(a, true); break;
      case TAB_MORE: more.update(a, true); break;
    }
  }

  void onResume() override { library.dirty = true; }
  void onSuspend() override { gLibrary.saveIfDirty(); }

  void draw() override {
    const Theme& t = gfx.theme;
    Rect a = area();
    switch (tab) {
      case TAB_LIBRARY: library.draw(a); break;
      case TAB_HISTORY: history.draw(a); break;
      case TAB_BROWSE: browse.draw(a); break;
      case TAB_MORE: more.draw(a); break;
    }
    // tab bar
    Rect tb = tabBar();
    gfx.fillRect(tb, t.bg);
    float w = 190, x0 = (gfx.width() - w * TAB_COUNT) / 2;
    gfx.fillRoundRect(Rect(x0 - 8, tb.y + 6, w * TAB_COUNT + 16, 46), 23, t.surface);
    gfx.fillRoundRect(Rect(x0 + tabAnim * w + 4, tb.y + 10, w - 8, 38), 19, t.accent);
    for (int i = 0; i < TAB_COUNT; i++) {
      bool on = i == tab;
      Color c = on ? t.accentText : t.textDim;
      float tw = gfx.textWidth(kTabNames[i], 19, true);
      float cx = x0 + i * w + w / 2;
      gfx.icon(kTabIcons[i], cx - tw / 2 - 8, tb.y + 29, 18, c);
      gfx.drawText(kTabNames[i], cx - tw / 2 + 8, tb.y + 29 - gfx.lineHeight(19) / 2, 19, c, ALIGN_LEFT, true);
    }
    gfx.drawButtonHint("L", "", x0 - 50, tb.y + 16, t.textFaint);
    gfx.drawButtonHint("R", "", x0 + w * TAB_COUNT + 24, tb.y + 16, t.textFaint);
  }

  void hints(std::vector<Hint>& h) override {
    switch (tab) {
      case TAB_LIBRARY:
        h.push_back({"-", "Sort & filter"});
        if (gLibrary.categories.size() > 0) h.push_back({"+", "Category"});
        h.push_back({"X", "Options"});
        h.push_back({"Y", "Continue"});
        h.push_back({"A", "Open"});
        break;
      case TAB_HISTORY:
        h.push_back({"X", "Options"});
        h.push_back({"Y", "Series"});
        h.push_back({"A", "Resume"});
        break;
      default:
        h.push_back({"A", "Select"});
        break;
    }
  }
};

// ------------------------------------------------------------ local source --

class LocalSourceScreen : public Screen {
 public:
  LocalSourceScreen() { rebuild(); }
  std::string title() const override { return "Local source"; }

  void rebuild() {
    items_ = gLibrary.all();
    if (!filter_.empty()) {
      std::string f = filter_;
      for (auto& ch : f) ch = (char)tolower((unsigned char)ch);
      items_.erase(std::remove_if(items_.begin(), items_.end(),
                                  [&](Manga* m) {
                                    std::string tl = m->title;
                                    for (auto& ch : tl) ch = (char)tolower((unsigned char)ch);
                                    return tl.find(f) == std::string::npos;
                                  }),
                   items_.end());
    }
    grid_.count = (int)items_.size();
  }

  void onResume() override { rebuild(); }

  void update(float) override {
    if (gLibrary.pollScan()) {
      rebuild();
      gImages.dropFailed("cover:");
    }
    if (gInput.pressed(BTN_B)) {
      gApp.pop();
      return;
    }
    Rect a = gApp.contentRect();
    a = Rect(a.x + 12, a.y, a.w - 24, a.h);
    grid_.layout(a, gSettings.gridColumns, 1.42f, 54);
    int lp = -1;
    int act = grid_.update(a, true, &lp);
    if (act >= 0) openManga(*items_[act]);
    if (items_.empty()) {
      if (gInput.pressed(BTN_Y)) {
        gLibrary.startScan();
      }
      return;
    }
    Manga& m = *items_[grid_.selected];
    if (gInput.pressed(BTN_X) || lp >= 0) {
      gLibrary.setFavorite(m, !m.favorite);
      gLibrary.save();
      gApp.toast(m.favorite ? "Added to library" : "Removed from library");
    }
    if (gInput.pressed(BTN_Y)) {
      gLibrary.startScan();
      gApp.toast("Rescanning...");
    }
    if (gInput.pressed(BTN_MINUS)) {
      if (!filter_.empty()) filter_.clear();
      else platform::showKeyboard("Search local manga", "", filter_, 64);
      rebuild();
      grid_.selected = 0;
    }
  }

  void draw() override {
    const Theme& t = gfx.theme;
    Rect a = gApp.contentRect();
    a = Rect(a.x + 12, a.y, a.w - 24, a.h);
    if (items_.empty()) {
      gfx.drawText(gLibrary.scanning() ? "Scanning..." : "No manga found", a.x + a.w / 2, a.y + a.h / 2 - 60, 26, t.text,
                   ALIGN_CENTER, true);
      gfx.drawParagraph(
          "Each series is a folder in " + localDir() +
              ". Inside it, put one folder of images or one archive (.cbz .zip .cbr .rar .cb7 .7z .tar .epub) per "
              "chapter. Optional: cover.jpg and details.json or ComicInfo.xml, like Tachiyomi on Android.",
          a.x + a.w / 2 - 400, a.y + a.h / 2 - 10, 19, 800, t.textDim);
      return;
    }
    gfx.setClip(&a);
    for (int i = 0; i < grid_.count; i++) {
      if (!grid_.visible(a, i)) continue;
      drawMangaCell(*items_[i], grid_.cell(a, i), i == grid_.selected && !gInput.usingTouch(), true,
                    std::abs(i - grid_.selected));
    }
    gfx.setClip(nullptr);
    grid_.drawScrollbar(a);
  }

  void hints(std::vector<Hint>& h) override {
    h.push_back({"B", "Back"});
    h.push_back({"-", filter_.empty() ? "Search" : "Clear search"});
    h.push_back({"Y", "Rescan"});
    h.push_back({"X", "Library +/-"});
    h.push_back({"A", "Open"});
  }

 private:
  GridView grid_;
  std::vector<Manga*> items_;
  std::string filter_;
};

}  // namespace

std::unique_ptr<Screen> makeMainScreen() { return std::make_unique<MainScreen>(); }
std::unique_ptr<Screen> makeLocalSourceScreen() { return std::make_unique<LocalSourceScreen>(); }

void openManga(Manga& m) { gApp.push(makeMangaScreen(&m)); }

void openReader(Manga& m, int index, int page) {
  if (index < 0 || index >= (int)m.chapters.size()) return;
  gApp.push(makeReaderScreen(&m, index, page));
}
