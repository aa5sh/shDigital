# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT TARGET shdigi_decoder OR NOT TARGET shdigi_radio_k4_qt OR
   NOT TARGET shdigi_radio_k4_audio)
  message(FATAL_ERROR "The shDigital app requires the decoder, K4 network, and Opus audio targets")
endif()

qt_add_executable(shdigi_app
  main.cpp
  AppController.cpp
  AppController.hpp
  DecodeListModel.cpp
  DecodeListModel.hpp
  WaterfallItem.cpp
  WaterfallItem.hpp
  SpectrumItem.cpp
  SpectrumItem.hpp
  CountryDatabase.cpp CountryDatabase.hpp StationStore.cpp StationStore.hpp StationStoreQrz.cpp StationStoreImport.cpp QrzLogbook.cpp QrzLogbook.hpp
  SecretStore.cpp SecretStore.hpp OperatingAids.cpp OperatingAids.hpp NtpClock.cpp NtpClock.hpp
  HeardMe.cpp HeardMe.hpp LotwUsers.cpp LotwUsers.hpp DxCluster.cpp DxCluster.hpp AlertSound.cpp AlertSound.hpp
  SuperCheckPartial.cpp SuperCheckPartial.hpp
  CwReceiver.cpp CwReceiver.hpp CwModelAssets.cpp CwModelAssets.hpp
  TextModeReceiver.cpp TextModeReceiver.hpp RttyReceiver.cpp RttyReceiver.hpp
  CwTransmitter.cpp CwTransmitter.hpp KeyboardOperator.cpp KeyboardOperator.hpp
  RttyKeyerTransmitter.cpp RttyKeyerTransmitter.hpp)
qt_add_qml_module(shdigi_app
  URI ShDigi
  VERSION 1.0
  QML_FILES qml/Main.qml)
target_link_libraries(shdigi_app PRIVATE
  shdigi_core shdigi_cw shdigi_rtty shdigi_decoder shdigi_ftx shdigi_radio_k4_qt shdigi_wsjt_udp
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Quick Qt6::QuickControls2 Qt6::Sql Qt6::Multimedia ZLIB::ZLIB)
if(TARGET shdigi_radio_icom_usb)
  target_link_libraries(shdigi_app PRIVATE shdigi_radio_icom_usb)
  target_compile_definitions(shdigi_app PRIVATE SHDIGI_HAS_IC705_USB=1)
endif()
if(TARGET shdigi_radio_yaesu)
  target_link_libraries(shdigi_app PRIVATE shdigi_radio_yaesu)
endif()
if(APPLE)
  target_link_libraries(shdigi_app PRIVATE "-framework Security" "-framework CoreFoundation")
elseif(WIN32)
  target_link_libraries(shdigi_app PRIVATE Advapi32)
endif()
qt_add_resources(shdigi_app country_data PREFIX "/countries" BASE data
  FILES data/cty.csv data/country-files-copyright.txt)
qt_add_resources(shdigi_app legal PREFIX "/legal" BASE ${PROJECT_SOURCE_DIR}
  FILES ${PROJECT_SOURCE_DIR}/NOTICE)
qt_add_resources(shdigi_app app_icons PREFIX "/icons" BASE resources/icons
  FILES resources/icons/shDigital-256.png)

if(APPLE AND NOT IOS)
  set_source_files_properties(resources/icons/shDigital.icns PROPERTIES
    MACOSX_PACKAGE_LOCATION "Resources")
  target_sources(shdigi_app PRIVATE resources/icons/shDigital.icns)
endif()
if(WIN32)
  target_sources(shdigi_app PRIVATE resources/app_icon.rc)
endif()

set_target_properties(shdigi_app PROPERTIES
  MACOSX_BUNDLE TRUE
  MACOSX_BUNDLE_BUNDLE_NAME "shDigital"
  MACOSX_BUNDLE_ICON_FILE "shDigital.icns"
  MACOSX_BUNDLE_GUI_IDENTIFIER "com.aa5sh.shdigital"
  MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
  WIN32_EXECUTABLE TRUE)

if(IOS)
  target_sources(shdigi_app PRIVATE IosIdleTimer.hpp IosIdleTimer.mm IosShare.hpp IosShare.mm)
  set_source_files_properties(resources/Assets.xcassets PROPERTIES
    MACOSX_PACKAGE_LOCATION "Resources")
  target_sources(shdigi_app PRIVATE resources/Assets.xcassets)
  # Qt adds the selected storyboard to the bundle during target finalization.
  # Registering it separately would also retain Qt's default LaunchScreen and
  # make Xcode produce the same storyboardc output twice.
  set_target_properties(shdigi_app PROPERTIES
    QT_IOS_LAUNCH_SCREEN "${CMAKE_CURRENT_SOURCE_DIR}/resources/LaunchScreen.storyboard")
  # The radio paths use raw PCM audio, not FFmpeg playback/recording. Avoid
  # importing the static FFmpeg plugin and its external codec dependencies.
  qt_import_plugins(shdigi_app EXCLUDE Qt6::QFFmpegMediaPlugin)
  set_target_properties(shdigi_app PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info-ios.plist.in"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2"
    XCODE_ATTRIBUTE_SUPPORTED_PLATFORMS "iphoneos iphonesimulator")
  # FTX-1 USB CAT: iPadOS has no serial ports for apps, so the app bundles the
  # USBSerialDriver DriverKit extension (ios/usb-serial-driver). The script
  # builds it with the app's signing team and embeds it before signing.
  option(SHDIGI_IOS_USB_DRIVER "Bundle the USB radio DriverKit extension" ON)
  if(SHDIGI_IOS_USB_DRIVER)
    set_target_properties(shdigi_app PROPERTIES
      XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_SOURCE_DIR}/shDigital-ios.entitlements")
    add_custom_command(TARGET shdigi_app POST_BUILD
      COMMAND "${PROJECT_SOURCE_DIR}/scripts/embed-ios-usb-driver.sh" "${PROJECT_SOURCE_DIR}"
      COMMENT "Embedding the USB radio driver"
      VERBATIM)
  endif()
endif()
