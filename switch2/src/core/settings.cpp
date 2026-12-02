// SPDX-License-Identifier: Apache-2.0
#include "settings.h"

#include <jansson.h>

#include "../platform/platform.h"
#include "fsutil.h"
#include "log.h"

Settings gSettings;

namespace {
int geti(json_t* o, const char* k, int def) {
  json_t* v = json_object_get(o, k);
  return json_is_integer(v) ? (int)json_integer_value(v) : def;
}
bool getb(json_t* o, const char* k, bool def) {
  json_t* v = json_object_get(o, k);
  return json_is_boolean(v) ? json_is_true(v) : def;
}
std::string gets(json_t* o, const char* k, const std::string& def) {
  json_t* v = json_object_get(o, k);
  return json_is_string(v) ? json_string_value(v) : def;
}
int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
}  // namespace

bool Settings::load(const std::string& path) {
  json_error_t err;
  json_t* root = json_load_file(path.c_str(), 0, &err);
  if (!root) {
    if (fsutil::exists(path)) LOGW("settings: %s line %d: %s (using defaults)", path.c_str(), err.line, err.text);
    return false;
  }
  Settings d;
  storageDir = gets(root, "storageDir", d.storageDir);
  readingMode = clampi(geti(root, "readingMode", d.readingMode), 0, MODE_COUNT - 1);
  scaleType = clampi(geti(root, "scaleType", d.scaleType), 0, SCALE_COUNT - 1);
  doublePage = clampi(geti(root, "doublePage", d.doublePage), 0, 2);
  coverAlone = getb(root, "coverAlone", d.coverAlone);
  rotation = geti(root, "rotation", d.rotation);
  if (rotation != 0 && rotation != 90 && rotation != 270) rotation = 0;
  readerBg = clampi(geti(root, "readerBg", d.readerBg), 0, 3);
  showPageNumber = getb(root, "showPageNumber", d.showPageNumber);
  keepAwake = getb(root, "keepAwake", d.keepAwake);
  tapZones = getb(root, "tapZones", d.tapZones);
  invertTapZones = getb(root, "invertTapZones", d.invertTapZones);
  animatePageTurns = getb(root, "animatePageTurns", d.animatePageTurns);
  webtoonSidePadding = clampi(geti(root, "webtoonSidePadding", d.webtoonSidePadding), 0, 30);
  preloadPages = clampi(geti(root, "preloadPages", d.preloadPages), 1, 10);
  skipTransitionPages = getb(root, "skipTransitionPages", d.skipTransitionPages);
  librarySort = clampi(geti(root, "librarySort", d.librarySort), 0, 3);
  librarySortDesc = getb(root, "librarySortDesc", d.librarySortDesc);
  gridColumns = clampi(geti(root, "gridColumns", d.gridColumns), 0, 10);
  showUnreadBadge = getb(root, "showUnreadBadge", d.showUnreadBadge);
  showContinueButton = getb(root, "showContinueButton", d.showContinueButton);
  autoAddLocal = getb(root, "autoAddLocal", d.autoAddLocal);
  chapterSortDesc = getb(root, "chapterSortDesc", d.chapterSortDesc);
  theme = clampi(geti(root, "theme", d.theme), 0, 2);
  accent = clampi(geti(root, "accent", d.accent), 0, 7);
  showHiddenFiles = getb(root, "showHiddenFiles", d.showHiddenFiles);
  autoStartFtp = getb(root, "autoStartFtp", d.autoStartFtp);
  textureBudgetMB = clampi(geti(root, "textureBudgetMB", d.textureBudgetMB), 64, 2048);
  json_decref(root);
  return true;
}

bool Settings::save(const std::string& path) const {
  json_t* o = json_object();
  json_object_set_new(o, "storageDir", json_string(storageDir.c_str()));
  json_object_set_new(o, "readingMode", json_integer(readingMode));
  json_object_set_new(o, "scaleType", json_integer(scaleType));
  json_object_set_new(o, "doublePage", json_integer(doublePage));
  json_object_set_new(o, "coverAlone", json_boolean(coverAlone));
  json_object_set_new(o, "rotation", json_integer(rotation));
  json_object_set_new(o, "readerBg", json_integer(readerBg));
  json_object_set_new(o, "showPageNumber", json_boolean(showPageNumber));
  json_object_set_new(o, "keepAwake", json_boolean(keepAwake));
  json_object_set_new(o, "tapZones", json_boolean(tapZones));
  json_object_set_new(o, "invertTapZones", json_boolean(invertTapZones));
  json_object_set_new(o, "animatePageTurns", json_boolean(animatePageTurns));
  json_object_set_new(o, "webtoonSidePadding", json_integer(webtoonSidePadding));
  json_object_set_new(o, "preloadPages", json_integer(preloadPages));
  json_object_set_new(o, "skipTransitionPages", json_boolean(skipTransitionPages));
  json_object_set_new(o, "librarySort", json_integer(librarySort));
  json_object_set_new(o, "librarySortDesc", json_boolean(librarySortDesc));
  json_object_set_new(o, "gridColumns", json_integer(gridColumns));
  json_object_set_new(o, "showUnreadBadge", json_boolean(showUnreadBadge));
  json_object_set_new(o, "showContinueButton", json_boolean(showContinueButton));
  json_object_set_new(o, "autoAddLocal", json_boolean(autoAddLocal));
  json_object_set_new(o, "chapterSortDesc", json_boolean(chapterSortDesc));
  json_object_set_new(o, "theme", json_integer(theme));
  json_object_set_new(o, "accent", json_integer(accent));
  json_object_set_new(o, "showHiddenFiles", json_boolean(showHiddenFiles));
  json_object_set_new(o, "autoStartFtp", json_boolean(autoStartFtp));
  json_object_set_new(o, "textureBudgetMB", json_integer(textureBudgetMB));
  char* s = json_dumps(o, JSON_INDENT(2) | JSON_PRESERVE_ORDER);
  json_decref(o);
  if (!s) return false;
  bool ok = fsutil::writeFileAtomic(path, s);
  free(s);
  if (!ok) LOGE("settings: could not write %s", path.c_str());
  return ok;
}

std::string storageRoot() {
  if (!gSettings.storageDir.empty() && fsutil::isDir(gSettings.storageDir)) return gSettings.storageDir;
  return platform::defaultStorageDir();
}

std::string localDir() { return fsutil::join(storageRoot(), "local"); }

const char* readingModeName(int m) {
  switch (m) {
    case MODE_RTL: return "Right to left";
    case MODE_LTR: return "Left to right";
    case MODE_VERTICAL: return "Vertical";
    case MODE_WEBTOON: return "Webtoon";
  }
  return "?";
}

const char* scaleTypeName(int s) {
  switch (s) {
    case SCALE_FIT_SCREEN: return "Fit screen";
    case SCALE_FIT_WIDTH: return "Fit width";
    case SCALE_FIT_HEIGHT: return "Fit height";
    case SCALE_ORIGINAL: return "Original size";
    case SCALE_SMART: return "Smart fit";
  }
  return "?";
}
