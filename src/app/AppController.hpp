// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "DecodeListModel.hpp"
#include "CwReceiver.hpp"
#include "RttyReceiver.hpp"
#include "CwTransmitter.hpp"
#include "RttyKeyerTransmitter.hpp"
#include "KeyboardOperator.hpp"
#include "CountryDatabase.hpp"
#include "StationStore.hpp"
#include "AlertSound.hpp"
#include "DxCluster.hpp"
#include "HeardMe.hpp"
#include "LotwUsers.hpp"
#include "SuperCheckPartial.hpp"
#include "NtpClock.hpp"
#include "OperatingAids.hpp"
#include "shdigi/core/QsoMessagePlan.hpp"
#include "shdigi/core/QsoSequencer.hpp"
#include "shdigi/core/HoundSequencer.hpp"
#include "shdigi/core/TxSequencer.hpp"
#include "shdigi/core/TxSafetyArbiter.hpp"
#include "shdigi/core/TxAudioLevel.hpp"
#include "shdigi/core/RadioAdapter.hpp"
#include "shdigi/decoder/K4DualDecodePipeline.hpp"
#include "shdigi/interoperability/WsjtUdpReporter.hpp"
#include "shdigi/interoperability/PskReporter.hpp"
#include "shdigi/radios/RadioAdapterRegistry.hpp"
#include "shdigi/radios/k4/K4TxAudioPacketizer.hpp"

#include <QObject>
#include <QHash>
#include <QStringList>
#include <QVariantList>
#include <QTimer>
#include <QElapsedTimer>

#include <future>
#include <memory>
#include <vector>

class AppController final : public QObject {
  friend class DisplayTests;
  Q_OBJECT
  Q_PROPERTY(StationStore* stationStore READ stationStore CONSTANT)
  Q_PROPERTY(CountryDatabase* countries READ countries CONSTANT)
  Q_PROPERTY(bool profileEditable READ profileEditable NOTIFY connectionStateChanged)
  Q_PROPERTY(QString savedPassword READ savedPassword NOTIFY profileChanged)
  Q_PROPERTY(QString selectedCountry READ selectedCountry NOTIFY selectionChanged)
  Q_PROPERTY(QVariantMap qsoLogDraft READ qsoLogDraft NOTIFY logDraftChanged)
  Q_PROPERTY(QVariantMap profileLayout READ profileLayout NOTIFY profileChanged)
  Q_PROPERTY(QString savedMainMode READ savedMainMode NOTIFY profileChanged)
  Q_PROPERTY(QString savedSubMode READ savedSubMode NOTIFY profileChanged)
  Q_PROPERTY(QString savedHost READ savedHost NOTIFY profileChanged)
  Q_PROPERTY(int savedPort READ savedPort NOTIFY profileChanged)
  Q_PROPERTY(QString connectionState READ connectionState NOTIFY connectionStateChanged)
  Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
  Q_PROPERTY(bool connected READ connected NOTIFY connectionStateChanged)
  Q_PROPERTY(QString mainFrequency READ mainFrequency NOTIFY radioStateChanged)
  Q_PROPERTY(QString subFrequency READ subFrequency NOTIFY radioStateChanged)
  Q_PROPERTY(QString radioOperationStatus READ radioOperationStatus NOTIFY radioStateChanged)
  Q_PROPERTY(QString mainRadioMode READ mainRadioMode NOTIFY radioStateChanged)
  Q_PROPERTY(QString subRadioMode READ subRadioMode NOTIFY radioStateChanged)
  Q_PROPERTY(int audioPackets READ audioPackets NOTIFY streamHealthChanged)
  Q_PROPERTY(int droppedPackets READ droppedPackets NOTIFY streamHealthChanged)
  Q_PROPERTY(QString decodeTiming READ decodeTiming NOTIFY streamHealthChanged)
  Q_PROPERTY(QString decodeTimingDetail READ decodeTimingDetail NOTIFY streamHealthChanged)
  Q_PROPERTY(int decodeBatches READ decodeBatches NOTIFY streamHealthChanged)
  Q_PROPERTY(int droppedDecodeWindows READ droppedDecodeWindows NOTIFY streamHealthChanged)
  Q_PROPERTY(QString clockStatus READ clockStatus NOTIFY streamHealthChanged)
  Q_PROPERTY(int clockState READ clockState NOTIFY streamHealthChanged)
  Q_PROPERTY(QVariantList callers READ callers NOTIFY callersChanged)
  Q_PROPERTY(int callerPolicy READ callerPolicy NOTIFY operatingSettingsChanged)
  Q_PROPERTY(int txWatchdogMinutes READ txWatchdogMinutes NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool lotwEnabled READ lotwEnabled NOTIFY operatingSettingsChanged)
  Q_PROPERTY(QString lotwStatus READ lotwStatus NOTIFY lotwChanged)
  Q_PROPERTY(bool heardMeEnabled READ heardMeEnabled WRITE setHeardMeEnabled NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool pskReporterEnabled READ pskReporterEnabled NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool dxClusterEnabled READ dxClusterEnabled NOTIFY operatingSettingsChanged)
  Q_PROPERTY(QString dxClusterHost READ dxClusterHost NOTIFY operatingSettingsChanged)
  Q_PROPERTY(int dxClusterPort READ dxClusterPort NOTIFY operatingSettingsChanged)
  Q_PROPERTY(QString dxClusterStatus READ dxClusterStatus NOTIFY dxClusterStatusChanged)
  Q_PROPERTY(int clusterRevision READ clusterRevision NOTIFY clusterSpotsChanged)
  Q_PROPERTY(QString selectedWorkedNote READ selectedWorkedNote NOTIFY workedNoteChanged)
  Q_PROPERTY(QString stationCallsign READ stationCallsign NOTIFY stationIdentityChanged)
  Q_PROPERTY(QString stationGrid READ stationGrid NOTIFY stationIdentityChanged)
  Q_PROPERTY(bool decodeSelected READ decodeSelected NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedReceiver READ selectedReceiver NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedTarget READ selectedTarget NOTIFY selectionChanged)
  Q_PROPERTY(int mainTxAudioFrequency READ mainTxAudioFrequency NOTIFY audioFrequencyChanged)
  Q_PROPERTY(int subTxAudioFrequency READ subTxAudioFrequency NOTIFY audioFrequencyChanged)
  Q_PROPERTY(int mainRxAudioFrequency READ mainRxAudioFrequency NOTIFY audioFrequencyChanged)
  Q_PROPERTY(int subRxAudioFrequency READ subRxAudioFrequency NOTIFY audioFrequencyChanged)
  Q_PROPERTY(QString selectedMessage READ selectedMessage NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedDialFrequency READ selectedDialFrequency NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedAudioFrequency READ selectedAudioFrequency NOTIFY selectionChanged)
  Q_PROPERTY(QString selectedTxRoute READ selectedTxRoute NOTIFY selectionChanged)
  Q_PROPERTY(QStringList qsoMessages READ qsoMessages NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(int qsoMessageIndex READ qsoMessageIndex NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(QString selectedQsoMessage READ selectedQsoMessage NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(bool houndMode READ houndMode WRITE setHoundMode NOTIFY qsoMessagePlanChanged)
  // A call heard sending Fox (DXpedition) messages while we are in normal
  // mode: offer to switch to Hound. Empty when there is nothing to offer.
  Q_PROPERTY(QString foxSuggestion READ foxSuggestion NOTIFY foxSuggestionChanged)
  Q_PROPERTY(bool automaticQso READ automaticQso NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(bool callingCq READ callingCq NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(bool autoReply READ autoReply NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(bool transmitRequested READ transmitRequested NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(bool replyListening READ replyListening NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(QString qsoSequenceStatus READ qsoSequenceStatus NOTIFY qsoMessagePlanChanged)
  Q_PROPERTY(bool txPreviewRunning READ txPreviewRunning NOTIFY txPreviewChanged)
  Q_PROPERTY(QString txPreviewStatus READ txPreviewStatus NOTIFY txPreviewChanged)
  Q_PROPERTY(bool routeTestRunning READ routeTestRunning NOTIFY routeTestChanged)
  Q_PROPERTY(QString routeTestStatus READ routeTestStatus NOTIFY routeTestChanged)
  Q_PROPERTY(QString txSafetyStatus READ txSafetyStatus NOTIFY txSafetyChanged)
  Q_PROPERTY(bool txSafetyArmed READ txSafetyArmed NOTIFY txSafetyChanged)
  Q_PROPERTY(QString benchSafetyStatus READ benchSafetyStatus NOTIFY benchSafetyChanged)
  Q_PROPERTY(bool benchCanConfirm READ benchCanConfirm NOTIFY benchSafetyChanged)
  Q_PROPERTY(bool benchConfirmed READ benchConfirmed NOTIFY benchSafetyChanged)
  Q_PROPERTY(bool benchTransmitRunning READ benchTransmitRunning NOTIFY txPreviewChanged)
  Q_PROPERTY(int txAudioLevel READ txAudioLevel NOTIFY txAudioLevelChanged)
  Q_PROPERTY(int ic705AlcLimit READ ic705AlcLimit NOTIFY txAudioLevelChanged)
  Q_PROPERTY(bool ic705ManualLevelTest READ ic705ManualLevelTest NOTIFY txPreviewChanged)
  Q_PROPERTY(QString txFeedbackStatus READ txFeedbackStatus NOTIFY displayChanged)
  Q_PROPERTY(QString txAlcStatus READ txAlcStatus NOTIFY txAudioLevelChanged)
  Q_PROPERTY(QString onAirSafetyStatus READ onAirSafetyStatus NOTIFY onAirSafetyChanged)
  Q_PROPERTY(bool onAirCanConfirm READ onAirCanConfirm NOTIFY onAirSafetyChanged)
  Q_PROPERTY(bool onAirConfirmed READ onAirConfirmed NOTIFY onAirSafetyChanged)
  Q_PROPERTY(QString txWorkflowAction READ txWorkflowAction NOTIFY txWorkflowChanged)
  Q_PROPERTY(QString txWorkflowStatus READ txWorkflowStatus NOTIFY txWorkflowChanged)
  Q_PROPERTY(bool txCalibrationCurrent READ txCalibrationCurrent NOTIFY txWorkflowChanged)
  Q_PROPERTY(int callAttempts READ callAttempts NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool wsjtUdpEnabled READ wsjtUdpEnabled NOTIFY wsjtUdpSettingsChanged)
  Q_PROPERTY(QString wsjtUdpHost READ wsjtUdpHost NOTIFY wsjtUdpSettingsChanged)
  Q_PROPERTY(int wsjtUdpPort READ wsjtUdpPort NOTIFY wsjtUdpSettingsChanged)
  Q_PROPERTY(bool wsjtUdpRemoteTx READ wsjtUdpRemoteTx NOTIFY wsjtUdpSettingsChanged)
  Q_PROPERTY(bool apDecoding READ apDecoding NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool ntpClockCheck READ ntpClockCheck NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool decodeLog READ decodeLog NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool workNextCaller READ workNextCaller NOTIFY operatingSettingsChanged)
  Q_PROPERTY(bool cqClearFrequency READ cqClearFrequency NOTIFY operatingSettingsChanged)
  // 0 none, 1 ARRL Field Day, 2 RTTY Roundup (shdigi::FtxContest).
  Q_PROPERTY(int contest READ contest NOTIFY operatingSettingsChanged)
  Q_PROPERTY(QString contestName READ contestName NOTIFY operatingSettingsChanged)
  Q_PROPERTY(QString fieldDayExchange READ fieldDayExchange NOTIFY operatingSettingsChanged)
  Q_PROPERTY(QString roundupExchange READ roundupExchange NOTIFY operatingSettingsChanged)
  Q_PROPERTY(QVariantMap wsjtHighlights READ wsjtHighlights NOTIFY wsjtHighlightsChanged)
  Q_PROPERTY(DecodeListModel* mainDecodes READ mainDecodes CONSTANT)
  Q_PROPERTY(DecodeListModel* subDecodes READ subDecodes CONSTANT)
  Q_PROPERTY(CwReceiver* mainCw READ mainCw CONSTANT)
  Q_PROPERTY(CwReceiver* subCw READ subCw CONSTANT)
  Q_PROPERTY(RttyReceiver* mainRtty READ mainRtty CONSTANT)
  Q_PROPERTY(RttyReceiver* subRtty READ subRtty CONSTANT)
  Q_PROPERTY(bool mainCwMode READ mainCwMode NOTIFY textModeChanged)
  Q_PROPERTY(bool subCwMode READ subCwMode NOTIFY textModeChanged)
  Q_PROPERTY(bool mainRttyMode READ mainRttyMode NOTIFY textModeChanged)
  Q_PROPERTY(KeyboardOperator* keyboard READ keyboard CONSTANT)
  Q_PROPERTY(bool cwTransmitting READ cwTransmitting NOTIFY cwTxChanged)
  Q_PROPERTY(QString cwTransmitStatus READ cwTransmitStatus NOTIFY cwTxChanged)
  Q_PROPERTY(bool radioInCwMode READ radioInCwMode NOTIFY cwTxChanged)
  Q_PROPERTY(bool cwKeyerAvailable READ cwKeyerAvailable NOTIFY cwTxChanged)
  Q_PROPERTY(bool rttyTransmitting READ rttyTransmitting NOTIFY rttyTxChanged)
  Q_PROPERTY(QString rttyTransmitStatus READ rttyTransmitStatus NOTIFY rttyTxChanged)
  Q_PROPERTY(bool radioInRttyTxMode READ radioInRttyTxMode NOTIFY rttyTxChanged)
  Q_PROPERTY(bool rttyTransmitAvailable READ rttyTransmitAvailable NOTIFY rttyTxChanged)
  Q_PROPERTY(QString rttyRadioModeLabel READ rttyRadioModeLabel NOTIFY rttyTxChanged)
  Q_PROPERTY(QString radioToneNote READ radioToneNote NOTIFY rttyTxChanged)
  Q_PROPERTY(QString scpStatus READ scpStatus NOTIFY scpChanged)
  Q_PROPERTY(bool subRttyMode READ subRttyMode NOTIFY textModeChanged)

  Q_PROPERTY(bool subEnabled READ subEnabled WRITE setSubEnabled NOTIFY displayChanged)
  Q_PROPERTY(bool supportsSubReceiver READ supportsSubReceiver NOTIFY profileChanged)
  Q_PROPERTY(bool ic705LevelTestAvailable READ ic705LevelTestAvailable NOTIFY profileChanged)
  Q_PROPERTY(bool txLevelTestAvailable READ txLevelTestAvailable NOTIFY profileChanged)
  Q_PROPERTY(bool transmitSupported READ transmitSupported NOTIFY connectionStateChanged)
  Q_PROPERTY(QVariantList mainMeterBars READ mainMeterBars NOTIFY displayChanged)
  Q_PROPERTY(QVariantList subMeterBars READ subMeterBars NOTIFY displayChanged)
  Q_PROPERTY(QString mainMeter READ mainMeter NOTIFY displayChanged)
  Q_PROPERTY(QString subMeter READ subMeter NOTIFY displayChanged)
 public:
  bool profileEditable() const;
  StationStore* stationStore() { return &stationStore_; }
  CountryDatabase* countries() { return &countries_; }
  QString savedPassword() const;
  QString selectedCountry() const;
  QString savedMainMode() const;
  QString savedSubMode() const;
  QVariantMap qsoLogDraft() const { return qsoLogDraft_; }
  QVariantMap profileLayout() const { return stationStore_.activeProfile().value("layout").toMap(); }
  int mainTxAudioFrequency() const { return hound_.active() && selectedMainReceiver_ ? selectedAudioFrequencyHz_ : mainTxAudioHz_; }
  int subTxAudioFrequency() const { return hound_.active() && !selectedMainReceiver_ ? selectedAudioFrequencyHz_ : subTxAudioHz_; }
  CwReceiver* mainCw() { return &mainCw_; }
  CwReceiver* subCw() { return &subCw_; }
  RttyReceiver* mainRtty() { return &mainRtty_; }
  KeyboardOperator* keyboard() { return &keyboard_; }
  bool cwTransmitting() const { return cwTx_.sending(); }
  // Empty when CW can be sent now; otherwise why not.
  QString cwTransmitStatus() const;
  bool radioInCwMode() const { return mainModeValue_ == 3 || mainModeValue_ == 7; }
  bool cwKeyerAvailable() const { return cwTx_.keyer() != nullptr; }
  // CW keyboard operation on Main (VFO A).
  Q_INVOKABLE bool sendCwText(const QString& text);
  Q_INVOKABLE bool sendCwMacro(int index);
  Q_INVOKABLE void stopCw();
  Q_INVOKABLE void setRadioCwMode();
  // RTTY keyboard operation on Main: the K4's own FSK encoder, or AFSK audio
  // through the radio's data mode (IC-705 USB-D, FTX-1 DATA-U).
  bool rttyTransmitting() const;
  QString rttyTransmitStatus() const;
  bool radioInRttyTxMode() const;
  bool rttyTransmitAvailable() const;
  QString rttyRadioModeLabel() const;
  // Where the CW/RTTY receive tones came from, for the panels.
  QString radioToneNote() const { return radioToneNote_; }
  QString scpStatus() const { return scp_.status(); }
  // How a word in CW/RTTY text reads as a callsign, for highlighting:
  // 0 not a callsign, 1 callsign-shaped, 2 listed in Super Check Partial,
  // 3 your own callsign.
  Q_INVOKABLE int callsignClass(const QString& word) const;
  Q_INVOKABLE bool sendRttyText(const QString& text);
  Q_INVOKABLE bool sendRttyMacro(int index);
  Q_INVOKABLE void stopRtty();
  Q_INVOKABLE void setRadioRttyMode();
  // Logs the keyboard-mode contact ("CW" or "RTTY"); then the next serial.
  Q_INVOKABLE bool logKeyboardQso(const QString& mode);
  RttyReceiver* subRtty() { return &subRtty_; }
  bool mainCwMode() const { return mainTextMode_ == TextMode::cw; }
  bool subCwMode() const { return subTextMode_ == TextMode::cw; }
  bool mainRttyMode() const { return mainTextMode_ == TextMode::rtty; }
  bool subRttyMode() const { return subTextMode_ == TextMode::rtty; }
  int mainRxAudioFrequency() const { return mainRxAudioHz_; }
  int subRxAudioFrequency() const { return subRxAudioHz_; }
  Q_INVOKABLE void setWaterfallFrequency(bool mainReceiver, int hz, bool transmit);
  Q_INVOKABLE QVariantList usbAudioInputs() const;
  Q_INVOKABLE QVariantList usbAudioOutputs() const;
  Q_INVOKABLE QVariantList catPorts() const;
  Q_INVOKABLE void connectRadio();
  Q_INVOKABLE bool selectRadioProfile(const QString& id);
  Q_INVOKABLE bool activateRadioProfile(const QString& id);
  Q_INVOKABLE QString saveRadioProfile(QVariantMap profile);
  Q_INVOKABLE bool deleteRadioProfile(const QString& id);
  Q_INVOKABLE void saveLayout(const QVariantMap& layout);
  Q_INVOKABLE bool saveQsoLog(QVariantMap entry);
  Q_INVOKABLE bool importAdifLog(const QUrl& file);
  bool transmitRequested() const { return requestedTxDeadline_ != 0; }
  bool callingCq() const { return operatingMode_ == OperatingMode::callingCq; }
  bool autoReply() const { return operatingMode_ == OperatingMode::autoReply; }
  bool houndMode() const { return houndMode_; }
  Q_INVOKABLE void setHoundMode(bool enabled);
  QString foxSuggestion() const { return foxSuggestion_; }
  Q_INVOKABLE void acceptFoxSuggestion();
  Q_INVOKABLE void dismissFoxSuggestion();
  bool replyListening() const { return houndMode_ ? hound_.active() : qsoSequencer_.listening(); }
  bool automaticQso() const { return houndMode_ ? hound_.active() : qsoSequencer_.automatic(); }
  QString decodeTiming() const { return mainDecodeTiming_ + (subEnabled_ ? " / " + subDecodeTiming_ : QString{}); }
  QString decodeTimingDetail() const { return mainDecodeTimingDetail_ + "\n" + subDecodeTimingDetail_; }
  QVariantList mainMeterBars() const { return meterBars(true); }
  QVariantList subMeterBars() const { return meterBars(false); }
  bool subEnabled() const { return subEnabled_; }
  bool supportsSubReceiver() const {
    return radioAdapter_->capabilities().hasReceiver("sub");
  }
  bool ic705LevelTestAvailable() const { return radioAdapter_->id() == "icom.ic705"; }
  bool txLevelTestAvailable() const {
    return radioAdapter_->id() == "icom.ic705" || radioAdapter_->id() == "yaesu.ftx1";
  }
  bool transmitSupported() const;
  void setSubEnabled(bool enabled);
  QString mainMeter() const { return meterText(true); }
  QString subMeter() const { return meterText(false); }
  explicit AppController(QObject* parent = nullptr, const QString& databasePath = {},
                         std::unique_ptr<shdigi::RadioEventSource> session = {});
  ~AppController() override;

  [[nodiscard]] QString savedHost() const;
  [[nodiscard]] int savedPort() const;
  [[nodiscard]] QString connectionState() const { return connectionState_; }
  [[nodiscard]] QString errorText() const { return errorText_; }
  [[nodiscard]] bool connected() const;
  [[nodiscard]] QString mainFrequency() const { return mainFrequency_; }
  [[nodiscard]] QString subFrequency() const { return subFrequency_; }
  [[nodiscard]] QString radioOperationStatus() const;
  [[nodiscard]] QString mainRadioMode() const { return mainRadioMode_; }
  [[nodiscard]] QString subRadioMode() const { return subRadioMode_; }
  [[nodiscard]] int audioPackets() const { return audioPackets_; }
  [[nodiscard]] int droppedPackets() const { return droppedPackets_; }
  [[nodiscard]] int decodeBatches() const { return decodeBatches_; }
  [[nodiscard]] int droppedDecodeWindows() const { return droppedDecodeWindows_; }
  [[nodiscard]] QString clockStatus() const { return clockHealth().text; }
  // 0 unknown, 1 ok, 2 warning, 3 fault (TX blocked).
  [[nodiscard]] int clockState() const { return static_cast<int>(clockHealth().state); }
  [[nodiscard]] bool ntpClockCheck() const { return ntpClockCheck_; }
  // Starts the NTP clock check when enabled (the app does at startup; tests
  // never reach a time server).
  void startClockCheck();
  // Writes log files in the app's data folder (the app does; tests do not):
  // sequence.log, QSO sequencing events (status, TX, replies, stops), and
  // ALL.TXT, every decode and transmission in WSJT-X's line format.
  void enableLogFiles(const QString& folder = {});
  [[nodiscard]] QString sequenceLogPath() const { return sequenceLogPath_; }
  [[nodiscard]] QString decodeLogPath() const { return decodeLogPath_; }
  [[nodiscard]] bool decodeLog() const { return decodeLog_; }
  [[nodiscard]] bool workNextCaller() const { return workNextCaller_; }
  [[nodiscard]] bool cqClearFrequency() const { return cqClearFrequency_; }
  [[nodiscard]] int contest() const { return static_cast<int>(contest_); }
  [[nodiscard]] QString contestName() const;
  [[nodiscard]] QString fieldDayExchange() const { return fieldDayExchange_; }
  [[nodiscard]] QString roundupExchange() const { return roundupExchange_; }
  // One ALL.TXT line: "261208_001730    14.074 Rx FT8    -12  0.2 1525 CQ K1ABC FN42".
  [[nodiscard]] static QString decodeLogLine(qint64 slotMilliseconds, quint64 dialHz, bool transmit,
                                             shdigi::DigitalMode mode, int snrDb, double deltaTimeSeconds,
                                             int audioHz, const QString& text);
  [[nodiscard]] QVariantList callers() const;
  [[nodiscard]] int callerPolicy() const { return static_cast<int>(callerPolicy_); }
  [[nodiscard]] int txWatchdogMinutes() const { return txWatchdogMinutes_; }
  [[nodiscard]] bool lotwEnabled() const { return lotwEnabled_; }
  [[nodiscard]] QString lotwStatus() const { return lotw_.status(); }
  [[nodiscard]] bool heardMeEnabled() const { return heardMeEnabled_; }
  void setHeardMeEnabled(bool enabled);
  [[nodiscard]] HeardMe& heardMe() { return heardMe_; }
  [[nodiscard]] bool pskReporterEnabled() const { return pskReporterEnabled_; }
  [[nodiscard]] bool dxClusterEnabled() const { return dxClusterEnabled_; }
  [[nodiscard]] QString dxClusterHost() const { return dxClusterHost_; }
  [[nodiscard]] int dxClusterPort() const { return dxClusterPort_; }
  [[nodiscard]] QString dxClusterStatus() const { return cluster_.status(); }
  [[nodiscard]] int clusterRevision() const { return clusterRevision_; }
  DxCluster& dxCluster() { return cluster_; }
  [[nodiscard]] QString selectedWorkedNote() const;
  // Network downloads deferred until the first frame is on screen.
  void startBackgroundUpdates();
  [[nodiscard]] QString stationCallsign() const { return stationCallsign_; }
  [[nodiscard]] QString stationGrid() const { return stationGrid_; }
  [[nodiscard]] bool decodeSelected() const { return decodeSelected_; }
  [[nodiscard]] QString selectedReceiver() const { return selectedReceiver_; }
  [[nodiscard]] QString selectedTarget() const { return selectedTarget_; }
  [[nodiscard]] QString selectedMessage() const { return selectedMessage_; }
  [[nodiscard]] QString selectedDialFrequency() const;
  [[nodiscard]] QString selectedAudioFrequency() const { return selectedAudioFrequency_; }
  [[nodiscard]] QString selectedTxRoute() const { return selectedTxRoute_; }
  [[nodiscard]] QStringList qsoMessages() const { return qsoMessages_; }
  [[nodiscard]] int qsoMessageIndex() const { return qsoMessageIndex_; }
  [[nodiscard]] QString selectedQsoMessage() const;
  [[nodiscard]] QString qsoSequenceStatus() const;
  [[nodiscard]] bool txPreviewRunning() const;
  [[nodiscard]] QString txPreviewStatus() const;
  [[nodiscard]] bool routeTestRunning() const;
  [[nodiscard]] QString routeTestStatus() const;
  [[nodiscard]] QString txSafetyStatus() const;
  [[nodiscard]] bool txSafetyArmed() const;
  [[nodiscard]] QString benchSafetyStatus() const;
  [[nodiscard]] bool benchCanConfirm() const;
  [[nodiscard]] bool benchConfirmed() const;
  [[nodiscard]] bool benchTransmitRunning() const { return txBenchPhysical_; }
  [[nodiscard]] int txAudioLevel() const { return txAudioLevelPercent_; }
  [[nodiscard]] int ic705AlcLimit() const { return ic705AlcLimitPercent_; }
  [[nodiscard]] bool ic705ManualLevelTest() const {
    return waveformTransmission_ && waveformTransmission_->calibration && !waveformTransmission_->autoFind && !waveformTransmission_->cancelled;
  }
  [[nodiscard]] QString txFeedbackStatus() const;
  [[nodiscard]] QString txAlcStatus() const;
  [[nodiscard]] double alcBarFraction(int raw) const;
  [[nodiscard]] QString onAirSafetyStatus() const;
  [[nodiscard]] bool onAirCanConfirm() const;
  [[nodiscard]] bool onAirConfirmed() const;
  [[nodiscard]] QString txWorkflowAction() const;
  [[nodiscard]] QString txWorkflowStatus() const;
  [[nodiscard]] bool txCalibrationCurrent() const;
  [[nodiscard]] int callAttempts() const { return maximumCallAttempts_; }
  [[nodiscard]] bool wsjtUdpEnabled() const { return wsjtUdpEnabled_; }
  [[nodiscard]] QString wsjtUdpHost() const { return wsjtUdpHost_; }
  [[nodiscard]] int wsjtUdpPort() const { return wsjtUdpPort_; }
  [[nodiscard]] bool wsjtUdpRemoteTx() const { return wsjtUdpRemoteTx_; }
  [[nodiscard]] bool apDecoding() const { return apDecoding_; }
  // A priori hypotheses for a receiver's next decode: this station's call,
  // and the QSO partner's, so their weak replies can still decode.
  [[nodiscard]] std::vector<shdigi::ApHypothesis> apHypotheses(bool mainReceiver,
                                                               shdigi::DigitalMode mode) const;
  // Callsign -> "#rrggbb" set by GridTracker/JTAlert HighlightCallsign.
  [[nodiscard]] QVariantMap wsjtHighlights() const { return wsjtHighlights_; }
  [[nodiscard]] DecodeListModel* mainDecodes() { return &mainDecodes_; }
  [[nodiscard]] DecodeListModel* subDecodes() { return &subDecodes_; }

  Q_INVOKABLE void connectK4(const QString& host, int port,
                             const QString& password,
                             const QString& mainMode,
                             const QString& subMode);
  Q_INVOKABLE void disconnectK4();
  Q_INVOKABLE void setMainDecodeMode(const QString& mode);
  Q_INVOKABLE void setSubDecodeMode(const QString& mode);
  Q_INVOKABLE void tuneReceiver(bool mainReceiver, const QString& frequency);
  // Tune so the signal at RF hz lands where the receiver listens: the CW
  // pitch, the RTTY centre, or the RX audio offset.
  Q_INVOKABLE void tuneToRf(bool mainReceiver, double hz);
  Q_INVOKABLE void setDxCluster(bool enabled, const QString& host, int port);
  // Cluster spots heard in the last half hour within [lowHz, highHz], as
  // {hz, label, color, tip} for the band spectrum; colour marks new DXCC
  // (pink), not yet worked on this band and mode (gold) or worked (grey).
  Q_INVOKABLE QVariantList clusterSpots(bool mainReceiver, double lowHz, double highHz);
  Q_INVOKABLE void setStationIdentity(const QString& callsign,
                                      const QString& grid);
  Q_INVOKABLE void setWsjtUdpSettings(bool enabled, const QString& host,
                                      int port);
  // Lets a Reply from GridTracker/JTAlert start a call, not just select it.
  Q_INVOKABLE void setWsjtUdpRemoteTx(bool allowed);
  Q_INVOKABLE void setApDecoding(bool enabled);
  Q_INVOKABLE void setNtpClockCheck(bool enabled);
  Q_INVOKABLE void setDecodeLog(bool enabled);
  Q_INVOKABLE void setWorkNextCaller(bool enabled);
  Q_INVOKABLE void setCqClearFrequency(bool enabled);
  // Returns an error for an invalid exchange (nothing is changed then).
  Q_INVOKABLE QString setContest(int contest, const QString& fieldDayExchange, const QString& roundupExchange);
  Q_INVOKABLE bool validContestExchange(int contest, const QString& exchange) const;
  // Moves Main TX to the clearest nearby spot among recent decodes.
  Q_INVOKABLE void moveToClearFrequency();
  // Shows ALL.TXT and sequence.log in Finder (Explorer on Windows).
  Q_INVOKABLE void openLogFolder() const;
  // The bundled NOTICE file, shown in the About box.
  Q_INVOKABLE QString noticeText() const;
  Q_INVOKABLE void setCallAttempts(int callAttempts);
  Q_INVOKABLE void selectDecode(bool mainReceiver, int row);
  Q_INVOKABLE void clearSelection();
  Q_INVOKABLE void setQsoMessageIndex(int index);
  Q_INVOKABLE void startTxPreview();
  Q_INVOKABLE void cancelTxPreview();
  Q_INVOKABLE void testSelectedRoute();
  Q_INVOKABLE void toggleTxSafetyArm();
  Q_INVOKABLE void haltTx();
  Q_INVOKABLE void prepareBenchTest();
  Q_INVOKABLE void confirmBenchTest();
  Q_INVOKABLE void startBenchTransmission();
  Q_INVOKABLE void startOnAirTransmission();
  Q_INVOKABLE void setTxAudioLevel(int percent);
  Q_INVOKABLE void prepareOnAir();
  Q_INVOKABLE void confirmOnAir();
  Q_INVOKABLE void callCq();
  Q_INVOKABLE void toggleAutoReply();
  Q_INVOKABLE void activateDecode(bool mainReceiver, int row);
  Q_INVOKABLE void prepareCq();
  Q_INVOKABLE void startTxWorkflow();
  Q_INVOKABLE void startIC705Calibration(int alcLimitPercent = 0, bool autoFind = true);
  // FTX-1: the same power-plateau search; the radio's own ALC guard applies.
  Q_INVOKABLE void startTxLevelTest(bool autoFind = true);
  Q_INVOKABLE void clearDecodes();
  Q_INVOKABLE void setOperatingAids(int callerPolicy, int txWatchdogMinutes,
                                    bool lotwEnabled, bool pskReporterEnabled);
  Q_INVOKABLE void workCaller(const QString& call);
  Q_INVOKABLE void playAlert();

 signals:
  void textModeChanged();
  void cwTxChanged();
  void rttyTxChanged();
  void scpChanged();
  void audioFrequencyChanged();
  void profileChanged();
  void logDraftChanged();
  void displayChanged();
  void spectrumReady(bool mainReceiver, const QVariantList& bins);
  // The radio's own panadapter. info: lowHz, highHz (the sweep), dialHz,
  // audioLowHz/audioHighHz (RF of the 0-3000 Hz audio display) and listenHz.
  void panadapterReady(bool mainReceiver, const QVariantMap& info,
                       const QVariantList& levels);
  void connectionStateChanged();
  void errorTextChanged();
  void foxSuggestionChanged();
  void radioStateChanged();
  void streamHealthChanged();
  void passwordConsumed();
  void selectionChanged();
  void stationIdentityChanged();
  void qsoMessagePlanChanged();
  void txPreviewChanged();
  void routeTestChanged();
  void txSafetyChanged();
  void benchSafetyChanged();
  void benchConfirmationRequested();
  void txAudioLevelChanged();
  void onAirSafetyChanged();
  void txWorkflowChanged();
  void wsjtUdpSettingsChanged();
  void wsjtHighlightsChanged();
  void operatingSettingsChanged();
  void dxClusterStatusChanged();
  void clusterSpotsChanged();
  void callersChanged();
  void lotwChanged();
  void workedNoteChanged();
  // Emitted for every decoded message so the UI can apply alert rules.
  void decodeReceived(const QString& text, bool newCall, bool newDxcc, bool newGrid);

 private:
  static std::optional<quint64> defaultDialFrequency(
      quint64 currentHz, shdigi::DigitalMode mode);
  void retuneForDecodeMode(bool mainReceiver);
  // selectDataMode: also switch the receiver to the FT8 data mode.
  void tuneDial(bool mainReceiver, const QString& frequency, bool selectDataMode);
  // Receive-only text modes replace FT8/FT4 slot decoding on that receiver.
  enum class TextMode { none, cw, rtty };
  static TextMode textModeFor(const QString& mode);
  void applyTextMode(bool mainReceiver, TextMode mode);
  void setDecodeMode(bool mainReceiver, const QString& mode);
  [[nodiscard]] QString decodeModeName(bool mainReceiver) const;
  // Non-empty when FT8/FT4 transmit would use a receiver in a text mode.
  [[nodiscard]] QString textModeTransmitBlock(bool mainReceiver) const;
  QString meterText(bool mainReceiver) const;
  QString lastRadioOperationStatus_;
  QVariantList meterBars(bool mainReceiver) const;
  void updateSpectrum(bool mainReceiver, const std::vector<float>& samples);
  QString mainDecodeTiming_{"M —"}, subDecodeTiming_{"S —"};
  QString mainDecodeTimingDetail_{"Main: no completed decode"};
  QString subDecodeTimingDetail_{"Sub: no completed decode"};
  bool subEnabled_{true};
  TextMode mainTextMode_{TextMode::none};
  TextMode subTextMode_{TextMode::none};
  CwReceiver mainCw_{QStringLiteral("main")};
  CwReceiver subCw_{QStringLiteral("sub")};
  RttyReceiver mainRtty_{QStringLiteral("main")};
  KeyboardOperator keyboard_;
  CwTransmitter cwTx_;
  RttyKeyerTransmitter rttyKeyerTx_;
  // AFSK text waiting for the current RTTY transmission to finish.
  QString rttyAfskQueue_;
  bool k4FskSelected_{false};
  // The radio's own receive tones (see RadioTelemetryUpdate).
  std::optional<int> radioCwPitchHz_, radioRttyMarkHz_, radioRttyShiftHz_, k4DataSubMode_;
  std::optional<bool> radioRttyMode_, radioRttySpaceAboveMark_;
  QString appliedRttyTones_;
  QString radioToneNote_;
  void applyRadioCwPitch(bool force);
  void applyRadioRttyTones(bool force);
  void updateRadioToneNote();
  bool sendKeyboardMacro(const QString& mode, int index);
  bool startRttyWaveform(const QString& text);
  // Preflight shared by FT8/FT4 and RTTY waveform transmissions. Empty when
  // transmission may start; otherwise the reason (empty text: no message).
  std::optional<QString> waveformPreflightFailure(const shdigi::TxSafetySnapshot& safety,
                                                  bool calibration);
  RttyReceiver subRtty_{QStringLiteral("sub")};
  int signalMain_{-1}, signalSub_{-1}, liveAlc_{-1};
  std::optional<double> mainSignalDbAboveS9_, subSignalDbAboveS9_;
  double livePower_{-1}, liveSwr_{-1};
  std::optional<double> ic705Alc_, ic705Swr_, ic705ForwardPower_;
  qint64 ic705AlcAt_{}, ic705SwrAt_{}, ic705ForwardPowerAt_{};
  struct AudioToRf { double offsetHz; double sign; };
  [[nodiscard]] AudioToRf audioToRf(bool main) const;
  [[nodiscard]] double listenAudioHz(bool main) const;
  void handlePanadapter(const shdigi::RadioPanadapterFrame& frame);
  qint64 mainPanadapterAt_{}, subPanadapterAt_{};
  qint64 mainSpectrumAt_{}, subSpectrumAt_{}, mainMeterAt_{}, subMeterAt_{}, txMeterAt_{};
  std::vector<float> mainSpectrumSamples_, subSpectrumSamples_;
  struct PendingDecode {
    std::future<shdigi::DecodeBatch> future;
    quint64 sessionGeneration{};
    quint64 modeGeneration{};
    bool mainReceiver{};
    // Dial when the window was captured; the band label must not follow a
    // retune that happens while the decode is running.
    std::uint64_t dialFrequencyHz{};
  };

  static shdigi::DigitalMode digitalMode(const QString& mode);
  static QString modeName(shdigi::DigitalMode mode);
  static QString stateName(shdigi::RadioConnectionState state);
  static QString formatFrequency(const QString& digits);
  void handleTelemetry(const shdigi::RadioTelemetryUpdate& update);
  void pollDecodes();
  shdigi::ReceiverId decodeReceiverId(bool main) const;
  void completeQsoTransmission(int messageIndex, qint64 slotStart);
  void processQsoReceiveBatch(const shdigi::DecodeBatch& batch);
  void processAutoReplyBatch(const shdigi::DecodeBatch& batch);
  bool targetBusy(bool mainReceiver, const QString& target,
                  const shdigi::DecodeBatch* batch = nullptr) const;
  void selectStation(bool mainReceiver, const DecodeListModel::Selection& selected);
  void startCqCycle();
  bool ensureTargetAvailable();
  void requestSelectedTransmission();
  void updateRequestedTransmission();
  // Ends CQ / Auto Reply / auto-sequencing and forgets tried stations.
  void stopAutomaticOperation();
  // Acts on Reply / HaltTx / Clear / Replay / HighlightCallsign from a server.
  void handleWsjtMessage(const shdigi::wsjt::InboundMessage& message);
  // Stops RF and returns to receive; leaves automatic operation running.
  void stopTransmitting();
  // cancelTxPreview() without ending automatic operation.
  void abortTxPreview();
  void handleLateTxPacket(std::int64_t lateNanoseconds, std::int64_t tickGapNanoseconds);
  void clearExchangeTimers();
  // Ends the current contact but keeps CQ / Auto Reply mode, so it can
  // move straight on to another station.
  void endExchange();
  // In CQ / Auto Reply mode, drops the current station and moves on.
  void abandonExchange(const QString& reason);
  // A call started by hand that stopped progressing: stop calling, keep the
  // station selected so Transmit tries again.
  void giveUpManualCall();
  // A partner repeating its R-report after our RR73 missed it: send RR73
  // again (CQ and Auto Reply do this through the caller queue).
  void continueAfterContact(const shdigi::DecodeBatch& batch);
  static constexpr int maximumSignoffResends = 3;
  QString signoffResendCall_;
  int signoffResends_{};
  // Auto Reply, CQ, or a call started by hand that is sequencing on its own.
  [[nodiscard]] bool sequenceRunning() const {
    return autoReply() || callingCq() || qsoSequencer_.automatic() || qsoSequencer_.pausedForOtherQso();
  }
  // clearSelection() without halting automatic operation.
  void resetSelection();
  void showDecode(bool mainReceiver, int row);
  [[nodiscard]] bool recentlyAttempted(const QString& call) const;
  void noteAttempted(const QString& call);
  enum class OperatingMode { off, callingCq, autoReply };
  void setOperatingMode(OperatingMode mode);
  OperatingMode operatingMode_{OperatingMode::off};
  qint64 requestedTxDeadline_{};
  qint64 sequenceProgressDeadline_{};
  qint64 cqResumeAtMilliseconds_{};
  std::int64_t cqResumeAfterSlot_{};
  // Automatic reconnect after a network radio drops an established session.
  // It only restores receive: operating mode stays off until the operator acts.
  QTimer radioReconnectTimer_;
  int radioReconnectAttempts_{};
  bool radioSessionWasReady_{};
  bool radioReconnecting_{};
  QString radioFailureText_;
  void scheduleRadioReconnect();
  void cancelRadioReconnect();
  void attemptRadioReconnect();
  void resumeCqOrWorkCaller();
  void workCaller(const aids::Caller& caller);
  void observeCallers(const shdigi::DecodeBatch& batch);
  void reportSpots(const shdigi::DecodeBatch& batch, std::uint64_t dialFrequencyHz);
  void configurePskReporter();
  void noteTxProgress();
  void checkTxWatchdog();
  [[nodiscard]] aids::ClockHealth clockHealth() const;
  [[nodiscard]] bool clockBlocksTx() const { return clockHealth().state == aids::DtMonitor::State::fault; }
  NtpClock ntpClock_;
  bool ntpClockCheck_{true};
  bool clockCheckStarted_{};
  aids::DtMonitor dtMonitor_;
  QString lastClockStatus_;
  QString sequenceLogPath_;
  QString decodeLogPath_;
  bool decodeLog_{true};
  bool workNextCaller_{true};
  bool cqClearFrequency_{true};
  shdigi::FtxContest contest_{shdigi::FtxContest::none};
  QString fieldDayExchange_;
  QString roundupExchange_;
  [[nodiscard]] shdigi::StationIdentity stationIdentity() const;
  // Worked on this band and mode today (in a contest: today or yesterday UTC,
  // as Field Day and the Roundup span two UTC days).
  [[nodiscard]] bool workedRecently(const QString& call, const QString& band, const QString& mode) const;
  [[nodiscard]] std::optional<int> clearMainTxFrequency() const;
  // keepSequence: move TX without halting a running CQ / Auto Reply / QSO.
  void setTxAudioFrequency(bool mainReceiver, int hz, bool keepSequence);
  void appendDecodeLog(const QStringList& lines);
  static void appendLogFile(const QString& path, const QByteArray& text, qint64 rotateBytes);
  QString lastLoggedSequence_;
  QString lastLoggedError_;
  void logSequenceEvent(const QString& text);
  aids::CallerQueue callerQueue_;
  aids::CallerPolicy callerPolicy_{aids::CallerPolicy::firstIn};
  int txWatchdogMinutes_{6};
  qint64 lastTxProgressMs_{};
  bool lotwEnabled_{true};
  LotwUsers lotw_;
  bool heardMeEnabled_{};
  HeardMe heardMe_;
  SuperCheckPartial scp_;
  AlertSound alertSound_;
  qint64 lastAlertMs_{};
  shdigi::psk::Reporter pskReporter_;
  bool pskReporterEnabled_{};
  void configureDxCluster();
  DxCluster cluster_;
  bool dxClusterEnabled_{};
  bool backgroundStarted_{};
  QString dxClusterHost_;
  int dxClusterPort_{7300};
  int clusterRevision_{};
  QHash<QString, QString> knownGrids_;
  bool requestedRoutePrepared_{};
  // Auto Reply skips a station it already called until this long has passed.
  static constexpr qint64 autoReplyRetryAfterMilliseconds = 30 * 60 * 1000;
  QHash<QString, qint64> autoReplyAttemptedCalls_;  // call -> last attempt (ms)
  void resetSessionData();
  void bindRadioSession();
  void loadAudioFrequencies();
  int mainTxAudioHz_{1500};
  int subTxAudioHz_{1500};
  int mainRxAudioHz_{1500};
  int subRxAudioHz_{1500};
  [[nodiscard]] QString targetCall(const shdigi::DecodedMessage& message) const;
  void rebuildQsoMessagePlan();
  [[nodiscard]] int initialQsoMessageIndex() const;
  void updateTxPreview();
  void updateRouteTest();
  void restoreRouteTest();
  [[nodiscard]] shdigi::RadioRouteSnapshot routeSnapshot() const;
  [[nodiscard]] shdigi::TxSafetySnapshot txSafetySnapshot() const;
  void startAutomaticCalibrationPass();
  void restoreBenchPower();
  bool benchPowerRestorePending_{};

  StationStore stationStore_;
  CountryDatabase countries_;
  QVariantMap qsoLogDraft_;
  bool qsoLogSaved_{};
  void loadRadioCalibration();
  void saveRadioCalibration();
  void persistManualTxSettings();
  bool manualTxSettingsPending_{false};
  void captureQsoReply(const QString& message);
  void noteQsoTransmissionStarted(qint64 milliseconds);
  // Replaces <...> in decoded messages with calls whose hash matches.
  void resolveHashedCalls(shdigi::DecodeBatch& batch);
  // Adds an on-air FT8/FT4 message to its receiver's decode list.
  void showSentMessage(const shdigi::TxSequencePlan& plan);
  shdigi::AsyncDecoder decoder_{2, 6};
  shdigi::RadioAdapterRegistry radioRegistry_;
  std::string selectedAdapterId_;
  const shdigi::IRadioAdapterDescriptor* radioAdapter_;
  std::unique_ptr<shdigi::K4DualDecodePipeline> pipeline_;
  std::unique_ptr<shdigi::RadioEventSource> radioSession_;
  shdigi::IRadioControl* radioControl_;
  shdigi::IRadioAudioSink* radioAudioSink_;
  shdigi::wsjt::UdpReporter wsjtUdp_;
  DecodeListModel mainDecodes_;
  DecodeListModel subDecodes_;
  QTimer decodePollTimer_;
  std::vector<PendingDecode> pending_;
  QString connectionState_{QStringLiteral("Disconnected")};
  QString errorText_;
  QString mainFrequency_{QStringLiteral("—")};
  QString subFrequency_{QStringLiteral("—")};
  QString mainRadioMode_{QStringLiteral("—")};
  QString subRadioMode_{QStringLiteral("—")};
  int audioPackets_{};
  int droppedPackets_{};
  int decodeBatches_{};
  int droppedDecodeWindows_{};
  quint64 generation_{1};
  quint64 mainModeGeneration_{1};
  quint64 subModeGeneration_{1};
  QString stationCallsign_;
  QString stationGrid_;
  QString selectedReceiver_;
  QString selectedTarget_;
  QString selectedMessage_;
  QString selectedAudioFrequency_;
  QString selectedTxRoute_;
  std::uint64_t mainFrequencyHz_{};
  std::uint64_t subFrequencyHz_{};
  std::uint64_t selectedDialFrequencyHz_{};
  std::uint32_t selectedAudioFrequencyHz_{};
  std::int64_t selectedRxSlotEpochNanoseconds_{};
  shdigi::DigitalMode mainDecodeMode_{shdigi::DigitalMode::ft8};
  shdigi::DigitalMode subDecodeMode_{shdigi::DigitalMode::ft8};
  bool decodeSelected_{};
  bool selectedMainReceiver_{};
  float selectedSnrDb_{};
  QStringList qsoMessages_;
  int qsoMessageIndex_{-1};
  shdigi::QsoSequencer qsoSequencer_;
  bool houndMode_{};
  QString foxSuggestion_;
  QStringList foxSuggestionsDismissed_;
  void noteFoxActivity(const shdigi::DecodedMessage& message, shdigi::DigitalMode mode);
  shdigi::HoundSequencer hound_;
  shdigi::HoundCallbook houndCalls_;
  // Calls whose hashes resolve <...> in decodes: this station, the current
  // partner and calls recently decoded in full.
  shdigi::HoundCallbook hashCalls_{true};
  std::optional<shdigi::HoundTransmission> houndTx_;
  QElapsedTimer houndClock_;
  qint64 houndEpoch_{};
  void prepareOnAirRoute();
  void activateHoundDecode(bool mainReceiver, int row);
  void processHoundBatch(const shdigi::DecodeBatch& batch, qint64 nowEpochNanoseconds = 0);
  void requestHoundTransmission();
  void stopHound(const std::string& reason);
  void checkHoundHealth();
  void startWaveformTransmission(bool calibration = false, bool autoFind = true);
  void updateWaveformTransmission();
  struct WaveformTransmission {
    shdigi::TxSequencePlan plan;
    shdigi::TxSafetySnapshot safety;
    std::vector<float> samples;
    QElapsedTimer clock;
    qint64 epochBaseline{};
    bool started{}, cancelled{}, partialStart{}, loggedStart{};
    int messageIndex{};
    bool calibration{}, calibrationReached{}, autoFind{true}, plateauChecking{};
    bool keyboard{};  // RTTY keyboard text: no slot, no QSO sequencing
    int calibrationLevel{5};
    qint64 calibrationStepAt{}, calibrationFeedbackAt{};
    std::vector<double> calibrationStepPower;
    std::vector<std::pair<int, double>> calibrationMeasurements;
    double plateauReferencePower{};
    // FTX-1: lowest raw ALC seen in this test (the radio reports ~20 with no ALC action).
    int calibrationAlcBaseline{1000};
    int calibrationBackoffs{};
    double calibrationTargetWatts{}, calibrationPowerWatts{}, calibrationPeakPowerWatts{}, calibrationPeakAlc{};
    QString calibrationResult;
  };
  std::optional<WaveformTransmission> waveformTransmission_;
  QString waveformTxStatus_;
  QString pendingProfileActivation_;
  bool pendingProfileConnect_{};
  qint64 pendingProfileDeadline_{};
  qint64 localAlcAt_{}, localSwrAt_{}, localForwardAt_{};
  int ic705AlcLimitPercent_{10};
  double ic705CalibratedTargetWatts_{};
  double ic705CalibratedPowerWatts_{};
  shdigi::DryRunTxSequencer txPreview_;
  std::vector<float> txPreviewWaveform_;
  std::vector<shdigi::k4::TxAudioPacket> txPreviewPackets_;
  std::size_t txPreviewPacketsConsumed_{};
  std::int64_t txPreviewPacketEpochNanoseconds_{};
  // Late K4 packet aborts: retry in our next period, stop after three in a row.
  static constexpr int maximumLateTxAborts{3};
  int consecutiveLateTxAborts_{};
  bool txRetrySkipPartialSlot_{};
  std::int64_t lastTxPreviewUpdateNanoseconds_{};
  bool txPreviewGuarded_{};
  bool txBenchPhysical_{};
  bool txOnAirPhysical_{};
  enum class RouteTestPhase { idle, preparing, holding, restoring, complete, fault };
  RouteTestPhase routeTestPhase_{RouteTestPhase::idle};
  shdigi::RadioRoutePlan routeTestPlan_;
  qint64 routeTestDeadlineMilliseconds_{};
  int mainModeValue_{-1};
  int subModeValue_{-1};
  bool splitEnabled_{};
  bool splitKnown_{};
  shdigi::TxSafetyArbiter txSafety_;
  qint64 routeTelemetryMilliseconds_{};
  qint64 txTelemetryMilliseconds_{};
  qint64 powerTelemetryMilliseconds_{};
  std::optional<int> configuredPowerLevel_;
  std::optional<bool> dataModeNetworkInput_;
  qint64 powerLevelAt_{}, dataInputAt_{};
  QString lastTxWorkflowStatus_;
  bool radioTransmitting_{};
  std::uint32_t powerWatts_{};
  double exactPowerWatts_{};
  bool testModeEnabled_{};
  qint64 testModeTelemetryMilliseconds_{};
  qint64 benchConfirmationMilliseconds_{};
  int txAudioLevelPercent_{20};
  int benchPeakAlc_{};
  int benchAlcReports_{};
  QString txLevelResult_;
  int calibratedPeakAlc_{};
  qint64 calibratedAtMilliseconds_{};
  QString calibratedHost_;
  int maximumCallAttempts_{3};
  bool autoCalibrationRunning_{};
  int autoCalibrationPass_{};
  int calibrationRouteConfirmationAttempts_{};
  bool wsjtUdpEnabled_{};
  QString wsjtUdpHost_{QStringLiteral("127.0.0.1")};
  int wsjtUdpPort_{2237};
  bool wsjtUdpRemoteTx_{};
  bool apDecoding_{true};
  void installApProviders();
  QVariantMap wsjtHighlights_;
};
