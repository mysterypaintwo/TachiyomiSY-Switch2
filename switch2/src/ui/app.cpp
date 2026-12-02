// SPDX-License-Identifier: Apache-2.0
#include "app.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <functional>

#include "../core/fsutil.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/page_source.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include "images.h"

App gApp;

namespace {
float approach(float cur, float target, float dt, float speed = 18) {
  float k = 1 - std::exp(-speed * dt);
  float v = cur + (target - cur) * k;
  if (std::fabs(target - v) < 0.5f) v = target;
  return v;
}
float gDt = 1 / 60.0f;
}  // namespace

// ------------------------------------------------------------------ theme --

Color accentColor(int i) {
  static const Color c[] = {{86, 140, 255}, {38, 196, 180}, {92, 196, 92}, {255, 150, 60},
                            {240, 98, 146}, {160, 110, 255}, {239, 83, 80}, {245, 200, 60}};
  return c[(i < 0 || i > 7) ? 0 : i];
}

const char* accentName(int i) {
  static const char* n[] = {"Blue", "Teal", "Green", "Orange", "Pink", "Purple", "Red", "Yellow"};
  return n[(i < 0 || i > 7) ? 0 : i];
}

void applyTheme() {
  Theme t;
  Color acc = accentColor(gSettings.accent);
  if (gSettings.theme == THEME_LIGHT) {
    t.bg = {244, 245, 248};
    t.surface = {255, 255, 255};
    t.surface2 = {234, 236, 241};
    t.surfaceHi = {222, 225, 232};
    t.text = {24, 25, 30};
    t.textDim = {88, 92, 104};
    t.textFaint = {140, 144, 156};
    t.divider = {0, 0, 0, 28};
    t.scrim = {0, 0, 0, 120};
  } else {
    bool amoled = gSettings.theme == THEME_AMOLED;
    t.bg = amoled ? Color(0, 0, 0) : Color(17, 18, 22);
    t.surface = amoled ? Color(14, 14, 16) : Color(27, 28, 34);
    t.surface2 = amoled ? Color(24, 24, 28) : Color(36, 38, 45);
    t.surfaceHi = amoled ? Color(36, 36, 42) : Color(48, 50, 60);
    t.text = {236, 237, 242};
    t.textDim = {164, 168, 180};
    t.textFaint = {108, 112, 124};
    t.divider = {255, 255, 255, 22};
    t.scrim = {0, 0, 0, 170};
  }
  t.accent = acc;
  int lum = (acc.r * 299 + acc.g * 587 + acc.b * 114) / 1000;
  t.accentText = lum > 150 ? Color(16, 16, 20) : Color(255, 255, 255);
  t.danger = {239, 83, 80};
  t.ok = {92, 196, 120};
  gfx.theme = t;
}

// ---------------------------------------------------------------- dialogs --

struct App::Dialog {
  enum Kind { MENU, CONFIRM, INFO } kind = MENU;
  std::string title, message, okLabel;
  std::vector<MenuItem> items;
  std::function<void(int)> onPick;
  std::function<void()> onOk;
  bool danger = false;
  ListView list;
  int button = 1;  // confirm: 0 = cancel, 1 = ok
  float appear = 0;
  Rect box;
};

void App::menu(const std::string& title, const std::vector<MenuItem>& items, std::function<void(int)> onPick,
               int selected) {
  auto d = std::make_unique<Dialog>();
  d->kind = Dialog::MENU;
  d->title = title;
  d->items = items;
  d->onPick = std::move(onPick);
  d->list.count = (int)items.size();
  d->list.itemH = 56;
  d->list.selected = std::max(0, std::min(selected, (int)items.size() - 1));
  dialogs_.push_back(std::move(d));
  gInput.consumeAll();
}

void App::confirm(const std::string& title, const std::string& message, const std::string& okLabel,
                  std::function<void()> onOk, bool danger) {
  auto d = std::make_unique<Dialog>();
  d->kind = Dialog::CONFIRM;
  d->title = title;
  d->message = message;
  d->okLabel = okLabel;
  d->onOk = std::move(onOk);
  d->danger = danger;
  d->button = danger ? 0 : 1;
  dialogs_.push_back(std::move(d));
  gInput.consumeAll();
}

void App::info(const std::string& title, const std::string& message) {
  auto d = std::make_unique<Dialog>();
  d->kind = Dialog::INFO;
  d->title = title;
  d->message = message;
  d->okLabel = "OK";
  dialogs_.push_back(std::move(d));
  gInput.consumeAll();
}

void App::toast(const std::string& message, float seconds) {
  toast_ = message;
  toastTime_ = seconds;
  LOGD("toast: %s", message.c_str());
}

// ------------------------------------------------------------------ stack --

void App::push(std::unique_ptr<Screen> s) {
  stack_.push_back(std::move(s));
  gInput.consumeAll();
}

void App::pop() {
  if (stack_.size() <= 1) return;
  // Destroy at the end of the frame: pop() is usually called from the
  // screen's own update().
  graveyard_.push_back(std::move(stack_.back()));
  stack_.pop_back();
  gInput.consumeAll();
  if (!stack_.empty()) stack_.back()->onResume();
}

void App::popToRoot() {
  while (stack_.size() > 1) {
    graveyard_.push_back(std::move(stack_.back()));
    stack_.pop_back();
  }
  gInput.consumeAll();
  stack_.back()->onResume();
}

Screen* App::top() { return stack_.empty() ? nullptr : stack_.back().get(); }

void App::suspendAll() {
  for (auto& s : stack_) s->onSuspend();
}

Rect App::contentRect() const {
  return Rect(0, kStatusH, gfx.width(), gfx.height() - kStatusH - kHintH);
}

void App::update(float dt) {
  gDt = dt;
  if (toastTime_ > 0) toastTime_ -= dt;
  if (!dialogs_.empty()) {
    Dialog& d = *dialogs_.back();
    d.appear = std::min(1.0f, d.appear + dt * 7);
    bool close = false;
    if (d.kind == Dialog::MENU) {
      Rect area(d.box.x, d.box.y + 64, d.box.w, d.box.h - 64 - 12);
      int pick = d.list.update(area);
      if (pick >= 0 && pick < (int)d.items.size() && d.items[pick].enabled) {
        auto cb = d.onPick;
        dialogs_.pop_back();
        gInput.consumeAll();
        if (cb) cb(pick);
        return;
      }
      if (gInput.pressed(BTN_B) || (gInput.pointer.tapped && !d.box.contains(gInput.pointer.x, gInput.pointer.y)))
        close = true;
    } else {
      if (d.kind == Dialog::CONFIRM) {
        if (gInput.repeat(BTN_LEFT)) d.button = 0;
        if (gInput.repeat(BTN_RIGHT)) d.button = 1;
      }
      bool ok = false;
      if (gInput.pressed(BTN_A)) {
        if (d.kind == Dialog::INFO || d.button == 1) ok = true;
        else close = true;
      }
      if (gInput.pointer.tapped) {
        float bw = 170, by = d.box.bottom() - 70;
        Rect okR(d.box.right() - 24 - bw, by, bw, 50), cancelR(okR.x - 16 - bw, by, bw, 50);
        if (okR.contains(gInput.pointer.x, gInput.pointer.y)) ok = true;
        else if (d.kind == Dialog::CONFIRM && cancelR.contains(gInput.pointer.x, gInput.pointer.y)) close = true;
        else if (!d.box.contains(gInput.pointer.x, gInput.pointer.y)) close = true;
      }
      if (gInput.pressed(BTN_B)) close = true;
      if (ok) {
        auto cb = d.onOk;
        dialogs_.pop_back();
        gInput.consumeAll();
        if (cb) cb();
        return;
      }
    }
    if (close) {
      dialogs_.pop_back();
      gInput.consumeAll();
    }
    return;
  }
  if (Screen* s = top()) s->update(dt);
  graveyard_.clear();
}

void App::drawStatusBar(const std::string& title) {
  const Theme& t = gfx.theme;
  gfx.fillRect(Rect(0, 0, gfx.width(), kStatusH), t.bg);
  gfx.drawTextFit(title, 28, 9, 22, gfx.width() * 0.55f, t.text, ALIGN_LEFT, true);
  float x = gfx.width() - 24;
  // clock
  time_t now = time(nullptr);
  struct tm tmv;
  localtime_r(&now, &tmv);
  char clk[16];
  snprintf(clk, sizeof(clk), "%d:%02d", tmv.tm_hour, tmv.tm_min);
  x -= gfx.drawText(clk, x, 11, 19, t.text, ALIGN_RIGHT);
  // battery
  int pct = platform::batteryPercent();
  if (pct >= 0) {
    x -= 14;
    Rect b(x - 34, 15, 30, 15);
    gfx.strokeRoundRect(b, 3, 1.6f, t.textDim);
    gfx.fillRect(Rect(b.right(), b.y + 4, 3, 7), t.textDim);
    Color fill = pct <= 15 && !platform::charging() ? t.danger : platform::charging() ? t.ok : t.text;
    gfx.fillRoundRect(Rect(b.x + 3, b.y + 3, (b.w - 6) * pct / 100.0f, b.h - 6), 1.5f, fill);
    x = b.x - 6;
    char ps[16];
    snprintf(ps, sizeof(ps), "%d%%", pct);
    x -= gfx.drawText(ps, x, 12, 16, t.textDim, ALIGN_RIGHT);
  }
  // network
  int bars = platform::wifiStrength();
  x -= 16;
  for (int i = 0; i < 3; i++) {
    float h = 6 + i * 5;
    gfx.fillRoundRect(Rect(x - 22 + i * 8, 30 - h, 5, h), 1.5f, i < bars ? t.text : t.textFaint.withAlpha(90));
  }
  x -= 30;
  // transfer indicators
  if (platform::ftpState() == platform::ServiceState::Running) {
    x -= gfx.drawText("FTP", x, 12, 16, t.accent, ALIGN_RIGHT, true) + 12;
  }
  if (platform::mtpStatus().state == platform::ServiceState::Running) {
    x -= gfx.drawText("MTP", x, 12, 16, t.accent, ALIGN_RIGHT, true) + 12;
  }
  if (gLibrary.scanning()) {
    gfx.spinner(x - 10, 22, 8, t.textDim);
  }
}

void App::drawHintBar(const std::vector<Hint>& hints) {
  const Theme& t = gfx.theme;
  float y = gfx.height() - kHintH;
  gfx.fillRect(Rect(0, y, gfx.width(), kHintH), t.bg);
  gfx.fillRect(Rect(24, y, gfx.width() - 48, 1), t.divider);
  float x = gfx.width() - 28;
  for (auto it = hints.rbegin(); it != hints.rend(); ++it) {
    float w = gfx.buttonHintWidth(it->button, it->label);
    x -= w;
    gfx.drawButtonHint(it->button, it->label, x, y + 10, t.textDim);
    x -= 26;
  }
}

void App::draw() {
  const Theme& t = gfx.theme;
  Screen* s = top();
  if (!s) return;
  if (!s->fullscreen()) gfx.clear(t.bg);
  s->draw();
  if (!s->fullscreen()) {
    drawStatusBar(s->title());
    std::vector<Hint> h;
    s->hints(h);
    drawHintBar(h);
  }

  for (auto& dp : dialogs_) {
    Dialog& d = *dp;
    float a = d.appear;
    gfx.fillRect(Rect(0, 0, gfx.width(), gfx.height()), t.scrim.withAlphaF(a * t.scrim.a / 255.0f));
    float w = d.kind == Dialog::MENU ? 560 : 640;
    float h;
    if (d.kind == Dialog::MENU) {
      h = std::min(gfx.height() - 120, 64 + d.list.itemH * d.items.size() + 12);
    } else {
      float mh = gfx.text(d.message, 20, w - 56).h;
      h = 64 + mh + 24 + 90;
    }
    float slide = (1 - a) * 30;
    d.box = Rect((gfx.width() - w) / 2, (gfx.height() - h) / 2 + slide, w, h);
    gfx.fillRoundRect(Rect(d.box.x, d.box.y + 6, d.box.w, d.box.h), 18, Color(0, 0, 0, (uint8_t)(70 * a)));
    gfx.fillRoundRect(d.box, 18, t.surface);
    gfx.drawTextFit(d.title, d.box.x + 28, d.box.y + 20, 24, w - 56, t.text, ALIGN_LEFT, true);
    if (d.kind == Dialog::MENU) {
      Rect area(d.box.x, d.box.y + 64, d.box.w, d.box.h - 64 - 12);
      gfx.setClip(&area);
      for (int i = 0; i < (int)d.items.size(); i++) {
        if (!d.list.visible(area, i)) continue;
        Rect r = d.list.row(area, i);
        const MenuItem& it = d.items[i];
        if (it.separatorAbove) gfx.fillRect(Rect(r.x + 24, r.y, r.w - 48, 1), t.divider);
        if (i == d.list.selected) gfx.fillRoundRect(r.inset(6), 10, t.surfaceHi);
        Color tc = it.enabled ? t.text : t.textFaint;
        float lx = r.x + 28;
        if (it.checked) {
          gfx.icon(Gfx::ICON_CHECK, r.x + 34, r.y + r.h / 2, 20, t.accent);
        }
        lx = r.x + 60;
        float valW = it.value.empty() ? 0 : std::min(220.0f, gfx.textWidth(it.value, 18) + 4);
        gfx.drawTextFit(it.label, lx, r.y + (r.h - gfx.lineHeight(20)) / 2, 20, r.w - (lx - r.x) - valW - 40, tc);
        if (!it.value.empty())
          gfx.drawTextFit(it.value, r.right() - 28, r.y + (r.h - gfx.lineHeight(18)) / 2, 18, 220, t.accent,
                          ALIGN_RIGHT);
      }
      gfx.setClip(nullptr);
      d.list.drawScrollbar(area);
    } else {
      gfx.drawParagraph(d.message, d.box.x + 28, d.box.y + 66, 20, w - 56, t.textDim);
      float bw = 170, by = d.box.bottom() - 70;
      Rect okR(d.box.right() - 24 - bw, by, bw, 50);
      Color okC = d.danger ? t.danger : t.accent;
      bool okFocus = d.kind == Dialog::INFO || d.button == 1;
      gfx.fillRoundRect(okR, 25, okFocus ? okC : t.surface2);
      gfx.drawText(d.okLabel, okR.x + bw / 2, okR.y + 25 - gfx.lineHeight(20) / 2, 20, okFocus ? t.accentText : t.text,
                   ALIGN_CENTER, true);
      if (d.kind == Dialog::CONFIRM) {
        Rect cR(okR.x - 16 - bw, by, bw, 50);
        gfx.fillRoundRect(cR, 25, d.button == 0 ? t.surfaceHi : t.surface2);
        if (d.button == 0) gfx.strokeRoundRect(cR, 25, 2.5f, t.text);
        gfx.drawText("Cancel", cR.x + bw / 2, cR.y + 25 - gfx.lineHeight(20) / 2, 20, t.text, ALIGN_CENTER, true);
      }
    }
  }

  if (toastTime_ > 0 && !toast_.empty()) {
    float a = std::min(1.0f, toastTime_ * 4);
    float tw = std::min(gfx.width() - 80, gfx.textWidth(toast_, 19) + 48);
    Rect r((gfx.width() - tw) / 2, gfx.height() - kHintH - 70, tw, 48);
    gfx.fillRoundRect(r, 24, Color(40, 42, 50, (uint8_t)(235 * a)));
    gfx.drawTextFit(toast_, r.x + 24, r.y + 24 - gfx.lineHeight(19) / 2, 19, tw - 48, Color(240, 240, 245, (uint8_t)(255 * a)));
  }
}

// ---------------------------------------------------------------- widgets --

void drawFocus(const Rect& r, float radius) {
  float pulse = 0.75f + 0.25f * std::sin((float)gfx.time() * 4);
  gfx.strokeRoundRect(Rect(r.x - 4, r.y - 4, r.w + 8, r.h + 8), radius + 4, 3.5f, gfx.theme.accent.withAlphaF(pulse));
}

Rect ListView::row(const Rect& a, int i) const { return Rect(a.x, a.y + i * itemH - scroll, a.w, itemH); }

bool ListView::visible(const Rect& a, int i) const {
  Rect r = row(a, i);
  return r.bottom() > a.y && r.y < a.bottom();
}

void ListView::clamp(const Rect& a) {
  float maxS = std::max(0.0f, count * itemH - a.h);
  target = std::max(0.0f, std::min(target, maxS));
}

void ListView::ensureVisible(const Rect& a) {
  float top = selected * itemH, bot = top + itemH;
  float margin = itemH * 0.6f;
  if (top - margin < target) target = top - margin;
  if (bot + margin > target + a.h) target = bot + margin - a.h;
  clamp(a);
}

int ListView::update(const Rect& a, bool accept, int* longPressed) {
  moved = false;
  if (count <= 0) {
    selected = 0;
    scroll = target = 0;
    return -1;
  }
  int activated = -1;
  if (accept) {
    int old = selected;
    if (gInput.repeat(BTN_UP)) selected = selected > 0 ? selected - 1 : (gInput.pressed(BTN_UP) ? count - 1 : 0);
    if (gInput.repeat(BTN_DOWN)) selected = selected < count - 1 ? selected + 1 : (gInput.pressed(BTN_DOWN) ? 0 : count - 1);
    int page = std::max(1, (int)(a.h / itemH) - 1);
    // ZL/ZR page through the list (L/R switch tabs on the main screen).
    if (gInput.repeat(BTN_ZL)) selected = std::max(0, selected - page);
    if (gInput.repeat(BTN_ZR)) selected = std::min(count - 1, selected + page);
    if (selected != old) {
      moved = true;
      ensureVisible(a);
    }
    if (gInput.pressed(BTN_A)) activated = selected;
    // Right stick scrolls freely.
    if (gInput.ry() != 0) {
      target += gInput.ry() * 1400 * gDt;
      clamp(a);
    }
    Pointer& p = gInput.pointer;
    if (p.down && p.dragging && a.contains(p.startX, p.startY) && !p.pinching) {
      target -= p.dy;
      scroll = target;
      fling_ = 0;
      // allow overscroll feel by not clamping while dragging
      clamp(a);
      scroll = target;
    }
    if (p.released && p.dragging && a.contains(p.startX, p.startY)) fling_ = -p.vy;
    if (p.tapped && a.contains(p.x, p.y)) {
      int i = (int)((p.y - a.y + scroll) / itemH);
      if (i >= 0 && i < count) {
        selected = i;
        activated = i;
      }
    }
    if (p.longPress && a.contains(p.x, p.y) && longPressed) {
      int i = (int)((p.y - a.y + scroll) / itemH);
      if (i >= 0 && i < count) {
        selected = i;
        *longPressed = i;
      }
    }
    if (p.wheel != 0 && a.contains(p.x, p.y)) {
      target -= p.wheel * itemH;
      clamp(a);
    }
  }
  if (fling_ != 0) {
    target += fling_ * gDt;
    fling_ *= std::exp(-4.0f * gDt);
    if (std::fabs(fling_) < 20) fling_ = 0;
    float before = target;
    clamp(a);
    if (before != target) fling_ = 0;
    scroll = target;
  }
  selected = std::max(0, std::min(selected, count - 1));
  clamp(a);
  scroll = approach(scroll, target, gDt);
  return activated;
}

void ListView::drawScrollbar(const Rect& a) {
  float total = count * itemH;
  if (total <= a.h + 1) return;
  float h = std::max(30.0f, a.h * a.h / total);
  float y = a.y + (a.h - h) * (scroll / (total - a.h));
  gfx.fillRoundRect(Rect(a.right() - 8, y, 4, h), 2, gfx.theme.textFaint.withAlpha(120));
}

void GridView::layout(const Rect& a, int columnsWanted, float aspect, float captionH) {
  captionH_ = captionH;
  float minW = 150;
  if (columnsWanted > 0) columns = columnsWanted;
  else columns = std::max(2, (int)((a.w - gap) / (minW + gap)));
  cellW = (a.w - gap * (columns + 1)) / columns;
  cellH = cellW * aspect + captionH;
}

Rect GridView::cell(const Rect& a, int i) const {
  int c = i % columns, r = i / columns;
  return Rect(a.x + gap + c * (cellW + gap), a.y + gap + r * (cellH + gap) - scroll, cellW, cellH);
}

bool GridView::visible(const Rect& a, int i) const {
  Rect r = cell(a, i);
  return r.bottom() > a.y - 10 && r.y < a.bottom() + 10;
}

void GridView::ensureVisible(const Rect& a) {
  int row = selected / columns;
  float top = gap + row * (cellH + gap), bot = top + cellH + gap;
  if (top - gap < target) target = top - gap;
  if (bot > target + a.h) target = bot - a.h;
  int rows = (count + columns - 1) / columns;
  float maxS = std::max(0.0f, gap + rows * (cellH + gap) - a.h);
  target = std::max(0.0f, std::min(target, maxS));
}

int GridView::update(const Rect& a, bool accept, int* longPressed) {
  moved = false;
  int rows = (count + columns - 1) / columns;
  float maxS = std::max(0.0f, gap + rows * (cellH + gap) - a.h);
  if (count <= 0) {
    selected = 0;
    scroll = target = 0;
    return -1;
  }
  int activated = -1;
  if (accept) {
    int old = selected;
    if (gInput.repeat(BTN_LEFT) && selected % columns > 0) selected--;
    if (gInput.repeat(BTN_RIGHT) && selected % columns < columns - 1 && selected + 1 < count) selected++;
    if (gInput.repeat(BTN_UP) && selected >= columns) selected -= columns;
    if (gInput.repeat(BTN_DOWN)) {
      if (selected + columns < count) selected += columns;
      else if (selected / columns < rows - 1) selected = count - 1;
    }
    if (gInput.repeat(BTN_ZR)) selected = std::min(count - 1, selected + columns * 3);
    if (gInput.repeat(BTN_ZL)) selected = std::max(0, selected - columns * 3);
    if (selected != old) {
      moved = true;
      ensureVisible(a);
    }
    if (gInput.pressed(BTN_A)) activated = selected;
    if (gInput.ry() != 0) target += gInput.ry() * 1400 * gDt;
    Pointer& p = gInput.pointer;
    if (p.down && p.dragging && a.contains(p.startX, p.startY) && !p.pinching) {
      target -= p.dy;
      fling_ = 0;
      target = std::max(0.0f, std::min(target, maxS));
      scroll = target;
    }
    if (p.released && p.dragging && a.contains(p.startX, p.startY)) fling_ = -p.vy;
    if ((p.tapped || (p.longPress && longPressed)) && a.contains(p.x, p.y)) {
      for (int i = 0; i < count; i++) {
        if (!visible(a, i)) continue;
        if (cell(a, i).contains(p.x, p.y)) {
          selected = i;
          if (p.tapped) activated = i;
          else *longPressed = i;
          break;
        }
      }
    }
    if (p.wheel != 0 && a.contains(p.x, p.y)) target -= p.wheel * cellH / 2;
  }
  if (fling_ != 0) {
    target += fling_ * gDt;
    fling_ *= std::exp(-4.0f * gDt);
    if (std::fabs(fling_) < 20) fling_ = 0;
    scroll = target;
  }
  if (target < 0 || target > maxS) fling_ = 0;
  target = std::max(0.0f, std::min(target, maxS));
  selected = std::max(0, std::min(selected, count - 1));
  scroll = approach(scroll, target, gDt);
  return activated;
}

void GridView::drawScrollbar(const Rect& a) {
  int rows = (count + columns - 1) / columns;
  float total = gap + rows * (cellH + gap);
  if (total <= a.h + 1) return;
  float h = std::max(30.0f, a.h * a.h / total);
  float y = a.y + (a.h - h) * (scroll / (total - a.h));
  gfx.fillRoundRect(Rect(a.right() - 6, y, 4, h), 2, gfx.theme.textFaint.withAlpha(120));
}

// ---------------------------------------------------------------- helpers --

std::string relativeTime(int64_t t) {
  if (t <= 0) return "";
  int64_t d = (int64_t)time(nullptr) - t;
  if (d < 60) return "Just now";
  if (d < 3600) return std::to_string(d / 60) + " min ago";
  if (d < 86400) return std::to_string(d / 3600) + " h ago";
  if (d < 2 * 86400) return "Yesterday";
  if (d < 7 * 86400) return std::to_string(d / 86400) + " days ago";
  time_t tt = (time_t)t;
  struct tm tmv;
  localtime_r(&tt, &tmv);
  char buf[32];
  strftime(buf, sizeof(buf), "%d %b %Y", &tmv);
  return buf;
}

std::string formatBytes(uint64_t b) {
  char buf[32];
  if (b < 1024) snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)b);
  else if (b < 1024 * 1024) snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
  else if (b < 1024ull * 1024 * 1024) snprintf(buf, sizeof(buf), "%.1f MB", b / 1048576.0);
  else snprintf(buf, sizeof(buf), "%.2f GB", b / 1073741824.0);
  return buf;
}

const Image* mangaCover(Manga& m, int priority) {
  // Before the folder scan, only library.json is known: no cover path yet.
  if (!m.scanned) return nullptr;
  std::string key = "cover:" + m.key;
  std::string coverPath = m.coverPath;
  std::string firstChapter = m.chapters.empty() ? "" : m.chapters[0].path;
  // Extracted covers are cached in <data>/covers so archives are opened once.
  std::string cacheName;
  for (char c : m.key) cacheName += (isalnum((unsigned char)c) ? c : '_');
  if (cacheName.size() > 120) cacheName = cacheName.substr(cacheName.size() - 120);
  std::string cachePath = fsutil::join(fsutil::join(platform::dataDir(), "covers"), cacheName + ".img");
  ImageLoader loader = [coverPath, firstChapter, cachePath](std::vector<uint8_t>& out, std::string& err) {
    if (!coverPath.empty()) return fsutil::readFile(coverPath, out);
    if (fsutil::isFile(cachePath) && fsutil::readFile(cachePath, out)) return true;
    if (firstChapter.empty()) {
      err = "no cover";
      return false;
    }
    if (!readFirstPage(firstChapter, out, err)) return false;
    fsutil::mkdirs(fsutil::parent(cachePath));
    fsutil::writeFileAtomic(cachePath, std::string(out.begin(), out.end()));
    return true;
  };
  int s = (int)std::ceil(gfx.scale());
  return gImages.get(key, loader, priority, 220 * s, 320 * s);
}

void drawCover(Manga& m, const Rect& r, float radius, int priority) {
  const Theme& t = gfx.theme;
  gfx.fillRoundRect(r, radius, t.surface2);
  const Image* img = mangaCover(m, priority);
  if (img && img->ready() && !img->tiles.empty()) {
    // Crop to the cell (keep the top), then round the corners by drawing
    // the background color over them.
    float ta = (float)img->w / img->h, da = r.w / r.h;
    SDL_Rect src{0, 0, img->w, img->h};
    if (ta > da) {
      src.w = (int)(img->h * da);
      src.x = (img->w - src.w) / 2;
    } else {
      src.h = (int)(img->w / da);
    }
    SDL_FRect d = gfx.pxf(r);
    SDL_RenderCopyF(gfx.renderer(), img->tiles[0].tex, &src, &d);
    // corner masks
    float rr = radius;
    Color bg = t.bg;
    for (int k = 0; k < 4; k++) {
      float cx = k % 2 ? r.right() - rr : r.x + rr, cy = k / 2 ? r.bottom() - rr : r.y + rr;
      float sx = k % 2 ? 1.f : -1.f, sy = k / 2 ? 1.f : -1.f;
      // draw a small fan masking outside the arc
      std::vector<SDL_Vertex> v;
      std::vector<int> idx;
      SDL_Color col{bg.r, bg.g, bg.b, 255};
      float s = gfx.scale();
      v.push_back({{(cx + sx * rr) * s, (cy + sy * rr) * s}, col, {0, 0}});
      int seg = 6;
      for (int i = 0; i <= seg; i++) {
        float ang = 3.14159265f / 2 * i / seg;
        v.push_back({{(cx + sx * std::cos(ang) * rr) * s, (cy + sy * std::sin(ang) * rr) * s}, col, {0, 0}});
      }
      for (int i = 1; i < seg + 1; i++) idx.insert(idx.end(), {0, i, i + 1});
      SDL_RenderGeometry(gfx.renderer(), nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
    }
  } else if (img && img->state == Image::FAILED) {
    gfx.icon(Gfx::ICON_BOOK, r.x + r.w / 2, r.y + r.h / 2 - 14, r.w * 0.3f, t.textFaint);
  } else {
    gfx.spinner(r.x + r.w / 2, r.y + r.h / 2, 12, t.textFaint);
  }
}

void App::clear() {
  dialogs_.clear();
  while (!stack_.empty()) stack_.pop_back();
  graveyard_.clear();
}
