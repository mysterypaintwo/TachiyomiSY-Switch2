// SPDX-License-Identifier: Apache-2.0
// Asynchronous image loading.
//
// Worker threads read and decode images (SDL_image: JPEG, PNG, WebP, GIF,
// BMP) into ABGR8888 surfaces - SDL's GLES2 renderer's native format, so the
// upload needs no conversion. The main thread turns them into textures within
// a per-frame time budget. Images taller than the GPU's maximum texture size
// (long webtoon strips) are split into tiles. Textures are evicted
// least-recently-used once the memory budget is exceeded.
#pragma once

#include <SDL2/SDL.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct Image {
  enum State { PENDING, READY, FAILED };
  State state = PENDING;
  int w = 0, h = 0;  // full size in pixels (after any downscale)
  struct Tile {
    SDL_Texture* tex;
    int y, h;
  };
  std::vector<Tile> tiles;
  std::string error;
  uint64_t lastUsed = 0;
  size_t bytes = 0;
  bool ready() const { return state == READY; }
  /// Draws the image (or a sub-rectangle of it, in image pixels) to `dst`
  /// in output pixels. Handles tiles.
  void draw(SDL_Renderer* r, const SDL_FRect& dst, double angle = 0) const;
};

/// Reads the encoded bytes for an image. Runs on a worker thread.
typedef std::function<bool(std::vector<uint8_t>& out, std::string& err)> ImageLoader;

class ImageCache {
 public:
  void start(SDL_Renderer* ren, int threads);
  void stop();

  /// Returns the image for `key`, scheduling a load if needed. `priority`:
  /// lower loads first. `maxW`/`maxH` > 0 downscale to fit (covers).
  const Image* get(const std::string& key, const ImageLoader& loader, int priority, int maxW = 0, int maxH = 0);
  /// Schedules without needing the result now.
  void prefetch(const std::string& key, const ImageLoader& loader, int priority, int maxW = 0, int maxH = 0);
  /// Already loaded (does not schedule).
  const Image* peek(const std::string& key);

  /// Drops queued requests whose key starts with `prefix` (leaving a chapter).
  void cancel(const std::string& prefix);
  /// Removes every image whose key starts with `prefix`.
  void drop(const std::string& prefix);
  void dropAll();
  /// Forgets failed images under `prefix` so they are retried.
  void dropFailed(const std::string& prefix);

  /// Main thread, once per frame: uploads finished decodes.
  void update();
  /// Stops workers from picking new jobs (backgrounded app).
  void setPaused(bool p);

  void setBudget(size_t bytes) { budget_ = bytes; }
  size_t usedBytes() const { return used_; }
  size_t queued();

 private:
  struct Job {
    std::string key;
    ImageLoader loader;
    int priority;
    int maxW, maxH;
    uint64_t seq;
  };
  struct Done {
    std::string key;
    SDL_Surface* surf;
    std::string error;
  };
  void worker();
  void enqueue(const std::string& key, const ImageLoader& loader, int priority, int maxW, int maxH);
  void evict();
  void destroy(Image& img);

  SDL_Renderer* ren_ = nullptr;
  int maxTex_ = 4096;
  std::vector<std::thread> threads_;
  std::mutex lock_;
  std::condition_variable cv_;
  std::vector<Job> jobs_;
  std::deque<Done> done_;
  std::map<std::string, bool> inflight_;
  std::atomic<bool> running_{false};
  std::atomic<bool> paused_{false};
  uint64_t seq_ = 0;
  uint64_t frame_ = 0;

  std::unordered_map<std::string, std::unique_ptr<Image>> images_;
  size_t used_ = 0;
  size_t budget_ = 320u * 1024u * 1024u;
};

extern ImageCache gImages;
