// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>
#include <string>

#include "app.h"

std::unique_ptr<Screen> makeMainScreen();
std::unique_ptr<Screen> makeMangaScreen(Manga* m);
std::unique_ptr<Screen> makeReaderScreen(Manga* m, int chapterIndex, int page);
std::unique_ptr<Screen> makeFileBrowser(const std::string& startDir);
std::unique_ptr<Screen> makeLocalSourceScreen();
std::unique_ptr<Screen> makeSettingsScreen();
std::unique_ptr<Screen> makeTransferScreen();
std::unique_ptr<Screen> makeLogScreen();
