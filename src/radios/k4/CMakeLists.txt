# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_radio_k4 STATIC
  include/shdigi/radios/k4/K4Adapter.hpp
  src/K4Adapter.cpp
  src/K4CatCodec.cpp
  src/K4DiscoveryCodec.cpp
  src/K4FrameCodec.cpp
  src/K4RoutePlan.cpp
  src/K4SessionProtocol.cpp)
target_include_directories(shdigi_radio_k4 PUBLIC include)
target_link_libraries(shdigi_radio_k4 PUBLIC shdigi_core)

if(MSVC)
  target_compile_options(shdigi_radio_k4 PRIVATE /W4 /WX)
else()
  target_compile_options(shdigi_radio_k4 PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND AND NOT CMAKE_CROSSCOMPILING)
  pkg_check_modules(OPUS QUIET IMPORTED_TARGET opus)
endif()
if(TARGET PkgConfig::OPUS)
  add_library(Opus::Opus ALIAS PkgConfig::OPUS)
else()
  find_path(OPUS_INCLUDE_DIR NAMES opus.h PATH_SUFFIXES opus)
  find_library(OPUS_LIBRARY NAMES opus libopus)
  if(OPUS_INCLUDE_DIR AND OPUS_LIBRARY AND NOT TARGET Opus::Opus)
    add_library(Opus::Opus UNKNOWN IMPORTED)
    set_target_properties(Opus::Opus PROPERTIES
      IMPORTED_LOCATION "${OPUS_LIBRARY}"
      INTERFACE_INCLUDE_DIRECTORIES "${OPUS_INCLUDE_DIR}")
  endif()
endif()
if(TARGET Opus::Opus)
  add_library(shdigi_radio_k4_audio STATIC
    src/K4AudioDecoder.cpp
    src/K4AudioStream.cpp
    src/K4TxAudioPacketizer.cpp)
  target_include_directories(shdigi_radio_k4_audio PUBLIC include)
  target_link_libraries(shdigi_radio_k4_audio PUBLIC
    shdigi_radio_k4 Opus::Opus)
  if(MSVC)
    target_compile_options(shdigi_radio_k4_audio PRIVATE /W4 /WX)
  else()
    target_compile_options(shdigi_radio_k4_audio PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
else()
  message(STATUS "Opus not found: K4 receive-audio decoding is disabled")
endif()

if(TARGET Qt6::Network AND TARGET shdigi_radio_k4_audio)
  add_library(shdigi_radio_k4_qt STATIC
    include/shdigi/radios/k4/K4SessionFactory.hpp
    include/shdigi/radios/icom/IC705Adapter.hpp
    src/IC705Adapter.cpp
    src/IC705NetworkSession.cpp
    src/IC705TxAudioPacer.cpp
    src/IC705TxAudioPacer.hpp
    src/K4SessionFactory.cpp
    include/shdigi/radios/k4/K4DiscoveryService.hpp
    include/shdigi/radios/k4/K4NetworkSession.hpp
    src/K4DiscoveryService.cpp
    src/K4NetworkSession.cpp)
  target_include_directories(shdigi_radio_k4_qt PUBLIC include)
  target_link_libraries(shdigi_radio_k4_qt PUBLIC
    shdigi_radio_common shdigi_radio_k4 shdigi_radio_k4_audio shdigi_radio_icom Qt6::Core Qt6::Network)
  if(WIN32)
    target_link_libraries(shdigi_radio_k4_qt PRIVATE ws2_32)
  endif()

  if(NOT IOS)
    add_executable(shdigi_k4_probe tools/K4Probe.cpp)
    target_link_libraries(shdigi_k4_probe PRIVATE
      shdigi_radio_k4_qt Qt6::Core Qt6::Network)
    if(TARGET shdigi_radio_k4_audio)
      target_link_libraries(shdigi_k4_probe PRIVATE shdigi_radio_k4_audio)
      target_compile_definitions(shdigi_k4_probe PRIVATE SHDIGI_HAS_K4_AUDIO=1)
    endif()
  endif()
endif()
