# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_decoder STATIC
  src/AsyncDecoder.cpp
  src/K4DualDecodePipeline.cpp
  src/NativeDecoder.cpp
  src/PreviousPeriodDecodes.cpp
  src/ReceiverDecodePipeline.cpp)

target_include_directories(shdigi_decoder PUBLIC include)
target_link_libraries(shdigi_decoder PUBLIC shdigi_audio shdigi_core
  PRIVATE ShDigiDecoderCore shdigi_ftx)
if(TARGET shdigi_radio_k4_audio)
  target_link_libraries(shdigi_decoder PUBLIC shdigi_radio_k4_audio)
else()
  set_source_files_properties(src/K4DualDecodePipeline.cpp PROPERTIES
    HEADER_FILE_ONLY TRUE)
endif()

if(NOT IOS)
  add_executable(shdigi_ft8_replay tools/Ft8ReplayWavs.cpp)
  target_link_libraries(shdigi_ft8_replay PRIVATE shdigi_decoder shdigi_ftx)
endif()

if(TARGET shdigi_radio_k4_qt AND TARGET shdigi_radio_k4_audio AND NOT IOS)
  add_executable(shdigi_k4_decode_probe tools/K4DecodeProbe.cpp)
  target_link_libraries(shdigi_k4_decode_probe PRIVATE
    shdigi_decoder shdigi_radio_k4_qt Qt6::Core Qt6::Network)
endif()

if(MSVC)
  target_compile_options(shdigi_decoder PRIVATE /W4 /WX)
else()
  target_compile_options(shdigi_decoder PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
