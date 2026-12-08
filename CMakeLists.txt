############################################################################
#    Copyright (C) 2014 by Ahmed Charles - acharles@outlook.com            #
#    Copyright (C) 2015-2018, 2020, 2022, 2024-2026 by Stephen Lyons       #
#                                                - slysven@virginmedia.com #
#                                                                          #
#    This program is free software; you can redistribute it and/or modify  #
#    it under the terms of the GNU General Public License as published by  #
#    the Free Software Foundation; either version 2 of the License, or     #
#    (at your option) any later version.                                   #
#                                                                          #
#    This program is distributed in the hope that it will be useful,       #
#    but WITHOUT ANY WARRANTY; without even the implied warranty of        #
#    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         #
#    GNU General Public License for more details.                          #
#                                                                          #
#    You should have received a copy of the GNU General Public License     #
#    along with this program; if not, write to the                         #
#    Free Software Foundation, Inc.,                                       #
#    59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             #
############################################################################

############################################################################
#                                                                          #
#    NOTICE: FreeBSD, OpenBSD and GNU/Hurd are not officially supported    #
#    platforms as such; the work on getting them working has been done by  #
#    myself, and other developers, unless they have explicitly said so,    #
#    are not able to address issues relating specifically to these         #
#    Operating Systems. Nevertheless users of these operating systems are  #
#    equally welcome to contribute to the development of Mudlet - bugfixes #
#    and enhancements are welcome from all!                                #
#        Stephen Lyons, February 2018, updated March 2021 & October 2022   #
#                                                                          #
############################################################################

# Should be called before PROJECT.
cmake_minimum_required(VERSION 3.25.1)

if(APPLE)
  # minimum supported version by Qt6
  set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "")
endif()

project(mudlet)

# All the other files that we want to see in the editor but which CMake doesn't
# do anything with.
# Gather non-compiled files for IDE visibility using glob patterns
# Note: New files are picked up automatically on CMake reconfigure
file(GLOB ROOT_FILES_LIST CONFIGURE_DEPENDS
  .clang-tidy
  .crowdin.yml
  .gitignore
  .gitmodules
  .imgbotconfig
  .DirIcon
  *.md
  COMMITMENT
  COMPILE
  COPYING
  CPPLINT.cfg
  dangerfile.js
  asan-suppressions.txt
  mudlet.desktop
  mudlet.png
  mudlet.svg
  icon_*.png
)

file(GLOB_RECURSE OTHER_FILES_LIST CONFIGURE_DEPENDS
  .agents/**
  .clang-format
  .claude/**
  .devcontainer/**
  .github/**
  .signpath/**
  .vscode/**
  3rdparty/discord/rpc/lib/*
  CI/**
  docker/**
  docs/**
  src/.gitignore
  src/mudlet-lua/**
  templates/**
)

# It is not clear that the "COMMENT" actually shows up anywhere - so include
# a status message:
message(STATUS "Refreshing OTHER_FILES list...")
add_custom_target(OTHER_FILES
  COMMENT "Refreshing OTHER_FILES list for passive file display in IDE"
  SOURCES
    ${ROOT_FILES_LIST}
    ${OTHER_FILES_LIST}
)

if(CMAKE_CONFIGURATION_TYPES)
  add_custom_target(
    check COMMAND ${CMAKE_CTEST_COMMAND} --force-new-ctest-process
                  --output-on-failure --build-config "$<CONFIGURATION>")
else()
  add_custom_target(check COMMAND ${CMAKE_CTEST_COMMAND}
                                  --force-new-ctest-process --output-on-failure)
endif()

enable_testing()

if(WIN32)
  set(APP_TARGET mudlet.exe)
elseif(APPLE)
  set(APP_TARGET Mudlet)
  enable_language(OBJCXX)
  # CMake's ENABLE_EXPORTS passes no flag to ld64, which exports an executable's globals anyway - but LTO
  # then drops Lua API functions that only runtime-loaded Lua C modules call
  set(CMAKE_EXE_EXPORTS_CXX_FLAG "-Wl,-export_dynamic")
else()
  set(APP_TARGET mudlet)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(WITH_SENTRY "Enable crash reporting via Sentry" OFF)
option(SENTRY_SEND_DEBUG "Send debug files to Sentry after build" OFF)

find_package(Git REQUIRED)
# Get Git SHA1 hash
execute_process(
    COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_SHA1
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# If a CI/CB build system provides an alternative Git SHA1 to identify the build
# use that instead - reporting which is being used:
if(DEFINED ENV{BUILD_COMMIT} AND NOT $ENV{BUILD_COMMIT} STREQUAL "")
    string(TOLOWER $ENV{BUILD_COMMIT} GIT_SHA1)
    message(STATUS "Git SHA1 set from environemnt: ${GIT_SHA1}")
else()
    message(STATUS "Git SHA1 used: ${GIT_SHA1}")
endif()

# Set APP_VERSION
set(APP_VERSION 5.1.0)

# Set APP_BUILD based on environment variable MUDLET_VERSION_BUILD. An explicitly
# empty value must be distinguished from an unset one so release builds (CI exports
# MUDLET_VERSION_BUILD="") get a clean version with no "-dev-<sha>" suffix:
#   unset (local dev build)         -> "-dev-<sha>"
#   defined but empty (release)     -> "" (no suffix)
#   defined with a value (ptb/test) -> "<value>-<sha>"
if(DEFINED ENV{MUDLET_VERSION_BUILD})
    if("$ENV{MUDLET_VERSION_BUILD}" STREQUAL "")
        set(BUILD_VALUE "")
    else()
        set(BUILD_VALUE "$ENV{MUDLET_VERSION_BUILD}-${GIT_SHA1}")
    endif()
else()
    set(BUILD_VALUE "-dev-${GIT_SHA1}")
endif()

# Write to app-build.txt and set APP_BUILD
file(WRITE ${CMAKE_SOURCE_DIR}/src/app-build.txt "${BUILD_VALUE}")
message(STATUS "Value written to app-build.txt file: ${BUILD_VALUE}")
set(APP_BUILD ${BUILD_VALUE} CACHE STRING "Auto-set during CMake run. Do not alter manually." FORCE)

set(LIB_MUDLET_TARGET "mudlet_core")
set(LIB_MUDLET_APP_TARGET "mudlet_app")

set(CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake ${CMAKE_MODULE_PATH})

# Static analysis support - always included, but only active when configured with
# -DENABLE_STATIC_ANALYSIS=ON (see cmake/StaticAnalysis.cmake for details)
include(StaticAnalysis)

# Profile-guided optimisation - inactive unless configured with -DMUDLET_PGO=GENERATE
# or USE (see cmake/ProfileGuidedOptimization.cmake for the steps)
include(ProfileGuidedOptimization)

include(IncludeOptionalModule)

include_optional_module(ENVIRONMENT_VARIABLE WITH_UPDATER
                        OPTION_VARIABLE USE_UPDATER
                        READABLE_NAME "updater"
                        SUPPORTED_SYSTEMS "Linux"
                                          "Windows"
                                          "Darwin")

# DEFAULT for the options below that pass it: Android cannot build what each brings, or has no use for it
if(ANDROID)
  set(DESKTOP_ONLY_DEFAULT OFF)
else()
  set(DESKTOP_ONLY_DEFAULT ON)
endif()

include_optional_module(ENVIRONMENT_VARIABLE WITH_FONTS
                        OPTION_VARIABLE USE_FONTS
                        READABLE_NAME "fonts")
include_optional_module(ENVIRONMENT_VARIABLE WITH_3DMAPPER
                        OPTION_VARIABLE USE_3DMAPPER
                        READABLE_NAME "3D mapper"
                        DEFAULT ${DESKTOP_ONLY_DEFAULT})
include_optional_module(ENVIRONMENT_VARIABLE WITH_MCPSERVER
                        OPTION_VARIABLE USE_MCPSERVER
                        READABLE_NAME "MCP server"
                        DEFAULT ${DESKTOP_ONLY_DEFAULT})
include_optional_module(ENVIRONMENT_VARIABLE WITH_SHADER_HOT_RELOAD
                        OPTION_VARIABLE USE_SHADER_HOT_RELOAD
                        READABLE_NAME "shader hot-reloading"
                        DEFAULT OFF)
include_optional_module(ENVIRONMENT_VARIABLE WITH_MEMORY_TRACKING
                        OPTION_VARIABLE USE_MEMORY_TRACKING
                        READABLE_NAME "memory tracking"
                        DEFAULT OFF)
# Off by default on a Linux without Debian's multiarch layout, whose Lua modules
# live where 3rdparty/lua51 does not look
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_LIBRARY_ARCHITECTURE)
  set(BUNDLED_LUA_DEFAULT OFF)
else()
  set(BUNDLED_LUA_DEFAULT ON)
endif()
include_optional_module(ENVIRONMENT_VARIABLE WITH_BUNDLED_LUA
                        OPTION_VARIABLE USE_BUNDLED_LUA
                        READABLE_NAME "bundled Lua 5.1"
                        DEFAULT ${BUNDLED_LUA_DEFAULT})
# On by default where no Mudlet is installed beside the app for its Lua files to be read from
if(ANDROID OR EMSCRIPTEN)
  set(BUILTIN_MUDLET_LUA_DEFAULT ON)
else()
  set(BUILTIN_MUDLET_LUA_DEFAULT OFF)
endif()
include_optional_module(ENVIRONMENT_VARIABLE WITH_BUILTIN_MUDLET_LUA
                        OPTION_VARIABLE USE_BUILTIN_MUDLET_LUA
                        READABLE_NAME "built-in Mudlet Lua files"
                        DEFAULT ${BUILTIN_MUDLET_LUA_DEFAULT})
# On by default where a program may load no Lua C module from a file; see cmake/BundledLuaModules.cmake
if(ANDROID OR EMSCRIPTEN)
  set(BUNDLED_LUA_MODULES_DEFAULT ON)
else()
  set(BUNDLED_LUA_MODULES_DEFAULT OFF)
endif()
include_optional_module(ENVIRONMENT_VARIABLE WITH_BUNDLED_LUA_MODULES
                        OPTION_VARIABLE USE_BUNDLED_LUA_MODULES
                        READABLE_NAME "bundled Lua C modules"
                        DEFAULT ${BUNDLED_LUA_MODULES_DEFAULT})
# On by default: it links mudlet_core alone, so building it is what proves the core still runs without
# Qt Widgets, and the teardown tests run it
include_optional_module(ENVIRONMENT_VARIABLE WITH_HEADLESS
                        OPTION_VARIABLE USE_HEADLESS
                        READABLE_NAME "headless runner")
# Off, only mudlet_core and what links it alone are built, so Qt Widgets need not be installed
include_optional_module(ENVIRONMENT_VARIABLE WITH_GUI
                        OPTION_VARIABLE USE_GUI
                        READABLE_NAME "desktop GUI"
                        DEFAULT ${DESKTOP_ONLY_DEFAULT})
include_optional_module(ENVIRONMENT_VARIABLE WITH_VARIABLE_SPLASH_SCREEN
                        OPTION_VARIABLE USE_VARIABLE_SPLASH_SCREEN
                        READABLE_NAME "build-type splash screen"
                        DEFAULT ${DESKTOP_ONLY_DEFAULT})
if(USE_VARIABLE_SPLASH_SCREEN AND NOT USE_GUI)
  message(STATUS "USE_VARIABLE_SPLASH_SCREEN=ON is ignored: with USE_GUI=OFF no target shows a splash")
endif()
# Each of these uses something an Android or iOS build of mudlet_core cannot have; see
# "Leaving out what a mobile build cannot use" in docs/platform-builds.md
include_optional_module(ENVIRONMENT_VARIABLE WITH_SPAWN
                        OPTION_VARIABLE USE_SPAWN
                        READABLE_NAME "spawn() of processes"
                        DEFAULT ${DESKTOP_ONLY_DEFAULT})
include_optional_module(ENVIRONMENT_VARIABLE WITH_DISCORD_RPC
                        OPTION_VARIABLE USE_DISCORD_RPC
                        READABLE_NAME "Discord RPC library loading"
                        DEFAULT ${DESKTOP_ONLY_DEFAULT})
include_optional_module(ENVIRONMENT_VARIABLE WITH_SPEECH_ENGINES
                        OPTION_VARIABLE USE_SPEECH_ENGINES
                        READABLE_NAME "Vosk and sherpa-onnx speech engine loading"
                        DEFAULT ${DESKTOP_ONLY_DEFAULT})
# Speaks to the running screen reader directly, which keeps announcements going while Mudlet is in the
# background; macOS is left out as VoiceOver gets the same announcement Qt already sends
include_optional_module(ENVIRONMENT_VARIABLE WITH_PRISM
                        OPTION_VARIABLE USE_PRISM
                        READABLE_NAME "Prism screen reader speech"
                        SUPPORTED_SYSTEMS "Linux" "Windows")

# Where CI/build-wasm-dependencies.sh keeps its stamps, under the prefix it built
set(MUDLET_WASM_DEPS_STAMPS_SUBDIR share/mudlet-wasm-deps)
if(EMSCRIPTEN)
  block(PROPAGATE CMAKE_FIND_ROOT_PATH MUDLET_WASM_DEPS_DIR)
    # Emscripten finds libraries only under CMAKE_FIND_ROOT_PATH, so the prefixes the
    # dependencies were built into (CI/build-wasm-dependencies.sh) are made roots too
    list(PREPEND CMAKE_FIND_ROOT_PATH $CACHE{CMAKE_PREFIX_PATH})
    foreach(wasm_deps_prefix $CACHE{CMAKE_PREFIX_PATH})
      # A relative one would be resolved against the source directory by the preset's configure, but against the build
      # directory when a build configures again
      if(NOT IS_ABSOLUTE "${wasm_deps_prefix}")
        message(FATAL_ERROR "CMAKE_PREFIX_PATH entry \"${wasm_deps_prefix}\" is relative: MUDLET_WASM_DEPS, which the "
                            "wasm-headless preset reads, must be an absolute path")
      endif()
      if(IS_DIRECTORY "${wasm_deps_prefix}/${MUDLET_WASM_DEPS_STAMPS_SUBDIR}")
        set(MUDLET_WASM_DEPS_DIR "${wasm_deps_prefix}")
        break()
      endif()
    endforeach()
    set(wasm_deps_stamps "${MUDLET_WASM_DEPS_DIR}/${MUDLET_WASM_DEPS_STAMPS_SUBDIR}")
    # The script writes this stamp last, so a run that stopped partway leaves none
    set(wasm_deps_complete "${wasm_deps_stamps}/complete")
    if(NOT MUDLET_WASM_DEPS_DIR OR NOT EXISTS "${wasm_deps_complete}")
      message(FATAL_ERROR "No CMAKE_PREFIX_PATH entry holds every library CI/build-wasm-dependencies.sh builds: "
                          "run it to the end, and set MUDLET_WASM_DEPS, which the wasm-headless preset reads, to its "
                          "prefix")
    endif()
    set(wasm_deps_script "${CMAKE_SOURCE_DIR}/CI/build-wasm-dependencies.sh")
    set(wasm_deps_patch "${CMAKE_SOURCE_DIR}/CI/yajl-cmake-fix.patch")
    # So a build reconfigures when the script or patch changes, or when a rerun of the script removes the stamp or
    # writes it anew, both of which change the stamp's directory
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${wasm_deps_stamps}" "${wasm_deps_script}"
                 "${wasm_deps_patch}")
    # The stamp ends with the hashes of the script and yajl patch that built the prefix
    file(SHA256 "${wasm_deps_script}" wasm_deps_script_hash)
    file(SHA256 "${wasm_deps_patch}" wasm_deps_patch_hash)
    file(STRINGS "${wasm_deps_complete}" wasm_deps_build_id LIMIT_COUNT 1)
    if(NOT wasm_deps_build_id MATCHES " script-${wasm_deps_script_hash} yajl-patch-${wasm_deps_patch_hash}$")
      message(WARNING "${MUDLET_WASM_DEPS_DIR} was built by another version of CI/build-wasm-dependencies.sh or its "
                      "yajl patch; rerun the script on it")
    endif()
  endblock()
endif()

find_package(Qt6 6.8.2 REQUIRED)

# Find Core5Compat for third-party libraries (communi, edbee-lib) that still need it
find_package(Qt6 COMPONENTS Core5Compat REQUIRED)

# AUTORCC runs the host's rcc, which compresses with zstd, and a Qt built without zstd, as Qt for
# Android is, cannot read that back. qt_add_library() and qt_add_executable() pass this themselves.
if(DEFINED QT_FEATURE_zstd AND NOT QT_FEATURE_zstd)
  list(APPEND CMAKE_AUTORCC_OPTIONS --no-zstd)
endif()

find_package(Lua 5.1 EXACT)

# Set Qt version for edbee-lib
option(BUILD_WITH_QT5 "" OFF)
option(BUILD_WITH_QT6 "" ON)

include(InitGitSubmodule)

if(USE_GUI)
  git_submodule_init(
    CHECK_FILE "3rdparty/edbee-lib/CMakeLists.txt" SUBMODULE_PATH
    "3rdparty/edbee-lib" READABLE_NAME "edbee-lib editor widget")

  git_submodule_init(
    CHECK_FILE "3rdparty/qt-tags-widget/src/qtagedit.cpp" SUBMODULE_PATH
    "3rdparty/qt-tags-widget" READABLE_NAME "qt-tags-widget widget")
endif()

# TODO: On macOS, we need to build qtkeychain from source because Homebrew's
# qtkeychain package is built against Homebrew's Qt, which is incompatible with
# the Qt installed by jurplel/install-qt-action in CI.
# See: https://github.com/Mudlet/Mudlet/issues/8875
# A browser build has no system copy to use either.
if(APPLE OR EMSCRIPTEN)
  set(USE_OWN_QTKEYCHAIN ON)
  git_submodule_init(
    CHECK_FILE "3rdparty/qtkeychain/CMakeLists.txt"
    SUBMODULE_PATH "3rdparty/qtkeychain"
    READABLE_NAME "QtKeychain")
  # Building qtkeychain's translations runs lupdate, which rewrites the .ts
  # files inside the submodule whenever a source is newer than them, so the
  # submodule shows as modified after every checkout. Mudlet neither bundles
  # nor loads those catalogues, so skip them. The normal variable overrides the
  # option() in the subdirectory (CMP0077) and is unset afterwards so the
  # generic name cannot leak into other 3rdparty projects.
  set(BUILD_TRANSLATIONS OFF)
  add_subdirectory(3rdparty/qtkeychain)
  unset(BUILD_TRANSLATIONS)
endif()

git_submodule_init(
  CHECK_FILE "3rdparty/lcf/lcf-scm-1.rockspec" SUBMODULE_PATH "3rdparty/lcf"
  READABLE_NAME "lua code formatter source code")

# PLACEMARKER: sample benchmarking code
# include(FetchContent)
# FetchContent_Declare(
#     nanobench
#     GIT_REPOSITORY https://github.com/martinus/nanobench.git
#     GIT_TAG v4.3.11
#     GIT_SHALLOW TRUE)
# FetchContent_MakeAvailable(nanobench)


if(APPLE)
  if(USE_UPDATER)
    set(SPARKLE_VERSION "2.10.1")
    set(SPARKLE_SHA256 "1a856d2a9edb8e628de88121d7be04cf0e2167f8641650b78fca00b14244cf27")
    set(SPARKLE_DIR "${CMAKE_HOME_DIRECTORY}/3rdparty/cocoapods/Pods/Sparkle")
    set(SPARKLE_STAMP "${SPARKLE_DIR}/.mudlet-sparkle-version")
    # A checkout that fetched an older Sparkle keeps it until the stamp says otherwise
    if(EXISTS "${SPARKLE_DIR}")
      set(SPARKLE_FETCHED_VERSION "")
      if(EXISTS "${SPARKLE_STAMP}")
        file(READ "${SPARKLE_STAMP}" SPARKLE_FETCHED_VERSION)
      endif()
      if(NOT SPARKLE_FETCHED_VERSION STREQUAL SPARKLE_VERSION)
        file(REMOVE_RECURSE "${SPARKLE_DIR}")
      endif()
    endif()
    if(NOT EXISTS "${SPARKLE_DIR}")
      message(STATUS "Sparkle ${SPARKLE_VERSION} is missing, fetching it...")
      set(SPARKLE_ARCHIVE "${CMAKE_HOME_DIRECTORY}/3rdparty/cocoapods/Pods/Sparkle-${SPARKLE_VERSION}.tar.xz")
      file(DOWNLOAD "https://github.com/sparkle-project/Sparkle/releases/download/${SPARKLE_VERSION}/Sparkle-${SPARKLE_VERSION}.tar.xz" "${SPARKLE_ARCHIVE}"
        TIMEOUT 60  # seconds
        TLS_VERIFY ON
        # also stops the configure on a failed download, instead of a missing Sparkle::Sparkle later
        EXPECTED_HASH SHA256=${SPARKLE_SHA256}
      )
      file(ARCHIVE_EXTRACT INPUT "${SPARKLE_ARCHIVE}" DESTINATION "${SPARKLE_DIR}")
      file(REMOVE "${SPARKLE_ARCHIVE}")
      file(WRITE "${SPARKLE_STAMP}" "${SPARKLE_VERSION}")
    endif()
  endif()
endif()

find_program(CCACHE_FOUND ccache)
if(CCACHE_FOUND)
  # Checkouts and worktrees only share hits once a base_dir turns their absolute
  # paths relative, so default it to this checkout unless one is configured
  execute_process(
    COMMAND ${CCACHE_FOUND} --get-config base_dir
    OUTPUT_VARIABLE ccacheBaseDir
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
  if(ccacheBaseDir STREQUAL "")
    set(MUDLET_CCACHE_ENV "CCACHE_BASEDIR=${CMAKE_SOURCE_DIR}")
    set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env ${MUDLET_CCACHE_ENV} ${CCACHE_FOUND})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env ${MUDLET_CCACHE_ENV} ${CCACHE_FOUND})
  else()
    set(CMAKE_C_COMPILER_LAUNCHER ccache)
    set(CMAKE_CXX_COMPILER_LAUNCHER ccache)
  endif()
endif(CCACHE_FOUND)

include(PrecompiledHeaders)

# credit to https://github.com/heavyai/heavydb/blob/72c90bc290b79dd30240da41c103a00720f6b050/CMakeLists.txt#L119
macro(set_alternate_linker linker)
  find_program(LINKER_EXECUTABLE ld.${USE_ALTERNATE_LINKER} ${USE_ALTERNATE_LINKER})
  if(LINKER_EXECUTABLE)
    if("${CMAKE_CXX_COMPILER_ID}" STREQUAL "GNU" AND "${CMAKE_CXX_COMPILER_VERSION}" VERSION_LESS 12.1.0 AND "${USE_ALTERNATE_LINKER}" STREQUAL "mold")
      # LINKER_EXECUTABLE will be a full path to ld.mold, so we replace the end of the path, resulting in the relative
      # libexec/mold dir, and tell GCC to look there first for an override version of executables, in this case, ld
      string(REPLACE "bin/ld.mold" "libexec/mold" PATH_TO_LIBEXEC_MOLD ${LINKER_EXECUTABLE})
      add_link_options("-B${PATH_TO_LIBEXEC_MOLD}")
    else()
      add_link_options("-fuse-ld=${USE_ALTERNATE_LINKER}")
    endif()
  else()
    message(WARNING "USE_ALTERNATE_LINKER=${USE_ALTERNATE_LINKER} was asked for but no such linker is installed - using the system one")
    set(USE_ALTERNATE_LINKER "" CACHE STRING "Use alternate linker" FORCE)
  endif()
endmacro()

# add_link_options() only reaches directories added after it, and most of the
# link time is in test/, so this has to come before those subdirectories
set(USE_ALTERNATE_LINKER "" CACHE STRING "Use alternate linker. Leave empty for system default; alternatives are 'gold', 'lld', 'bfd', 'mold'")
if(NOT "${USE_ALTERNATE_LINKER}" STREQUAL "")
  set_alternate_linker(${USE_ALTERNATE_LINKER})
endif()

if(USE_GUI)
  add_subdirectory(3rdparty/edbee-lib/edbee-lib)
  # edbee-lib's AUTOMOC mocs_compilation.cpp hits the same GCC 16
  # -Wsfinae-incomplete false positives as mudlet_core's (qmetatype.h's
  # is_complete SFINAE instantiated from one moc file while a type defined in a
  # later moc file is incomplete). The per-source property used for mudlet_core
  # does not cross the add_subdirectory() boundary for a generated AUTOMOC file,
  # so silence the warning on the edbee-lib target itself - PRIVATE so it does
  # not propagate to mudlet_core. Scoped to GCC: the flag is GCC-only (GCC 15+)
  # and Clang/MSVC would diagnose the unknown option.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(edbee-lib PRIVATE -Wno-sfinae-incomplete)
  endif()
endif()
add_subdirectory(3rdparty/communi)
if(USE_GUI AND USE_PRISM)
  git_submodule_init(
    CHECK_FILE "3rdparty/prism/CMakeLists.txt" SUBMODULE_PATH "3rdparty/prism"
    READABLE_NAME "Prism screen reader library")
  # Prism creates this as an ON cache entry when it is missing, which would make every later untyped
  # add_library() shared
  if(NOT DEFINED CACHE{BUILD_SHARED_LIBS})
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build shared libraries")
  endif()
  if(MINGW)
    # Prism expects MSVC: midl.exe for its NVDA stub, and the "xaudio2" import library, which mingw-w64 calls
    # xaudio2_9
    if(NOT TARGET xaudio2)
      add_library(xaudio2 INTERFACE IMPORTED)
      set_target_properties(xaudio2 PROPERTIES INTERFACE_LINK_LIBRARIES xaudio2_9)
    endif()
    set(PRISM_MIDL_COMPILER "${CMAKE_COMMAND};-P;${CMAKE_SOURCE_DIR}/cmake/prism-mingw/midl-to-widl.cmake"
        CACHE STRING "Runs widl in place of midl.exe" FORCE)
  endif()
  block()
    set(BUILD_SHARED_LIBS OFF)
    set(PRISM_IPO OFF)
    # Screen readers only: the speech engines would talk over the player's screen reader, and Prism's UIA
    # backend sends the same notification NVDA drops from background apps
    set(PRISM_BACKEND_DEFAULT OFF)
    if(WIN32)
      set(prism_backends NVDA JAWS ZOOM_TEXT SENSE_READER PC_TALKER ZDSR BOY_PC_READER)
    else()
      set(prism_backends ORCA)
    endif()
    foreach(backend ${prism_backends})
      set(PRISM_ENABLE_${backend}_BACKEND AUTO)
    endforeach()
    # Always buildable, so configure does not stop when no screen reader backend can be built here
    set(PRISM_ENABLE_NO_SPEECH_BACKEND ON)
    if(MINGW)
      set(PRISM_ENABLE_POWER_MANAGEMENT OFF)
    endif()
    add_subdirectory(3rdparty/prism EXCLUDE_FROM_ALL)
  endblock()
  if(MINGW)
    # mingw-w64 ships no ATL, and its __uuidof ignores the __declspec(uuid) the screen reader vendors' headers use
    foreach(prism_target prism prism_backend_jaws prism_backend_zoom_text prism_backend_sense_reader)
      if(TARGET ${prism_target})
        target_include_directories(${prism_target} SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/cmake/prism-mingw")
        target_compile_definitions(${prism_target}
                                   PRIVATE "XAUDIO2_USE_DEFAULT_PROCESSOR=static_cast<XAUDIO2_PROCESSOR>(0)")
        if(NOT prism_target STREQUAL "prism")
          target_compile_options(${prism_target} PRIVATE -include
                                                         "${CMAKE_SOURCE_DIR}/cmake/prism-mingw/prism_mingw_uuids.h")
        endif()
      endif()
    endforeach()
  endif()
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT TARGET prism_backend_orca)
    message(WARNING "Prism found no dbus-1, so announcements cannot go straight to Orca and Mudlet falls back to "
                    "the ones Orca drops while it is in the background - install libdbus-1-dev or dbus-devel")
  endif()
endif()
if(USE_BUNDLED_LUA)
  add_subdirectory(3rdparty/lua51)
endif()
add_subdirectory(translations/translated)
add_subdirectory(src)

option(BUILD_TESTING "Build the test tree" ON)
if(BUILD_TESTING)
  if(USE_GUI)
    add_subdirectory(test)
  else()
    message(WARNING "BUILD_TESTING is on, but every test binary links the desktop GUI, so with USE_GUI off no tests are built")
  endif()
endif()
