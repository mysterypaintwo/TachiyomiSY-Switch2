// SPDX-License-Identifier: Apache-2.0
// Series details and chapter list.
#include <algorithm>
#include <cmath>

#include "../core/chapter_recognition.h"
#include "../core/fsutil.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include "images.h"
#include "screens.h"

namespace {

class MangaScreen : public Screen {
 public:
  explicit MangaScreen(Manga* m) : m_(m) {
    gLibrary.refreshManga(*m_);
    list_.itemH = 74;
    rebuild();
    // Start on the chapter to continue.
    int ci = m_->continueIndex();
    if (ci >= 0) {
      for (size_t i = 0; i < order_.size(); i++)
        if (order_[i] == ci) list_.selected = (int)i;
    }
    pendingEnsure_ = true;
  }

  std::string title() const override { return m_->title; }

  void rebuild() {
    order_.clear();
    for (int i = 0; i < (int)m_->chapters.size(); i++) order_.push_back(i);
    if (gSettings.chapterSortDesc) std::reverse(order_.begin(), order_.end());
    list_.count = (int)order_.size();
  }

  Rect headerRect() const {
    Rect c = gApp.contentRect();
    return Rect(c.x, c.y, c.w * 0.38f, c.h);
  }
  Rect listRect() const {
    Rect c = gApp.contentRect();
    float x = c.x + c.w * 0.38f;
    return Rect(x, c.y + 56, c.w - (x - c.x) - 16, c.h - 56);
  }

  void onResume() override {
    // Back from the reader: progress changed, keep the cursor on the chapter
    // that was being read.
    int ci = -1;
    for (size_t i = 0; i < m_->chapters.size(); i++)
      if (m_->chapters[i].key == m_->lastChapterKey) ci = (int)i;
    for (size_t i = 0; i < order_.size(); i++)
      if (order_[i] == ci) list_.selected = (int)i;
    pendingEnsure_ = true;
  }

  void update(float) override {
    Rect lr = listRect();
    if (pendingEnsure_) {
      list_.ensureVisible(lr);
      list_.scroll = list_.target;
      pendingEnsure_ = false;
    }
    if (gInput.pressed(BTN_B)) {
      gApp.pop();
      return;
    }
    // Header actions
    Pointer& p = gInput.pointer;
    if (p.tapped) {
      if (favRect_.contains(p.x, p.y)) toggleFavorite();
      else if (continueRect_.contains(p.x, p.y)) continueReading();
      else if (descRect_.contains(p.x, p.y)) descExpanded_ = !descExpanded_;
    }
    if (gInput.pressed(BTN_Y)) continueReading();
    if (gInput.pressed(BTN_PLUS)) toggleFavorite();
    if (gInput.pressed(BTN_RSTICK)) descExpanded_ = !descExpanded_;
    int lp = -1;
    int act = list_.update(lr, true, &lp);
    if (act >= 0 && act < (int)order_.size()) openReader(*m_, order_[act]);
    if (order_.empty()) return;
    if (gInput.pressed(BTN_X) || lp >= 0) chapterMenu(order_[list_.selected]);
    if (gInput.pressed(BTN_MINUS)) seriesMenu();
  }

  void toggleFavorite() {
    gLibrary.setFavorite(*m_, !m_->favorite);
    gLibrary.save();
    gApp.toast(m_->favorite ? "Added to library" : "Removed from library");
  }

  void continueReading() {
    int ci = m_->continueIndex();
    if (ci >= 0) openReader(*m_, ci);
    else if (!m_->chapters.empty()) gApp.toast("All chapters read");
  }

  void chapterMenu(int idx) {
    const Chapter& c = m_->chapters[idx];
    const ChapterState* s = m_->state(c.key);
    bool read = s && s->read, bm = s && s->bookmark;
    std::vector<MenuItem> it = {{"Read"}, {read ? "Mark as unread" : "Mark as read"}, {bm ? "Remove bookmark" : "Bookmark"},
                                {"Mark previous as read"}, {"Start from the first page"}};
    gApp.menu(c.name, it, [this, idx](int i) {
      Chapter& ch = m_->chapters[idx];
      switch (i) {
        case 0: openReader(*m_, idx); break;
        case 1: {
          const ChapterState* st = m_->state(ch.key);
          gLibrary.markChapterRead(*m_, ch.key, !(st && st->read));
          break;
        }
        case 2: {
          ChapterState& st = m_->stateMut(ch.key);
          st.bookmark = !st.bookmark;
          gLibrary.markDirty();
          break;
        }
        case 3:
          for (int k = 0; k < idx; k++) gLibrary.markChapterRead(*m_, m_->chapters[k].key, true);
          break;
        case 4: openReader(*m_, idx, 0); break;
      }
      gLibrary.save();
    });
  }

  void seriesMenu() {
    std::vector<MenuItem> it;
    it.push_back({m_->favorite ? "Remove from library" : "Add to library"});
    it.push_back({std::string("Chapter order"), gSettings.chapterSortDesc ? "Newest first" : "Oldest first"});
    MenuItem mode;
    mode.label = "Reading mode for this series";
    mode.value = m_->readerMode < 0 ? "Default" : readingModeName(m_->readerMode);
    it.push_back(mode);
    it.push_back({"Mark all as read"});
    it.push_back({"Mark all as unread"});
    it.push_back({"Refresh from SD card"});
    gApp.menu(m_->title, it, [this](int i) {
      switch (i) {
        case 0: toggleFavorite(); break;
        case 1:
          gSettings.chapterSortDesc = !gSettings.chapterSortDesc;
          gSettings.save(fsutil::join(platform::dataDir(), "settings.json"));
          rebuild();
          break;
        case 2: {
          std::vector<MenuItem> modes;
          MenuItem d;
          d.label = "Default";
          d.value = readingModeName(gSettings.readingMode);
          d.checked = m_->readerMode < 0;
          modes.push_back(d);
          for (int k = 0; k < MODE_COUNT; k++) {
            MenuItem mi;
            mi.label = readingModeName(k);
            mi.checked = m_->readerMode == k;
            modes.push_back(mi);
          }
          gApp.menu("Reading mode", modes, [this](int k) {
            m_->readerMode = k - 1;
            gLibrary.markDirty();
            gLibrary.save();
          });
          break;
        }
        case 3:
        case 4:
          for (auto& c : m_->chapters) gLibrary.markChapterRead(*m_, c.key, i == 3);
          gLibrary.save();
          break;
        case 5:
          gLibrary.refreshManga(*m_);
          gImages.drop("cover:" + m_->key);
          rebuild();
          gApp.toast(std::to_string(m_->chapters.size()) + " chapters");
          break;
      }
    });
  }

  void draw() override {
    const Theme& t = gfx.theme;
    Rect h = headerRect();
    // Blurred-looking backdrop: the cover stretched and darkened.
    const Image* cov = mangaCover(*m_, 0);
    if (cov && cov->ready()) {
      SDL_FRect d = gfx.pxf(Rect(0, h.y, h.w + 40, h.h));
      SDL_SetTextureAlphaMod(cov->tiles[0].tex, 60);
      SDL_RenderCopyF(gfx.renderer(), cov->tiles[0].tex, nullptr, &d);
      SDL_SetTextureAlphaMod(cov->tiles[0].tex, 255);
      gfx.verticalGradient(Rect(0, h.y, h.w + 40, h.h), t.bg.withAlpha(150), t.bg);
    }
    float cw = 190, ch = cw * 1.42f;
    Rect cr(h.x + 36, h.y + 20, cw, ch);
    drawCover(*m_, cr, 10, 0);
    float tx = cr.right() + 22, tw = h.right() - tx - 10;
    float y = cr.y + 2;
    y += gfx.drawParagraph(m_->title, tx, y, 23, tw, t.text, 4, true) + 10;
    if (!m_->author.empty()) {
      y += gfx.drawParagraph(m_->author + (m_->artist.empty() || m_->artist == m_->author ? "" : ", " + m_->artist), tx, y,
                             17, tw, t.textDim, 2) + 6;
    }
    if (m_->status != STATUS_UNKNOWN) y += gfx.drawParagraph(statusName(m_->status), tx, y, 17, tw, t.textDim, 1) + 6;
    std::string src = m_->source == "local" ? "Local source" : "SD card";
    gfx.drawText(src, tx, y, 16, t.textFaint);
    y += 26;
    int unread = m_->unreadCount();
    gfx.drawText(std::to_string(m_->chapters.size()) + " chapters, " + std::to_string(unread) + " unread", tx, y, 16,
                 t.textFaint);

    // Buttons
    float by = cr.bottom() + 18;
    favRect_ = Rect(h.x + 36, by, (h.w - 36 - 20) / 2 - 6, 48);
    continueRect_ = Rect(favRect_.right() + 12, by, favRect_.w, 48);
    gfx.fillRoundRect(favRect_, 24, m_->favorite ? t.surfaceHi : t.surface2);
    gfx.icon(m_->favorite ? Gfx::ICON_HEART_FILL : Gfx::ICON_HEART, favRect_.x + 30, by + 24, 20,
             m_->favorite ? t.accent : t.textDim);
    gfx.drawText(m_->favorite ? "In library" : "Add to library", favRect_.x + 50, by + 24 - gfx.lineHeight(18) / 2, 18,
                 t.text, ALIGN_LEFT, true);
    gfx.drawButtonHint("+", "", favRect_.right() - 40, by + 11, t.textFaint);
    int ci = m_->continueIndex();
    bool started = false;
    for (auto& kv : m_->progress)
      if (kv.second.read || kv.second.lastPage > 0) started = true;
    gfx.fillRoundRect(continueRect_, 24, ci >= 0 ? t.accent : t.surface2);
    gfx.drawText(ci < 0 ? "All read" : started ? "Continue" : "Start reading", continueRect_.x + 22,
                 by + 24 - gfx.lineHeight(18) / 2, 18, ci >= 0 ? t.accentText : t.textDim, ALIGN_LEFT, true);
    gfx.drawButtonHint("Y", "", continueRect_.right() - 40, by + 11, ci >= 0 ? t.accentText : t.textFaint);

    // Description + genres
    float dy = by + 70;
    float dh = h.bottom() - dy - 10;
    descRect_ = Rect(h.x + 36, dy, h.w - 56, dh);
    std::string desc = m_->description.empty() ? "No description." : m_->description;
    int maxLines = descExpanded_ ? 0 : 5;
    Rect clip = descRect_;
    gfx.setClip(&clip);
    float used = gfx.drawParagraph(desc, descRect_.x, dy, 17, descRect_.w, t.textDim, maxLines);
    float gy = dy + used + 14;
    float gx = descRect_.x;
    for (auto& g : m_->genres) {
      float w = gfx.textWidth(g, 15) + 22;
      if (gx + w > descRect_.right()) {
        gx = descRect_.x;
        gy += 36;
      }
      if (gy > h.bottom()) break;
      gfx.strokeRoundRect(Rect(gx, gy, w, 28), 14, 1.5f, t.textFaint);
      gfx.drawText(g, gx + 11, gy + 14 - gfx.lineHeight(15) / 2, 15, t.textDim);
      gx += w + 8;
    }
    gfx.setClip(nullptr);

    // Chapter list
    Rect lr = listRect();
    gfx.drawText(std::to_string(m_->chapters.size()) + " chapters", lr.x + 16, lr.y - 44, 20, t.text, ALIGN_LEFT, true);
    gfx.drawText(gSettings.chapterSortDesc ? "Newest first" : "Oldest first", lr.right() - 16, lr.y - 42, 17,
                 t.textFaint, ALIGN_RIGHT);
    if (m_->chapters.empty()) {
      gfx.drawParagraph(m_->missing ? "This folder is no longer on the SD card." : "No chapters found in " + m_->dir,
                        lr.x + 16, lr.y + 20, 19, lr.w - 32, t.textDim);
      return;
    }
    gfx.setClip(&lr);
    for (int i = 0; i < list_.count; i++) {
      if (!list_.visible(lr, i)) continue;
      const Chapter& c = m_->chapters[order_[i]];
      const ChapterState* s = m_->state(c.key);
      bool read = s && s->read;
      Rect r = list_.row(lr, i).inset(3);
      bool sel = i == list_.selected;
      if (sel) gfx.fillRoundRect(r, 12, t.surface2);
      Color tc = read ? t.textFaint : t.text;
      float x = r.x + 18;
      if (s && s->bookmark) {
        gfx.icon(Gfx::ICON_BOOKMARK, x + 8, r.y + r.h / 2, 18, t.accent);
        x += 30;
      }
      gfx.drawTextFit(c.name, x, r.y + 12, 20, r.right() - x - 150, tc, ALIGN_LEFT, !read && sel);
      std::string sub;
      if (c.number >= 0) sub = "Ch. " + chapter_recognition::formatNumber(c.number);
      sub += sub.empty() ? "" : "  -  ";
      sub += c.kind == CHAPTER_DIR ? "Folder" : fsutil::ext(c.key);
      if (s && !read && s->lastPage > 0)
        sub += "  -  Page " + std::to_string(s->lastPage + 1) + (s->pageCount ? " / " + std::to_string(s->pageCount) : "");
      gfx.drawTextFit(sub, x, r.y + 42, 16, r.right() - x - 150, read ? t.textFaint : t.accent.withAlpha(220));
      if (read) gfx.icon(Gfx::ICON_CHECK, r.right() - 30, r.y + r.h / 2, 20, t.textFaint);
      else if (s && s->lastRead) gfx.drawText(relativeTime(s->lastRead), r.right() - 18, r.y + 14, 15, t.textFaint, ALIGN_RIGHT);
    }
    gfx.setClip(nullptr);
    list_.drawScrollbar(lr);
  }

  void hints(std::vector<Hint>& h) override {
    h.push_back({"B", "Back"});
    h.push_back({"-", "Series"});
    h.push_back({"X", "Chapter"});
    h.push_back({"Y", "Continue"});
    h.push_back({"A", "Read"});
  }

 private:
  Manga* m_;
  ListView list_;
  std::vector<int> order_;
  bool descExpanded_ = false;
  bool pendingEnsure_ = false;
  Rect favRect_, continueRect_, descRect_;
};

}  // namespace

std::unique_ptr<Screen> makeMangaScreen(Manga* m) { return std::make_unique<MangaScreen>(m); }
