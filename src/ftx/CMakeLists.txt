# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_ftx STATIC
  src/MessageEncoder.cpp
  src/WaveformGenerator.cpp)
target_include_directories(shdigi_ftx PUBLIC include)
target_link_libraries(shdigi_ftx PUBLIC shdigi_core)

if(MSVC)
  target_compile_options(shdigi_ftx PRIVATE /W4 /WX)
else()
  target_compile_options(shdigi_ftx PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
