# Shared events/registry do not depend on K4 or Opus. Header paths stay compatible.
if(TARGET Qt6::Core)
  add_library(shdigi_radio_common STATIC
    ../k4/include/shdigi/radios/RadioEventSource.hpp
    ../k4/src/RadioAdapterRegistry.cpp)
  target_include_directories(shdigi_radio_common PUBLIC ../k4/include)
  target_link_libraries(shdigi_radio_common PUBLIC shdigi_core Qt6::Core)
endif()
