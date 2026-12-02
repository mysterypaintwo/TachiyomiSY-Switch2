// SPDX-License-Identifier: Apache-2.0
// Settings, file transfer (FTP/MTP) and the log viewer.
#include <algorithm>
#include <functional>

#include "../core/fsutil.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include "images.h"
#include "screens.h"

namespace {

void saveSettings() { gSettings.save(fsutil::join(platform::dataDir(), "settings.json")); }

// ---------------------------------------------------------------- settings --

struct SettingRow {
  std::string section;  // non-empty: a header row
  std::string label;
  std::function<std::string()> value;
  std::function<void(int dir)> change;  // dir: +1 (A/right), -1 (left)
  std::string help;
};

std::string onOff(bool b) { return b ? "On" : "Off"; }

class SettingsScreen : public Screen {
 public:
  SettingsScreen() {
    auto cycle = [](int& v, int n, int d) { v = ((v + d) % n + n) % n; };
    rows_ = {
        {"Reader"},
        {"", "Default reading mode", [] { return std::string(readingModeName(gSettings.readingMode)); },
         [=](int d) { cycle(gSettings.readingMode, MODE_COUNT, d); }, "Per-series overrides are set from the reader menu."},
        {"", "Scale type", [] { return std::string(scaleTypeName(gSettings.scaleType)); },
         [=](int d) { cycle(gSettings.scaleType, SCALE_COUNT, d); }},
        {"", "Two-page spreads",
         [] {
           static const char* v[] = {"Off", "Auto (landscape)", "Always"};
           return std::string(v[gSettings.doublePage]);
         },
         [=](int d) { cycle(gSettings.doublePage, 3, d); }, "Wide pages are always shown alone."},
        {"", "First page alone in spreads", [] { return onOff(gSettings.coverAlone); },
         [](int) { gSettings.coverAlone = !gSettings.coverAlone; }},
        {"", "Rotation",
         [] { return gSettings.rotation == 0 ? std::string("Off") : std::to_string(gSettings.rotation) + " degrees"; },
         [](int d) {
           static const int r[] = {0, 90, 270};
           int i = gSettings.rotation == 90 ? 1 : gSettings.rotation == 270 ? 2 : 0;
           i = ((i + d) % 3 + 3) % 3;
           gSettings.rotation = r[i];
         },
         "Hold the console vertically to read tall pages bigger."},
        {"", "Background",
         [] {
           static const char* v[] = {"Black", "Gray", "White", "Auto"};
           return std::string(v[gSettings.readerBg]);
         },
         [=](int d) { cycle(gSettings.readerBg, 4, d); }},
        {"", "Webtoon side padding",
         [] { return gSettings.webtoonSidePadding == 0 ? std::string("Auto") : std::to_string(gSettings.webtoonSidePadding) + "%"; },
         [](int d) { gSettings.webtoonSidePadding = std::max(0, std::min(30, gSettings.webtoonSidePadding + d * 5)); }},
        {"", "Page number", [] { return onOff(gSettings.showPageNumber); },
         [](int) { gSettings.showPageNumber = !gSettings.showPageNumber; }},
        {"", "Tap zones", [] { return onOff(gSettings.tapZones); }, [](int) { gSettings.tapZones = !gSettings.tapZones; },
         "Tap the sides of the screen to turn pages, the middle for the menu."},
        {"", "Invert tap zones", [] { return onOff(gSettings.invertTapZones); },
         [](int) { gSettings.invertTapZones = !gSettings.invertTapZones; }},
        {"", "Page turn animation", [] { return onOff(gSettings.animatePageTurns); },
         [](int) { gSettings.animatePageTurns = !gSettings.animatePageTurns; }},
        {"", "Skip chapter transition pages", [] { return onOff(gSettings.skipTransitionPages); },
         [](int) { gSettings.skipTransitionPages = !gSettings.skipTransitionPages; }},
        {"", "Pages to preload", [] { return std::to_string(gSettings.preloadPages); },
         [](int d) { gSettings.preloadPages = std::max(1, std::min(10, gSettings.preloadPages + d)); }},
        {"", "Keep the screen on while reading", [] { return onOff(gSettings.keepAwake); },
         [](int) { gSettings.keepAwake = !gSettings.keepAwake; }, "Stops the console from dimming and sleeping in the reader."},
        {"Library"},
        {"", "Add new local manga to the library", [] { return onOff(gSettings.autoAddLocal); },
         [](int) { gSettings.autoAddLocal = !gSettings.autoAddLocal; }},
        {"", "Grid columns",
         [] { return gSettings.gridColumns == 0 ? std::string("Auto") : std::to_string(gSettings.gridColumns); },
         [](int d) { gSettings.gridColumns = std::max(0, std::min(10, gSettings.gridColumns + d)); }},
        {"", "Unread badges", [] { return onOff(gSettings.showUnreadBadge); },
         [](int) { gSettings.showUnreadBadge = !gSettings.showUnreadBadge; }},
        {"Appearance"},
        {"", "Theme",
         [] {
           static const char* v[] = {"Dark", "Pure black", "Light"};
           return std::string(v[gSettings.theme]);
         },
         [=](int d) {
           cycle(gSettings.theme, 3, d);
           applyTheme();
         }},
        {"", "Accent color", [] { return std::string(accentName(gSettings.accent)); },
         [=](int d) {
           cycle(gSettings.accent, 8, d);
           applyTheme();
         }},
        {"Storage"},
        {"", "Manga storage folder", [] { return storageRoot(); },
         [](int) { gApp.push(makeFileBrowser(fsutil::parent(storageRoot()))); },
         "Pick a folder in the SD card browser and choose \"Use as manga storage folder\". Series go in its local/ folder."},
        {"", "Reset storage folder to default", [] { return platform::defaultStorageDir(); },
         [](int) {
           gSettings.storageDir.clear();
           gLibrary.startScan();
         }},
        {"", "Clear cover cache", [] { return std::string(""); },
         [](int) {
           fsutil::removeTree(fsutil::join(platform::dataDir(), "covers"));
           gImages.dropAll();
           gApp.toast("Cover cache cleared");
         }},
        {"", "Image memory budget", [] { return std::to_string(gSettings.textureBudgetMB) + " MB"; },
         [](int d) {
           gSettings.textureBudgetMB = std::max(64, std::min(2048, gSettings.textureBudgetMB + d * 64));
           gImages.setBudget((size_t)gSettings.textureBudgetMB * 1024 * 1024);
         },
         "Lower it if the app runs out of memory on very large pages."},
        {"Network"},
        {"", "Start FTP server at launch", [] { return onOff(gSettings.autoStartFtp); },
         [](int) { gSettings.autoStartFtp = !gSettings.autoStartFtp; }},
        {"Debug"},
        {"", "Verbose (trace) logging", [] { return onOff(logGetLevel() == LOG_TRACE); },
         [](int) {
           std::string flag = fsutil::join(platform::dataDir(), "debug.txt");
           if (logGetLevel() == LOG_TRACE) {
             remove(flag.c_str());
             logSetLevel(LOG_DEBUG);
           } else {
             fsutil::writeFileAtomic(flag, "trace logging on\n");
             logSetLevel(LOG_TRACE);
           }
         },
         "Writes much more to logs/tachiyomi.log. Stays on across restarts (debug.txt)."},
    };
    list_.itemH = 58;
    list_.count = (int)rows_.size();
    list_.selected = 1;
  }

  std::string title() const override { return "Settings"; }

  void update(float) override {
    if (gInput.pressed(BTN_B)) {
      saveSettings();
      gApp.pop();
      return;
    }
    Rect a = gApp.contentRect();
    int old = list_.selected;
    int act = list_.update(a);
    // Skip headers
    if (!rows_[list_.selected].section.empty()) {
      int dir = list_.selected >= old ? 1 : -1;
      int s = list_.selected;
      while (s >= 0 && s < (int)rows_.size() && !rows_[s].section.empty()) s += dir;
      if (s < 0 || s >= (int)rows_.size()) s = old;
      list_.selected = s;
      list_.ensureVisible(a);
    }
    SettingRow& r = rows_[list_.selected];
    if (r.change) {
      int d = 0;
      if (act >= 0 && act == list_.selected) d = 1;
      if (gInput.repeat(BTN_RIGHT)) d = 1;
      if (gInput.repeat(BTN_LEFT)) d = -1;
      if (d) {
        r.change(d);
        saveSettings();
      }
    }
  }

  void onResume() override { saveSettings(); }

  void draw() override {
    const Theme& t = gfx.theme;
    Rect a = gApp.contentRect();
    float helpW = 360;
    Rect la(a.x, a.y, a.w - helpW, a.h);
    gfx.setClip(&la);
    for (int i = 0; i < list_.count; i++) {
      if (!list_.visible(la, i)) continue;
      Rect r = list_.row(la, i);
      const SettingRow& row = rows_[i];
      if (!row.section.empty()) {
        gfx.drawText(row.section, r.x + 40, r.bottom() - 30, 18, t.accent, ALIGN_LEFT, true);
        continue;
      }
      Rect rr = r.inset(3);
      rr.x += 20;
      rr.w -= 30;
      if (i == list_.selected) gfx.fillRoundRect(rr, 10, t.surface2);
      gfx.drawTextFit(row.label, rr.x + 20, rr.y + rr.h / 2 - gfx.lineHeight(19) / 2, 19, rr.w * 0.55f, t.text);
      std::string v = row.value ? row.value() : "";
      float vx = rr.right() - 20;
      if (i == list_.selected && row.change) {
        gfx.icon(Gfx::ICON_ARROW_RIGHT, vx - 6, rr.y + rr.h / 2, 16, t.textDim);
        vx -= 24;
      }
      gfx.drawTextFit(v, vx, rr.y + rr.h / 2 - gfx.lineHeight(18) / 2, 18, rr.w * 0.4f, t.accent, ALIGN_RIGHT);
    }
    gfx.setClip(nullptr);
    list_.drawScrollbar(la);
    // Help panel
    Rect hp(a.right() - helpW + 10, a.y + 20, helpW - 40, a.h - 40);
    gfx.fillRoundRect(hp, 14, t.surface);
    const SettingRow& sel = rows_[list_.selected];
    gfx.drawParagraph(sel.label, hp.x + 20, hp.y + 20, 20, hp.w - 40, t.text, 3, true);
    std::string help = sel.help.empty() ? "Change with A or left/right." : sel.help;
    gfx.drawParagraph(help, hp.x + 20, hp.y + 90, 17, hp.w - 40, t.textDim);
    gfx.drawParagraph("Saved to " + fsutil::join(platform::dataDir(), "settings.json"), hp.x + 20, hp.bottom() - 84, 14,
                      hp.w - 40, t.textFaint, 3);
  }

  void hints(std::vector<Hint>& h) override {
    h.push_back({"B", "Back"});
    h.push_back({"<>", "Change"});
    h.push_back({"A", "Change"});
  }

 private:
  std::vector<SettingRow> rows_;
  ListView list_;
};

// ----------------------------------------------------------- file transfer --

class TransferScreen : public Screen {
 public:
  std::string title() const override { return "File transfer"; }

  void update(float) override {
    if (gInput.pressed(BTN_B)) {
      gApp.pop();
      return;
    }
    if (gInput.repeat(BTN_LEFT) || gInput.repeat(BTN_UP)) sel_ = 0;
    if (gInput.repeat(BTN_RIGHT) || gInput.repeat(BTN_DOWN)) sel_ = 1;
    Pointer& p = gInput.pointer;
    bool act = gInput.pressed(BTN_A);
    if (p.tapped) {
      if (ftpBtn_.contains(p.x, p.y)) {
        sel_ = 0;
        act = true;
      } else if (mtpBtn_.contains(p.x, p.y)) {
        sel_ = 1;
        act = true;
      }
    }
    if (!act) return;
    if (sel_ == 0) {
      if (!platform::ftpSupported()) {
        gApp.toast(platform::ftpError());
        return;
      }
      auto st = platform::ftpState();
      if (st == platform::ServiceState::Running || st == platform::ServiceState::Starting) platform::ftpStop();
      else platform::ftpStart();
    } else {
      if (!platform::mtpSupported()) {
        gApp.toast(platform::mtpStatus().error);
        return;
      }
      auto st = platform::mtpStatus().state;
      if (st == platform::ServiceState::Running || st == platform::ServiceState::Starting) {
        platform::mtpStop();
        // New files may have arrived.
        gLibrary.startScan();
      } else {
        platform::mtpStart();
      }
    }
  }

  void onSuspend() override {}

  void card(const Rect& r, bool selected, Gfx::Icon icon, const std::string& name, platform::ServiceState st,
            const std::string& detail, const std::string& err, Rect& btn) {
    const Theme& t = gfx.theme;
    gfx.fillRoundRect(r, 18, t.surface);
    if (selected) gfx.strokeRoundRect(r, 18, 3, t.accent);
    gfx.fillRoundRect(Rect(r.x + 24, r.y + 24, 64, 64), 16, t.surfaceHi);
    gfx.icon(icon, r.x + 56, r.y + 56, 34, t.accent);
    gfx.drawText(name, r.x + 108, r.y + 28, 26, t.text, ALIGN_LEFT, true);
    std::string stTxt = st == platform::ServiceState::Running    ? "Running"
                        : st == platform::ServiceState::Starting ? "Starting..."
                        : st == platform::ServiceState::Error    ? "Error"
                                                                 : "Off";
    Color stC = st == platform::ServiceState::Running ? t.ok : st == platform::ServiceState::Error ? t.danger : t.textDim;
    gfx.fillCircle(r.x + 116, r.y + 74, 6, stC);
    gfx.drawText(stTxt, r.x + 130, r.y + 62, 18, stC, ALIGN_LEFT, true);
    float y = r.y + 116;
    y += gfx.drawParagraph(detail, r.x + 28, y, 18, r.w - 56, t.textDim) + 12;
    if (!err.empty() && st != platform::ServiceState::Running) gfx.drawParagraph(err, r.x + 28, y, 17, r.w - 56, t.danger, 3);
    bool on = st == platform::ServiceState::Running || st == platform::ServiceState::Starting;
    btn = Rect(r.x + 28, r.bottom() - 76, r.w - 56, 52);
    gfx.fillRoundRect(btn, 26, on ? t.surfaceHi : t.accent);
    gfx.drawText(on ? "Stop" : "Start", btn.x + btn.w / 2, btn.y + 26 - gfx.lineHeight(20) / 2, 20,
                 on ? t.text : t.accentText, ALIGN_CENTER, true);
  }

  void draw() override {
    Rect a = gApp.contentRect();
    float w = (a.w - 48 * 2 - 32) / 2;
    Rect l(a.x + 48, a.y + 24, w, a.h - 48), r(l.right() + 32, a.y + 24, w, a.h - 48);

    auto fst = platform::ftpState();
    std::string ftpDetail;
    if (fst == platform::ServiceState::Running) {
      ftpDetail = "Connect with an FTP client (FileZilla, WinSCP, Finder's Connect to Server...):\n\n" +
                  platform::ftpAddress() +
                  "\n\nNo user name or password. The whole SD card is shared; put manga in " + localDir() + ".";
    } else {
      std::string ip = platform::ipAddress();
      ftpDetail = "Wi-Fi file transfer on port 1337. " +
                  (ip.empty() ? std::string("Not connected to a network right now.") : "This console: " + ip) +
                  "\n\nThe server keeps running in the background while you read; it restarts by itself if Wi-Fi drops "
                  "or the console sleeps.";
    }
    card(l, sel_ == 0, Gfx::ICON_WIFI, "FTP (Wi-Fi)", fst, ftpDetail, platform::ftpError(), ftpBtn_);

    auto ms = platform::mtpStatus();
    std::string mtpDetail;
    if (ms.state == platform::ServiceState::Running || ms.state == platform::ServiceState::Starting) {
      mtpDetail = ms.stateText;
      if (ms.usbSpeedMbps) mtpDetail += "  (USB " + std::to_string(ms.usbSpeedMbps) + ")";
      if (ms.total > 0 && !ms.currentFile.empty()) {
        mtpDetail += "\n" + std::string(ms.toPc ? "Sending " : "Receiving ") + ms.currentFile;
        if (ms.total != UINT64_MAX) mtpDetail += "  " + formatBytes(ms.done) + " / " + formatBytes(ms.total);
      }
      mtpDetail += "\nTo console: " + std::to_string(ms.filesToSwitch) + " files (" + formatBytes(ms.bytesToSwitch) +
                   ")\nTo computer: " + std::to_string(ms.filesToPc) + " files (" + formatBytes(ms.bytesToPc) + ")";
      for (size_t i = ms.recent.size() > 4 ? ms.recent.size() - 4 : 0; i < ms.recent.size(); i++) mtpDetail += "\n" + ms.recent[i];
    } else {
      mtpDetail =
          "USB cable file transfer. The SD card shows up as \"Nintendo Switch 2\" on Windows, macOS (OpenMTP / "
          "Android File Transfer) and Linux, without drivers.\n\nStopping MTP rescans the local folder.";
    }
    card(r, sel_ == 1, Gfx::ICON_USB, "MTP (USB)", ms.state, mtpDetail, ms.error, mtpBtn_);
  }

  void hints(std::vector<Hint>& h) override {
    h.push_back({"B", "Back"});
    h.push_back({"A", "Start / stop"});
  }

 private:
  int sel_ = 0;
  Rect ftpBtn_, mtpBtn_;
};

// --------------------------------------------------------------- log viewer --

class LogScreen : public Screen {
 public:
  std::string title() const override { return "Logs"; }

  void refresh() {
    lines_ = logRecent(600);
    serial_ = logSerial();
    list_.count = (int)lines_.size();
  }

  LogScreen() {
    list_.itemH = 26;
    refresh();
    list_.selected = std::max(0, list_.count - 1);
    follow_ = true;
  }

  void update(float) override {
    if (gInput.pressed(BTN_B)) {
      gApp.pop();
      return;
    }
    if (logSerial() != serial_) {
      refresh();
      if (follow_) list_.selected = list_.count - 1;
    }
    Rect a = area();
    int old = list_.selected;
    list_.update(a);
    if (list_.selected != old) follow_ = list_.selected == list_.count - 1;
    if (follow_) list_.ensureVisible(a);
    if (gInput.pressed(BTN_Y)) {
      LOGI("--- marker (pressed Y in the log viewer) ---");
      gApp.toast("Marker written to the log");
    }
  }

  Rect area() const {
    Rect c = gApp.contentRect();
    return Rect(c.x + 16, c.y + 44, c.w - 32, c.h - 50);
  }

  void draw() override {
    const Theme& t = gfx.theme;
    Rect c = gApp.contentRect();
    gfx.drawTextFit("File: " + logPath() + "   (previous session: tachiyomi.log.prev, crashes: crash-*.txt)", 32, c.y + 10,
                    16, c.w - 64, t.textDim);
    Rect a = area();
    gfx.fillRoundRect(a, 10, t.surface);
    gfx.setClip(&a);
    for (int i = 0; i < list_.count; i++) {
      if (!list_.visible(a, i)) continue;
      Rect r = list_.row(a, i);
      const std::string& l = lines_[i];
      Color col = t.textDim;
      if (l.find("[E]") != std::string::npos) col = t.danger;
      else if (l.find("[W]") != std::string::npos) col = Color(240, 180, 70);
      else if (l.find("[I]") != std::string::npos) col = t.text;
      if (i == list_.selected) gfx.fillRect(r, t.surfaceHi);
      gfx.drawTextFit(l, r.x + 12, r.y + 2, 15, r.w - 24, col);
    }
    gfx.setClip(nullptr);
    list_.drawScrollbar(a);
  }

  void hints(std::vector<Hint>& h) override {
    h.push_back({"B", "Back"});
    h.push_back({"Y", "Add marker"});
    h.push_back({"ZL/ZR", "Page"});
  }

 private:
  std::vector<std::string> lines_;
  unsigned long serial_ = 0;
  ListView list_;
  bool follow_ = true;
};

}  // namespace

std::unique_ptr<Screen> makeSettingsScreen() { return std::make_unique<SettingsScreen>(); }
std::unique_ptr<Screen> makeTransferScreen() { return std::make_unique<TransferScreen>(); }
std::unique_ptr<Screen> makeLogScreen() { return std::make_unique<LogScreen>(); }
