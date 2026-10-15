# SPDX-License-Identifier: Apache-2.0

if(NOT TARGET shdigi_decoder OR NOT TARGET shdigi_radio_k4_qt OR
   NOT TARGET shdigi_radio_k4_audio)
  message(FATAL_ERROR "The shDigi app requires the decoder, K4 network, and Opus audio targets")
endif()

qt_add_executable(shdigi_app
  main.cpp
  AppController.cpp
  AppController.hpp
  DecodeListModel.cpp
  DecodeListModel.hpp
  CountryDatabase.cpp CountryDatabase.hpp StationStore.cpp StationStore.hpp)
qt_add_qml_module(shdigi_app
  URI ShDigi
  VERSION 1.0
  QML_FILES qml/Main.qml)
target_link_libraries(shdigi_app PRIVATE
  shdigi_core shdigi_decoder shdigi_ftx shdigi_radio_k4_qt shdigi_wsjt_udp
  Qt6::Core Qt6::Gui Qt6::Quick Qt6::QuickControls2 Qt6::Sql ZLIB::ZLIB)
qt_add_resources(shdigi_app country_data PREFIX "/countries" BASE data
  FILES data/cty.csv data/country-files-copyright.txt)

set_target_properties(shdigi_app PROPERTIES
  MACOSX_BUNDLE TRUE
  MACOSX_BUNDLE_BUNDLE_NAME "shDigi"
  MACOSX_BUNDLE_GUI_IDENTIFIER "org.aa5sh.shdigi"
  MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
  WIN32_EXECUTABLE TRUE)
