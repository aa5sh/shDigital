# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_audio STATIC src/PcmWindowAccumulator.cpp)
target_include_directories(shdigi_audio PUBLIC include)
target_link_libraries(shdigi_audio PUBLIC shdigi_core)

if(MSVC)
  target_compile_options(shdigi_audio PRIVATE /W4 /WX)
else()
  target_compile_options(shdigi_audio PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
