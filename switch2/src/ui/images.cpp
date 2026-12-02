// SPDX-License-Identifier: Apache-2.0
#include "images.h"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cmath>

#include "../core/log.h"

ImageCache gImages;

namespace {
// Pages bigger than this many pixels are downscaled on decode: a 24 MP RGBA
// page is already ~96 MB of texture memory.
const int64_t kMaxPixels = 24ll * 1000 * 1000;

uint64_t ticks() { return SDL_GetTicks64(); }

SDL_Surface* decode(const std::vector<uint8_t>& data, std::string& err) {
  SDL_RWops* rw = SDL_RWFromConstMem(data.data(), (int)data.size());
  if (!rw) {
    err = "out of memory";
    return nullptr;
  }
  SDL_Surface* s = IMG_Load_RW(rw, 1);
  if (!s) {
    err = IMG_GetError();
    return nullptr;
  }
  SDL_Surface* conv = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ABGR8888, 0);
  SDL_FreeSurface(s);
  if (!conv) err = SDL_GetError();
  return conv;
}

SDL_Surface* scaled(SDL_Surface* s, int w, int h) {
  if (w < 1) w = 1;
  if (h < 1) h = 1;
  SDL_Surface* d = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ABGR8888);
  if (!d) return s;
  // Downscale in halving steps first so the linear filter stays sharp and
  // does not alias on large reductions (covers are often 1/8 size).
  SDL_Surface* cur = s;
  bool owned = false;
  while (cur->w / 2 >= w * 1.5 && cur->h / 2 >= h * 1.5) {
    SDL_Surface* half = SDL_CreateRGBSurfaceWithFormat(0, cur->w / 2, cur->h / 2, 32, SDL_PIXELFORMAT_ABGR8888);
    if (!half || SDL_SoftStretchLinear(cur, nullptr, half, nullptr) != 0) {
      if (half) SDL_FreeSurface(half);
      break;
    }
    if (owned) SDL_FreeSurface(cur);
    cur = half;
    owned = true;
  }
  if (SDL_SoftStretchLinear(cur, nullptr, d, nullptr) != 0) {
    SDL_FreeSurface(d);
    if (owned) SDL_FreeSurface(cur);
    return s;
  }
  if (owned) SDL_FreeSurface(cur);
  SDL_FreeSurface(s);
  return d;
}
}  // namespace

void Image::draw(SDL_Renderer* r, const SDL_FRect& dst, double angle) const {
  if (state != READY || tiles.empty() || h <= 0) return;
  float sy = dst.h / h;
  if (angle == 0 || tiles.size() == 1) {
    if (tiles.size() == 1) {
      if (angle == 0) SDL_RenderCopyF(r, tiles[0].tex, nullptr, &dst);
      else SDL_RenderCopyExF(r, tiles[0].tex, nullptr, &dst, angle, nullptr, SDL_FLIP_NONE);
      return;
    }
    // Cull against the current target (the rotated reader draws into an
    // off-screen texture taller than the window).
    int outH = 0;
    if (SDL_Texture* tgt = SDL_GetRenderTarget(r)) SDL_QueryTexture(tgt, nullptr, nullptr, nullptr, &outH);
    else SDL_GetRendererOutputSize(r, nullptr, &outH);
    for (auto& t : tiles) {
      SDL_FRect d{dst.x, dst.y + t.y * sy, dst.w, t.h * sy};
      if (d.y > outH || d.y + d.h < 0) continue;  // off-screen tile
      SDL_RenderCopyF(r, t.tex, nullptr, &d);
    }
    return;
  }
  // Rotated tiled image: rotate each tile around the whole image's center.
  float cx = dst.x + dst.w / 2, cy = dst.y + dst.h / 2;
  for (auto& t : tiles) {
    SDL_FRect d{dst.x, dst.y + t.y * sy, dst.w, t.h * sy};
    SDL_FPoint c{cx - d.x, cy - d.y};
    SDL_RenderCopyExF(r, t.tex, nullptr, &d, angle, &c, SDL_FLIP_NONE);
  }
}

void ImageCache::start(SDL_Renderer* ren, int threads) {
  ren_ = ren;
  SDL_RendererInfo info;
  if (SDL_GetRendererInfo(ren, &info) == 0 && info.max_texture_height > 0)
    maxTex_ = std::min(info.max_texture_width, info.max_texture_height);
  if (maxTex_ > 8192) maxTex_ = 8192;
  int flags = IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG | IMG_INIT_WEBP);
  LOGI("images: SDL_image formats%s%s%s, %d worker(s), tile %d px", (flags & IMG_INIT_JPG) ? " jpg" : "",
       (flags & IMG_INIT_PNG) ? " png" : "", (flags & IMG_INIT_WEBP) ? " webp" : "", threads, maxTex_);
  running_ = true;
  for (int i = 0; i < threads; i++) threads_.emplace_back(&ImageCache::worker, this);
}

void ImageCache::stop() {
  {
    std::lock_guard<std::mutex> lk(lock_);
    running_ = false;
    jobs_.clear();
  }
  cv_.notify_all();
  for (auto& t : threads_) t.join();
  threads_.clear();
  for (auto& d : done_)
    if (d.surf) SDL_FreeSurface(d.surf);
  done_.clear();
  dropAll();
  IMG_Quit();
}

void ImageCache::setPaused(bool p) {
  paused_ = p;
  cv_.notify_all();
}

size_t ImageCache::queued() {
  std::lock_guard<std::mutex> lk(lock_);
  return jobs_.size() + inflight_.size();
}

void ImageCache::worker() {
  while (true) {
    Job job;
    {
      std::unique_lock<std::mutex> lk(lock_);
      cv_.wait(lk, [&] { return !running_ || (!paused_ && !jobs_.empty()); });
      if (!running_) return;
      // Lowest priority value first; among equals, the newest request.
      auto best = std::min_element(jobs_.begin(), jobs_.end(), [](const Job& a, const Job& b) {
        return a.priority != b.priority ? a.priority < b.priority : a.seq > b.seq;
      });
      job = std::move(*best);
      jobs_.erase(best);
      inflight_[job.key] = true;
    }
    std::vector<uint8_t> data;
    std::string err;
    SDL_Surface* surf = nullptr;
    uint64_t t0 = ticks();
    if (job.loader(data, err)) {
      surf = decode(data, err);
      if (surf) {
        int w = surf->w, h = surf->h;
        double f = 1.0;
        if (job.maxW > 0 && job.maxH > 0) f = std::min({1.0, (double)job.maxW / w, (double)job.maxH / h});
        if ((int64_t)w * h * f * f > kMaxPixels) f = std::sqrt((double)kMaxPixels / ((double)w * h));
        // Width must fit in one texture (tiles split height only).
        if (w * f > maxTex_) f = (double)maxTex_ / w;
        if (f < 0.999) surf = scaled(surf, (int)(w * f), (int)(h * f));
      }
    }
    if (!surf && err.empty()) err = "could not load";
    if (!surf) LOGW("image %s: %s", job.key.c_str(), err.c_str());
    else LOGT("image %s: %dx%d in %llu ms", job.key.c_str(), surf->w, surf->h, (unsigned long long)(ticks() - t0));
    std::lock_guard<std::mutex> lk(lock_);
    inflight_.erase(job.key);
    done_.push_back({job.key, surf, err});
  }
}

void ImageCache::enqueue(const std::string& key, const ImageLoader& loader, int priority, int maxW, int maxH) {
  std::lock_guard<std::mutex> lk(lock_);
  if (inflight_.count(key)) return;
  for (auto& j : jobs_) {
    if (j.key == key) {
      j.priority = std::min(j.priority, priority);
      j.seq = ++seq_;
      return;
    }
  }
  jobs_.push_back({key, loader, priority, maxW, maxH, ++seq_});
  cv_.notify_one();
}

const Image* ImageCache::get(const std::string& key, const ImageLoader& loader, int priority, int maxW, int maxH) {
  auto it = images_.find(key);
  if (it == images_.end()) {
    auto img = std::make_unique<Image>();
    img->lastUsed = frame_;
    Image* raw = img.get();
    images_[key] = std::move(img);
    enqueue(key, loader, priority, maxW, maxH);
    return raw;
  }
  Image* img = it->second.get();
  img->lastUsed = frame_;
  if (img->state == Image::PENDING) enqueue(key, loader, priority, maxW, maxH);
  return img;
}

void ImageCache::prefetch(const std::string& key, const ImageLoader& loader, int priority, int maxW, int maxH) {
  auto it = images_.find(key);
  if (it != images_.end()) {
    // Keep prefetched pages from being evicted while they are still near.
    it->second->lastUsed = frame_;
    if (it->second->state != Image::PENDING) return;
  }
  get(key, loader, priority, maxW, maxH);
}

const Image* ImageCache::peek(const std::string& key) {
  auto it = images_.find(key);
  if (it == images_.end()) return nullptr;
  it->second->lastUsed = frame_;
  return it->second.get();
}

void ImageCache::cancel(const std::string& prefix) {
  std::lock_guard<std::mutex> lk(lock_);
  jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(),
                             [&](const Job& j) { return j.key.compare(0, prefix.size(), prefix) == 0; }),
              jobs_.end());
  // Pending images that will never load must not stay PENDING forever.
  for (auto it = images_.begin(); it != images_.end();) {
    if (it->first.compare(0, prefix.size(), prefix) == 0 && it->second->state == Image::PENDING &&
        !inflight_.count(it->first)) {
      it = images_.erase(it);
    } else {
      ++it;
    }
  }
}

void ImageCache::destroy(Image& img) {
  for (auto& t : img.tiles) SDL_DestroyTexture(t.tex);
  img.tiles.clear();
  used_ -= std::min(used_, img.bytes);
  img.bytes = 0;
}

void ImageCache::drop(const std::string& prefix) {
  cancel(prefix);
  for (auto it = images_.begin(); it != images_.end();) {
    if (it->first.compare(0, prefix.size(), prefix) == 0) {
      destroy(*it->second);
      it = images_.erase(it);
    } else {
      ++it;
    }
  }
}

void ImageCache::dropFailed(const std::string& prefix) {
  for (auto it = images_.begin(); it != images_.end();) {
    if (it->first.compare(0, prefix.size(), prefix) == 0 && it->second->state == Image::FAILED) it = images_.erase(it);
    else ++it;
  }
}

void ImageCache::dropAll() {
  for (auto& kv : images_) destroy(*kv.second);
  images_.clear();
  used_ = 0;
}

void ImageCache::update() {
  frame_++;
  uint64_t start = ticks();
  while (true) {
    Done d;
    {
      std::lock_guard<std::mutex> lk(lock_);
      if (done_.empty()) break;
      d = std::move(done_.front());
      done_.pop_front();
    }
    auto it = images_.find(d.key);
    if (it == images_.end()) {
      // Dropped while decoding.
      if (d.surf) SDL_FreeSurface(d.surf);
      continue;
    }
    Image& img = *it->second;
    if (!d.surf) {
      img.state = Image::FAILED;
      img.error = d.error;
      continue;
    }
    img.w = d.surf->w;
    img.h = d.surf->h;
    bool ok = true;
    for (int y = 0; y < img.h; y += maxTex_) {
      int th = std::min(maxTex_, img.h - y);
      SDL_Texture* tex = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, img.w, th);
      if (!tex) {
        LOGE("texture %dx%d failed: %s", img.w, th, SDL_GetError());
        ok = false;
        break;
      }
      SDL_UpdateTexture(tex, nullptr, (uint8_t*)d.surf->pixels + (size_t)y * d.surf->pitch, d.surf->pitch);
      SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
      SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
      img.tiles.push_back({tex, y, th});
    }
    SDL_FreeSurface(d.surf);
    if (!ok) {
      destroy(img);
      img.state = Image::FAILED;
      img.error = "out of video memory";
      evict();
      continue;
    }
    img.bytes = (size_t)img.w * img.h * 4;
    used_ += img.bytes;
    img.state = Image::READY;
    img.lastUsed = frame_;
    // Upload at most ~8 ms per frame so scrolling stays smooth.
    if (ticks() - start > 8) break;
  }
  if (used_ > budget_) evict();
}

void ImageCache::evict() {
  if (used_ <= budget_) return;
  std::vector<std::pair<uint64_t, std::string>> order;
  for (auto& kv : images_)
    if (kv.second->state == Image::READY && kv.second->lastUsed + 2 < frame_) order.push_back({kv.second->lastUsed, kv.first});
  std::sort(order.begin(), order.end());
  for (auto& o : order) {
    if (used_ <= budget_ * 85 / 100) break;
    auto it = images_.find(o.second);
    destroy(*it->second);
    images_.erase(it);
  }
}
