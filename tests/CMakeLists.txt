# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(shdigi_core_tests core/TxRouteTests.cpp)
target_link_libraries(shdigi_core_tests PRIVATE shdigi_core)
add_test(NAME shdigi_core_tests COMMAND shdigi_core_tests)

add_executable(shdigi_audio_tests audio/PcmWindowAccumulatorTests.cpp)
target_link_libraries(shdigi_audio_tests PRIVATE shdigi_audio)
add_test(NAME shdigi_audio_tests COMMAND shdigi_audio_tests)

add_executable(shdigi_cw_tests cw/CwDecoderTests.cpp)
target_link_libraries(shdigi_cw_tests PRIVATE shdigi_cw)
add_test(NAME shdigi_cw_tests COMMAND shdigi_cw_tests)

add_executable(shdigi_keyboard_tests core/KeyboardTests.cpp)
target_link_libraries(shdigi_keyboard_tests PRIVATE shdigi_core)
add_test(NAME shdigi_keyboard_tests COMMAND shdigi_keyboard_tests)

add_executable(shdigi_rtty_tests rtty/RttyDemodulatorTests.cpp)
target_link_libraries(shdigi_rtty_tests PRIVATE shdigi_rtty)
add_test(NAME shdigi_rtty_tests COMMAND shdigi_rtty_tests)

add_executable(shdigi_k4_protocol_tests radios/k4/K4ProtocolTests.cpp)
target_link_libraries(shdigi_k4_protocol_tests PRIVATE shdigi_radio_k4)
add_test(NAME shdigi_k4_protocol_tests COMMAND shdigi_k4_protocol_tests)

if(TARGET shdigi_radio_icom)
  add_executable(shdigi_icom_tx_readback_tests radios/icom/IcomTxReadbackTests.cpp)
  target_link_libraries(shdigi_icom_tx_readback_tests PRIVATE shdigi_radio_icom)
  add_test(NAME shdigi_icom_tx_readback_tests COMMAND shdigi_icom_tx_readback_tests)
  add_executable(shdigi_icom_tx_session_tests radios/icom/IcomTxSessionGuardTests.cpp)
  target_link_libraries(shdigi_icom_tx_session_tests PRIVATE shdigi_radio_icom)
  add_test(NAME shdigi_icom_tx_session_tests COMMAND shdigi_icom_tx_session_tests)
  add_executable(shdigi_icom_tx_audio_tests radios/icom/IcomTxAudioStreamTests.cpp)
  target_link_libraries(shdigi_icom_tx_audio_tests PRIVATE shdigi_radio_icom shdigi_ftx)
  add_test(NAME shdigi_icom_tx_audio_tests COMMAND shdigi_icom_tx_audio_tests)
  add_executable(shdigi_icom_protocol_tests
    radios/icom/IcomProtocolTests.cpp)
  target_link_libraries(shdigi_icom_protocol_tests PRIVATE shdigi_radio_icom)
  add_test(NAME shdigi_icom_protocol_tests COMMAND shdigi_icom_protocol_tests)
endif()

if(TARGET shdigi_radio_k4_audio)
  add_executable(shdigi_k4_audio_tests radios/k4/K4AudioDecoderTests.cpp)
  target_link_libraries(shdigi_k4_audio_tests PRIVATE shdigi_radio_k4_audio)
  add_test(NAME shdigi_k4_audio_tests COMMAND shdigi_k4_audio_tests)

  add_executable(shdigi_k4_tx_audio_tests
    radios/k4/K4TxAudioPacketizerTests.cpp)
  target_link_libraries(shdigi_k4_tx_audio_tests PRIVATE
    shdigi_ftx shdigi_radio_k4_audio)
  add_test(NAME shdigi_k4_tx_audio_tests COMMAND shdigi_k4_tx_audio_tests)
endif()

if(TARGET shdigi_radio_k4_qt)
  add_executable(shdigi_ic705_transmit_tests radios/icom/IC705TransmitSessionTests.cpp)
  target_include_directories(shdigi_ic705_transmit_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/src/radios/k4/src")
  target_link_libraries(shdigi_ic705_transmit_tests PRIVATE
    shdigi_radio_k4_qt Qt6::Test Qt6::Network)
  add_test(NAME shdigi_ic705_transmit_tests COMMAND shdigi_ic705_transmit_tests
    -o -,txt -o "${CMAKE_CURRENT_BINARY_DIR}/shdigi_ic705_transmit_tests.txt,txt")
  # These suites exercise real-time transmit deadlines over loopback UDP.
  set_tests_properties(shdigi_ic705_transmit_tests PROPERTIES LABELS realtime RUN_SERIAL ON)
  add_executable(shdigi_ic705_network_tests radios/icom/IC705NetworkSessionTests.cpp)
  target_link_libraries(shdigi_ic705_network_tests PRIVATE
    shdigi_radio_k4_qt Qt6::Test Qt6::Network)
  add_test(NAME shdigi_ic705_network_tests COMMAND shdigi_ic705_network_tests)
  add_executable(shdigi_k4_network_tests radios/k4/K4NetworkSessionTests.cpp)
  target_link_libraries(shdigi_k4_network_tests PRIVATE
    shdigi_radio_k4_qt Qt6::Test Qt6::Network)
  add_test(NAME shdigi_k4_network_tests COMMAND shdigi_k4_network_tests)
endif()

if(TARGET shdigi_wsjt_udp)
  add_executable(shdigi_wsjt_udp_tests interoperability/WsjtMessageCodecTests.cpp)
  target_link_libraries(shdigi_wsjt_udp_tests PRIVATE shdigi_wsjt_udp Qt6::Core Qt6::Network)
  add_test(NAME shdigi_wsjt_udp_tests COMMAND shdigi_wsjt_udp_tests)
  add_executable(shdigi_psk_reporter_tests interoperability/PskReporterTests.cpp)
  target_link_libraries(shdigi_psk_reporter_tests PRIVATE shdigi_wsjt_udp Qt6::Core Qt6::Network)
  add_test(NAME shdigi_psk_reporter_tests COMMAND shdigi_psk_reporter_tests)
endif()

if(TARGET shdigi_decoder)
  add_executable(shdigi_ftx_message_tests ftx/MessageEncoderTests.cpp)
  target_link_libraries(shdigi_ftx_message_tests PRIVATE shdigi_ftx)
  add_test(NAME shdigi_ftx_message_tests COMMAND shdigi_ftx_message_tests)

  add_executable(shdigi_ftx_waveform_tests ftx/WaveformGeneratorTests.cpp)
  target_link_libraries(shdigi_ftx_waveform_tests PRIVATE
    shdigi_ftx shdigi_decoder ShDigiDecoderCore)
  add_test(NAME shdigi_ftx_waveform_tests COMMAND shdigi_ftx_waveform_tests)

  add_executable(shdigi_decoder_wrapper_tests decoder/DecoderWrapperTests.cpp)
  target_link_libraries(shdigi_decoder_wrapper_tests PRIVATE shdigi_decoder)
  add_test(NAME shdigi_decoder_wrapper_tests COMMAND shdigi_decoder_wrapper_tests)
  if(TARGET shdigi_ftx)
    # Manual AP decoding calibration (sensitivity gain and false decodes).
    add_executable(shdigi_ap_calibration decoder/ApCalibration.cpp)
    target_link_libraries(shdigi_ap_calibration PRIVATE shdigi_decoder shdigi_ftx)
    add_executable(shdigi_ap_decode_tests decoder/ApDecodeTests.cpp)
    target_link_libraries(shdigi_ap_decode_tests PRIVATE shdigi_decoder shdigi_ftx)
    add_test(NAME shdigi_ap_decode_tests COMMAND shdigi_ap_decode_tests)
    add_executable(shdigi_previous_period_tests decoder/PreviousPeriodTests.cpp)
    target_link_libraries(shdigi_previous_period_tests PRIVATE shdigi_decoder)
    add_test(NAME shdigi_previous_period_tests COMMAND shdigi_previous_period_tests)
  endif()

  if(TARGET shdigi_radio_k4_audio)
    add_executable(shdigi_k4_dual_decode_tests
      decoder/K4DualDecodePipelineTests.cpp)
    target_link_libraries(shdigi_k4_dual_decode_tests PRIVATE shdigi_decoder)
    add_test(NAME shdigi_k4_dual_decode_tests
      COMMAND shdigi_k4_dual_decode_tests)
  endif()

  set(SHDIGI_REFERENCE_FT8_WAV
      "${CMAKE_CURRENT_SOURCE_DIR}/last-received-main-ft8.wav")
  set(SHDIGI_REFERENCE_FT4_WAV
      "${CMAKE_CURRENT_SOURCE_DIR}/last-received-sub-ft4.wav")
  if(EXISTS "${SHDIGI_REFERENCE_FT8_WAV}" AND
     EXISTS "${SHDIGI_REFERENCE_FT4_WAV}")
    add_test(NAME shdigi_decoder_recorded_corpus
      COMMAND ${CMAKE_COMMAND}
        -DDECODER=$<TARGET_FILE:shdigi_decode_wav>
        -DFT8_WAV=${SHDIGI_REFERENCE_FT8_WAV}
        -DFT4_WAV=${SHDIGI_REFERENCE_FT4_WAV}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/DecoderCorpusSmoke.cmake)
    set_tests_properties(shdigi_decoder_recorded_corpus PROPERTIES TIMEOUT 90)
  endif()
endif()

if(TARGET shdigi_app)
  add_executable(shdigi_display_tests app/DisplayTests.cpp
    ../src/app/AppController.cpp ../src/app/AppController.hpp
    ../src/app/DecodeListModel.cpp ../src/app/DecodeListModel.hpp
    ../src/app/WaterfallItem.cpp ../src/app/WaterfallItem.hpp
    ../src/app/SpectrumItem.cpp ../src/app/SpectrumItem.hpp
    ../src/app/CountryDatabase.cpp ../src/app/CountryDatabase.hpp
    ../src/app/StationStore.cpp ../src/app/StationStore.hpp ../src/app/StationStoreQrz.cpp ../src/app/StationStoreImport.cpp ../src/app/QrzLogbook.cpp ../src/app/QrzLogbook.hpp
    ../src/app/SecretStore.cpp ../src/app/SecretStore.hpp
    ../src/app/OperatingAids.cpp ../src/app/OperatingAids.hpp
    ../src/app/NtpClock.cpp ../src/app/NtpClock.hpp
    ../src/app/HeardMe.cpp ../src/app/HeardMe.hpp ../src/app/LotwUsers.cpp ../src/app/LotwUsers.hpp
    ../src/app/DxCluster.cpp ../src/app/DxCluster.hpp
    ../src/app/SuperCheckPartial.cpp ../src/app/SuperCheckPartial.hpp
    ../src/app/AlertSound.cpp ../src/app/AlertSound.hpp
    ../src/app/CwReceiver.cpp ../src/app/CwReceiver.hpp
    ../src/app/CwModelAssets.cpp ../src/app/CwModelAssets.hpp
    ../src/app/TextModeReceiver.cpp ../src/app/TextModeReceiver.hpp
    ../src/app/RttyReceiver.cpp ../src/app/RttyReceiver.hpp
    ../src/app/CwTransmitter.cpp ../src/app/CwTransmitter.hpp
    ../src/app/RttyKeyerTransmitter.cpp ../src/app/RttyKeyerTransmitter.hpp
    ../src/app/KeyboardOperator.cpp ../src/app/KeyboardOperator.hpp)
  target_include_directories(shdigi_display_tests PRIVATE ../src/app)
  if(APPLE)
    target_link_libraries(shdigi_display_tests PRIVATE "-framework Security" "-framework CoreFoundation")
  elseif(WIN32)
    target_link_libraries(shdigi_display_tests PRIVATE Advapi32)
  endif()
  target_compile_definitions(shdigi_display_tests PRIVATE
    SHDIGI_MAIN_QML="${PROJECT_SOURCE_DIR}/src/app/qml/Main.qml")
  target_link_libraries(shdigi_display_tests PRIVATE shdigi_core shdigi_cw shdigi_rtty shdigi_decoder
    shdigi_ftx shdigi_radio_k4_qt shdigi_radio_yaesu shdigi_wsjt_udp Qt6::Core Qt6::Gui
    Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Test Qt6::Sql Qt6::Multimedia ZLIB::ZLIB)
  qt_add_resources(shdigi_display_tests legal_test PREFIX "/legal"
    BASE ${PROJECT_SOURCE_DIR} FILES ${PROJECT_SOURCE_DIR}/NOTICE)
  qt_add_resources(shdigi_display_tests country_data_test PREFIX "/countries"
    BASE ../src/app/data FILES ../src/app/data/cty.csv)
  # Keep a report even when the Windows runner does not capture QtTest stdout.
  add_test(NAME shdigi_display_tests COMMAND shdigi_display_tests
    -o -,txt -o "${CMAKE_CURRENT_BINARY_DIR}/shdigi_display_tests.txt,txt")
  set_tests_properties(shdigi_display_tests PROPERTIES
    LABELS realtime RUN_SERIAL ON
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;SHDIGI_SECRET_STORE=memory")
endif()

if(TARGET shdigi_app)
  add_executable(shdigi_operating_aids_tests app/OperatingAidsTests.cpp
    ../src/app/OperatingAids.cpp ../src/app/OperatingAids.hpp)
  target_include_directories(shdigi_operating_aids_tests PRIVATE ../src/app)
  target_link_libraries(shdigi_operating_aids_tests PRIVATE shdigi_decoder shdigi_core Qt6::Core Qt6::Test)
  add_test(NAME shdigi_operating_aids_tests COMMAND shdigi_operating_aids_tests)
  # Talks only to a local stand-in server on the loopback interface.
  add_executable(shdigi_ntp_clock_tests app/NtpClockTests.cpp
    ../src/app/NtpClock.cpp ../src/app/NtpClock.hpp)
  target_include_directories(shdigi_ntp_clock_tests PRIVATE ../src/app)
  target_link_libraries(shdigi_ntp_clock_tests PRIVATE Qt6::Core Qt6::Network Qt6::Test)
  add_test(NAME shdigi_ntp_clock_tests COMMAND shdigi_ntp_clock_tests)
  # Talks only to a local stand-in cluster node on the loopback interface.
  add_executable(shdigi_dx_cluster_tests app/DxClusterTests.cpp
    ../src/app/DxCluster.cpp ../src/app/DxCluster.hpp)
  target_include_directories(shdigi_dx_cluster_tests PRIVATE ../src/app)
  target_link_libraries(shdigi_dx_cluster_tests PRIVATE Qt6::Core Qt6::Network Qt6::Test)
  add_test(NAME shdigi_dx_cluster_tests COMMAND shdigi_dx_cluster_tests)
endif()

add_executable(shdigi_qso_sequencer_tests core/QsoSequencerTests.cpp)
target_link_libraries(shdigi_qso_sequencer_tests PRIVATE shdigi_core)
add_test(NAME shdigi_qso_sequencer_tests COMMAND shdigi_qso_sequencer_tests)

if(TARGET shdigi_app)
  add_executable(shdigi_station_services_tests app/StationServicesTests.cpp
    ../src/app/CountryDatabase.cpp ../src/app/CountryDatabase.hpp
    ../src/app/StationStore.cpp ../src/app/StationStore.hpp ../src/app/StationStoreQrz.cpp ../src/app/StationStoreImport.cpp ../src/app/QrzLogbook.cpp ../src/app/QrzLogbook.hpp
    ../src/app/HeardMe.cpp ../src/app/HeardMe.hpp
    ../src/app/SecretStore.cpp ../src/app/SecretStore.hpp)
  target_include_directories(shdigi_station_services_tests PRIVATE ../src/app)
  if(APPLE)
    target_link_libraries(shdigi_station_services_tests PRIVATE "-framework Security" "-framework CoreFoundation")
  elseif(WIN32)
    target_link_libraries(shdigi_station_services_tests PRIVATE Advapi32)
  endif()
  target_link_libraries(shdigi_station_services_tests PRIVATE
    Qt6::Core Qt6::Network Qt6::Sql Qt6::Test ZLIB::ZLIB)
  qt_add_resources(shdigi_station_services_tests country_data_services PREFIX "/countries"
    BASE ../src/app/data FILES ../src/app/data/cty.csv)
  add_test(NAME shdigi_station_services_tests COMMAND shdigi_station_services_tests)
  set_tests_properties(shdigi_station_services_tests PROPERTIES
    ENVIRONMENT "SHDIGI_SECRET_STORE=memory")
endif()

if(TARGET shdigi_radio_icom_usb)
  add_executable(shdigi_ic705_usb_tests radios/icom/IC705UsbSessionTests.cpp)
  target_link_libraries(shdigi_ic705_usb_tests PRIVATE shdigi_radio_icom_usb Qt6::Test)
  add_test(NAME shdigi_ic705_usb_tests COMMAND shdigi_ic705_usb_tests)
  # Real-time CI-V replies and transmit pacing.
  set_tests_properties(shdigi_ic705_usb_tests PROPERTIES LABELS realtime RUN_SERIAL ON)
endif()

if(TARGET shdigi_radio_yaesu AND TARGET shdigi_decoder)
  add_executable(shdigi_ftx1_session_tests radios/yaesu/FTX1SessionTests.cpp)
  target_link_libraries(shdigi_ftx1_session_tests PRIVATE shdigi_radio_yaesu shdigi_decoder shdigi_ftx Qt6::Test)
  add_test(NAME shdigi_ftx1_session_tests COMMAND shdigi_ftx1_session_tests)
endif()

if(TARGET shdigi_radio_yaesu)
  add_executable(shdigi_ftx1_transmit_tests radios/yaesu/FTX1TransmitTests.cpp)
  target_link_libraries(shdigi_ftx1_transmit_tests PRIVATE shdigi_radio_yaesu Qt6::Test)
  add_test(NAME shdigi_ftx1_transmit_tests COMMAND shdigi_ftx1_transmit_tests)
endif()

add_executable(shdigi_hound_tests core/HoundTests.cpp)
target_link_libraries(shdigi_hound_tests PRIVATE shdigi_core)
add_test(NAME shdigi_hound_tests COMMAND shdigi_hound_tests)
if(TARGET shdigi_decoder)
  add_executable(shdigi_standard_exchange_unpack_tests
    decoder/StandardExchangeUnpackTests.cpp)
  target_link_libraries(shdigi_standard_exchange_unpack_tests PRIVATE
    shdigi_ftx ShDigiDecoderCore)
  add_test(NAME shdigi_standard_exchange_unpack_tests
    COMMAND shdigi_standard_exchange_unpack_tests)
  add_executable(shdigi_hound_codec_tests decoder/HoundCodecTests.cpp)
  target_link_libraries(shdigi_hound_codec_tests PRIVATE shdigi_decoder shdigi_ftx ShDigiDecoderCore)
  add_test(NAME shdigi_hound_codec_tests COMMAND shdigi_hound_codec_tests)
  add_executable(shdigi_contest_codec_tests decoder/ContestCodecTests.cpp)
  target_link_libraries(shdigi_contest_codec_tests PRIVATE shdigi_ftx ShDigiDecoderCore)
  add_test(NAME shdigi_contest_codec_tests COMMAND shdigi_contest_codec_tests)
endif()
