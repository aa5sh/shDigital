# USB support has no dependency on K4 networking or Opus.
# CAT goes through QSerialPort on desktop and the bundled USBSerialDriver
# DriverKit extension on iPadOS (ios/usb-serial-driver).
if(TARGET Qt6::Multimedia AND (IOS OR TARGET Qt6::SerialPort))
  add_library(shdigi_radio_yaesu STATIC
    include/shdigi/radios/yaesu/FTX1Session.hpp
    include/shdigi/radios/yaesu/FTX1CatPort.hpp
    src/FTX1Session.cpp src/FTX1Transmit.cpp src/FTX1UsbEndpoints.cpp src/FTX1UsbAudio.cpp)
  target_include_directories(shdigi_radio_yaesu PUBLIC include)
  target_link_libraries(shdigi_radio_yaesu PUBLIC shdigi_radio_common Qt6::Multimedia)
  if(IOS)
    target_sources(shdigi_radio_yaesu PRIVATE src/FTX1CatPortDriverKit.cpp
      src/FTX1IosAudioRoute.hpp src/FTX1IosAudioRoute.mm)
    target_include_directories(shdigi_radio_yaesu PRIVATE
      "${PROJECT_SOURCE_DIR}/ios/usb-serial-driver/Shared")
    target_link_libraries(shdigi_radio_yaesu PUBLIC "-framework IOKit" "-framework AVFoundation")
  else()
    target_sources(shdigi_radio_yaesu PRIVATE src/FTX1CatPortSerial.cpp)
    target_link_libraries(shdigi_radio_yaesu PUBLIC Qt6::SerialPort)
  endif()
endif()
