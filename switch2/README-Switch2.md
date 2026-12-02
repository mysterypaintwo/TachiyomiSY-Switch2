# TachiyomiSY for Nintendo Switch 2

A native homebrew port of TachiyomiSY's library and reader for Nintendo Switch 2
(`.nro`, built with devkitPro + the [ounce devkit](../../ounce-devkit): libounce
and OunceVK).

TachiyomiSY itself is an Android app written in Kotlin, and the console cannot
run Android code. This folder is a C++ rewrite of the parts that make sense on
the console. It reads the same folder layout as Tachiyomi's **local source** on
Android, so you can copy a `Tachiyomi/` folder straight onto the SD card.

## What works

- **Library**: cover grid with unread badges, categories, sorting (title, last
  read, date added, unread), search, "continue reading" from the grid.
- **History**: recently read series with the chapter, page and progress bar.
- **Local source**: one folder per series in `local/`. A chapter is a folder of
  images or an archive: `.cbz .zip .cbr .rar .cb7 .7z .cbt .tar .epub`. Supports
  `cover.jpg`, `details.json` and `ComicInfo.xml`, like Android. Chapter numbers
  are worked out from names with a port of TachiyomiSY's `ChapterRecognition`.
- **SD card browser**: browse all of `sdmc:/`, open any folder of images or
  archive directly in the reader, create, rename and delete folders, and pick
  the folder the app uses for manga storage.
- **Reader**:
  - right-to-left, left-to-right, vertical and webtoon modes, set globally or
    per series;
  - fit screen / width / height, original size, smart fit;
  - two-page spreads (auto in landscape; wide pages always alone; optional
    first page alone);
  - zoom (Y, or pinch) and pan (right stick, or drag);
  - rotation (90 or 270 degrees) to hold the console vertically;
  - tap zones, swipes, chapter transition pages, page slider, quick settings;
  - progress is saved per page; finishing a chapter marks it read.
- **File transfer**: in-app **FTP** server (port 1337) and **MTP** over USB, on
  worker threads so you can keep reading. Taken from the Furnace Switch 2 port
  (mtheall's ftpd, public domain; OunceMTP, ISC).
- **HOME / sleep**: handled like OpenHCL-Switch2 (see below).
- **Debug logging** to the SD card, crash reports, and a live network log.
- **Fonts**: the console's system fonts, so Japanese, Chinese and Korean titles
  display.

## Not done yet

- **Online sources / extensions.** Tachiyomi extensions are Android APKs, so
  they cannot run here. Possible routes, in order of effort: a Suwayomi-Server
  or Komga client (the extensions run on a PC, the console reads from it), or
  native sources such as MangaDex's public API. The Furnace port's HTTPS
  client (Mbed TLS with bundled CA roots) is the reference for networking:
  the system SSL backend cannot verify public certificates.
- Library updates, downloads, backups (Android `.tachibk` import), trackers.
- EPUB pages are ordered by file name, not by the book's spine.
- Encrypted archives are refused.
- The reader overlay stays unrotated when rotation is on.

## Build

Console (needs devkitPro and the ounce devkit, `sh ../../ounce-devkit/install.sh`):

```sh
./scripts/build-switch2.sh
```

The output is `build-s2/tachiyomisy.nro`. Keep `build-s2/tachiyomisy.elf` with
each NRO you test: crash reports are symbolized against it. Do not source
`$DEVKITPRO/switch2vars.sh` first: it exports `-fPIC`, which libounce's linker
script cannot link.

Desktop development build (macOS or Linux; needs SDL2, SDL2_image, SDL2_ttf,
libarchive and jansson, e.g. `brew install sdl2 sdl2_image sdl2_ttf libarchive
jansson`):

```sh
./scripts/build-host.sh
./build-host/core_tests          # chapter-number and filesystem tests
TSY_SDMC=/path/to/fake-sd ./build-host/tachiyomisy
```

The desktop build treats `TSY_SDMC` (default `./sdmc`) as the SD card. Keys:
arrows, Enter/Z = A, Esc/X = B, C = X, V = Y, Q/W = L/R, PageUp/PageDown =
ZL/ZR, Tab = +, N = -. For automated runs, `TSY_SCRIPT` takes steps such as
`"w:30 k:A t:640,230 s:shot.bmp q"` (wait, press, tap, screenshot, quit), and
`SDL_VIDEODRIVER=dummy SDL_RENDER_DRIVER=software` runs it without a window.

## Install

Copy `tachiyomisy.nro` to `sdmc:/switch/TachiyomiSY/` and start it from the
homebrew menu. On first run it creates:

```
sdmc:/Tachiyomi/                 manga storage (same layout as Android)
    local/                       one folder per series
        Series Name/
            cover.jpg            optional
            details.json         optional (or ComicInfo.xml)
            Chapter 1/           a folder of images...
            Chapter 2.cbz        ...or an archive
    downloads/  autobackup/      reserved
sdmc:/switch/TachiyomiSY/        app data
    settings.json  library.json  covers/  logs/
```

The storage folder can be changed in Settings or from the SD card browser.

## Controls

| Where | Input |
|-------|-------|
| Everywhere | D-pad / left stick move, **A** select, **B** back, touch works everywhere |
| Main screen | **L / R** switch tabs |
| Library | **Y** continue reading, **X** options, **-** sort & filter, **+** next category |
| Series | **A** read chapter, **Y** continue, **X** chapter options, **-** series options, **+** add/remove from library |
| SD card | **A** open, **B** up a folder, **Y** new folder, **X** rename/delete/..., **+** close |
| Reader | **A / R** or the reading direction next page, **L** previous page, **ZL / ZR** previous / next chapter, **Y** zoom, right stick pan or scroll, **+** or **X** menu, **B** exit |
| Reader (touch) | tap left/right third to turn pages, middle for the menu, swipe, pinch to zoom |

## HOME menu and sleep

The approach is OpenHCL-Switch2's, which is known to work on hardware:

- `appletSetFocusHandlingMode(NoSuspend)` keeps the app's threads alive while the
  HOME menu is open, so **Close Software** reaches the app's normal exit path
  (progress and library saved) instead of killing it mid-write.
- An applet hook marks the app as in the background. The main loop then stops
  drawing and decoding, saves progress and the library, and keeps pumping
  events with a short sleep so a resume or a close is still seen.
- The app never calls `appletMainLoop()` itself: SDL's Switch backend already
  does inside `SDL_PollEvent`, and calling it twice crashes on exit.
- On exit, SDL is shut down before the applet hook and services are released.
- While reading, auto-dim and auto-sleep are off (`appletSetMediaPlaybackState`;
  Settings > Keep the screen on).
- The FTP server restarts by itself when Wi-Fi comes back after sleep.

Create an empty `sdmc:/switch/TachiyomiSY/nohook.txt` to fall back to the
system's standard suspend if a firmware ever disagrees with this.

## Logs and crash reports

Everything is in `sdmc:/switch/TachiyomiSY/logs/`:

| File | What |
|------|------|
| `tachiyomi.log` | this session's log, flushed after every line (rotated at 4 MB) |
| `tachiyomi.log.prev` | the previous session's log: look here after a crash |
| `crash-<time>.txt`, `last-crash.txt` | registers and backtrace from the crash handler |
| `unclean-exit.txt` | present when the previous session never reached its clean exit |
| `stage.txt` | the last lifecycle stage reached (startup, background, shutdown...) |

- **More > Logs** shows the log in the app; **Y** there writes a marker line.
- For more detail, turn on Settings > Debug > Verbose logging, or create an empty
  `sdmc:/switch/TachiyomiSY/debug.txt`.
- **Crashes**: the handler writes `text+0x...` offsets. Turn them into
  `file:line` with the matching ELF:

  ```sh
  python3 scripts/symbolize-crash.py build-s2/tachiyomisy.elf last-crash.txt
  ```

- **Live log**: every line is also broadcast over UDP port 6969. On a computer
  on the same network run `python3 scripts/log-listen.py`. If broadcasts do
  not arrive, put the computer's IP in `sdmc:/switch/TachiyomiSY/loghost.txt`
  (one `ip` or `ip:port` per line). `nonet.txt` turns the network log off.
- A one-line heartbeat with memory use is logged every minute.

## Layout of the code

```
src/main.cpp            main loop, background/resume, shutdown order
src/core/               no SDL: log, filesystem, settings, library (JSON),
                        chapter recognition, page sources (folders, libarchive)
src/ui/                 SDL2 drawing (gfx), input, async image cache, screens
src/platform/platform.h platform interface
src/platform/switch2/   libounce: applet lifecycle, crash handler, fonts,
                        keyboard, network log, FTP (ftpd/) and MTP (mtp/)
src/platform/host/      desktop stand-ins and the TSY_SCRIPT test driver
```

## Licence

Apache 2.0, like TachiyomiSY. `src/platform/switch2/ftpd` is public domain
(Unlicense) and `src/platform/switch2/mtp` is ISC; both come from the Furnace
Switch 2 port, and both licence files are kept next to them. Furnace's own
GPL code is not used: the platform glue here was written for this port.
