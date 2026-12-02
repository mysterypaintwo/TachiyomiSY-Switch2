// SPDX-License-Identifier: Apache-2.0
// Desktop-only test driver. TSY_SCRIPT holds space-separated steps:
//   w:N      wait N frames          k:A      press a button (A B X Y L R ZL ZR
//   t:X,Y    tap at design coords            PLUS MINUS UP DOWN LEFT RIGHT)
//   s:FILE   save a screenshot (BMP) q        quit
#pragma once
#include <SDL2/SDL.h>
/// Call once per frame before SDL_PollEvent. Returns false to quit.
bool hostScriptStep(SDL_Renderer* ren, float uiScale);
/// Call after drawing, before SDL_RenderPresent.
void hostScriptCapture(SDL_Renderer* ren);
