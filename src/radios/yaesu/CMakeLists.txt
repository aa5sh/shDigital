# USB support has no dependency on K4 networking or Opus. The serial port and
# USB audio come from shdigi_radio_usb (src/radios/usb).
if(TARGET shdigi_radio_usb)
  add_library(shdigi_radio_yaesu STATIC
    include/shdigi/radios/yaesu/FTX1Session.hpp
    src/FTX1Session.cpp src/FTX1Transmit.cpp src/FTX1UsbEndpoints.cpp)
  target_include_directories(shdigi_radio_yaesu PUBLIC include)
  target_link_libraries(shdigi_radio_yaesu PUBLIC shdigi_radio_common shdigi_radio_usb)
endif()
