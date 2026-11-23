# SPDX-License-Identifier: GPL-3.0-or-later

add_library(shdigi_core STATIC
  include/shdigi/core/RadioAdapter.hpp
  include/shdigi/core/RadioSession.hpp
  include/shdigi/core/RadioWaveformTransport.hpp
  src/CwKeying.cpp
  src/HoundProtocol.cpp
  src/MacroExpander.cpp
  src/HoundSequencer.cpp
  src/QsoMessagePlan.cpp
  src/QsoSequencer.cpp
  src/RadioCapabilities.cpp
  src/TxAudioLevel.cpp
  src/TxSafetyArbiter.cpp
  src/TxSequencer.cpp
  src/TxRoute.cpp)

target_include_directories(shdigi_core PUBLIC include)

if(MSVC)
  target_compile_options(shdigi_core PRIVATE /W4 /WX)
else()
  target_compile_options(shdigi_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
