// SPDX-License-Identifier: Apache-2.0
// Drawing layer on top of SDL_Renderer.
//
// Layout is written in "design units" for a 1280x720 screen; gfx scales
// them to the real output (1920x1080 on Switch 2, docked or handheld) so text
// and lines are rasterized at native resolution instead of being upscaled.
#pragma once

#include <SDL2/SDL.h>

#include <cstdint>
#include <list>
#include <string>
#include <unordered_map>
#include <vector>

#include <SDL2/SDL_ttf.h>

struct Color {
  uint8_t r = 255, g = 255, b = 255, a = 255;
  Color() = default;
  constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255) : r(r_), g(g_), b(b_), a(a_) {}
  Color withAlpha(uint8_t na) const { return Color(r, g, b, na); }
  Color withAlphaF(float f) const { return Color(r, g, b, (uint8_t)(a * (f < 0 ? 0 : f > 1 ? 1 : f))); }
};

struct Theme {
  Color bg, surface, surface2, surfaceHi, text, textDim, textFaint, accent, accentText, danger, ok, divider, scrim;
};

enum Align { ALIGN_LEFT = 0, ALIGN_CENTER = 1, ALIGN_RIGHT = 2 };

struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
  Rect() = default;
  Rect(float x_, float y_, float w_, float h_) : x(x_), y(y_), w(w_), h(h_) {}
  bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
  float right() const { return x + w; }
  float bottom() const { return y + h; }
  Rect inset(float d) const { return Rect(x + d, y + d, w - 2 * d, h - 2 * d); }
};

/// A rendered text block (cached).
struct TextBlock {
  SDL_Texture* tex = nullptr;
  int pxW = 0, pxH = 0;  // pixels
  float w = 0, h = 0;    // design units
  int lines = 0;
};

class Gfx {
 public:
  bool init(SDL_Window* win, SDL_Renderer* ren);
  void shutdown();

  /// Call at the start of every frame (handles docked/handheld size changes).
  void beginFrame();
  void endFrame();

  SDL_Renderer* renderer() const { return ren_; }
  int pixelW() const { return pw_; }
  int pixelH() const { return ph_; }
  /// Design-space size of the screen (1280 x 720 at 16:9).
  float width() const { return dw_; }
  float height() const { return dh_; }
  float scale() const { return s_; }
  int maxTextureSize() const { return maxTex_; }

  SDL_Rect px(const Rect& r) const;
  SDL_FRect pxf(const Rect& r) const;

  void clear(Color c);
  void fillRect(const Rect& r, Color c);
  void fillRoundRect(const Rect& r, float radius, Color c);
  void strokeRect(const Rect& r, float thickness, Color c);
  void strokeRoundRect(const Rect& r, float radius, float thickness, Color c);
  void fillCircle(float cx, float cy, float radius, Color c);
  void line(float x0, float y0, float x1, float y1, float thickness, Color c);
  void verticalGradient(const Rect& r, Color top, Color bottom);
  void triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c);

  void setClip(const Rect* r);

  /// Draws `tex` into `dst` (design units). `src` in texture pixels (null = all).
  void image(SDL_Texture* tex, const Rect& dst, const SDL_Rect* src = nullptr, uint8_t alpha = 255);
  /// Draws `tex` cropped to fill `dst` while keeping its aspect ratio.
  void imageCover(SDL_Texture* tex, int texW, int texH, const Rect& dst, float radius = 0);
  /// Draws `tex` letterboxed inside `dst`.
  void imageContain(SDL_Texture* tex, int texW, int texH, const Rect& dst);

  // ---- text ----
  /// Lays out and caches a text block. `wrapW` > 0 wraps (design units);
  /// `maxLines` > 0 truncates with an ellipsis.
  const TextBlock& text(const std::string& s, float size, float wrapW = 0, int maxLines = 0, bool bold = false);
  /// Draws text with its top-left at (x, y). Returns its width.
  float drawText(const std::string& s, float x, float y, float size, Color c, Align align = ALIGN_LEFT,
                 bool bold = false);
  /// Single line, cut with an ellipsis to fit `maxW`.
  float drawTextFit(const std::string& s, float x, float y, float size, float maxW, Color c,
                    Align align = ALIGN_LEFT, bool bold = false);
  /// Wrapped paragraph; returns the height used.
  float drawParagraph(const std::string& s, float x, float y, float size, float wrapW, Color c, int maxLines = 0,
                      bool bold = false);
  float textWidth(const std::string& s, float size, bool bold = false);
  float lineHeight(float size);

  /// A controller-button pill ("A", "B", "+", "ZL", ...) followed by a label.
  float drawButtonHint(const std::string& button, const std::string& label, float x, float y, Color c);
  float buttonHintWidth(const std::string& button, const std::string& label);

  /// Spinner animation centered on (cx, cy).
  void spinner(float cx, float cy, float radius, Color c);

  /// Rasterizes simple built-in icons (vector, no assets).
  enum Icon {
    ICON_LIBRARY, ICON_HISTORY, ICON_BROWSE, ICON_MORE, ICON_FOLDER, ICON_FILE, ICON_ARCHIVE, ICON_BOOK,
    ICON_CHECK, ICON_BOOKMARK, ICON_SETTINGS, ICON_WIFI, ICON_USB, ICON_LOG, ICON_INFO, ICON_PLUS, ICON_SEARCH,
    ICON_BATTERY, ICON_ARROW_LEFT, ICON_ARROW_RIGHT, ICON_HEART, ICON_HEART_FILL, ICON_SD, ICON_UPDATE
  };
  void icon(Icon icon, float cx, float cy, float size, Color c);

  /// Frees text textures not used for a while.
  void collectGarbage();
  void flushTextCache();

  uint64_t frame() const { return frame_; }
  double time() const { return time_; }

  Theme theme;

 private:
  struct Face {
    std::vector<uint8_t> owned;
    const void* data = nullptr;
    size_t size = 0;
    std::unordered_map<int, TTF_Font*> sizes;
  };
  TTF_Font* font(size_t face, int px, bool bold);
  size_t faceFor(uint32_t cp, int px);
  SDL_Surface* renderLine(const std::string& s, int px, bool bold);
  int measureLine(const std::string& s, int px, bool bold);
  std::vector<std::string> wrap(const std::string& s, int px, int wrapPx, int maxLines, bool bold);
  std::string fitLine(const std::string& s, int px, int maxPx, bool bold);

  SDL_Window* win_ = nullptr;
  SDL_Renderer* ren_ = nullptr;
  int pw_ = 1280, ph_ = 720;
  float dw_ = 1280, dh_ = 720, s_ = 1;
  int maxTex_ = 4096;
  uint64_t frame_ = 0;
  double time_ = 0;
  std::vector<Face> faces_;
  std::unordered_map<uint32_t, size_t> cpFace_;

  struct CacheEntry {
    TextBlock block;
    uint64_t lastUsed = 0;
  };
  std::unordered_map<std::string, CacheEntry> cache_;
};

extern Gfx gfx;
