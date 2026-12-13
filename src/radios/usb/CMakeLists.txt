# SPDX-License-Identifier: GPL-3.0-or-later
# USB radio plumbing shared by the FTX-1 and IC-705: the radio's serial port
# (QSerialPort on desktop, the bundled USBSerialDriver DriverKit extension on
# iPadOS, ios/usb-serial-driver) and its USB audio codec.
if(TARGET Qt6::Multimedia AND (IOS OR TARGET Qt6::SerialPort))
  add_library(shdigi_radio_usb STATIC
    include/shdigi/radios/usb/UsbRadioEndpoints.hpp
    include/shdigi/radios/usb/UsbSerialPort.hpp
    include/shdigi/radios/usb/UsbAudioPcm.hpp
    src/UsbRadioEndpoints.cpp src/UsbAudioPcm.cpp)
  target_include_directories(shdigi_radio_usb PUBLIC include)
  target_link_libraries(shdigi_radio_usb PUBLIC shdigi_core Qt6::Multimedia)
  if(IOS)
    target_sources(shdigi_radio_usb PRIVATE src/UsbSerialPortDriverKit.cpp
      src/IosAudioRoute.hpp src/IosAudioRoute.mm)
    target_include_directories(shdigi_radio_usb PRIVATE
      "${PROJECT_SOURCE_DIR}/ios/usb-serial-driver/Shared")
    target_link_libraries(shdigi_radio_usb PUBLIC "-framework IOKit" "-framework AVFoundation")
  else()
    target_sources(shdigi_radio_usb PRIVATE src/UsbSerialPortSerial.cpp)
    target_link_libraries(shdigi_radio_usb PUBLIC Qt6::SerialPort)
  endif()
endif()
