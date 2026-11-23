# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_wsjt_udp STATIC
  include/shdigi/interoperability/WsjtMessageCodec.hpp
  include/shdigi/interoperability/WsjtUdpReporter.hpp
  include/shdigi/interoperability/PskReporter.hpp
  src/WsjtMessageCodec.cpp
  src/WsjtUdpReporter.cpp
  src/PskReporter.cpp)
target_include_directories(shdigi_wsjt_udp PUBLIC include)
target_link_libraries(shdigi_wsjt_udp PUBLIC Qt6::Core Qt6::Network)

if(MSVC)
  target_compile_options(shdigi_wsjt_udp PRIVATE /W4 /WX)
else()
  target_compile_options(shdigi_wsjt_udp PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
