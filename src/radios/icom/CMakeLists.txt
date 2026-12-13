# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_radio_icom STATIC
  src/IC705CivTelemetry.cpp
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

# IC-705 over USB (CI-V serial + USB audio). Needs the Qt radio event source
# and the shared USB plumbing (src/radios/usb).
if(TARGET shdigi_radio_common AND TARGET shdigi_radio_usb)
  add_library(shdigi_radio_icom_usb STATIC
    include/shdigi/radios/icom/IC705UsbSession.hpp
    src/IC705UsbSession.cpp)
  target_include_directories(shdigi_radio_icom_usb PUBLIC include)
  target_link_libraries(shdigi_radio_icom_usb PUBLIC
    shdigi_radio_icom shdigi_radio_common shdigi_radio_usb)
  if(MSVC)
    target_compile_options(shdigi_radio_icom_usb PRIVATE /W4 /WX)
  else()
    target_compile_options(shdigi_radio_icom_usb PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endif()
