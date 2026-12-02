// SPDX-License-Identifier: Apache-2.0
#include "gfx.h"

#include <SDL2/SDL_ttf.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../core/log.h"
#include "../core/utf8.h"
#include "../platform/platform.h"

Gfx gfx;

namespace {
const float kPi = 3.14159265f;

SDL_Color sdl(Color c) { return SDL_Color{c.r, c.g, c.b, c.a}; }

bool isBreakable(uint32_t cp) {
  // CJK ideographs, kana, hangul and fullwidth forms can break anywhere.
  return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0xFF00 && cp <= 0xFFEF);
}
}  // namespace

bool Gfx::init(SDL_Window* win, SDL_Renderer* ren) {
  win_ = win;
  ren_ = ren;
  if (TTF_Init() != 0) {
    LOGE("TTF_Init failed: %s", TTF_GetError());
    return false;
  }
  for (auto& blob : platform::uiFonts()) {
    Face f;
    f.data = blob.data;
    f.size = blob.size;
    faces_.push_back(std::move(f));
    LOGI("font: %s (%zu KB)", blob.name.c_str(), blob.size / 1024);
  }
  if (faces_.empty()) {
    LOGE("no UI font available; text will not render");
  }
  SDL_RendererInfo info;
  if (SDL_GetRendererInfo(ren_, &info) == 0) {
    maxTex_ = std::max(1024, std::min(info.max_texture_width, info.max_texture_height));
    if (maxTex_ <= 0) maxTex_ = 4096;
    LOGI("renderer %s, max texture %d", info.name ? info.name : "?", maxTex_);
  }
  beginFrame();
  return true;
}

void Gfx::shutdown() {
  flushTextCache();
  for (auto& f : faces_)
    for (auto& kv : f.sizes)
      if (kv.second) TTF_CloseFont(kv.second);
  faces_.clear();
  TTF_Quit();
}

void Gfx::beginFrame() {
  frame_++;
  time_ = SDL_GetTicks64() / 1000.0;
  int w = 0, h = 0;
  SDL_GetRendererOutputSize(ren_, &w, &h);
  if (w <= 0 || h <= 0) {
    w = 1280;
    h = 720;
  }
  if (w != pw_ || h != ph_) {
    pw_ = w;
    ph_ = h;
    s_ = h / 720.0f;
    dh_ = 720.0f;
    dw_ = w / s_;
    LOGI("output size %dx%d (scale %.2f)", w, h, s_);
    flushTextCache();
  }
}

void Gfx::endFrame() {
  if ((frame_ % 120) == 0) collectGarbage();
}

SDL_Rect Gfx::px(const Rect& r) const {
  int x0 = (int)std::floor(r.x * s_), y0 = (int)std::floor(r.y * s_);
  int x1 = (int)std::floor((r.x + r.w) * s_), y1 = (int)std::floor((r.y + r.h) * s_);
  return SDL_Rect{x0, y0, x1 - x0, y1 - y0};
}

SDL_FRect Gfx::pxf(const Rect& r) const { return SDL_FRect{r.x * s_, r.y * s_, r.w * s_, r.h * s_}; }

void Gfx::clear(Color c) {
  SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, 255);
  SDL_RenderClear(ren_);
}

void Gfx::fillRect(const Rect& r, Color c) {
  if (c.a == 0) return;
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, c.a);
  SDL_FRect f = pxf(r);
  SDL_RenderFillRectF(ren_, &f);
}

void Gfx::fillRoundRect(const Rect& r, float radius, Color c) {
  if (c.a == 0 || r.w <= 0 || r.h <= 0) return;
  radius = std::min(radius, std::min(r.w, r.h) / 2);
  if (radius <= 0.5f) return fillRect(r, c);
  SDL_FRect f = pxf(r);
  float rad = radius * s_;
  int seg = std::max(4, (int)(rad / 2.5f));
  if (seg > 16) seg = 16;
  std::vector<SDL_Vertex> v;
  std::vector<int> idx;
  SDL_Color col = sdl(c);
  float cx = f.x + f.w / 2, cy = f.y + f.h / 2;
  v.push_back({{cx, cy}, col, {0, 0}});
  const float corners[4][3] = {{f.x + f.w - rad, f.y + rad, -kPi / 2},
                               {f.x + f.w - rad, f.y + f.h - rad, 0},
                               {f.x + rad, f.y + f.h - rad, kPi / 2},
                               {f.x + rad, f.y + rad, kPi}};
  for (int k = 0; k < 4; k++) {
    for (int i = 0; i <= seg; i++) {
      float a = corners[k][2] + (kPi / 2) * i / seg;
      v.push_back({{corners[k][0] + std::cos(a) * rad, corners[k][1] + std::sin(a) * rad}, col, {0, 0}});
    }
  }
  int n = (int)v.size() - 1;
  for (int i = 1; i <= n; i++) {
    idx.push_back(0);
    idx.push_back(i);
    idx.push_back(i == n ? 1 : i + 1);
  }
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  SDL_RenderGeometry(ren_, nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
}

void Gfx::strokeRect(const Rect& r, float t, Color c) {
  fillRect(Rect(r.x, r.y, r.w, t), c);
  fillRect(Rect(r.x, r.bottom() - t, r.w, t), c);
  fillRect(Rect(r.x, r.y + t, t, r.h - 2 * t), c);
  fillRect(Rect(r.right() - t, r.y + t, t, r.h - 2 * t), c);
}

void Gfx::strokeRoundRect(const Rect& r, float radius, float t, Color c) {
  if (c.a == 0) return;
  radius = std::min(radius, std::min(r.w, r.h) / 2);
  SDL_FRect f = pxf(r);
  float rad = radius * s_, th = t * s_;
  int seg = std::max(4, std::min(16, (int)(rad / 2.5f)));
  // Build the outline as a strip between the outer and inner path.
  std::vector<SDL_FPoint> outer, inner;
  const float corners[4][3] = {{f.x + f.w - rad, f.y + rad, -kPi / 2},
                               {f.x + f.w - rad, f.y + f.h - rad, 0},
                               {f.x + rad, f.y + f.h - rad, kPi / 2},
                               {f.x + rad, f.y + rad, kPi}};
  for (int k = 0; k < 4; k++) {
    for (int i = 0; i <= seg; i++) {
      float a = corners[k][2] + (kPi / 2) * i / seg;
      outer.push_back({corners[k][0] + std::cos(a) * rad, corners[k][1] + std::sin(a) * rad});
      float ir = std::max(0.0f, rad - th);
      inner.push_back({corners[k][0] + std::cos(a) * ir, corners[k][1] + std::sin(a) * ir});
    }
  }
  SDL_Color col = sdl(c);
  std::vector<SDL_Vertex> v;
  std::vector<int> idx;
  size_t n = outer.size();
  for (size_t i = 0; i < n; i++) {
    v.push_back({outer[i], col, {0, 0}});
    v.push_back({inner[i], col, {0, 0}});
  }
  for (size_t i = 0; i < n; i++) {
    int a = (int)(2 * i), b = (int)(2 * i + 1), c2 = (int)(2 * ((i + 1) % n)), d = (int)(2 * ((i + 1) % n) + 1);
    idx.insert(idx.end(), {a, b, c2, b, d, c2});
  }
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  SDL_RenderGeometry(ren_, nullptr, v.data(), (int)v.size(), idx.data(), (int)idx.size());
}

void Gfx::fillCircle(float cx, float cy, float radius, Color c) {
  fillRoundRect(Rect(cx - radius, cy - radius, radius * 2, radius * 2), radius, c);
}

void Gfx::line(float x0, float y0, float x1, float y1, float t, Color c) {
  float dx = x1 - x0, dy = y1 - y0;
  float len = std::sqrt(dx * dx + dy * dy);
  if (len <= 0.0001f) return;
  float nx = -dy / len * t / 2 * s_, ny = dx / len * t / 2 * s_;
  SDL_Color col = sdl(c);
  SDL_Vertex v[4] = {{{x0 * s_ + nx, y0 * s_ + ny}, col, {0, 0}},
                     {{x1 * s_ + nx, y1 * s_ + ny}, col, {0, 0}},
                     {{x1 * s_ - nx, y1 * s_ - ny}, col, {0, 0}},
                     {{x0 * s_ - nx, y0 * s_ - ny}, col, {0, 0}}};
  int idx[6] = {0, 1, 2, 0, 2, 3};
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  SDL_RenderGeometry(ren_, nullptr, v, 4, idx, 6);
}

void Gfx::triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c) {
  SDL_Color col = sdl(c);
  SDL_Vertex v[3] = {{{x0 * s_, y0 * s_}, col, {0, 0}}, {{x1 * s_, y1 * s_}, col, {0, 0}}, {{x2 * s_, y2 * s_}, col, {0, 0}}};
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  SDL_RenderGeometry(ren_, nullptr, v, 3, nullptr, 0);
}

void Gfx::verticalGradient(const Rect& r, Color top, Color bottom) {
  SDL_FRect f = pxf(r);
  SDL_Vertex v[4] = {{{f.x, f.y}, sdl(top), {0, 0}},
                     {{f.x + f.w, f.y}, sdl(top), {0, 0}},
                     {{f.x + f.w, f.y + f.h}, sdl(bottom), {0, 0}},
                     {{f.x, f.y + f.h}, sdl(bottom), {0, 0}}};
  int idx[6] = {0, 1, 2, 0, 2, 3};
  SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
  SDL_RenderGeometry(ren_, nullptr, v, 4, idx, 6);
}

void Gfx::setClip(const Rect* r) {
  if (!r) {
    SDL_RenderSetClipRect(ren_, nullptr);
    return;
  }
  SDL_Rect p = px(*r);
  SDL_RenderSetClipRect(ren_, &p);
}

void Gfx::image(SDL_Texture* tex, const Rect& dst, const SDL_Rect* src, uint8_t alpha) {
  if (!tex) return;
  SDL_SetTextureAlphaMod(tex, alpha);
  SDL_FRect d = pxf(dst);
  SDL_RenderCopyF(ren_, tex, src, &d);
}

void Gfx::imageCover(SDL_Texture* tex, int tw, int th, const Rect& dst, float) {
  if (!tex || tw <= 0 || th <= 0) return;
  float ta = (float)tw / th, da = dst.w / dst.h;
  SDL_Rect src{0, 0, tw, th};
  if (ta > da) {
    src.w = (int)(th * da);
    src.x = (tw - src.w) / 2;
  } else {
    src.h = (int)(tw / da);
    src.y = 0;  // keep the top of covers (titles live there)
  }
  image(tex, dst, &src);
}

void Gfx::imageContain(SDL_Texture* tex, int tw, int th, const Rect& dst) {
  if (!tex || tw <= 0 || th <= 0) return;
  float sc = std::min(dst.w / tw, dst.h / th);
  float w = tw * sc, h = th * sc;
  image(tex, Rect(dst.x + (dst.w - w) / 2, dst.y + (dst.h - h) / 2, w, h));
}

// ---------------------------------------------------------------- text ----

TTF_Font* Gfx::font(size_t face, int px, bool bold) {
  if (face >= faces_.size()) return nullptr;
  int key = px * 2 + (bold ? 1 : 0);
  auto& f = faces_[face];
  auto it = f.sizes.find(key);
  if (it != f.sizes.end()) return it->second;
  SDL_RWops* rw = SDL_RWFromConstMem(f.data, (int)f.size);
  TTF_Font* tf = rw ? TTF_OpenFontRW(rw, 1, px) : nullptr;
  if (!tf) LOGW("TTF_OpenFontRW(face %zu, %dpx) failed: %s", face, px, TTF_GetError());
  if (tf) {
    TTF_SetFontHinting(tf, TTF_HINTING_LIGHT);
    if (bold) TTF_SetFontStyle(tf, TTF_STYLE_BOLD);
  }
  f.sizes[key] = tf;
  return tf;
}

size_t Gfx::faceFor(uint32_t cp, int px) {
  if (cp < 0x80) return 0;
  auto it = cpFace_.find(cp);
  if (it != cpFace_.end()) return it->second;
  size_t pick = 0;
  for (size_t i = 0; i < faces_.size(); i++) {
    TTF_Font* f = font(i, px, false);
    if (f && TTF_GlyphIsProvided32(f, cp)) {
      pick = i;
      break;
    }
  }
  cpFace_[cp] = pick;
  return pick;
}

int Gfx::measureLine(const std::string& s, int px, bool bold) {
  if (s.empty() || faces_.empty()) return 0;
  int total = 0;
  size_t i = 0;
  while (i < s.size()) {
    size_t start = i;
    uint32_t cp = utf8::decode(s, i);
    size_t face = faceFor(cp, px);
    while (i < s.size()) {
      size_t save = i;
      uint32_t c2 = utf8::decode(s, i);
      if (faceFor(c2, px) != face) {
        i = save;
        break;
      }
    }
    int w = 0, h = 0;
    TTF_Font* f = font(face, px, bold);
    if (f) TTF_SizeUTF8(f, s.substr(start, i - start).c_str(), &w, &h);
    total += w;
  }
  return total;
}

SDL_Surface* Gfx::renderLine(const std::string& s, int px, bool bold) {
  if (faces_.empty()) return nullptr;
  struct Run {
    SDL_Surface* surf;
    TTF_Font* font;
  };
  std::vector<Run> runs;
  size_t i = 0;
  while (i < s.size()) {
    size_t start = i;
    uint32_t cp = utf8::decode(s, i);
    size_t face = faceFor(cp, px);
    while (i < s.size()) {
      size_t save = i;
      uint32_t c2 = utf8::decode(s, i);
      if (faceFor(c2, px) != face) {
        i = save;
        break;
      }
    }
    TTF_Font* f = font(face, px, bold);
    if (!f) continue;
    std::string part = s.substr(start, i - start);
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, part.c_str(), SDL_Color{255, 255, 255, 255});
    if (surf) runs.push_back({surf, f});
  }
  TTF_Font* primary = font(0, px, bold);
  int ascent = primary ? TTF_FontAscent(primary) : px;
  int descent = primary ? -TTF_FontDescent(primary) : px / 4;
  int width = 0;
  for (auto& r : runs) {
    width += r.surf->w;
    ascent = std::max(ascent, TTF_FontAscent(r.font));
    descent = std::max(descent, -TTF_FontDescent(r.font));
  }
  int height = std::max(1, ascent + descent);
  width = std::max(1, width);
  SDL_Surface* out = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
  if (!out) {
    for (auto& r : runs) SDL_FreeSurface(r.surf);
    return nullptr;
  }
  SDL_FillRect(out, nullptr, SDL_MapRGBA(out->format, 255, 255, 255, 0));
  int x = 0;
  for (auto& r : runs) {
    SDL_SetSurfaceBlendMode(r.surf, SDL_BLENDMODE_NONE);
    SDL_Rect dst{x, ascent - TTF_FontAscent(r.font), r.surf->w, r.surf->h};
    SDL_BlitSurface(r.surf, nullptr, out, &dst);
    x += r.surf->w;
    SDL_FreeSurface(r.surf);
  }
  return out;
}

std::string Gfx::fitLine(const std::string& s, int px, int maxPx, bool bold) {
  if (measureLine(s, px, bold) <= maxPx) return s;
  const std::string ell = "\xE2\x80\xA6";
  std::vector<size_t> cuts;
  size_t i = 0;
  while (i < s.size()) {
    utf8::decode(s, i);
    cuts.push_back(i);
  }
  // Binary search the longest prefix that fits with the ellipsis.
  int lo = 0, hi = (int)cuts.size() - 1, best = -1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    std::string t = s.substr(0, cuts[mid]) + ell;
    if (measureLine(t, px, bold) <= maxPx) {
      best = mid;
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (best < 0) return ell;
  std::string t = s.substr(0, cuts[best]);
  while (!t.empty() && t.back() == ' ') t.pop_back();
  return t + ell;
}

std::vector<std::string> Gfx::wrap(const std::string& s, int px, int wrapPx, int maxLines, bool bold) {
  std::vector<std::string> lines;
  // Split paragraphs on newlines first.
  size_t pstart = 0;
  while (pstart <= s.size()) {
    size_t nl = s.find('\n', pstart);
    std::string para = s.substr(pstart, nl == std::string::npos ? std::string::npos : nl - pstart);
    pstart = nl == std::string::npos ? s.size() + 1 : nl + 1;
    // Tokens: words with their trailing space, or single CJK characters.
    std::vector<std::string> tokens;
    size_t i = 0;
    std::string cur;
    while (i < para.size()) {
      size_t st = i;
      uint32_t cp = utf8::decode(para, i);
      std::string ch = para.substr(st, i - st);
      if (isBreakable(cp)) {
        if (!cur.empty()) tokens.push_back(cur);
        cur.clear();
        tokens.push_back(ch);
      } else if (cp == ' ') {
        cur += ch;
        tokens.push_back(cur);
        cur.clear();
      } else {
        cur += ch;
      }
    }
    if (!cur.empty()) tokens.push_back(cur);
    std::string line;
    for (auto& tok : tokens) {
      std::string cand = line + tok;
      std::string trimmed = cand;
      while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
      if (line.empty() || measureLine(trimmed, px, bold) <= wrapPx) {
        line = cand;
        continue;
      }
      while (!line.empty() && line.back() == ' ') line.pop_back();
      lines.push_back(line);
      line = tok;
      // A single token wider than the line: hard-cut it.
      while (measureLine(line, px, bold) > wrapPx && utf8::length(line) > 1) {
        std::string cutLine = fitLine(line, px, wrapPx, bold);
        size_t keep = cutLine.size() >= 3 ? cutLine.size() - 3 : 0;  // drop the ellipsis
        if (keep == 0) break;
        lines.push_back(line.substr(0, keep));
        line = line.substr(keep);
      }
    }
    while (!line.empty() && line.back() == ' ') line.pop_back();
    lines.push_back(line);
  }
  if (maxLines > 0 && (int)lines.size() > maxLines) {
    std::string last = lines[maxLines - 1] + " " + lines[maxLines];
    lines.resize(maxLines);
    lines.back() = fitLine(last + "\xE2\x80\xA6", px, wrapPx, bold);
  }
  return lines;
}

const TextBlock& Gfx::text(const std::string& s, float size, float wrapW, int maxLines, bool bold) {
  int pxSize = std::max(6, (int)std::lround(size * s_));
  int wrapPx = wrapW > 0 ? (int)(wrapW * s_) : 0;
  std::string key;
  key.reserve(s.size() + 24);
  key += std::to_string(pxSize);
  key += '|';
  key += std::to_string(wrapPx);
  key += '|';
  key += std::to_string(maxLines);
  key += bold ? "|b|" : "|r|";
  key += s;
  auto it = cache_.find(key);
  if (it != cache_.end()) {
    it->second.lastUsed = frame_;
    return it->second.block;
  }
  CacheEntry e;
  e.lastUsed = frame_;
  std::vector<std::string> lines;
  if (wrapPx > 0) lines = wrap(s, pxSize, wrapPx, maxLines, bold);
  else lines.push_back(s);
  std::vector<SDL_Surface*> surfs;
  int w = 0, h = 0;
  TTF_Font* primary = font(0, pxSize, bold);
  int skip = primary ? TTF_FontLineSkip(primary) : pxSize;
  for (auto& l : lines) {
    SDL_Surface* sf = renderLine(l.empty() ? " " : l, pxSize, bold);
    surfs.push_back(sf);
    if (sf) w = std::max(w, sf->w);
  }
  if (!surfs.empty()) h = skip * (int)(surfs.size() - 1) + (surfs.back() ? surfs.back()->h : skip);
  if (w > 0 && h > 0) {
    SDL_Surface* all = surfs.size() == 1 ? surfs[0] : SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (all && surfs.size() > 1) {
      SDL_FillRect(all, nullptr, SDL_MapRGBA(all->format, 255, 255, 255, 0));
      int y = 0;
      for (auto* sf : surfs) {
        if (sf) {
          SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_NONE);
          SDL_Rect d{0, y, sf->w, sf->h};
          SDL_BlitSurface(sf, nullptr, all, &d);
        }
        y += skip;
      }
    }
    if (all) {
      e.block.tex = SDL_CreateTextureFromSurface(ren_, all);
      if (e.block.tex) SDL_SetTextureBlendMode(e.block.tex, SDL_BLENDMODE_BLEND);
      e.block.pxW = all->w;
      e.block.pxH = all->h;
    }
    if (surfs.size() > 1 && all) SDL_FreeSurface(all);
  }
  for (auto* sf : surfs)
    if (sf) SDL_FreeSurface(sf);
  e.block.w = e.block.pxW / s_;
  e.block.h = e.block.pxH / s_;
  e.block.lines = (int)lines.size();
  auto res = cache_.emplace(key, e);
  return res.first->second.block;
}

float Gfx::drawText(const std::string& s, float x, float y, float size, Color c, Align align, bool bold) {
  if (s.empty()) return 0;
  const TextBlock& b = text(s, size, 0, 0, bold);
  if (!b.tex) return 0;
  float dx = align == ALIGN_CENTER ? x - b.w / 2 : align == ALIGN_RIGHT ? x - b.w : x;
  SDL_SetTextureColorMod(b.tex, c.r, c.g, c.b);
  SDL_SetTextureAlphaMod(b.tex, c.a);
  SDL_FRect d{std::round(dx * s_), std::round(y * s_), (float)b.pxW, (float)b.pxH};
  SDL_RenderCopyF(ren_, b.tex, nullptr, &d);
  return b.w;
}

float Gfx::drawTextFit(const std::string& s, float x, float y, float size, float maxW, Color c, Align align,
                       bool bold) {
  if (s.empty() || maxW <= 0) return 0;
  int pxSize = std::max(6, (int)std::lround(size * s_));
  // Cache the fitted string per (string, width) through the text cache key.
  const TextBlock& full = text(s, size, 0, 0, bold);
  if (full.w <= maxW) return drawText(s, x, y, size, c, align, bold);
  static std::unordered_map<std::string, std::string> fitCache;
  std::string key = std::to_string(pxSize) + "|" + std::to_string((int)(maxW * s_)) + (bold ? "b" : "r") + s;
  auto it = fitCache.find(key);
  if (it == fitCache.end()) {
    if (fitCache.size() > 4000) fitCache.clear();
    it = fitCache.emplace(key, fitLine(s, pxSize, (int)(maxW * s_), bold)).first;
  }
  return drawText(it->second, x, y, size, c, align, bold);
}

float Gfx::drawParagraph(const std::string& s, float x, float y, float size, float wrapW, Color c, int maxLines,
                         bool bold) {
  if (s.empty()) return 0;
  const TextBlock& b = text(s, size, wrapW, maxLines, bold);
  if (!b.tex) return 0;
  SDL_SetTextureColorMod(b.tex, c.r, c.g, c.b);
  SDL_SetTextureAlphaMod(b.tex, c.a);
  SDL_FRect d{std::round(x * s_), std::round(y * s_), (float)b.pxW, (float)b.pxH};
  SDL_RenderCopyF(ren_, b.tex, nullptr, &d);
  return b.h;
}

float Gfx::textWidth(const std::string& s, float size, bool bold) {
  if (s.empty()) return 0;
  return text(s, size, 0, 0, bold).w;
}

float Gfx::lineHeight(float size) {
  int pxSize = std::max(6, (int)std::lround(size * s_));
  TTF_Font* f = font(0, pxSize, false);
  return f ? TTF_FontLineSkip(f) / s_ : size * 1.3f;
}

float Gfx::buttonHintWidth(const std::string& button, const std::string& label) {
  float bw = std::max(26.0f, textWidth(button, 15, true) + 14);
  return bw + 8 + textWidth(label, 17);
}

float Gfx::drawButtonHint(const std::string& button, const std::string& label, float x, float y, Color c) {
  float bw = std::max(26.0f, textWidth(button, 15, true) + 14);
  Rect pill(x, y, bw, 26);
  fillRoundRect(pill, 13, c);
  drawText(button, x + bw / 2, y + 13 - lineHeight(15) / 2, 15, theme.bg, ALIGN_CENTER, true);
  float lw = drawText(label, x + bw + 8, y + 13 - lineHeight(17) / 2, 17, c);
  return bw + 8 + lw;
}

void Gfx::spinner(float cx, float cy, float radius, Color c) {
  int n = 10;
  double t = time_ * 1.4;
  for (int i = 0; i < n; i++) {
    float a = (float)(i * 2 * kPi / n + t * 2 * kPi);
    float alpha = (float)i / n;
    fillCircle(cx + std::cos(a) * radius, cy + std::sin(a) * radius, radius * 0.16f + 0.5f, c.withAlphaF(alpha));
  }
}

void Gfx::icon(Icon ic, float cx, float cy, float sz, Color c) {
  float h = sz / 2;
  float t = std::max(1.5f, sz / 12);
  switch (ic) {
    case ICON_LIBRARY: {
      // three book spines
      for (int i = 0; i < 3; i++) {
        float x = cx - h + i * sz / 3 + t;
        fillRoundRect(Rect(x, cy - h + (i == 1 ? 0 : sz * 0.12f), sz / 3 - t * 1.5f, sz - (i == 1 ? 0 : sz * 0.12f)),
                      t / 2, c);
      }
      break;
    }
    case ICON_HISTORY: {
      strokeRoundRect(Rect(cx - h, cy - h, sz, sz), h, t, c);
      line(cx, cy, cx, cy - h * 0.6f, t, c);
      line(cx, cy, cx + h * 0.45f, cy + h * 0.25f, t, c);
      break;
    }
    case ICON_BROWSE: {
      strokeRoundRect(Rect(cx - h, cy - h, sz, sz), h, t, c);
      triangle(cx - h * 0.25f, cy - h * 0.25f, cx + h * 0.55f, cy - h * 0.55f, cx + h * 0.25f, cy + h * 0.25f, c);
      triangle(cx - h * 0.25f, cy - h * 0.25f, cx + h * 0.25f, cy + h * 0.25f, cx - h * 0.55f, cy + h * 0.55f,
               c.withAlpha(c.a / 2));
      break;
    }
    case ICON_MORE: {
      for (int i = -1; i <= 1; i++) fillCircle(cx + i * h * 0.65f, cy, sz * 0.1f, c);
      break;
    }
    case ICON_FOLDER: {
      fillRoundRect(Rect(cx - h, cy - h * 0.7f, sz * 0.45f, sz * 0.3f), t, c);
      fillRoundRect(Rect(cx - h, cy - h * 0.5f, sz, sz * 0.75f), t, c);
      break;
    }
    case ICON_FILE:
    case ICON_ARCHIVE: {
      fillRoundRect(Rect(cx - h * 0.75f, cy - h, sz * 0.75f, sz), t, c);
      if (ic == ICON_ARCHIVE) {
        for (int i = 0; i < 4; i++)
          fillRect(Rect(cx - t * (i % 2 ? 0 : 1), cy - h + t + i * t * 1.6f, t, t), theme.bg);
      } else {
        for (int i = 0; i < 3; i++) fillRect(Rect(cx - h * 0.45f, cy - h * 0.4f + i * h * 0.4f, h * 0.9f, t), theme.bg);
      }
      break;
    }
    case ICON_BOOK: {
      fillRoundRect(Rect(cx - h, cy - h * 0.8f, h - t / 2, sz * 0.8f), t, c);
      fillRoundRect(Rect(cx + t / 2, cy - h * 0.8f, h - t / 2, sz * 0.8f), t, c);
      break;
    }
    case ICON_CHECK: {
      line(cx - h * 0.7f, cy, cx - h * 0.2f, cy + h * 0.5f, t * 1.4f, c);
      line(cx - h * 0.2f, cy + h * 0.5f, cx + h * 0.75f, cy - h * 0.55f, t * 1.4f, c);
      break;
    }
    case ICON_BOOKMARK: {
      fillRect(Rect(cx - h * 0.6f, cy - h, sz * 0.6f, sz * 0.7f), c);
      triangle(cx - h * 0.6f, cy + h * 0.4f, cx + h * 0.6f, cy + h * 0.4f, cx - h * 0.6f, cy + h, c);
      triangle(cx + h * 0.6f, cy + h * 0.4f, cx + h * 0.6f, cy + h, cx - h * 0.6f + 0.01f, cy + h * 0.4f, c);
      triangle(cx - h * 0.6f, cy + h, cx, cy + h * 0.45f, cx - h * 0.6f, cy + h * 0.4f, c);
      fillRect(Rect(cx - h * 0.6f, cy + h * 0.39f, sz * 0.6f, h * 0.1f), c);
      // notch
      triangle(cx - h * 0.62f, cy + h * 1.01f, cx + h * 0.62f, cy + h * 1.01f, cx, cy + h * 0.45f, theme.bg);
      fillRect(Rect(cx - h * 0.6f, cy + h * 0.4f, h * 0.3f, h * 0.6f), c);
      fillRect(Rect(cx + h * 0.3f, cy + h * 0.4f, h * 0.3f, h * 0.6f), c);
      break;
    }
    case ICON_SETTINGS: {
      for (int i = 0; i < 8; i++) {
        float a = i * kPi / 4;
        fillCircle(cx + std::cos(a) * h * 0.78f, cy + std::sin(a) * h * 0.78f, sz * 0.12f, c);
      }
      fillCircle(cx, cy, h * 0.72f, c);
      fillCircle(cx, cy, h * 0.3f, theme.bg);
      break;
    }
    case ICON_WIFI: {
      for (int i = 0; i < 3; i++) {
        float r = h * (0.35f + i * 0.33f);
        int seg = 10;
        for (int k = 0; k < seg; k++) {
          float a0 = -kPi * 0.75f + (kPi * 0.5f) * k / seg;
          float a1 = -kPi * 0.75f + (kPi * 0.5f) * (k + 1) / seg;
          line(cx + std::cos(a0) * r, cy + h * 0.6f + std::sin(a0) * r, cx + std::cos(a1) * r,
               cy + h * 0.6f + std::sin(a1) * r, t, c);
        }
      }
      fillCircle(cx, cy + h * 0.6f, t, c);
      break;
    }
    case ICON_USB: {
      line(cx, cy - h, cx, cy + h * 0.7f, t, c);
      triangle(cx - h * 0.3f, cy - h * 0.6f, cx + h * 0.3f, cy - h * 0.6f, cx, cy - h, c);
      line(cx, cy + h * 0.2f, cx - h * 0.5f, cy - h * 0.1f, t, c);
      line(cx, cy, cx + h * 0.5f, cy - h * 0.3f, t, c);
      fillCircle(cx, cy + h * 0.75f, h * 0.22f, c);
      break;
    }
    case ICON_LOG: {
      strokeRoundRect(Rect(cx - h * 0.8f, cy - h, sz * 0.8f, sz), t, t, c);
      for (int i = 0; i < 3; i++) fillRect(Rect(cx - h * 0.5f, cy - h * 0.5f + i * h * 0.45f, h, t), c);
      break;
    }
    case ICON_INFO: {
      strokeRoundRect(Rect(cx - h, cy - h, sz, sz), h, t, c);
      fillRect(Rect(cx - t / 2, cy - h * 0.15f, t, h * 0.7f), c);
      fillCircle(cx, cy - h * 0.45f, t * 0.7f, c);
      break;
    }
    case ICON_PLUS: {
      fillRect(Rect(cx - h * 0.7f, cy - t / 2, sz * 0.7f, t), c);
      fillRect(Rect(cx - t / 2, cy - h * 0.7f, t, sz * 0.7f), c);
      break;
    }
    case ICON_SEARCH: {
      strokeRoundRect(Rect(cx - h * 0.8f, cy - h * 0.8f, sz * 0.6f, sz * 0.6f), sz * 0.3f, t, c);
      line(cx + h * 0.1f, cy + h * 0.1f, cx + h * 0.8f, cy + h * 0.8f, t * 1.3f, c);
      break;
    }
    case ICON_BATTERY: {
      strokeRect(Rect(cx - h, cy - h * 0.45f, sz * 0.9f, sz * 0.45f), t * 0.8f, c);
      fillRect(Rect(cx + h * 0.8f, cy - h * 0.2f, sz * 0.08f, h * 0.4f), c);
      break;
    }
    case ICON_ARROW_LEFT:
    case ICON_ARROW_RIGHT: {
      float d = ic == ICON_ARROW_LEFT ? -1 : 1;
      line(cx - d * h * 0.3f, cy - h * 0.6f, cx + d * h * 0.3f, cy, t * 1.3f, c);
      line(cx + d * h * 0.3f, cy, cx - d * h * 0.3f, cy + h * 0.6f, t * 1.3f, c);
      break;
    }
    case ICON_HEART:
    case ICON_HEART_FILL: {
      if (ic == ICON_HEART_FILL) {
        fillCircle(cx - h * 0.42f, cy - h * 0.25f, h * 0.45f, c);
        fillCircle(cx + h * 0.42f, cy - h * 0.25f, h * 0.45f, c);
        triangle(cx - h * 0.85f, cy - h * 0.1f, cx + h * 0.85f, cy - h * 0.1f, cx, cy + h * 0.8f, c);
      } else {
        line(cx - h * 0.85f, cy - h * 0.15f, cx, cy + h * 0.8f, t, c);
        line(cx + h * 0.85f, cy - h * 0.15f, cx, cy + h * 0.8f, t, c);
        strokeRoundRect(Rect(cx - h * 0.88f, cy - h * 0.72f, h * 0.92f, h * 0.92f), h * 0.46f, t, c);
        strokeRoundRect(Rect(cx - h * 0.04f, cy - h * 0.72f, h * 0.92f, h * 0.92f), h * 0.46f, t, c);
      }
      break;
    }
    case ICON_SD: {
      fillRoundRect(Rect(cx - h * 0.7f, cy - h, sz * 0.7f, sz), t, c);
      for (int i = 0; i < 3; i++) fillRect(Rect(cx - h * 0.45f + i * h * 0.32f, cy - h * 0.8f, h * 0.16f, h * 0.4f), theme.bg);
      break;
    }
    case ICON_UPDATE: {
      strokeRoundRect(Rect(cx - h * 0.8f, cy - h * 0.8f, sz * 0.8f, sz * 0.8f), h * 0.8f, t, c);
      triangle(cx + h * 0.5f, cy - h * 0.9f, cx + h * 0.95f, cy - h * 0.2f, cx + h * 0.2f, cy - h * 0.3f, c);
      break;
    }
  }
}

void Gfx::collectGarbage() {
  for (auto it = cache_.begin(); it != cache_.end();) {
    if (frame_ - it->second.lastUsed > 240) {
      if (it->second.block.tex) SDL_DestroyTexture(it->second.block.tex);
      it = cache_.erase(it);
    } else {
      ++it;
    }
  }
}

void Gfx::flushTextCache() {
  for (auto& kv : cache_)
    if (kv.second.block.tex) SDL_DestroyTexture(kv.second.block.tex);
  cache_.clear();
}
