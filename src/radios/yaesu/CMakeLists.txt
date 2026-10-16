# USB support has no dependency on K4 networking or Opus.
if(TARGET Qt6::SerialPort AND TARGET Qt6::Multimedia)
  add_library(shdigi_radio_yaesu STATIC
    include/shdigi/radios/yaesu/FTX1Session.hpp
    src/FTX1Session.cpp src/FTX1Transmit.cpp src/FTX1UsbEndpoints.cpp src/FTX1UsbAudio.cpp)
  target_include_directories(shdigi_radio_yaesu PUBLIC include)
  target_link_libraries(shdigi_radio_yaesu PUBLIC shdigi_radio_common Qt6::SerialPort Qt6::Multimedia)
endif()
