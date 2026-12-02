// SPDX-License-Identifier: Apache-2.0
// TachiyomiSY for Nintendo Switch 2 - entry point and main loop.
#include <SDL2/SDL.h>

#include <algorithm>

#include "core/fsutil.h"
#include "core/library.h"
#include "core/log.h"
#include "core/settings.h"
#include "platform/platform.h"
#include "ui/app.h"
#include "ui/gfx.h"
#include "ui/images.h"
#include "ui/input.h"
#include "ui/screens.h"
#ifndef __SWITCH__
#include "platform/host/script.h"
#endif

namespace {
SDL_Window* gWindow = nullptr;
SDL_Renderer* gRenderer = nullptr;

bool initVideo() {
  // Linear filtering for page scaling; the GLES renderer through OunceVK.
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
    LOGE("SDL_Init failed: %s", SDL_GetError());
    return false;
  }
  int w = 1280, h = 720;
  Uint32 flags = SDL_WINDOW_SHOWN;
#ifdef __SWITCH__
  SDL_DisplayMode dm;
  if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.w > 0) {
    w = dm.w;
    h = dm.h;
  } else {
    w = 1920;
    h = 1080;
  }
#else
  flags |= SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
  gWindow = SDL_CreateWindow("TachiyomiSY", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags);
  if (!gWindow) {
    LOGE("SDL_CreateWindow failed: %s", SDL_GetError());
    return false;
  }
  gRenderer = SDL_CreateRenderer(gWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
  if (!gRenderer) {
    LOGE("accelerated renderer unavailable (%s)", SDL_GetError());
    return false;
  }
  SDL_RendererInfo info;
  SDL_GetRendererInfo(gRenderer, &info);
  int ow = 0, oh = 0;
  SDL_GetRendererOutputSize(gRenderer, &ow, &oh);
  LOGI("video: window %dx%d, output %dx%d, renderer %s", w, h, ow, oh, info.name ? info.name : "?");
  return true;
}

void enterBackground() {
  LOGI("main: suspending (saving state)");
  gApp.suspendAll();
  gLibrary.saveIfDirty();
  gImages.setPaused(true);
  gInput.clear();
  logStage("suspended");
}

void leaveBackground() {
  LOGI("main: resumed");
  gImages.setPaused(false);
  gInput.clear();
  logStage("running");
}
}  // namespace

int main(int argc, char** argv) {
  platform::earlyInit(argc, argv);
  std::string settingsPath = fsutil::join(platform::dataDir(), "settings.json");
  gSettings.load(settingsPath);
  applyTheme();

  logStage("video-init");
  if (!initVideo()) {
    logStage("video-init failed");
    SDL_Quit();
    platform::shutdown();
    return 1;
  }
  platform::postVideoInit();
  gfx.init(gWindow, gRenderer);
  gInput.init();
  gImages.setBudget((size_t)gSettings.textureBudgetMB * 1024 * 1024);
  gImages.start(gRenderer, 2);

  gLibrary.load(fsutil::join(platform::dataDir(), "library.json"));
  gLibrary.startScan();
  if (gSettings.autoStartFtp) platform::ftpStart();
  platform::logMemory("startup");

  gApp.push(makeMainScreen());
  logStage("running");

  bool running = true;
  bool wasBackground = false;
  uint64_t last = SDL_GetPerformanceCounter();
  const double freq = (double)SDL_GetPerformanceFrequency();
  while (running) {
    platform::pump();
#ifndef __SWITCH__
    if (!hostScriptStep(gRenderer, gfx.scale())) running = false;
#endif
    gInput.beginFrame();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      switch (e.type) {
        case SDL_QUIT:
          LOGI("main: SDL_QUIT");
          running = false;
          break;
        case SDL_APP_WILLENTERBACKGROUND:
        case SDL_APP_DIDENTERBACKGROUND:
          if (!wasBackground) {
            wasBackground = true;
            enterBackground();
          }
          break;
        case SDL_WINDOWEVENT:
          if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) LOGD("main: window resized");
          break;
        default:
          gInput.handleEvent(e, gfx.scale(), gfx.width(), gfx.height());
          break;
      }
    }
    if (platform::exitRequested() || gApp.quitRequested) running = false;
    if (!running) break;

    // HOME menu / sleep: stop drawing and decoding, keep pumping events so a
    // resume or a "Close Software" is still seen.
    bool bg = platform::inBackground();
    if (bg && !wasBackground) {
      wasBackground = true;
      enterBackground();
    }
    if (wasBackground && !bg) {
      wasBackground = false;
      leaveBackground();
      last = SDL_GetPerformanceCounter();
    }
    if (platform::takeResume()) last = SDL_GetPerformanceCounter();
    if (bg) {
      SDL_Delay(16);
      continue;
    }

    uint64_t now = SDL_GetPerformanceCounter();
    float dt = (float)((now - last) / freq);
    last = now;
    dt = std::min(dt, 0.1f);  // clamp after hitches

    gInput.endFrame(dt);
    gfx.beginFrame();
    gImages.update();
    gApp.update(dt);
    gApp.draw();
    gfx.endFrame();
#ifndef __SWITCH__
    hostScriptCapture(gRenderer);
#endif
    SDL_RenderPresent(gRenderer);
  }

  logStage("shutdown");
  LOGI("main: shutting down");
  gApp.suspendAll();
  gLibrary.stopScan();
  gLibrary.save();
  gSettings.save(settingsPath);
  gApp.clear();
  gImages.stop();
  gfx.shutdown();
  gInput.shutdown();
  // SDL first, then the applet hook and services (OpenHCL's known-good order).
  SDL_DestroyRenderer(gRenderer);
  SDL_DestroyWindow(gWindow);
  SDL_Quit();
  platform::shutdown();
  return 0;
}
