// SPDX-License-Identifier: Apache-2.0
// Desktop unit tests for the platform-independent core. Cases are taken from
// TachiyomiSY's domain/src/test/.../ChapterRecognitionTest.kt.
#include <cmath>
#include <cstdio>
#include <string>

#include "../src/core/chapter_recognition.h"
#include "../src/core/fsutil.h"

static int failures = 0;

static void num(const char* title, const char* name, double want) {
  double got = chapter_recognition::parseChapterNumber(title, name);
  if (std::fabs(got - want) > 1e-6) {
    printf("FAIL chapter \"%s\" / \"%s\": got %g want %g\n", title, name, got, want);
    failures++;
  }
}

static void vol(const char* name, double want) {
  double got = chapter_recognition::parseVolume(name);
  if (std::fabs(got - want) > 1e-6) {
    printf("FAIL volume \"%s\": got %g want %g\n", name, got, want);
    failures++;
  }
}

static void nat(const char* a, const char* b) {
  if (!fsutil::naturalLess(a, b) || fsutil::naturalLess(b, a)) {
    printf("FAIL natural order: \"%s\" < \"%s\"\n", a, b);
    failures++;
  }
}

int main() {
  num("Mokushiroku Alice", "Mokushiroku Alice Vol.1 Ch. 4: Misrepresentation", 4);
  num("Mokushiroku Alice", "Mokushiroku Alice Vol.1 Ch.4: Misrepresentation", 4);
  num("Mokushiroku Alice", "Mokushiroku Alice Vol.1 Ch.4.1: Misrepresentation", 4.1);
  num("Mokushiroku Alice", "Mokushiroku Alice Vol.1 Ch.4.a: Misrepresentation", 4.1);
  num("Bleach", "Bleach 567 Down With Snowwhite", 567);
  num("Bleach", "Bleach 567.1 Down With Snowwhite", 567.1);
  num("Bleach", "Bleach 567.a Down With Snowwhite", 567.1);
  num("Bleach", "Bleach 567.b Down With Snowwhite", 567.2);
  num("Bleach", "Bleach 567.extra Down With Snowwhite", 567.99);
  num("Solanin", "Solanin 028 Vol. 2", 28);
  num("Solanin", "Solanin 028.1 Vol. 2", 28.1);
  num("Onepunch-Man", "Onepunch-Man Punch Ver002 028", 28);
  num("Onepunch-Man", "Onepunch-Man Punch Ver002 028.4", 28.4);
  num("random", "Vol.1 Ch.5v.2: Alones", 5);
  num("Ayame 14", "Ayame 14 1 - The summer of 14", 1);
  num("Ayame 14", "Vol.1 Ch.1: March 25 (First Day Cohabiting)", 1);
  num("random", "Vol.001 Ch.003: Kaguya Doesn't Know Much", 3);
  num("Ansatsu Kyoushitsu", "Ansatsu Kyoushitsu 011v002: Assembly Time", 11);
  num("One-punch Man", "Mag Version 195.5", 195.5);
  num("random", "Foo", -1);
  num("random", "Fairy Tail 404: 00:00", 404);
  num("random", "Asu No Yoichi 19a", 19.1);
  num("Fairy Tail", "Fairy Tail 404.extravol002", 404.99);
  num("Fairy Tail", "Fairy Tail 404 omakevol002", 404.98);
  num("Fairy Tail", "Fairy Tail 404 specialvol002", 404.97);
  num("One Piece", "One Piece 300,a", 300.1);
  num("One Piece", "One Piece the sunny, goes swimming 024,005", 24.005);
  num("Solo Leveling", "ch 122-a", 122.1);
  num("Solo Leveling", "Solo Leveling Ch.123-extra", 123.99);
  num("random", "Prologue", 0);
  num("random", "Chapter 12", 12);
  num("random", "c012", 12);
  vol("Vol.1 Ch.4", 1);
  vol("Solanin 028 Vol. 2", 2);
  vol("Chapter 12", -1);
  nat("page2.jpg", "page10.jpg");
  nat("001.png", "2.png");
  nat("Chapter 9", "chapter 10");
  nat("a", "B");
  if (fsutil::sanitizeName("a:b?c ") != "a_b_c") {
    printf("FAIL sanitizeName\n");
    failures++;
  }
  if (fsutil::parent("sdmc:/Tachiyomi") != "sdmc:/") {
    printf("FAIL parent(sdmc:/Tachiyomi) = %s\n", fsutil::parent("sdmc:/Tachiyomi").c_str());
    failures++;
  }
  if (fsutil::ext("Vol 1.CBZ") != "cbz" || fsutil::stem("Vol 1.cbz") != "Vol 1") {
    printf("FAIL ext/stem\n");
    failures++;
  }
  printf("%s (%d failure%s)\n", failures ? "FAILED" : "all tests passed", failures, failures == 1 ? "" : "s");
  return failures ? 1 : 0;
}
