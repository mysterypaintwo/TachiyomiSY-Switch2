// SPDX-License-Identifier: Apache-2.0
#include "chapter_recognition.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <regex>

#include "utf8.h"

namespace chapter_recognition {

namespace {
// Same patterns as the Kotlin version (std::regex has no lookbehind, so
// "(?<=ch\.)" became a capture after "ch\.").
const char* kNumber = "([0-9]+)(\\.[0-9]+)?(\\.?[a-z]+)?";

const std::regex& reBasic() {
  static const std::regex r(std::string("ch\\. *") + kNumber);
  return r;
}
const std::regex& reNumber() {
  static const std::regex r(kNumber);
  return r;
}
const std::regex& reUnwanted() {
  static const std::regex r("\\b(?:ver|version)[^a-z]?[0-9]+(?![.0-9])");
  return r;
}
const std::regex& reUnwantedSpace() {
  static const std::regex r("\\s(extra|special|omake)");
  return r;
}
const std::regex& reVolume() {
  static const std::regex r("\\b(?:(?:vol(?:ume)?|season)[^a-z0-9]? *|[vs]\\.?)([0-9]+(?:\\.[0-9]+)?)\\b");
  return r;
}
const std::regex& rePrologue() {
  static const std::regex r("\\b(?:prologue|one.?shot|pilot)\\b");
  return r;
}
const std::regex& reChapterWord() {
  static const std::regex r("(?:\\b(?:ch|chap|chapter|ep|episode)\\.? *|#)" + std::string(kNumber));
  return r;
}

std::string clean(const std::string& mangaTitle, const std::string& name) {
  std::string n = utf8::lower(name);
  std::string t = utf8::lower(mangaTitle);
  if (!t.empty()) {
    size_t pos = n.find(t);
    if (pos != std::string::npos) n.erase(pos, t.size());
  }
  for (auto& c : n)
    if (c == ',') c = '.';
  // Like the Kotlin version: "122-a" -> 122a, "024-005" -> 24.005.
  for (auto& c : n) {
    if (c == '-') c = '.';
    else if (c == '_') c = ' ';
  }
  n = std::regex_replace(n, reUnwanted(), "");
  n = std::regex_replace(n, reUnwantedSpace(), "$1");
  return n;
}

double numberFrom(const std::smatch& m, int base) {
  double v = atof(m[base].str().c_str());
  if (m[base + 1].matched) v += atof(("0" + m[base + 1].str()).c_str());
  if (m[base + 2].matched) {
    // "12a" -> 12.1 ... "12i" -> 12.9 (a letter only counts without decimals);
    // "12.extra"/"12special" -> 12.99 like the Kotlin version.
    std::string suf = m[base + 2].str();
    if (!suf.empty() && suf[0] == '.') suf = suf.substr(1);
    if (suf.rfind("extra", 0) == 0) return v + 0.99;
    if (suf.rfind("omake", 0) == 0) return v + 0.98;
    if (suf.rfind("special", 0) == 0) return v + 0.97;
    if (suf.size() == 1 && !m[base + 1].matched && suf[0] >= 'a' && suf[0] <= 'i') return v + (suf[0] - 'a' + 1) / 10.0;
  }
  return v;
}
}  // namespace

double parseVolume(const std::string& chapterName) {
  std::string n = utf8::lower(chapterName);
  std::smatch m;
  if (std::regex_search(n, m, reVolume())) return atof(m[1].str().c_str());
  return -1;
}

double parseChapterNumber(const std::string& mangaTitle, const std::string& chapterName) {
  try {
    std::string n = clean(mangaTitle, chapterName);
    std::smatch m;
    if (std::regex_search(n, m, reBasic())) return numberFrom(m, 1);
    if (std::regex_search(n, m, reChapterWord())) return numberFrom(m, 1);
    // Take the volume out, then the first number left is the chapter.
    std::string noVol = std::regex_replace(n, reVolume(), " ");
    if (std::regex_search(noVol, m, reNumber())) return numberFrom(m, 1);
    if (std::regex_search(n, m, rePrologue())) return 0;
  } catch (const std::exception&) {
  }
  return -1;
}

std::string formatNumber(double n) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%.3f", n);
  std::string s = buf;
  while (!s.empty() && s.back() == '0') s.pop_back();
  if (!s.empty() && s.back() == '.') s.pop_back();
  return s;
}

}  // namespace chapter_recognition
