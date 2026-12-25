# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.21)

project(ShDigiDecoderCore VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(SHDIGI_DECODER_BUILD_SHARED "Build a shared decoder library" ON)
option(SHDIGI_DECODER_BUILD_TESTS "Build decoder tests" ON)
option(SHDIGI_DECODER_OPTIMIZE_DEBUG
  "Optimize DSP in Debug builds (disable for instruction-by-instruction decoder debugging)" ON)

if(SHDIGI_DECODER_BUILD_SHARED)
  set(SHDIGI_DECODER_LIBRARY_TYPE SHARED)
else()
  set(SHDIGI_DECODER_LIBRARY_TYPE STATIC)
endif()

add_library(ShDigiDecoderCore ${SHDIGI_DECODER_LIBRARY_TYPE}
  ShDigiDecoderCore.c)
target_include_directories(ShDigiDecoderCore
  PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
if(SHDIGI_DECODER_BUILD_SHARED)
  target_compile_definitions(ShDigiDecoderCore PRIVATE SHDIGI_DECODER_BUILD=1)
else()
  target_compile_definitions(ShDigiDecoderCore PUBLIC SHDIGI_DECODER_STATIC=1)
endif()
set_target_properties(ShDigiDecoderCore PROPERTIES
  C_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN YES
  OUTPUT_NAME "ShDigiDecoderCore")

if(WIN32)
  set_target_properties(ShDigiDecoderCore PROPERTIES PREFIX "")
endif()

# The FT8 window decoder spreads candidate decoding over worker threads
# (see SHDIGI_DECODER_THREADS); Windows builds decode on one thread.
if(NOT WIN32)
  set(THREADS_PREFER_PTHREAD_FLAG ON)
  find_package(Threads REQUIRED)
  target_link_libraries(ShDigiDecoderCore PRIVATE Threads::Threads)
endif()

if(APPLE AND IOS)
  set_target_properties(ShDigiDecoderCore PROPERTIES
    FRAMEWORK TRUE
    FRAMEWORK_VERSION A
    MACOSX_FRAMEWORK_IDENTIFIER "com.aa5sh.ShDigiDecoderCore"
    PUBLIC_HEADER "${CMAKE_CURRENT_LIST_DIR}/ShDigiDecoderCore.h"
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO")
endif()

# Unoptimized FFT/search/LDPC loops cannot reliably finish inside the slot's
# decode headroom. Keep symbols and normal FP semantics while optimizing DSP.
if(SHDIGI_DECODER_OPTIMIZE_DEBUG AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(ShDigiDecoderCore PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()

if(MSVC)
  target_compile_options(ShDigiDecoderCore PRIVATE /W4 /WX)
else()
  target_compile_options(ShDigiDecoderCore PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(ShDigiDecoderCore PRIVATE m)
endif()

if(SHDIGI_DECODER_BUILD_TESTS)
  enable_testing()
  add_executable(test_decoder_core test_decoder_core.c)
  target_link_libraries(test_decoder_core PRIVATE ShDigiDecoderCore)
  add_executable(shdigi_decode_wav shdigi_decode_wav.c)
  target_link_libraries(shdigi_decode_wav PRIVATE ShDigiDecoderCore)
  if(NOT MSVC)
    target_compile_options(test_decoder_core PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
    target_link_libraries(test_decoder_core PRIVATE m)
    target_compile_options(shdigi_decode_wav PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME shdigi_decoder_signal_analysis COMMAND test_decoder_core)
endif()
