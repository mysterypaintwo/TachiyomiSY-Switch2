// SPDX-License-Identifier: Apache-2.0
// Screen stack, dialogs, toasts and shared widgets.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "gfx.h"
#include "input.h"

struct Manga;
struct Chapter;

struct Hint {
  std::string button, label;
};

class Screen {
 public:
  virtual ~Screen() = default;
  virtual void update(float dt) = 0;
  virtual void draw() = 0;
  /// Back on top after the screen above it was popped.
  virtual void onResume() {}
  /// The app is going to the background (HOME/sleep) or closing: save now.
  virtual void onSuspend() {}
  /// Hide the status bar / hint bar (reader).
  virtual bool fullscreen() const { return false; }
  virtual std::string title() const { return ""; }
  virtual void hints(std::vector<Hint>& out) { (void)out; }
};

struct MenuItem {
  std::string label;
  std::string value;     // shown right-aligned (current setting)
  bool checked = false;  // shows a check mark
  bool enabled = true;
  bool separatorAbove = false;
};

class App {
 public:
  void push(std::unique_ptr<Screen> s);
  void pop();
  /// Pops every screen above the root.
  void popToRoot();
  Screen* top();
  size_t depth() const { return stack_.size(); }

  void menu(const std::string& title, const std::vector<MenuItem>& items, std::function<void(int)> onPick,
            int selected = 0);
  void confirm(const std::string& title, const std::string& message, const std::string& okLabel,
               std::function<void()> onOk, bool danger = false);
  void info(const std::string& title, const std::string& message);
  void toast(const std::string& message, float seconds = 2.5f);
  bool dialogOpen() const { return !dialogs_.empty(); }

  void update(float dt);
  void draw();
  void suspendAll();
  /// Destroys every screen (shutdown).
  void clear();

  bool quitRequested = false;

  // Shared layout
  static constexpr float kStatusH = 44;
  static constexpr float kHintH = 46;
  Rect contentRect() const;
  void drawStatusBar(const std::string& title);
  void drawHintBar(const std::vector<Hint>& hints);

 private:
  struct Dialog;
  std::vector<std::unique_ptr<Screen>> stack_;
  std::vector<std::unique_ptr<Screen>> graveyard_;  // popped this frame
  std::vector<std::unique_ptr<Dialog>> dialogs_;
  std::string toast_;
  float toastTime_ = 0;
};

extern App gApp;

/// Vertical list with selection, smooth scrolling and touch dragging.
class ListView {
 public:
  int count = 0;
  int selected = 0;
  float itemH = 64;
  float scroll = 0;  // current offset (animated)
  float target = 0;  // wanted offset

  /// Handles d-pad and touch inside `area`. Returns the index activated
  /// with A or a tap, -1 otherwise. `touchedRow` receives a long-pressed row.
  int update(const Rect& area, bool acceptInput = true, int* longPressed = nullptr);
  /// Row rectangle in screen space for index i.
  Rect row(const Rect& area, int i) const;
  bool visible(const Rect& area, int i) const;
  void ensureVisible(const Rect& area);
  void drawScrollbar(const Rect& area);
  void clamp(const Rect& area);
  /// True for the frame the user moved the selection.
  bool moved = false;

 private:
  float fling_ = 0;
};

/// Grid of fixed-size cells (cover grids).
class GridView {
 public:
  int count = 0;
  int columns = 5;
  int selected = 0;
  float cellW = 180, cellH = 290, gap = 16;
  float scroll = 0, target = 0;
  bool moved = false;

  /// Fits columns to the area width when `autoColumns`.
  void layout(const Rect& area, int columnsWanted, float aspect = 1.45f, float captionH = 0);
  int update(const Rect& area, bool acceptInput = true, int* longPressed = nullptr);
  Rect cell(const Rect& area, int i) const;
  bool visible(const Rect& area, int i) const;
  void ensureVisible(const Rect& area);
  void drawScrollbar(const Rect& area);

 private:
  float fling_ = 0;
  float captionH_ = 0;
};

/// Draws a selection highlight ring around `r`.
void drawFocus(const Rect& r, float radius);

/// "3 min ago", "Yesterday", "12 Nov".
std::string relativeTime(int64_t unixTime);
std::string formatBytes(uint64_t bytes);

/// Cover image for a manga (cover.* in its folder, a cached extract, or the
/// first page of its first chapter). Null while loading.
const struct Image* mangaCover(Manga& m, int priority = 5);
void drawCover(Manga& m, const Rect& r, float radius = 8, int priority = 5);

/// Opens the reader on chapter `index` of `m` (page -1 = resume).
void openReader(Manga& m, int index, int page = -1);
void openManga(Manga& m);
void applyTheme();
Color accentColor(int index);
const char* accentName(int index);
