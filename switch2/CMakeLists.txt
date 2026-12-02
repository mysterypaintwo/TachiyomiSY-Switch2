# SPDX-License-Identifier: Apache-2.0
#
# TachiyomiSY for Nintendo Switch 2.
#
# Console build (NRO), with devkitPro + the ounce devkit (libounce, OunceVK):
#   ./scripts/build-switch2.sh
# Desktop development build (macOS/Linux, needs SDL2, SDL2_image, SDL2_ttf,
# libarchive, jansson):
#   ./scripts/build-host.sh
cmake_minimum_required(VERSION 3.16)
project(TachiyomiSY-Switch2 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(TSY_SOURCES
  src/main.cpp
  src/core/log.cpp
  src/core/fsutil.cpp
  src/core/settings.cpp
  src/core/library.cpp
  src/core/chapter_recognition.cpp
  src/core/page_source.cpp
  src/ui/gfx.cpp
  src/ui/input.cpp
  src/ui/images.cpp
  src/ui/app.cpp
  src/ui/screen_main.cpp
  src/ui/screen_manga.cpp
  src/ui/screen_reader.cpp
  src/ui/screen_files.cpp
  src/ui/screen_more.cpp
)

if (NINTENDO_SWITCH2)
  # ---------------------------------------------------------------- console
  add_compile_definitions(_GNU_SOURCE _POSIX_C_SOURCE=200809L TSY_EXTERNAL_SOCKETS LIBARCHIVE_STATIC)
  list(APPEND TSY_SOURCES
    src/platform/switch2/platform_switch2.cpp
    src/platform/switch2/netlog_switch2.cpp
    src/platform/switch2/transfer_switch2.cpp
    src/platform/switch2/ftpd/ftp.c
    src/platform/switch2/mtp/mtp.c
    src/platform/switch2/mtp/dataset.c
    src/platform/switch2/mtp/objdb.c
    src/platform/switch2/mtp/status.c
    src/platform/switch2/mtp/usb_transport.c
  )
  add_executable(tachiyomisy ${TSY_SOURCES})
  target_compile_definitions(tachiyomisy PRIVATE TSY_VERSION="${PROJECT_VERSION}")
  # Frame pointers make the crash handler's backtrace work.
  target_compile_options(tachiyomisy PRIVATE -g -fno-omit-frame-pointer -Wall -Wno-unused-function)
  # devkitPro's Switch 1 portlibs (SDL2, SDL2_image/ttf, libarchive, ...) only
  # use the C library and libnx's API, which libounce provides. Do not use
  # their pkg-config files: they add libnx's include dir and Switch 1 CPU
  # flags (see the Furnace port's notes).
  target_include_directories(tachiyomisy SYSTEM PRIVATE
    "$ENV{DEVKITPRO}/libounce/include"
    "$ENV{DEVKITPRO}/portlibs/switch2/include"
    "$ENV{DEVKITPRO}/portlibs/switch/include")
  target_link_libraries(tachiyomisy PRIVATE
    -Wl,--start-group
    SDL2_ttf SDL2_image SDL2 harfbuzz freetype
    png16 jpeg webp
    archive jansson
    bz2 lzma lz4 zstd expat z
    EGL glapi drm_nouveau
    stdc++ pthread nx m
    -Wl,--end-group)

  set(TSY_ROMFS "${CMAKE_BINARY_DIR}/romfs")
  file(MAKE_DIRECTORY "${TSY_ROMFS}")
  file(WRITE "${TSY_ROMFS}/version.txt" "${PROJECT_VERSION}\n")

  set(TSY_ICON "${CMAKE_SOURCE_DIR}/res/icon.jpg")
  if (NOT EXISTS "${TSY_ICON}")
    set(TSY_ICON "${NX_DEFAULT_ICON}")
  endif()
  nx_generate_nacp(
    OUTPUT "${CMAKE_BINARY_DIR}/tachiyomisy.nacp"
    NAME "TachiyomiSY"
    AUTHOR "TachiyomiSY contributors (Switch 2 port by mysterypaint)"
    VERSION "${PROJECT_VERSION}")
  nx_create_nro(tachiyomisy
    ICON "${TSY_ICON}"
    NACP "${CMAKE_BINARY_DIR}/tachiyomisy.nacp"
    ROMFS "${TSY_ROMFS}")
else()
  # ---------------------------------------------------------------- desktop
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET sdl2 SDL2_image SDL2_ttf libarchive jansson)
  list(APPEND TSY_SOURCES src/platform/host/platform_host.cpp src/platform/host/script.cpp)
  add_executable(tachiyomisy ${TSY_SOURCES})
  target_compile_definitions(tachiyomisy PRIVATE TSY_VERSION="${PROJECT_VERSION}-desktop")
  target_compile_options(tachiyomisy PRIVATE -Wall -Wno-unused-function)
  target_link_libraries(tachiyomisy PRIVATE PkgConfig::DEPS)
  # The code includes <SDL2/SDL.h>; pkg-config gives .../include/SDL2.
  foreach(dir ${DEPS_INCLUDE_DIRS})
    get_filename_component(parent "${dir}" DIRECTORY)
    target_include_directories(tachiyomisy PRIVATE "${parent}")
  endforeach()

  # Unit tests for the platform-independent core.
  add_executable(core_tests tests/core_tests.cpp src/core/fsutil.cpp src/core/chapter_recognition.cpp)
  enable_testing()
  add_test(NAME core_tests COMMAND core_tests)
endif()
