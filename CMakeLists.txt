# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.24)

project(shDigital VERSION 0.1.4 LANGUAGES C CXX)
if(IOS)
  enable_language(OBJCXX) # iPadOS audio routing (AVAudioSession)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# One version for the app, its network user agents and the bundle plists.
add_compile_definitions(SHDIGI_VERSION="${PROJECT_VERSION}")

option(SHDIGI_BUILD_APP "Build the Qt Quick application" OFF)
option(SHDIGI_BUILD_TESTS "Build tests" ON)
option(SHDIGI_BUILD_DECODER "Build the native FT8/FT4 decoder" ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

if(SHDIGI_BUILD_APP)
  set(CMAKE_AUTOMOC ON)
  find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core Gui Network Quick QuickControls2 Sql Multimedia)
  if(NOT IOS)
    find_package(Qt6 REQUIRED COMPONENTS SerialPort)
  endif()
  if(SHDIGI_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
  endif()
  find_package(ZLIB REQUIRED)
endif()

add_subdirectory(src/core)
add_subdirectory(src/audio)
add_subdirectory(src/cw)
add_subdirectory(src/rtty)
add_subdirectory(src/ftx)
add_subdirectory(src/radios/common)
add_subdirectory(src/radios/usb)
add_subdirectory(src/radios/icom)
add_subdirectory(src/radios/k4)
add_subdirectory(src/radios/yaesu)

if(SHDIGI_BUILD_APP)
  add_subdirectory(src/interoperability)
endif()

if(SHDIGI_BUILD_DECODER)
  set(SHDIGI_DECODER_BUILD_SHARED OFF CACHE BOOL "" FORCE)
  set(SHDIGI_DECODER_BUILD_TESTS ${SHDIGI_BUILD_TESTS} CACHE BOOL "" FORCE)
  add_subdirectory(native/decoder)
  # GCC 15 cannot infer the protocol-bounded report range at snprintf calls in
  # the protocol-bounded report range. Keep all other warnings fatal.
  if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND
     CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 15)
    target_compile_options(ShDigiDecoderCore PRIVATE
      -Wno-error=format-truncation)
  endif()
  add_subdirectory(src/decoder)
endif()

if(SHDIGI_BUILD_APP)
  qt_policy(SET QTP0001 NEW)
  # Preserve the existing single-module layout: Main.qml lives in a source
  # subdirectory but is exported as the ShDigi module's root Main type.
  qt_policy(SET QTP0004 OLD)
  add_subdirectory(src/app)
endif()

if(SHDIGI_BUILD_TESTS)
  include(CTest)
  add_subdirectory(tests)
endif()
