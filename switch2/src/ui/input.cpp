// SPDX-License-Identifier: Apache-2.0
#include "input.h"

#include <cmath>
#include <vector>

#include "../core/log.h"

Input gInput;

namespace {
std::vector<SDL_GameController*> gPads;
const float kDead = 0.28f;
const float kRepeatDelay = 0.38f;
const float kRepeatRate = 0.075f;
const float kTapSlop = 14.0f;  // design units

float axis(Sint16 v) {
  float f = v / 32767.0f;
  if (std::fabs(f) < kDead) return 0;
  // Rescale so the output starts at 0 just outside the dead zone.
  return (f > 0 ? f - kDead : f + kDead) / (1 - kDead);
}
}  // namespace

void Input::init() {
  if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) LOGW("input: gamecontroller init failed: %s", SDL_GetError());
  for (int i = 0; i < SDL_NumJoysticks(); i++) {
    if (SDL_IsGameController(i)) {
      if (SDL_GameController* c = SDL_GameControllerOpen(i)) {
        gPads.push_back(c);
        LOGI("input: controller %d: %s", i, SDL_GameControllerName(c) ? SDL_GameControllerName(c) : "?");
      }
    }
  }
}

void Input::shutdown() {
  for (auto* c : gPads) SDL_GameControllerClose(c);
  gPads.clear();
}

void Input::clear() {
  for (int i = 0; i < BTN_COUNT; i++) {
    held_[i] = pressed_[i] = released_[i] = repeat_[i] = keyDown_[i] = padDown_[i] = false;
    holdTime_[i] = 0;
  }
  pointer = Pointer();
  f0_ = f1_ = -1;
  mouseDown_ = false;
}

void Input::consumeAll() {
  for (int i = 0; i < BTN_COUNT; i++) pressed_[i] = repeat_[i] = false;
  pointer.tapped = pointer.pressed = pointer.longPress = false;
}

void Input::beginFrame() {
  for (int i = 0; i < BTN_COUNT; i++) pressed_[i] = released_[i] = repeat_[i] = false;
  pointer.pressed = pointer.released = pointer.tapped = pointer.longPress = false;
  pointer.dx = pointer.dy = 0;
  pointer.pinchScale = 1;
  pointer.wheel = 0;
  any_ = false;
}

void Input::setButton(Button b, bool down) {
  bool now = keyDown_[b] || padDown_[b] || (b >= BTN_UP && b <= BTN_RIGHT && stickDir_[b - BTN_UP]);
  (void)down;
  if (now && !held_[b]) {
    pressed_[b] = repeat_[b] = true;
    holdTime_[b] = 0;
    nextRepeat_[b] = kRepeatDelay;
    any_ = true;
    lastWasTouch_ = false;
  } else if (!now && held_[b]) {
    released_[b] = true;
  }
  held_[b] = now;
}

static int keyToButton(SDL_Keycode k) {
  switch (k) {
    case SDLK_RETURN: case SDLK_z: case SDLK_KP_ENTER: return BTN_A;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_x: return BTN_B;
    case SDLK_c: return BTN_X;
    case SDLK_v: return BTN_Y;
    case SDLK_q: return BTN_L;
    case SDLK_w: return BTN_R;
    case SDLK_PAGEUP: case SDLK_1: return BTN_ZL;
    case SDLK_PAGEDOWN: case SDLK_2: return BTN_ZR;
    case SDLK_TAB: case SDLK_m: return BTN_PLUS;
    case SDLK_n: return BTN_MINUS;
    case SDLK_UP: return BTN_UP;
    case SDLK_DOWN: return BTN_DOWN;
    case SDLK_LEFT: return BTN_LEFT;
    case SDLK_RIGHT: return BTN_RIGHT;
  }
  return -1;
}

static int padToButton(Uint8 b) {
  switch (b) {
    case SDL_CONTROLLER_BUTTON_B: return BTN_A;
    case SDL_CONTROLLER_BUTTON_A: return BTN_B;
    case SDL_CONTROLLER_BUTTON_Y: return BTN_X;
    case SDL_CONTROLLER_BUTTON_X: return BTN_Y;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return BTN_L;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return BTN_R;
    case SDL_CONTROLLER_BUTTON_START: return BTN_PLUS;
    case SDL_CONTROLLER_BUTTON_BACK: return BTN_MINUS;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return BTN_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return BTN_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return BTN_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return BTN_RIGHT;
    case SDL_CONTROLLER_BUTTON_LEFTSTICK: return BTN_LSTICK;
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return BTN_RSTICK;
  }
  return -1;
}

void Input::handleEvent(const SDL_Event& e, float s, float designW, float designH) {
  switch (e.type) {
    case SDL_CONTROLLERDEVICEADDED: {
      if (SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which)) {
        bool have = false;
        for (auto* p : gPads) have |= p == c;
        if (!have) {
          gPads.push_back(c);
          LOGI("input: controller connected: %s", SDL_GameControllerName(c) ? SDL_GameControllerName(c) : "?");
        }
      }
      break;
    }
    case SDL_CONTROLLERDEVICEREMOVED:
      for (size_t i = 0; i < gPads.size(); i++) {
        if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gPads[i])) == e.cdevice.which) {
          SDL_GameControllerClose(gPads[i]);
          gPads.erase(gPads.begin() + i);
          LOGI("input: controller disconnected");
          break;
        }
      }
      break;
    case SDL_KEYDOWN:
    case SDL_KEYUP: {
      if (e.key.repeat) break;
      int b = keyToButton(e.key.keysym.sym);
      if (b >= 0) {
        keyDown_[b] = e.type == SDL_KEYDOWN;
        setButton((Button)b, keyDown_[b]);
      }
      break;
    }
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP: {
      int b = padToButton(e.cbutton.button);
      if (b >= 0) {
        padDown_[b] = e.type == SDL_CONTROLLERBUTTONDOWN;
        setButton((Button)b, padDown_[b]);
      }
      break;
    }
    case SDL_CONTROLLERAXISMOTION: {
      if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
        Button b = e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? BTN_ZL : BTN_ZR;
        padDown_[b] = e.caxis.value > 8000;
        setButton(b, padDown_[b]);
      }
      break;
    }
    case SDL_FINGERDOWN: {
      lastWasTouch_ = true;
      any_ = true;
      // SDL gives normalized coordinates (0..1) over the screen.
      float x = e.tfinger.x * designW;
      float y = e.tfinger.y * designH;
      if (f0_ < 0) {
        f0_ = e.tfinger.fingerId;
        f0x_ = x;
        f0y_ = y;
        pointer.down = pointer.pressed = true;
        pointer.x = pointer.startX = x;
        pointer.y = pointer.startY = y;
        pointer.dragging = false;
        pointer.downAt = SDL_GetTicks64();
        pointer.vx = pointer.vy = 0;
        lastMoveX_ = x;
        lastMoveY_ = y;
        lastMoveT_ = pointer.downAt;
      } else if (f1_ < 0) {
        f1_ = e.tfinger.fingerId;
        f1x_ = x;
        f1y_ = y;
        pointer.pinching = true;
        pointer.dragging = true;
        lastPinchDist_ = std::hypot(f1x_ - f0x_, f1y_ - f0y_);
      }
      break;
    }
    case SDL_FINGERMOTION: {
      float x = e.tfinger.x * designW;
      float y = e.tfinger.y * designH;
      if (e.tfinger.fingerId == f0_) {
        pointer.dx += x - f0x_;
        pointer.dy += y - f0y_;
        f0x_ = x;
        f0y_ = y;
        if (!pointer.pinching) {
          pointer.x = x;
          pointer.y = y;
        }
      } else if (e.tfinger.fingerId == f1_) {
        f1x_ = x;
        f1y_ = y;
      } else {
        break;
      }
      if (pointer.pinching) {
        float d = std::hypot(f1x_ - f0x_, f1y_ - f0y_);
        if (lastPinchDist_ > 1) pointer.pinchScale *= d / lastPinchDist_;
        lastPinchDist_ = d;
        pointer.pinchX = (f0x_ + f1x_) / 2;
        pointer.pinchY = (f0y_ + f1y_) / 2;
      }
      break;
    }
    case SDL_FINGERUP: {
      if (e.tfinger.fingerId == f1_) {
        f1_ = -1;
        pointer.pinching = false;
        break;
      }
      if (e.tfinger.fingerId != f0_) break;
      f0_ = -1;
      if (f1_ >= 0) {
        // Second finger becomes the primary one.
        f0_ = f1_;
        f0x_ = f1x_;
        f0y_ = f1y_;
        f1_ = -1;
        pointer.pinching = false;
        pointer.x = f0x_;
        pointer.y = f0y_;
        break;
      }
      pointer.down = false;
      pointer.released = true;
      pointer.pinching = false;
      if (!pointer.dragging && SDL_GetTicks64() - pointer.downAt < 500) pointer.tapped = true;
      break;
    }
    // Mouse acts as a single finger on the desktop. Touch-generated mouse
    // events are ignored (SDL_TOUCH_MOUSEID).
    case SDL_MOUSEBUTTONDOWN:
      if (e.button.which == SDL_TOUCH_MOUSEID || e.button.button != SDL_BUTTON_LEFT) break;
      mouseDown_ = true;
      any_ = true;
      lastWasTouch_ = true;
      pointer.down = pointer.pressed = true;
      pointer.x = pointer.startX = e.button.x / s;
      pointer.y = pointer.startY = e.button.y / s;
      pointer.dragging = false;
      pointer.downAt = SDL_GetTicks64();
      lastMoveX_ = pointer.x;
      lastMoveY_ = pointer.y;
      lastMoveT_ = pointer.downAt;
      break;
    case SDL_MOUSEMOTION:
      if (e.motion.which == SDL_TOUCH_MOUSEID) break;
      if (mouseDown_) {
        pointer.dx += e.motion.x / s - pointer.x;
        pointer.dy += e.motion.y / s - pointer.y;
      }
      pointer.x = e.motion.x / s;
      pointer.y = e.motion.y / s;
      break;
    case SDL_MOUSEBUTTONUP:
      if (e.button.which == SDL_TOUCH_MOUSEID || e.button.button != SDL_BUTTON_LEFT || !mouseDown_) break;
      mouseDown_ = false;
      pointer.down = false;
      pointer.released = true;
      if (!pointer.dragging && SDL_GetTicks64() - pointer.downAt < 500) pointer.tapped = true;
      break;
    case SDL_MOUSEWHEEL:
      if (e.wheel.which == SDL_TOUCH_MOUSEID) break;
      pointer.wheel += e.wheel.preciseY;
      any_ = true;
      break;
  }
}

void Input::endFrame(float dt) {
  // Sticks: merge every controller; the largest deflection wins.
  float lx = 0, ly = 0, rx = 0, ry = 0;
  for (auto* c : gPads) {
    float v;
    if (std::fabs(v = axis(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX))) > std::fabs(lx)) lx = v;
    if (std::fabs(v = axis(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY))) > std::fabs(ly)) ly = v;
    if (std::fabs(v = axis(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX))) > std::fabs(rx)) rx = v;
    if (std::fabs(v = axis(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY))) > std::fabs(ry)) ry = v;
  }
  lx_ = lx;
  ly_ = ly;
  rx_ = rx;
  ry_ = ry;
  if (lx || ly || rx || ry) any_ = true;
  // Left stick doubles as the d-pad (with hysteresis).
  bool dirs[4] = {ly < -0.5f, ly > 0.5f, lx < -0.5f, lx > 0.5f};
  for (int i = 0; i < 4; i++) {
    bool keep = stickDir_[i] && (i == 0 ? ly < -0.3f : i == 1 ? ly > 0.3f : i == 2 ? lx < -0.3f : lx > 0.3f);
    bool now = dirs[i] || keep;
    if (now != stickDir_[i]) {
      stickDir_[i] = now;
      setButton((Button)(BTN_UP + i), now);
    }
  }
  // Key repeat.
  for (int i = 0; i < BTN_COUNT; i++) {
    if (!held_[i]) continue;
    holdTime_[i] += dt;
    if (holdTime_[i] >= nextRepeat_[i]) {
      repeat_[i] = true;
      nextRepeat_[i] += kRepeatRate;
    }
  }
  // Pointer: drag threshold, velocity, long press.
  if (pointer.down) {
    if (!pointer.dragging && std::hypot(pointer.x - pointer.startX, pointer.y - pointer.startY) > kTapSlop)
      pointer.dragging = true;
    uint64_t t = SDL_GetTicks64();
    if (t > lastMoveT_) {
      float sec = (t - lastMoveT_) / 1000.0f;
      if (sec > 0.008f) {
        float nvx = (pointer.x - lastMoveX_) / sec, nvy = (pointer.y - lastMoveY_) / sec;
        pointer.vx = pointer.vx * 0.4f + nvx * 0.6f;
        pointer.vy = pointer.vy * 0.4f + nvy * 0.6f;
        lastMoveX_ = pointer.x;
        lastMoveY_ = pointer.y;
        lastMoveT_ = t;
      }
    }
    static uint64_t firedFor = 0;
    if (!pointer.dragging && t - pointer.downAt > 500 && firedFor != pointer.downAt) {
      firedFor = pointer.downAt;
      pointer.longPress = true;
    }
  }
}
