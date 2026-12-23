cmake_minimum_required(VERSION 3.22)

# Use CMAKE_MSVC_RUNTIME_LIBRARY to pick the CRT (statically linked MT).
# Must be NEW before any target is created.
cmake_policy(SET CMP0091 NEW)

# The ONE place the version is defined. The UI shows it (compile definition
# below) and CI refuses to publish a tag that does not match it.
set(REABEAT_VERSION 2.0.4)

# Oldest macOS the binaries must run on. Has to be set before project();
# without it the compiler targets the build machine's own macOS and the plugin
# does not load on anything older. CI passes the same values explicitly.
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET AND NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
  if(CMAKE_OSX_ARCHITECTURES)
    set(_reabeat_arch "${CMAKE_OSX_ARCHITECTURES}")
  else()
    execute_process(COMMAND uname -m OUTPUT_VARIABLE _reabeat_arch
                    OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()
  if(_reabeat_arch STREQUAL "arm64")
    set(_reabeat_min_macos 11.0)
  else()
    set(_reabeat_min_macos 10.15)
  endif()
  set(CMAKE_OSX_DEPLOYMENT_TARGET "${_reabeat_min_macos}" CACHE STRING
      "Minimum macOS version" FORCE)
endif()

if(APPLE)
  project(reaper_reabeat VERSION ${REABEAT_VERSION} LANGUAGES C CXX OBJCXX)
else()
  project(reaper_reabeat VERSION ${REABEAT_VERSION} LANGUAGES C CXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Statically link the MSVC C/C++ runtime so the plugin doesn't require
# the user to install the Visual C++ Redistributable separately.
# MUST be set before any add_library/add_subdirectory so JUCE targets
# pick up the same runtime.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# --- Dependencies ---

# REAPER SDK
if(EXISTS "${CMAKE_SOURCE_DIR}/vendor/reaper-sdk/sdk/reaper_plugin.h")
  set(REAPER_SDK_DIR "${CMAKE_SOURCE_DIR}/vendor/reaper-sdk/sdk")
elseif(EXISTS "${CMAKE_SOURCE_DIR}/vendor/reaper-sdk/reaper_plugin.h")
  set(REAPER_SDK_DIR "${CMAKE_SOURCE_DIR}/vendor/reaper-sdk")
else()
  message(FATAL_ERROR "REAPER SDK not found. Run: git submodule update --init")
endif()

# WDL
set(WDL_DIR "${CMAKE_SOURCE_DIR}/vendor/WDL/WDL")
if(NOT EXISTS "${WDL_DIR}/wdltypes.h")
  message(FATAL_ERROR "WDL not found. Run: git submodule update --init")
endif()

# JUCE
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/vendor/JUCE/CMakeLists.txt")
  message(FATAL_ERROR "JUCE not found. Run: git submodule update --init")
endif()
add_subdirectory(vendor/JUCE EXCLUDE_FROM_ALL)

# ONNX Runtime
set(REABEAT_ORT_DIR "${CMAKE_SOURCE_DIR}/vendor/onnxruntime" CACHE PATH
    "Unpacked ONNX Runtime package (include/ and lib/)")
option(REABEAT_ALLOW_NO_ORT
       "Build without ONNX Runtime (the plugin loads but cannot detect beats)" OFF)
set(ORT_DIR "${REABEAT_ORT_DIR}")
if(NOT EXISTS "${ORT_DIR}/include/onnxruntime_cxx_api.h")
  if(NOT REABEAT_ALLOW_NO_ORT)
    message(FATAL_ERROR "ONNX Runtime not found at ${ORT_DIR}. Unpack a release from "
      "https://github.com/microsoft/onnxruntime/releases there, point REABEAT_ORT_DIR "
      "at it, or pass -DREABEAT_ALLOW_NO_ORT=ON for a build without beat detection.")
  endif()
  message(WARNING "Building WITHOUT ONNX Runtime: beat detection will not work.")
  set(ORT_FOUND FALSE)
else()
  set(ORT_FOUND TRUE)
  add_library(onnxruntime SHARED IMPORTED)
  if(APPLE)
    set_target_properties(onnxruntime PROPERTIES
      IMPORTED_LOCATION "${ORT_DIR}/lib/libonnxruntime.dylib"
    )
  elseif(WIN32)
    set_target_properties(onnxruntime PROPERTIES
      IMPORTED_LOCATION "${ORT_DIR}/lib/onnxruntime.dll"
      IMPORTED_IMPLIB "${ORT_DIR}/lib/onnxruntime.lib"
    )
  else()
    set_target_properties(onnxruntime PROPERTIES
      IMPORTED_LOCATION "${ORT_DIR}/lib/libonnxruntime.so"
    )
  endif()
  set_target_properties(onnxruntime PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${ORT_DIR}/include"
  )
endif()

# PocketFFT (header-only)
set(POCKETFFT_DIR "${CMAKE_SOURCE_DIR}/vendor")

# --- Binary resources ---

juce_add_binary_data(ReaBeatResources SOURCES
  resources/icon.png
)

# --- Main target ---

file(GLOB REABEAT_SOURCES "src/*.cpp")
add_library(reaper_reabeat SHARED ${REABEAT_SOURCES})

# JUCE modules + resources
target_link_libraries(reaper_reabeat PRIVATE
  juce::juce_gui_basics
  juce::juce_gui_extra
  juce::juce_cryptography
  juce::juce_audio_formats
  ReaBeatResources
)

if(ORT_FOUND)
  target_link_libraries(reaper_reabeat PRIVATE onnxruntime)
  target_compile_definitions(reaper_reabeat PRIVATE REABEAT_HAS_ONNX=1)
endif()

target_include_directories(reaper_reabeat PRIVATE
  ${REAPER_SDK_DIR}
  ${WDL_DIR}
  ${WDL_DIR}/swell
  ${POCKETFFT_DIR}
  src
)

target_compile_definitions(reaper_reabeat PRIVATE
  JUCE_STANDALONE_APPLICATION=0
  JUCE_DISPLAY_SPLASH_SCREEN=0
  JUCE_MODAL_LOOPS_PERMITTED=1
  JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
  JUCE_WEB_BROWSER=0
  $<$<PLATFORM_ID:Linux>:JUCE_USE_CURL=1>
  # dlopen libcurl when a download starts instead of linking it: a system
  # without libcurl.so.4 then loses the model download, not the whole plugin
  $<$<PLATFORM_ID:Linux>:JUCE_LOAD_CURL_SYMBOLS_LAZILY=1>
  $<$<NOT:$<PLATFORM_ID:Linux>>:JUCE_USE_CURL=0>
  WDL_NO_DEFINE_MINMAX
  REABEAT_VERSION="${PROJECT_VERSION}"
  $<$<NOT:$<PLATFORM_ID:Windows>>:SWELL_PROVIDED_BY_APP>
  $<$<PLATFORM_ID:Windows>:NOMINMAX>
  $<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN>
  $<$<PLATFORM_ID:Windows>:JUCE_REMOVE_COMPONENT_FROM_DESKTOP_ON_WM_DESTROY=1>
  $<$<PLATFORM_ID:Linux>:JUCE_USE_XSHM=0>
  $<$<CONFIG:Debug>:REABEAT_DEBUG>
)

# Symbol visibility: the plugin exports its entry point(s) and nothing else.
# JUCE (with its bundled HarfBuzz, FreeType helpers, zlib, libpng) is compiled
# INTO this library; with default visibility on Linux those symbols are
# exported and interpose with other copies loaded into REAPER by other
# extensions -> two versions of one library get mixed -> crash (issue #4).
# ReaperPluginEntry / SWELL_dllMain carry explicit default visibility.
# ReaBeatResources is a separate static library (BinaryData::*, a name every
# JUCE-based extension shares), so it needs the same settings.
set_target_properties(reaper_reabeat ReaBeatResources PROPERTIES
  C_VISIBILITY_PRESET hidden
  CXX_VISIBILITY_PRESET hidden
  OBJCXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN YES
)

# Compiler warnings (MSVC runtime selection is done globally at top of file)
if(MSVC)
  target_compile_options(reaper_reabeat PRIVATE /W3)
else()
  target_compile_options(reaper_reabeat PRIVATE
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
    -fsigned-char  # ARM defaults to unsigned char; WDL/SWELL assumes signed
  )
endif()

# --- Platform-specific ---

if(APPLE)
  # Determine architecture for output name (CMAKE_OSX_ARCHITECTURES takes priority)
  if(CMAKE_OSX_ARCHITECTURES)
    set(ARCH_NAME "${CMAKE_OSX_ARCHITECTURES}")
  else()
    set(ARCH_NAME "${CMAKE_SYSTEM_PROCESSOR}")
  endif()

  set_target_properties(reaper_reabeat PROPERTIES
    SUFFIX ".dylib"
    PREFIX ""
    OUTPUT_NAME "reaper_reabeat-${ARCH_NAME}"
  )

  # Set rpath to look for dylibs next to the plugin binary
  # SKIP_BUILD_RPATH=OFF + BUILD_RPATH_USE_ORIGIN=OFF + explicit BUILD_RPATH
  # prevents CMake from adding the ORT vendor path as an extra RPATH entry
  set_target_properties(reaper_reabeat PROPERTIES
    BUILD_RPATH "@loader_path"
    INSTALL_RPATH "@loader_path"
    BUILD_WITH_INSTALL_RPATH ON
  )

  # Export only the entry points (macOS counterpart of linux-exports.map)
  target_link_options(reaper_reabeat PRIVATE
    "LINKER:-exported_symbols_list,${CMAKE_SOURCE_DIR}/src/macos-exports.txt")
  set_property(TARGET reaper_reabeat APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_SOURCE_DIR}/src/macos-exports.txt")

  target_link_libraries(reaper_reabeat PRIVATE
    "-framework AppKit"
    "-framework CoreFoundation"
  )

  # SWELL mod stub (REAPER provides SWELL implementation)
  target_sources(reaper_reabeat PRIVATE
    ${WDL_DIR}/swell/swell-modstub.mm
  )

elseif(WIN32)
  set_target_properties(reaper_reabeat PROPERTIES
    SUFFIX ".dll"
    PREFIX ""
    OUTPUT_NAME "reaper_reabeat-x64"
  )
  # Delay-load onnxruntime.dll so we can pre-load it from UserPlugins
  # before Windows resolves it from System32 (where v1.17 may exist)
  if(ORT_FOUND)
    target_link_options(reaper_reabeat PRIVATE /DELAYLOAD:onnxruntime.dll)
    target_link_libraries(reaper_reabeat PRIVATE delayimp shlwapi)
  endif()

elseif(UNIX)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(LINUX_ARCH "aarch64")
  else()
    set(LINUX_ARCH "x86_64")
  endif()
  set_target_properties(reaper_reabeat PROPERTIES
    SUFFIX ".so"
    PREFIX ""
    OUTPUT_NAME "reaper_reabeat-${LINUX_ARCH}"
    # Look for libonnxruntime.so.1 next to the plugin, and nowhere else: the
    # default build RPATH would add this machine's vendor directory
    INSTALL_RPATH "$ORIGIN"
    BUILD_WITH_INSTALL_RPATH ON
  )
  # Defense in depth for the visibility settings above:
  #  - the version script makes every symbol local except the entry points,
  #    whatever flags a (static) dependency was compiled with;
  #  - -Bsymbolic binds our own references inside the library at link time, so
  #    no other library in the REAPER process can interpose on them.
  target_link_options(reaper_reabeat PRIVATE
    "-Wl,--version-script=${CMAKE_SOURCE_DIR}/src/linux-exports.map"
    "-Wl,-Bsymbolic"
    "-Wl,--exclude-libs,ALL"
  )
  set_property(TARGET reaper_reabeat APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_SOURCE_DIR}/src/linux-exports.map")
  target_link_libraries(reaper_reabeat PRIVATE dl pthread)

  # SWELL mod stub for Linux (REAPER provides SWELL implementation)
  target_sources(reaper_reabeat PRIVATE
    ${WDL_DIR}/swell/swell-modstub-generic.cpp
  )
endif()

# --- Install ---

if(APPLE)
  set(REAPER_PLUGINS_DIR "$ENV{HOME}/Library/Application Support/REAPER/UserPlugins")
elseif(WIN32)
  set(REAPER_PLUGINS_DIR "$ENV{APPDATA}/REAPER/UserPlugins")
else()
  set(REAPER_PLUGINS_DIR "$ENV{HOME}/.config/REAPER/UserPlugins")
endif()

install(TARGETS reaper_reabeat DESTINATION "${REAPER_PLUGINS_DIR}")
