// SPDX-License-Identifier: Apache-2.0
#include "script.h"

#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "../../core/log.h"

namespace {
std::vector<std::string> gSteps;
size_t gPos = 0;
int gWait = 0;
bool gLoaded = false;
SDL_Keycode gRelease = 0;
bool gTapUp = false;
std::string gShot;
float gTapX = 0, gTapY = 0;

SDL_Keycode keyFor(const std::string& n) {
  if (n == "A") return SDLK_RETURN;
  if (n == "B") return SDLK_ESCAPE;
  if (n == "X") return SDLK_c;
  if (n == "Y") return SDLK_v;
  if (n == "L") return SDLK_q;
  if (n == "R") return SDLK_w;
  if (n == "ZL") return SDLK_PAGEUP;
  if (n == "ZR") return SDLK_PAGEDOWN;
  if (n == "PLUS") return SDLK_TAB;
  if (n == "MINUS") return SDLK_n;
  if (n == "UP") return SDLK_UP;
  if (n == "DOWN") return SDLK_DOWN;
  if (n == "LEFT") return SDLK_LEFT;
  if (n == "RIGHT") return SDLK_RIGHT;
  return 0;
}

void pushKey(SDL_Keycode k, bool down) {
  SDL_Event e;
  memset(&e, 0, sizeof(e));
  e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
  e.key.keysym.sym = k;
  e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
  SDL_PushEvent(&e);
}

void pushMouse(Uint32 type, float x, float y) {
  SDL_Event e;
  memset(&e, 0, sizeof(e));
  e.type = type;
  e.button.button = SDL_BUTTON_LEFT;
  e.button.which = 0;
  e.button.x = (int)x;
  e.button.y = (int)y;
  SDL_PushEvent(&e);
}
}  // namespace

bool hostScriptStep(SDL_Renderer*, float s) {
  if (!gLoaded) {
    gLoaded = true;
    if (const char* sc = getenv("TSY_SCRIPT")) {
      std::istringstream in(sc);
      std::string t;
      while (in >> t) gSteps.push_back(t);
    }
  }
  if (gRelease) {
    pushKey(gRelease, false);
    gRelease = 0;
    return true;
  }
  if (gTapUp) {
    pushMouse(SDL_MOUSEBUTTONUP, gTapX, gTapY);
    gTapUp = false;
    return true;
  }
  if (gWait > 0) {
    gWait--;
    return true;
  }
  while (gPos < gSteps.size()) {
    std::string st = gSteps[gPos++];
    std::string arg = st.size() > 2 ? st.substr(2) : "";
    switch (st[0]) {
      case 'w': gWait = atoi(arg.c_str()); return true;
      case 'k':
        if (SDL_Keycode k = keyFor(arg)) {
          pushKey(k, true);
          gRelease = k;
        }
        return true;
      case 't': {
        float x = 0, y = 0;
        sscanf(arg.c_str(), "%f,%f", &x, &y);
        gTapX = x * s;
        gTapY = y * s;
        pushMouse(SDL_MOUSEBUTTONDOWN, gTapX, gTapY);
        gTapUp = true;
        return true;
      }
      case 's': gShot = arg; return true;
      case 'q': return false;
    }
  }
  return true;
}

void hostScriptCapture(SDL_Renderer* ren) {
  if (gShot.empty()) return;
  int w = 0, h = 0;
  SDL_GetRendererOutputSize(ren, &w, &h);
  SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
  if (surf && SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, surf->pixels, surf->pitch) == 0) {
    SDL_SaveBMP(surf, gShot.c_str());
    LOGI("script: screenshot %s", gShot.c_str());
  }
  if (surf) SDL_FreeSurface(surf);
  gShot.clear();
}
