// SPDX-License-Identifier: Apache-2.0
// Chapter number recognition, a port of the single-name path of
// tachiyomi.domain.chapter.service.ChapterRecognition:
//   "Mokushiroku Alice Vol.1 Ch. 4: Misrepresentation" -> 4
//   "Bleach 567: Down With Snowwhite"                    -> 567
//   "Onepunch-Man Punch Ver002 028"                       -> 28
//   "Chapter 1.5 Part II"                                 -> 1.5
//   "Prologue"                                            -> 0
#pragma once

#include <string>

namespace chapter_recognition {

/// -1 when no number is found.
double parseChapterNumber(const std::string& mangaTitle, const std::string& chapterName);
/// -1 when no volume is found.
double parseVolume(const std::string& chapterName);

/// "12" / "10.5" without trailing zeros.
std::string formatNumber(double n);

}  // namespace chapter_recognition
