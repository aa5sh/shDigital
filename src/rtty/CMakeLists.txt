# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_rtty STATIC
  src/Baudot.cpp
  src/RttyDemodulator.cpp
  src/RttyModulator.cpp)
target_include_directories(shdigi_rtty PUBLIC include)
if(MSVC)
  target_compile_options(shdigi_rtty PRIVATE /W4)
else()
  target_compile_options(shdigi_rtty PRIVATE -Wall -Wextra -Wpedantic)
endif()
