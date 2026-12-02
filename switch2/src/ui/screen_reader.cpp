// SPDX-License-Identifier: Apache-2.0
// The reader.
//
// Paged modes (right-to-left, left-to-right, vertical) show one page or a
// two-page spread; webtoon mode is one continuous vertical strip. With a
// rotation set (vertical "tate" handheld reading) the pages are drawn into an
// off-screen target and rotated onto the screen, and controller directions
// and touches are rotated back into the page's frame.
//
// Coordinates: the view is in output pixels (not design units) so pages are
// drawn 1:1; the overlay menu uses design units like the rest of the UI.
#include <SDL2/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <thread>

#include "../core/fsutil.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/page_source.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include "images.h"
#include "screens.h"

namespace {

float approachF(float cur, float target, float dt, float speed) {
  float k = 1 - std::exp(-speed * dt);
  float v = cur + (target - cur) * k;
  if (std::fabs(target - v) < 0.5f) v = target;
  return v;
}

/// Loads a PageSource on a worker thread (rar/7z chapters are read whole).
struct ChapterLoad {
  std::thread thread;
  std::atomic<bool> done{false};
  std::shared_ptr<PageSource> src;
  std::string error;
  ~ChapterLoad() {
    if (thread.joinable()) thread.join();
  }
  void start(const std::string& path) {
    thread = std::thread([this, path] {
      src = openPageSource(path, error);
      done = true;
    });
  }
};

struct Spread {
  int a = 0, b = -1;  // page indices (b = -1: single page)
};

enum OverlayRow { ROW_SLIDER = 0, ROW_BUTTONS = 1 };

class ReaderScreen : public Screen {
 public:
  ReaderScreen(Manga* m, int chapter, int page) : m_(m) {
    platform::setKeepAwake(gSettings.keepAwake);
    loadChapter(chapter, page);
  }

  ~ReaderScreen() override {
    saveProgress(true);
    platform::setKeepAwake(false);
    if (target_) SDL_DestroyTexture(target_);
    if (src_) gImages.drop(prefix());
  }

  bool fullscreen() const override { return true; }

  void onSuspend() override { saveProgress(true); }

  // ------------------------------------------------------------ loading --

  int mode() const { return m_->readerMode >= 0 ? m_->readerMode : gSettings.readingMode; }
  bool webtoon() const { return mode() == MODE_WEBTOON; }
  bool vertical() const { return mode() == MODE_VERTICAL || mode() == MODE_WEBTOON; }
  bool rtl() const { return mode() == MODE_RTL; }

  std::string prefix() const { return "page:" + (src_ ? src_->path() : std::string()) + "#"; }

  void loadChapter(int chapter, int page) {
    if (chapter < 0 || chapter >= (int)m_->chapters.size()) return;
    saveProgress(true);
    if (src_) gImages.cancel(prefix());
    // Keep the old chapter's textures until the new one shows, then drop.
    oldPrefix_ = src_ ? prefix() : "";
    chapter_ = chapter;
    pendingPage_ = page;
    load_ = std::make_unique<ChapterLoad>();
    load_->start(m_->chapters[chapter].path);
    loading_ = true;
    error_.clear();
    LOGI("reader: opening %s / %s", m_->title.c_str(), m_->chapters[chapter].name.c_str());
  }

  void finishLoad() {
    if (!load_ || !load_->done) return;
    if (load_->thread.joinable()) load_->thread.join();
    loading_ = false;
    if (!load_->src) {
      error_ = load_->error.empty() ? "Could not open this chapter" : load_->error;
      LOGW("reader: %s: %s", m_->chapters[chapter_].path.c_str(), error_.c_str());
      load_.reset();
      return;
    }
    if (!oldPrefix_.empty()) gImages.drop(oldPrefix_);
    oldPrefix_.clear();
    src_ = load_->src;
    load_.reset();
    count_ = src_->count();
    aspects_.assign(count_, 0.0f);
    const ChapterState* st = m_->state(m_->chapters[chapter_].key);
    int start = pendingPage_;
    if (start < 0) start = (st && !st->read) ? st->lastPage : 0;
    if (pendingPage_ == -2) start = count_ - 1;  // entered backwards
    start = std::max(0, std::min(start, count_ - 1));
    page_ = start;
    transition_ = 0;
    zoom_ = 1;
    panX_ = panY_ = 0;
    slide_ = 0;
    buildSpreads();
    if (webtoon()) {
      heights_.assign(count_, 0.0f);
      webScroll_ = 0;
      webTarget_ = 0;
      webJumpTo_ = page_;
    }
    sliderPage_ = page_;
    LOGI("reader: %d pages, starting at %d (%s)", count_, page_ + 1, readingModeName(mode()));
    saveProgress(false);
  }

  void saveProgress(bool persist) {
    if (!src_ || count_ <= 0 || chapter_ < 0) return;
    int p = webtoon() ? webPage_ : page_;
    // The last page of a spread counts: a chapter read in double-page mode
    // ends on a spread whose second page is the last page.
    if (!webtoon() && !spreads_.empty()) {
      const Spread& s = spreads_[spreadOf(page_)];
      p = std::max(s.a, s.b);
    }
    gLibrary.setProgress(*m_, m_->chapters[chapter_], p, count_);
    if (persist) gLibrary.saveIfDirty();
  }

  // ------------------------------------------------------------ spreads --

  bool doubleEnabled() const {
    if (vertical()) return false;
    if (gSettings.doublePage == DOUBLE_ON) return true;
    if (gSettings.doublePage == DOUBLE_OFF) return false;
    return viewW_ > viewH_;  // landscape view
  }

  void buildSpreads() {
    spreads_.clear();
    bool dbl = doubleEnabled();
    int i = 0;
    while (i < count_) {
      Spread s;
      s.a = i;
      bool wide = aspects_[i] > 1.05f;
      bool alone = wide || (gSettings.coverAlone && i == 0);
      if (dbl && !alone && i + 1 < count_ && !(aspects_[i + 1] > 1.05f)) {
        s.b = i + 1;
        i += 2;
      } else {
        i += 1;
      }
      spreads_.push_back(s);
    }
  }

  int spreadOf(int page) const {
    for (size_t i = 0; i < spreads_.size(); i++)
      if (spreads_[i].a == page || spreads_[i].b == page) return (int)i;
    return 0;
  }

  // -------------------------------------------------------------- images --

  const Image* pageImage(int i, int priority) {
    if (!src_ || i < 0 || i >= count_) return nullptr;
    std::shared_ptr<PageSource> src = src_;
    ImageLoader loader = [src, i](std::vector<uint8_t>& out, std::string& err) { return src->read(i, out, err); };
    const Image* img = gImages.get(prefix() + std::to_string(i), loader, priority);
    if (img && img->ready() && i < (int)aspects_.size() && aspects_[i] == 0) {
      aspects_[i] = (float)img->w / img->h;
      if (aspects_[i] > 1.05f && doubleEnabled()) {
        int keep = page_;
        buildSpreads();
        page_ = spreads_[spreadOf(keep)].a;
      }
    }
    return img;
  }

  void prefetch() {
    if (!src_) return;
    int center = webtoon() ? webPage_ : page_;
    int n = gSettings.preloadPages;
    std::shared_ptr<PageSource> src = src_;
    for (int d = -1; d <= n + 1; d++) {
      int i = center + d;
      if (i < 0 || i >= count_) continue;
      ImageLoader loader = [src, i](std::vector<uint8_t>& out, std::string& err) { return src->read(i, out, err); };
      gImages.prefetch(prefix() + std::to_string(i), loader, 10 + std::abs(d) * 2);
    }
  }

  // ----------------------------------------------------------- navigation --

  bool hasNextChapter() const { return chapter_ + 1 < (int)m_->chapters.size(); }
  bool hasPrevChapter() const { return chapter_ > 0; }

  void markReadIfLast() {
    if (count_ > 0 && !spreads_.empty() && spreadOf(page_) == (int)spreads_.size() - 1) saveProgress(false);
  }

  void nextPage() {
    if (loading_ || !src_) return;
    if (transition_ == 1) {
      if (hasNextChapter()) loadChapter(chapter_ + 1, 0);
      else gApp.toast("No next chapter");
      return;
    }
    if (transition_ == -1) {
      transition_ = 0;
      return;
    }
    // A page taller/wider than the view pans before it turns.
    if (panStep(1)) return;
    int si = spreadOf(page_);
    if (si + 1 < (int)spreads_.size()) {
      page_ = spreads_[si + 1].a;
      onPageTurn(1);
    } else {
      saveProgress(false);  // marks the chapter read
      if (gSettings.skipTransitionPages && hasNextChapter()) loadChapter(chapter_ + 1, 0);
      else transition_ = 1;
    }
  }

  void prevPage() {
    if (loading_ || !src_) return;
    if (transition_ == -1) {
      if (hasPrevChapter()) loadChapter(chapter_ - 1, -2);
      else gApp.toast("This is the first chapter");
      return;
    }
    if (transition_ == 1) {
      transition_ = 0;
      return;
    }
    if (panStep(-1)) return;
    int si = spreadOf(page_);
    if (si > 0) {
      page_ = spreads_[si - 1].a;
      onPageTurn(-1);
      startAtEnd_ = true;
    } else {
      if (gSettings.skipTransitionPages && hasPrevChapter()) loadChapter(chapter_ - 1, -2);
      else transition_ = -1;
    }
  }

  void onPageTurn(int dir) {
    zoom_ = 1;
    panX_ = panY_ = 0;
    startAtEnd_ = false;
    if (gSettings.animatePageTurns) slide_ = (float)dir;
    sliderPage_ = page_;
    saveProgress(false);
    sinceSave_ = 0;
  }

  void jumpTo(int page) {
    page = std::max(0, std::min(page, count_ - 1));
    if (webtoon()) {
      webJumpTo_ = page;
    } else {
      page_ = spreads_[spreadOf(page)].a;
      onPageTurn(0);
    }
    transition_ = 0;
  }

  /// Pans an oversized page in reading direction. True if it moved.
  bool panStep(int dir) {
    if (contentW_ <= viewW_ + 1 && contentH_ <= viewH_ + 1) return false;
    float maxX = std::max(0.0f, (contentW_ - viewW_) / 2), maxY = std::max(0.0f, (contentH_ - viewH_) / 2);
    // Vertical first (top to bottom), then horizontal in reading direction.
    float stepY = viewH_ * 0.8f, stepX = viewW_ * 0.8f;
    if (dir > 0) {
      if (maxY > 0 && panY_ > -maxY + 1) {
        panY_ = std::max(-maxY, panY_ - stepY);
        return true;
      }
      float xDir = rtl() ? 1 : -1;
      if (maxX > 0 && (xDir > 0 ? panX_ < maxX - 1 : panX_ > -maxX + 1)) {
        panX_ = std::max(-maxX, std::min(maxX, panX_ + xDir * stepX));
        panY_ = maxY;  // back to the top of the next column
        return true;
      }
    } else {
      if (maxY > 0 && panY_ < maxY - 1) {
        panY_ = std::min(maxY, panY_ + stepY);
        return true;
      }
      float xDir = rtl() ? -1 : 1;
      if (maxX > 0 && (xDir > 0 ? panX_ < maxX - 1 : panX_ > -maxX + 1)) {
        panX_ = std::max(-maxX, std::min(maxX, panX_ + xDir * stepX));
        panY_ = -maxY;
        return true;
      }
    }
    return false;
  }

  // ------------------------------------------------------- input mapping --

  /// Maps a screen-space direction button to the page's frame (rotation).
  Button viewDir(Button b) const {
    int r = gSettings.rotation;
    if (r == 0) return b;
    // screen = R(view); view = R^-1(screen). 90 = content turned clockwise,
    // so the page's "up" points to the screen's right.
    // Indexed by the screen direction: UP, DOWN, LEFT, RIGHT.
    static const Button cw[4] = {BTN_LEFT, BTN_RIGHT, BTN_DOWN, BTN_UP};
    static const Button ccw[4] = {BTN_RIGHT, BTN_LEFT, BTN_UP, BTN_DOWN};
    int i = b - BTN_UP;
    if (i < 0 || i > 3) return b;
    return r == 90 ? cw[i] : ccw[i];
  }

  bool dirRepeat(Button viewButton) const {
    for (Button b : {BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT})
      if (viewDir(b) == viewButton && gInput.repeat(b)) return true;
    return false;
  }
  bool dirHeld(Button viewButton) const {
    for (Button b : {BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT})
      if (viewDir(b) == viewButton && gInput.held(b)) return true;
    return false;
  }

  /// Screen (design units) -> view pixels.
  void toView(float sx, float sy, float& vx, float& vy) const {
    float px = sx * gfx.scale(), py = sy * gfx.scale();
    int r = gSettings.rotation;
    if (r == 0) {
      vx = px;
      vy = py;
    } else if (r == 90) {
      // view rotated clockwise onto the screen: screen x = H - vy, y = vx
      vx = py;
      vy = gfx.pixelW() - px;
    } else {
      vx = gfx.pixelH() - py;
      vy = px;
    }
  }
  /// Rotates a stick/drag delta from screen to view.
  void deltaToView(float dx, float dy, float& vx, float& vy) const {
    int r = gSettings.rotation;
    if (r == 0) {
      vx = dx;
      vy = dy;
    } else if (r == 90) {
      vx = dy;
      vy = -dx;
    } else {
      vx = -dy;
      vy = dx;
    }
  }

  // --------------------------------------------------------------- update --

  void update(float dt) override {
    dt_ = dt;
    finishLoad();
    viewW_ = gSettings.rotation ? gfx.pixelH() : gfx.pixelW();
    viewH_ = gSettings.rotation ? gfx.pixelW() : gfx.pixelH();
    if (src_ && (viewW_ != lastViewW_ || viewH_ != lastViewH_)) {
      lastViewW_ = viewW_;
      lastViewH_ = viewH_;
      int keep = page_;
      buildSpreads();
      if (!spreads_.empty()) page_ = spreads_[spreadOf(keep)].a;
    }
    sinceSave_ += dt;
    if (sinceSave_ > 30) {
      sinceSave_ = 0;
      gLibrary.saveIfDirty();
    }

    if (overlay_) {
      updateOverlay(dt);
      return;
    }
    if (gInput.pressed(BTN_B)) {
      gApp.pop();
      return;
    }
    if (gInput.pressed(BTN_PLUS) || gInput.pressed(BTN_X)) {
      openOverlay();
      return;
    }
    if (!src_) {
      if (!error_.empty() && gInput.pressed(BTN_A)) gApp.pop();
      return;
    }
    if (gInput.pressed(BTN_ZR)) {
      if (hasNextChapter()) loadChapter(chapter_ + 1, 0);
      else gApp.toast("No next chapter");
    }
    if (gInput.pressed(BTN_ZL)) {
      if (hasPrevChapter()) loadChapter(chapter_ - 1, 0);
      else gApp.toast("This is the first chapter");
    }
    if (webtoon()) updateWebtoon(dt);
    else updatePaged(dt);
    prefetch();
  }

  void updatePaged(float dt) {
    // Turn pages
    Button nextB = mode() == MODE_VERTICAL ? BTN_DOWN : rtl() ? BTN_LEFT : BTN_RIGHT;
    Button prevB = mode() == MODE_VERTICAL ? BTN_UP : rtl() ? BTN_RIGHT : BTN_LEFT;
    bool zoomed = zoom_ > 1.01f;
    if (!zoomed) {
      if (dirRepeat(nextB) || gInput.repeat(BTN_R) || gInput.pressed(BTN_A)) nextPage();
      if (dirRepeat(prevB) || gInput.repeat(BTN_L)) prevPage();
      // In horizontal modes up/down scroll a tall page.
      if (mode() != MODE_VERTICAL) {
        float maxY = std::max(0.0f, (contentH_ - viewH_) / 2);
        if (dirHeld(BTN_DOWN)) panY_ = std::max(-maxY, panY_ - viewH_ * 1.6f * dt);
        if (dirHeld(BTN_UP)) panY_ = std::min(maxY, panY_ + viewH_ * 1.6f * dt);
      }
    } else {
      if (gInput.repeat(BTN_R) || gInput.pressed(BTN_A)) nextPage();
      if (gInput.repeat(BTN_L)) prevPage();
      float sp = viewH_ * 1.4f * dt;
      if (dirHeld(BTN_LEFT)) panX_ += sp;
      if (dirHeld(BTN_RIGHT)) panX_ -= sp;
      if (dirHeld(BTN_UP)) panY_ += sp;
      if (dirHeld(BTN_DOWN)) panY_ -= sp;
    }
    // Right stick pans (any zoom); Y toggles zoom.
    float sx, sy;
    deltaToView(gInput.rx(), gInput.ry(), sx, sy);
    panX_ -= sx * viewH_ * 1.6f * dt;
    panY_ -= sy * viewH_ * 1.6f * dt;
    if (gInput.pressed(BTN_Y)) {
      zoom_ = zoomed ? 1.0f : 2.0f;
      if (!zoomed) {
        panX_ *= 2;
        panY_ *= 2;
      } else {
        panX_ = panY_ = 0;
      }
    }
    handlePagedTouch();
    slide_ = approachF(slide_, 0, dt, 16);
    if (std::fabs(slide_) < 0.002f) slide_ = 0;
  }

  void handlePagedTouch() {
    Pointer& p = gInput.pointer;
    float vx, vy;
    toView(p.x, p.y, vx, vy);
    if (p.pinching) {
      float before = zoom_;
      zoom_ = std::max(1.0f, std::min(5.0f, zoom_ * p.pinchScale));
      float f = zoom_ / before;
      float cx, cy;
      toView(p.pinchX, p.pinchY, cx, cy);
      // keep the pinch center fixed
      float ox = cx - viewW_ / 2, oy = cy - viewH_ / 2;
      panX_ = ox - (ox - panX_) * f;
      panY_ = oy - (oy - panY_) * f;
      return;
    }
    if (p.down && p.dragging) {
      float dx, dy;
      deltaToView(p.dx * gfx.scale(), p.dy * gfx.scale(), dx, dy);
      if (zoom_ > 1.01f || contentW_ > viewW_ + 1 || contentH_ > viewH_ + 1) {
        panX_ += dx;
        panY_ += dy;
      } else {
        dragOffset_ += vertical() ? dy : dx;
      }
    }
    if (p.released && p.dragging && dragOffset_ != 0) {
      float threshold = (vertical() ? viewH_ : viewW_) * 0.12f;
      // Swipe toward the reading direction's "next".
      float forward = vertical() ? -dragOffset_ : rtl() ? dragOffset_ : -dragOffset_;
      if (forward > threshold) nextPage();
      else if (forward < -threshold) prevPage();
      dragOffset_ = 0;
    }
    if (!p.down) dragOffset_ = approachF(dragOffset_, 0, dt_, 18);
    if (p.tapped) {
      if (!gSettings.tapZones) {
        openOverlay();
        return;
      }
      // Thirds across the reading axis: back / menu / forward.
      float pos = vertical() ? vy / viewH_ : vx / viewW_;
      int zone = pos < 0.33f ? 0 : pos > 0.67f ? 2 : 1;
      if (zone == 1) {
        openOverlay();
        return;
      }
      bool forward = vertical() ? zone == 2 : rtl() ? zone == 0 : zone == 2;
      if (gSettings.invertTapZones) forward = !forward;
      if (forward) nextPage();
      else prevPage();
    }
    if (p.wheel != 0) {
      if (p.wheel < 0) nextPage();
      else prevPage();
    }
  }

  // ------------------------------------------------------------- webtoon --

  float stripWidth() const {
    float p = gSettings.webtoonSidePadding / 100.0f;
    float w = viewW_ * (1 - 2 * p);
    // On a landscape screen a full-width strip is far too big; default to a
    // phone-like column unless the user set a padding.
    if (gSettings.webtoonSidePadding == 0 && viewW_ > viewH_) w = std::min((float)viewW_, viewH_ * 0.85f);
    return w * webZoom_;
  }

  float pageHeight(int i) const {
    if (i < (int)heights_.size() && heights_[i] > 0) return heights_[i];
    return stripWidth() * 1.45f;  // estimate until loaded
  }

  float pageTop(int i) const {
    float y = 0;
    for (int k = 0; k < i; k++) y += pageHeight(k);
    return y;
  }

  float stripHeight() const { return pageTop(count_); }

  void updateWebtoon(float dt) {
    // Resolve a pending jump (start page, slider).
    if (webJumpTo_ >= 0) {
      webTarget_ = webScroll_ = pageTop(webJumpTo_);
      webJumpTo_ = -1;
    }
    float sw = stripWidth();
    // Heights: as pages load, correct the layout and keep what is on screen
    // still (pages above the view shift the scroll by their change).
    for (int i = 0; i < count_; i++) {
      const Image* img = gImages.peek(prefix() + std::to_string(i));
      if (img && img->ready() && img->w > 0) {
        float h = sw * img->h / img->w;
        if (std::fabs(h - pageHeight(i)) > 0.5f) {
          float delta = h - pageHeight(i);
          bool above = pageTop(i) + pageHeight(i) <= webScroll_ + 1;
          heights_[i] = h;
          if (above) {
            webScroll_ += delta;
            webTarget_ += delta;
          }
        }
      }
    }
    float maxS = std::max(0.0f, stripHeight() - viewH_);
    float step = viewH_ * 0.75f;
    if (dirRepeat(BTN_DOWN) || gInput.repeat(BTN_R) || gInput.pressed(BTN_A)) {
      if (webTarget_ >= maxS - 1) {
        transition_ = 1;
        if (gInput.pressed(BTN_A) || gInput.pressed(BTN_R) || dirRepeat(BTN_DOWN)) {
          if (transitionArmed_) {
            if (hasNextChapter()) loadChapter(chapter_ + 1, 0);
            transitionArmed_ = false;
            return;
          }
          transitionArmed_ = true;
        }
      }
      webTarget_ += step;
    }
    if (dirRepeat(BTN_UP) || gInput.repeat(BTN_L)) {
      transitionArmed_ = false;
      if (webTarget_ <= 1 && hasPrevChapter() && gInput.pressed(BTN_L)) {
        loadChapter(chapter_ - 1, -2);
        return;
      }
      webTarget_ -= step;
    }
    float stickY = gInput.ly() != 0 ? gInput.ly() : gInput.ry();
    float sx, sy;
    deltaToView(0, stickY, sx, sy);
    (void)sx;
    if (sy != 0) {
      webTarget_ += sy * viewH_ * 2.2f * dt;
      webScroll_ = webTarget_;
    }
    if (gInput.pressed(BTN_Y)) webZoom_ = webZoom_ > 1.01f ? 1.0f : 1.5f;
    Pointer& p = gInput.pointer;
    if (p.pinching) {
      webZoom_ = std::max(0.6f, std::min(3.0f, webZoom_ * p.pinchScale));
    } else if (p.down && p.dragging) {
      float dx, dy;
      deltaToView(p.dx * gfx.scale(), p.dy * gfx.scale(), dx, dy);
      webTarget_ -= dy;
      webScroll_ = webTarget_;
      webFling_ = 0;
    }
    if (p.released && p.dragging) {
      float vx, vy;
      deltaToView(p.vx * gfx.scale(), p.vy * gfx.scale(), vx, vy);
      webFling_ = -vy;
    }
    if (p.tapped) {
      float vx, vy;
      toView(p.x, p.y, vx, vy);
      float pos = vy / viewH_;
      if (pos > 0.33f && pos < 0.67f) openOverlay();
      else if (gSettings.tapZones) webTarget_ += (pos >= 0.67f ? 1 : -1) * step * (gSettings.invertTapZones ? -1 : 1);
    }
    if (p.wheel != 0) webTarget_ -= p.wheel * viewH_ * 0.2f;
    if (webFling_ != 0) {
      webTarget_ += webFling_ * dt;
      webScroll_ = webTarget_;
      webFling_ *= std::exp(-3.0f * dt);
      if (std::fabs(webFling_) < 30) webFling_ = 0;
    }
    if (webTarget_ < maxS - 1) {
      if (transition_ == 1) transition_ = 0;
      transitionArmed_ = false;
    }
    webTarget_ = std::max(0.0f, std::min(webTarget_, maxS));
    webScroll_ = approachF(webScroll_, webTarget_, dt, 14);
    // Current page = the one under the middle of the view.
    float mid = webScroll_ + viewH_ * 0.5f, y = 0;
    int cur = 0;
    for (int i = 0; i < count_; i++) {
      float h = pageHeight(i);
      if (mid >= y && mid < y + h) {
        cur = i;
        break;
      }
      y += h;
      cur = i;
    }
    if (cur != webPage_) {
      webPage_ = cur;
      sliderPage_ = cur;
      saveProgress(false);
    }
    if (webScroll_ >= maxS - 1 && count_ > 0 && webPage_ == count_ - 1) saveProgress(false);
  }

  // -------------------------------------------------------------- overlay --

  void openOverlay() {
    overlay_ = true;
    overlayRow_ = ROW_SLIDER;
    sliderPage_ = webtoon() ? webPage_ : page_;
    gInput.consumeAll();
  }

  struct QuickButton {
    std::string label, value;
  };

  std::vector<QuickButton> quickButtons() const {
    static const char* dbl[] = {"Off", "Auto", "On"};
    static const char* bg[] = {"Black", "Gray", "White", "Auto"};
    std::string rot = gSettings.rotation == 0 ? "Off" : gSettings.rotation == 90 ? "90" : "270";
    return {{"Mode", readingModeName(mode())},
            {"Scale", scaleTypeName(gSettings.scaleType)},
            {"Two pages", dbl[gSettings.doublePage]},
            {"Rotate", rot},
            {"Background", bg[gSettings.readerBg]},
            {"Chapters", std::to_string(chapter_ + 1) + "/" + std::to_string(m_->chapters.size())}};
  }

  void activateQuick(int i) {
    switch (i) {
      case 0: {
        std::vector<MenuItem> it;
        for (int k = 0; k < MODE_COUNT; k++) {
          MenuItem mi;
          mi.label = readingModeName(k);
          mi.checked = mode() == k;
          it.push_back(mi);
        }
        MenuItem def;
        def.label = "Use this mode for every series";
        def.separatorAbove = true;
        it.push_back(def);
        gApp.menu("Reading mode (this series)", it, [this](int k) {
          if (k == MODE_COUNT) {
            gSettings.readingMode = mode();
            m_->readerMode = -1;
          } else {
            m_->readerMode = k;
          }
          gLibrary.markDirty();
          changedLayout();
        }, mode());
        break;
      }
      case 1: {
        std::vector<MenuItem> it;
        for (int k = 0; k < SCALE_COUNT; k++) {
          MenuItem mi;
          mi.label = scaleTypeName(k);
          mi.checked = gSettings.scaleType == k;
          it.push_back(mi);
        }
        gApp.menu("Scale type", it, [this](int k) {
          gSettings.scaleType = k;
          zoom_ = 1;
          panX_ = panY_ = 0;
          saveSettings();
        }, gSettings.scaleType);
        break;
      }
      case 2:
        gSettings.doublePage = (gSettings.doublePage + 1) % 3;
        changedLayout();
        break;
      case 3:
        gSettings.rotation = gSettings.rotation == 0 ? 90 : gSettings.rotation == 90 ? 270 : 0;
        changedLayout();
        break;
      case 4:
        gSettings.readerBg = (gSettings.readerBg + 1) % 4;
        saveSettings();
        break;
      case 5: {
        std::vector<MenuItem> it;
        for (size_t k = 0; k < m_->chapters.size(); k++) {
          MenuItem mi;
          mi.label = m_->chapters[k].name;
          mi.checked = (int)k == chapter_;
          const ChapterState* s = m_->state(m_->chapters[k].key);
          if (s && s->read) mi.value = "Read";
          it.push_back(mi);
        }
        gApp.menu("Chapters", it, [this](int k) {
          overlay_ = false;
          loadChapter(k, -1);
        }, chapter_);
        break;
      }
    }
  }

  void saveSettings() { gSettings.save(fsutil::join(platform::dataDir(), "settings.json")); }

  void changedLayout() {
    saveSettings();
    int keep = webtoon() ? webPage_ : page_;
    lastViewW_ = lastViewH_ = 0;  // forces a spread rebuild in update()
    viewW_ = gSettings.rotation ? gfx.pixelH() : gfx.pixelW();
    viewH_ = gSettings.rotation ? gfx.pixelW() : gfx.pixelH();
    if (target_) {
      SDL_DestroyTexture(target_);
      target_ = nullptr;
    }
    buildSpreads();
    if (webtoon()) {
      heights_.assign(count_, 0.0f);
      webJumpTo_ = keep;
      webPage_ = keep;
    } else if (!spreads_.empty()) {
      page_ = spreads_[spreadOf(keep)].a;
    }
    zoom_ = 1;
    panX_ = panY_ = 0;
    transition_ = 0;
  }

  void updateOverlay(float) {
    if (gInput.pressed(BTN_B) || gInput.pressed(BTN_PLUS) || gInput.pressed(BTN_X)) {
      closeOverlay();
      return;
    }
    if (gInput.repeat(BTN_UP)) overlayRow_ = ROW_SLIDER;
    if (gInput.repeat(BTN_DOWN)) overlayRow_ = ROW_BUTTONS;
    auto qb = quickButtons();
    if (overlayRow_ == ROW_SLIDER && count_ > 0) {
      // The slider runs in reading direction.
      int d = 0;
      if (gInput.repeat(BTN_RIGHT)) d = rtl() ? -1 : 1;
      if (gInput.repeat(BTN_LEFT)) d = rtl() ? 1 : -1;
      if (gInput.repeat(BTN_R)) d = 10;
      if (gInput.repeat(BTN_L)) d = -10;
      if (d) sliderPage_ = std::max(0, std::min(count_ - 1, sliderPage_ + d));
      if (gInput.pressed(BTN_A)) {
        jumpTo(sliderPage_);
        closeOverlay();
        return;
      }
    } else {
      if (gInput.repeat(BTN_RIGHT)) quickSel_ = std::min((int)qb.size() - 1, quickSel_ + 1);
      if (gInput.repeat(BTN_LEFT)) quickSel_ = std::max(0, quickSel_ - 1);
      if (gInput.pressed(BTN_A)) activateQuick(quickSel_);
    }
    if (gInput.pressed(BTN_ZR) && hasNextChapter()) {
      loadChapter(chapter_ + 1, 0);
      closeOverlay();
    }
    if (gInput.pressed(BTN_ZL) && hasPrevChapter()) {
      loadChapter(chapter_ - 1, 0);
      closeOverlay();
    }
    // Touch
    Pointer& p = gInput.pointer;
    if ((p.pressed || (p.down && p.dragging)) && sliderRect_.contains(p.startX, p.startY) && count_ > 1) {
      float f = (p.x - sliderRect_.x) / sliderRect_.w;
      f = std::max(0.0f, std::min(1.0f, f));
      if (rtl()) f = 1 - f;
      sliderPage_ = (int)std::lround(f * (count_ - 1));
      overlayRow_ = ROW_SLIDER;
    }
    if (p.released && sliderRect_.contains(p.startX, p.startY) && count_ > 1) {
      jumpTo(sliderPage_);
    }
    if (p.tapped) {
      for (size_t i = 0; i < quickRects_.size(); i++) {
        if (quickRects_[i].contains(p.x, p.y)) {
          quickSel_ = (int)i;
          overlayRow_ = ROW_BUTTONS;
          activateQuick((int)i);
          return;
        }
      }
      if (backRect_.contains(p.x, p.y)) {
        gApp.pop();
        return;
      }
      if (prevChRect_.contains(p.x, p.y) && hasPrevChapter()) {
        loadChapter(chapter_ - 1, 0);
        closeOverlay();
        return;
      }
      if (nextChRect_.contains(p.x, p.y) && hasNextChapter()) {
        loadChapter(chapter_ + 1, 0);
        closeOverlay();
        return;
      }
      if (!topBar_.contains(p.x, p.y) && !bottomBar_.contains(p.x, p.y)) closeOverlay();
    }
  }

  void closeOverlay() {
    overlay_ = false;
    gInput.consumeAll();
  }

  // ----------------------------------------------------------------- draw --

  Color bgColor() const {
    switch (gSettings.readerBg) {
      case BG_GRAY: return Color(48, 48, 52);
      case BG_WHITE: return Color(255, 255, 255);
      default: return Color(0, 0, 0);
    }
  }

  void draw() override {
    SDL_Renderer* r = gfx.renderer();
    Color bg = bgColor();
    gfx.clear(bg);
    int rot = gSettings.rotation;
    if (rot) {
      if (!target_) {
        target_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, viewW_, viewH_);
        if (!target_) {
          LOGW("reader: rotation target failed (%s); rotation off", SDL_GetError());
          gSettings.rotation = 0;
          rot = 0;
        }
      }
    }
    if (rot && target_) {
      SDL_SetRenderTarget(r, target_);
      SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, 255);
      SDL_RenderClear(r);
    }
    drawView();
    if (rot && target_) {
      SDL_SetRenderTarget(r, nullptr);
      // Rotate the view (viewW x viewH) around the screen center.
      SDL_FRect dst{(gfx.pixelW() - viewW_) / 2.0f, (gfx.pixelH() - viewH_) / 2.0f, (float)viewW_, (float)viewH_};
      SDL_RenderCopyExF(r, target_, nullptr, &dst, rot, nullptr, SDL_FLIP_NONE);
    }
    drawChrome();
  }

  void drawView() {
    const Theme& t = gfx.theme;
    float s = gfx.scale();
    if (loading_ && !src_) {
      drawCentered("Opening " + m_->chapters[chapter_].name + "...", true);
      return;
    }
    if (!error_.empty() && !src_) {
      drawCentered(error_ + "\n\nPress A to go back.", false);
      return;
    }
    if (!src_) return;
    if (transition_ != 0 && !webtoon()) {
      drawTransition();
      return;
    }
    if (webtoon()) {
      drawWebtoon();
      if (transition_ == 1) drawTransitionBanner();
      return;
    }
    const Spread& sp = spreads_[spreadOf(page_)];
    int first = sp.a, second = sp.b;
    // RTL puts the first page on the right.
    int left = second >= 0 && rtl() ? second : first;
    int right = second >= 0 ? (rtl() ? first : second) : -1;
    const Image* li = pageImage(left, 0);
    const Image* ri = right >= 0 ? pageImage(right, 0) : nullptr;
    bool lr = li && li->ready();
    bool rr = !ri || ri->ready();
    if (!lr || !rr) {
      const Image* bad = (li && li->state == Image::FAILED) ? li : (ri && ri->state == Image::FAILED) ? ri : nullptr;
      if (bad) drawCentered("Page " + std::to_string(page_ + 1) + " could not be loaded\n" + bad->error, false);
      else drawCentered("Loading page " + std::to_string(page_ + 1) + "...", true);
      contentW_ = contentH_ = 0;
      return;
    }
    // Natural size of the spread at a common height.
    float lw = (float)li->w, lh = (float)li->h, rw = 0, rh = 0;
    if (ri) {
      rh = lh;
      rw = (float)ri->w * lh / ri->h;
    }
    float natW = lw + rw, natH = lh;
    float vw = (float)viewW_, vh = (float)viewH_;
    float sc;
    switch (gSettings.scaleType) {
      case SCALE_FIT_WIDTH: sc = vw / natW; break;
      case SCALE_FIT_HEIGHT: sc = vh / natH; break;
      case SCALE_ORIGINAL: sc = 1; break;
      case SCALE_SMART:
        sc = (natH / natW > 2.2f) ? vw / natW : std::min(vw / natW, vh / natH);
        break;
      default: sc = std::min(vw / natW, vh / natH); break;
    }
    sc *= zoom_;
    contentW_ = natW * sc;
    contentH_ = natH * sc;
    float maxX = std::max(0.0f, (contentW_ - vw) / 2), maxY = std::max(0.0f, (contentH_ - vh) / 2);
    if (startAtEnd_) {
      panY_ = -maxY;
      startAtEnd_ = false;
    } else if (!panInit_) {
      panY_ = maxY;  // start at the top
    }
    panInit_ = true;
    if (lastPanPage_ != page_) {
      lastPanPage_ = page_;
      panY_ = maxY;
      panX_ = rtl() ? maxX : -maxX;  // start at the reading side
    }
    panX_ = std::max(-maxX, std::min(maxX, panX_));
    panY_ = std::max(-maxY, std::min(maxY, panY_));
    float x0 = (vw - contentW_) / 2 + panX_, y0 = (vh - contentH_) / 2 + panY_;
    // Slide animation and drag offset along the reading axis.
    float off = dragOffset_ + slide_ * (vertical() ? vh : vw) * 0.35f * (vertical() ? 1 : (rtl() ? -1 : 1));
    if (vertical()) y0 += off;
    else x0 += off;
    li->draw(gfx.renderer(), SDL_FRect{x0, y0, lw * sc, lh * sc});
    if (ri) ri->draw(gfx.renderer(), SDL_FRect{x0 + lw * sc, y0, rw * sc, rh * sc});
    (void)t;
    (void)s;
  }

  void drawWebtoon() {
    float sw = stripWidth();
    float x0 = (viewW_ - sw) / 2;
    float y = -webScroll_;
    for (int i = 0; i < count_; i++) {
      float h = pageHeight(i);
      if (y + h >= -viewH_ * 0.5f && y <= viewH_ * 1.5f) {
        const Image* img = pageImage(i, std::abs(i - webPage_));
        if (y + h >= 0 && y <= viewH_) {
          if (img && img->ready()) {
            img->draw(gfx.renderer(), SDL_FRect{x0, y, sw, h});
          } else {
            SDL_SetRenderDrawColor(gfx.renderer(), 30, 30, 34, 255);
            SDL_FRect f{x0, y, sw, h};
            SDL_RenderFillRectF(gfx.renderer(), &f);
            float cy = std::max(y + 60.0f, std::min(y + h - 60.0f, viewH_ / 2.0f));
            spinnerPx(x0 + sw / 2, cy);
            if (img && img->state == Image::FAILED) textPx("Page " + std::to_string(i + 1) + ": " + img->error, x0 + sw / 2, cy + 50);
          }
        }
      }
      y += h;
    }
    contentW_ = sw;
    contentH_ = stripHeight();
  }

  // Simple text/spinner helpers in view pixels (used inside the rotated target).
  void textPx(const std::string& s, float cx, float y, float size = 22, Color c = Color(220, 220, 225)) {
    float sc = gfx.scale();
    const TextBlock& b = gfx.text(s, size, viewW_ / sc * 0.8f);
    if (!b.tex) return;
    SDL_SetTextureColorMod(b.tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(b.tex, c.a);
    SDL_FRect d{std::round(cx - b.pxW / 2.0f), std::round(y), (float)b.pxW, (float)b.pxH};
    SDL_RenderCopyF(gfx.renderer(), b.tex, nullptr, &d);
  }
  void spinnerPx(float cx, float cy) {
    float sc = gfx.scale();
    gfx.spinner(cx / sc, cy / sc, 18, Color(160, 160, 170));
  }

  void drawCentered(const std::string& msg, bool spin) {
    Color c = gSettings.readerBg == BG_WHITE ? Color(40, 40, 45) : Color(220, 220, 225);
    float cy = viewH_ / 2.0f;
    if (spin) spinnerPx(viewW_ / 2.0f, cy - 50 * gfx.scale());
    textPx(msg, viewW_ / 2.0f, cy, 22, c);
  }

  void drawTransition() {
    const Chapter& cur = m_->chapters[chapter_];
    Color c = gSettings.readerBg == BG_WHITE ? Color(30, 30, 35) : Color(230, 230, 235);
    Color dim = gSettings.readerBg == BG_WHITE ? Color(90, 90, 100) : Color(150, 150, 160);
    float sc = gfx.scale();
    float y = viewH_ / 2.0f - 120 * sc;
    if (transition_ == 1) {
      textPx("Finished:", viewW_ / 2.0f, y, 20, dim);
      textPx(cur.name, viewW_ / 2.0f, y + 32 * sc, 26, c);
      if (hasNextChapter()) {
        textPx("Next:", viewW_ / 2.0f, y + 110 * sc, 20, dim);
        textPx(m_->chapters[chapter_ + 1].name, viewW_ / 2.0f, y + 142 * sc, 26, c);
        textPx("Turn the page again to continue", viewW_ / 2.0f, y + 220 * sc, 18, dim);
      } else {
        textPx("There is no next chapter", viewW_ / 2.0f, y + 110 * sc, 24, c);
      }
    } else {
      textPx("Current:", viewW_ / 2.0f, y, 20, dim);
      textPx(cur.name, viewW_ / 2.0f, y + 32 * sc, 26, c);
      if (hasPrevChapter()) {
        textPx("Previous:", viewW_ / 2.0f, y + 110 * sc, 20, dim);
        textPx(m_->chapters[chapter_ - 1].name, viewW_ / 2.0f, y + 142 * sc, 26, c);
        textPx("Turn the page back again to go there", viewW_ / 2.0f, y + 220 * sc, 18, dim);
      } else {
        textPx("There is no previous chapter", viewW_ / 2.0f, y + 110 * sc, 24, c);
      }
    }
  }

  void drawTransitionBanner() {
    float sc = gfx.scale();
    SDL_FRect f{0, viewH_ - 120 * sc, (float)viewW_, 120 * sc};
    SDL_SetRenderDrawBlendMode(gfx.renderer(), SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gfx.renderer(), 0, 0, 0, 200);
    SDL_RenderFillRectF(gfx.renderer(), &f);
    std::string msg = hasNextChapter() ? "End of chapter. Press again for: " + m_->chapters[chapter_ + 1].name
                                       : "End of the last chapter";
    textPx(msg, viewW_ / 2.0f, viewH_ - 80 * sc, 20);
  }

  /// Page number, loading banner and the overlay (screen-aligned, unrotated).
  void drawChrome() {
    const Theme& t = gfx.theme;
    float W = gfx.width(), H = gfx.height();
    if (loading_ && src_) {
      Rect r(W / 2 - 160, 20, 320, 44);
      gfx.fillRoundRect(r, 22, Color(0, 0, 0, 190));
      gfx.spinner(r.x + 30, r.y + 22, 10, Color(220, 220, 225));
      gfx.drawTextFit("Opening " + m_->chapters[chapter_].name, r.x + 52, r.y + 22 - gfx.lineHeight(17) / 2, 17, 250,
                      Color(230, 230, 235));
    }
    if (!overlay_ && gSettings.showPageNumber && src_ && count_ > 0) {
      std::string pn;
      if (transition_ == 0 || webtoon()) {
        int p = webtoon() ? webPage_ : page_;
        const Spread& sp = spreads_.empty() ? Spread() : spreads_[spreadOf(p)];
        pn = std::to_string(p + 1);
        if (!webtoon() && sp.b >= 0) pn += "-" + std::to_string(sp.b + 1);
        pn += " / " + std::to_string(count_);
      }
      if (!pn.empty()) {
        float w = gfx.textWidth(pn, 16) + 24;
        Rect r(W / 2 - w / 2, H - 38, w, 28);
        gfx.fillRoundRect(r, 14, Color(0, 0, 0, 140));
        gfx.drawText(pn, W / 2, r.y + 14 - gfx.lineHeight(16) / 2, 16, Color(235, 235, 240), ALIGN_CENTER);
      }
    }
    if (!overlay_) return;
    // Top bar
    topBar_ = Rect(0, 0, W, 76);
    gfx.fillRect(topBar_, t.surface.withAlpha(240));
    backRect_ = Rect(10, 10, 56, 56);
    gfx.icon(Gfx::ICON_ARROW_LEFT, backRect_.x + 28, backRect_.y + 28, 26, t.text);
    gfx.drawTextFit(m_->title, 76, 10, 22, W - 400, t.text, ALIGN_LEFT, true);
    gfx.drawTextFit(chapter_ >= 0 ? m_->chapters[chapter_].name : "", 76, 42, 17, W - 400, t.textDim);
    std::string info = src_ ? std::string(readingModeName(mode())) : "";
    gfx.drawText(info, W - 24, 26, 17, t.textDim, ALIGN_RIGHT);

    // Bottom panel
    bottomBar_ = Rect(0, H - 214, W, 214);
    gfx.fillRect(bottomBar_, t.surface.withAlpha(240));
    float y = bottomBar_.y + 18;
    // The arrows point where they go on screen: in right-to-left mode the
    // left button is the next chapter.
    Rect leftB(24, y, 56, 56), rightB(W - 80, y, 56, 56);
    bool leftOk = rtl() ? hasNextChapter() : hasPrevChapter();
    bool rightOk = rtl() ? hasPrevChapter() : hasNextChapter();
    gfx.fillRoundRect(leftB, 28, leftOk ? t.surface2 : t.surface);
    gfx.fillRoundRect(rightB, 28, rightOk ? t.surface2 : t.surface);
    gfx.icon(Gfx::ICON_ARROW_LEFT, leftB.x + 28, y + 28, 24, leftOk ? t.text : t.textFaint);
    gfx.icon(Gfx::ICON_ARROW_RIGHT, rightB.x + 28, y + 28, 24, rightOk ? t.text : t.textFaint);
    prevChRect_ = rtl() ? rightB : leftB;
    nextChRect_ = rtl() ? leftB : rightB;
    sliderRect_ = Rect(150, y + 16, W - 300, 24);
    gfx.fillRoundRect(Rect(sliderRect_.x, sliderRect_.y + 9, sliderRect_.w, 6), 3, t.surfaceHi);
    if (count_ > 1) {
      float f = (float)sliderPage_ / (count_ - 1);
      if (rtl()) f = 1 - f;
      float kx = sliderRect_.x + f * sliderRect_.w;
      if (rtl()) gfx.fillRoundRect(Rect(kx, sliderRect_.y + 9, sliderRect_.right() - kx, 6), 3, t.accent);
      else gfx.fillRoundRect(Rect(sliderRect_.x, sliderRect_.y + 9, kx - sliderRect_.x, 6), 3, t.accent);
      gfx.fillCircle(kx, sliderRect_.y + 12, overlayRow_ == ROW_SLIDER ? 13 : 10, t.accent);
      if (overlayRow_ == ROW_SLIDER) gfx.strokeRoundRect(Rect(kx - 18, sliderRect_.y - 6, 36, 36), 18, 2.5f, t.text);
    }
    std::string pg = std::to_string(sliderPage_ + 1);
    std::string tot = std::to_string(count_);
    gfx.drawText(rtl() ? tot : pg, sliderRect_.x - 20, y + 16, 18, t.text, ALIGN_RIGHT);
    gfx.drawText(rtl() ? pg : tot, sliderRect_.right() + 20, y + 16, 18, t.text);

    auto qb = quickButtons();
    quickRects_.clear();
    float bw = std::min(190.0f, (W - 48 - 10 * (qb.size() - 1)) / qb.size());
    float bx = (W - (bw * qb.size() + 10 * (qb.size() - 1))) / 2;
    float by = y + 74;
    for (size_t i = 0; i < qb.size(); i++) {
      Rect r(bx + i * (bw + 10), by, bw, 66);
      quickRects_.push_back(r);
      bool sel = overlayRow_ == ROW_BUTTONS && (int)i == quickSel_;
      gfx.fillRoundRect(r, 14, sel ? t.surfaceHi : t.surface2);
      if (sel) gfx.strokeRoundRect(r, 14, 2.5f, t.accent);
      gfx.drawText(qb[i].label, r.x + bw / 2, r.y + 8, 15, t.textDim, ALIGN_CENTER);
      gfx.drawTextFit(qb[i].value, r.x + bw / 2, r.y + 32, 18, bw - 16, t.text, ALIGN_CENTER, true);
    }
    // hints
    std::vector<Hint> h = {{"ZL/ZR", "Chapter"}, {"Y", "Zoom"}, {"B", "Close"}, {"A", "Select"}};
    float hx = W - 24;
    for (auto it = h.rbegin(); it != h.rend(); ++it) {
      hx -= gfx.buttonHintWidth(it->button, it->label);
      gfx.drawButtonHint(it->button, it->label, hx, H - 38, t.textFaint);
      hx -= 22;
    }
  }

 private:
  Manga* m_;
  int chapter_ = -1;
  std::unique_ptr<ChapterLoad> load_;
  std::shared_ptr<PageSource> src_;
  std::string oldPrefix_;
  bool loading_ = false;
  std::string error_;
  int pendingPage_ = -1;
  int count_ = 0;
  int page_ = 0;
  int transition_ = 0;  // -1 before the first page, 1 after the last
  std::vector<float> aspects_;
  std::vector<Spread> spreads_;
  // view
  int viewW_ = 1280, viewH_ = 720, lastViewW_ = 0, lastViewH_ = 0;
  SDL_Texture* target_ = nullptr;
  float zoom_ = 1, panX_ = 0, panY_ = 0;
  bool panInit_ = false, startAtEnd_ = false;
  int lastPanPage_ = -1;
  float contentW_ = 0, contentH_ = 0;
  float slide_ = 0, dragOffset_ = 0;
  float dt_ = 1 / 60.0f;
  float sinceSave_ = 0;
  // webtoon
  std::vector<float> heights_;
  float webScroll_ = 0, webTarget_ = 0, webFling_ = 0, webZoom_ = 1;
  int webPage_ = 0, webJumpTo_ = -1;
  bool transitionArmed_ = false;
  // overlay
  bool overlay_ = false;
  int overlayRow_ = ROW_SLIDER;
  int sliderPage_ = 0;
  int quickSel_ = 0;
  Rect topBar_, bottomBar_, backRect_, prevChRect_, nextChRect_, sliderRect_;
  std::vector<Rect> quickRects_;
};

}  // namespace

std::unique_ptr<Screen> makeReaderScreen(Manga* m, int chapterIndex, int page) {
  return std::make_unique<ReaderScreen>(m, chapterIndex, page);
}
