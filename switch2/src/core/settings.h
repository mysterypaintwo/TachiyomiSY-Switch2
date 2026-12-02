// SPDX-License-Identifier: Apache-2.0
// User settings, stored as <data>/settings.json.
#pragma once

#include <string>

enum ReadingMode {
  MODE_RTL = 0,       // paged, right to left (manga)
  MODE_LTR = 1,       // paged, left to right (comics)
  MODE_VERTICAL = 2,  // paged, top to bottom
  MODE_WEBTOON = 3,   // continuous vertical strip
  MODE_COUNT
};

enum ScaleType {
  SCALE_FIT_SCREEN = 0,
  SCALE_FIT_WIDTH = 1,
  SCALE_FIT_HEIGHT = 2,
  SCALE_ORIGINAL = 3,
  SCALE_SMART = 4,  // fit screen; wide spreads fit height
  SCALE_COUNT
};

enum DoublePage { DOUBLE_OFF = 0, DOUBLE_AUTO = 1, DOUBLE_ON = 2 };
enum ReaderBg { BG_BLACK = 0, BG_GRAY = 1, BG_WHITE = 2, BG_AUTO = 3 };
enum LibrarySort { SORT_TITLE = 0, SORT_LAST_READ = 1, SORT_DATE_ADDED = 2, SORT_UNREAD = 3 };
enum UiTheme { THEME_DARK = 0, THEME_AMOLED = 1, THEME_LIGHT = 2 };

struct Settings {
  // storage
  std::string storageDir;  // "" = platform default (sdmc:/Tachiyomi)

  // reader
  int readingMode = MODE_RTL;
  int scaleType = SCALE_FIT_SCREEN;
  int doublePage = DOUBLE_AUTO;
  bool coverAlone = true;      // first page shown on its own in double-page mode
  int rotation = 0;            // 0, 90, 270 (vertical "tate" handheld)
  int readerBg = BG_BLACK;
  bool showPageNumber = true;
  bool keepAwake = true;
  bool tapZones = true;
  bool invertTapZones = false;
  bool animatePageTurns = true;
  int webtoonSidePadding = 0;  // percent of the screen width, 0..30
  int preloadPages = 4;
  bool skipTransitionPages = false;

  // library
  int librarySort = SORT_TITLE;
  bool librarySortDesc = false;
  int gridColumns = 0;  // 0 = auto
  bool showUnreadBadge = true;
  bool showContinueButton = true;
  bool autoAddLocal = true;  // new manga in local/ appear in the library
  bool chapterSortDesc = false;

  // general
  int theme = THEME_DARK;
  int accent = 0;  // index into the accent palette
  bool showHiddenFiles = false;
  bool autoStartFtp = false;
  int textureBudgetMB = 320;

  bool load(const std::string& path);
  bool save(const std::string& path) const;
};

extern Settings gSettings;

/// The storage root actually in use (settings value or the platform default).
std::string storageRoot();
std::string localDir();

const char* readingModeName(int m);
const char* scaleTypeName(int s);
