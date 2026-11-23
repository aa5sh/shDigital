# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_radio_icom STATIC
  src/IcomCivCodec.cpp
  src/IcomNetworkPacketCodec.cpp
  src/IcomTxAudioStream.cpp
  src/IcomTxReadback.cpp
  src/IcomTxSessionGuard.cpp)
target_include_directories(shdigi_radio_icom PUBLIC include)
target_link_libraries(shdigi_radio_icom PUBLIC shdigi_core)
if(MSVC)
  target_compile_options(shdigi_radio_icom PRIVATE /W4 /WX)
else()
  target_compile_options(shdigi_radio_icom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
