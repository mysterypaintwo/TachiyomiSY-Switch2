// SPDX-License-Identifier: Apache-2.0
// Input: controllers (Joy-Con, Pro Controller), keyboard (desktop/USB) and
// touch, reduced to buttons with key repeat and pointer gestures.
//
// Buttons are named by their Nintendo labels. SDL_GameController names face
// buttons by position (Xbox layout) and devkitPro's SDL maps the Switch pad
// that way, so Nintendo A (east) = SDL B, B (south) = SDL A, X (north) =
// SDL Y, Y (west) = SDL X - see OpenHCL-Switch2's input.cpp.
#pragma once

#include <SDL2/SDL.h>

#include <cstdint>

enum Button {
  BTN_A = 0, BTN_B, BTN_X, BTN_Y,
  BTN_L, BTN_R, BTN_ZL, BTN_ZR,
  BTN_PLUS, BTN_MINUS,
  BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,
  BTN_LSTICK, BTN_RSTICK,
  BTN_COUNT
};

struct Pointer {
  bool down = false;      // finger/mouse currently down
  bool pressed = false;   // went down this frame
  bool released = false; // went up this frame
  bool tapped = false;    // released without moving much, quickly
  bool dragging = false;  // moved past the tap threshold
  bool longPress = false; // held still for 500 ms (fires once)
  float x = 0, y = 0;     // design units
  float startX = 0, startY = 0;
  float dx = 0, dy = 0;   // movement this frame
  float vx = 0, vy = 0;   // velocity (units/s), for flings
  uint64_t downAt = 0;
  // Two-finger pinch
  bool pinching = false;
  float pinchScale = 1;   // ratio since last frame
  float pinchX = 0, pinchY = 0;
  float wheel = 0;        // mouse wheel (desktop)
};

class Input {
 public:
  void init();
  void shutdown();
  /// Before the event loop of a frame.
  void beginFrame();
  void handleEvent(const SDL_Event& e, float uiScale, float designW, float designH);
  /// After the event loop.
  void endFrame(float dt);
  void clear();

  bool held(Button b) const { return held_[b]; }
  bool pressed(Button b) const { return pressed_[b]; }
  /// Pressed or auto-repeating (menus, page turns).
  bool repeat(Button b) const { return repeat_[b]; }
  bool released(Button b) const { return released_[b]; }
  void consume(Button b) { pressed_[b] = repeat_[b] = false; }
  void consumeAll();

  /// Analog sticks, -1..1 after a dead zone.
  float lx() const { return lx_; }
  float ly() const { return ly_; }
  float rx() const { return rx_; }
  float ry() const { return ry_; }

  Pointer pointer;
  bool usingTouch() const { return lastWasTouch_; }
  /// True when any input happened this frame (used to wake the UI).
  bool any() const { return any_; }

 private:
  void setButton(Button b, bool down);
  bool held_[BTN_COUNT] = {};
  bool pressed_[BTN_COUNT] = {};
  bool released_[BTN_COUNT] = {};
  bool repeat_[BTN_COUNT] = {};
  float holdTime_[BTN_COUNT] = {};
  float nextRepeat_[BTN_COUNT] = {};
  bool keyDown_[BTN_COUNT] = {};
  bool padDown_[BTN_COUNT] = {};
  bool stickDir_[4] = {};
  float lx_ = 0, ly_ = 0, rx_ = 0, ry_ = 0;
  bool lastWasTouch_ = false;
  bool any_ = false;
  float lastMoveX_ = 0, lastMoveY_ = 0;
  uint64_t lastMoveT_ = 0;
  // fingers
  SDL_FingerID f0_ = -1, f1_ = -1;
  float f0x_ = 0, f0y_ = 0, f1x_ = 0, f1y_ = 0;
  float lastPinchDist_ = 0;
  bool mouseDown_ = false;
};

extern Input gInput;
