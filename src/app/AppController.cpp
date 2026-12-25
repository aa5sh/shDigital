// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.hpp"

#include "shdigi/core/CwKeying.hpp"
#include "shdigi/core/MacroExpander.hpp"
#include "shdigi/rtty/RttyModulator.hpp"

#include "shdigi/radios/k4/K4Adapter.hpp"
#include "shdigi/radios/k4/K4SessionFactory.hpp"
#include "shdigi/radios/icom/IC705Adapter.hpp"
#ifdef SHDIGI_HAS_IC705_USB
#include "shdigi/radios/icom/IC705UsbSession.hpp"
#endif
#include "shdigi/radios/icom/IcomTxReadback.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/ftx/WaveformGenerator.hpp"

#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include "shdigi/radios/usb/UsbSerialPort.hpp"
#include <QMediaDevices>
#include <QAudioDevice>
#include <QDateTime>
#include <QDesktopServices>
#include <QUrl>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
#include <QCoreApplication>
#include <QPermission>
#endif
#include <QSettings>
#include <QTimeZone>
#include <QUuid>
#include <QRegularExpression>

#include <algorithm>
#include <sstream>
#include <tuple>
#include <chrono>
#include <complex>
#include <numbers>
#include <cmath>
#include <cstdint>
#include <exception>
#include <span>
#include <utility>

namespace {
#ifdef Q_OS_IOS
constexpr auto kMicrophoneSettingsHint = "Allow microphone access for USB radio capture in Settings → Privacy & Security → Microphone.";
#else
constexpr auto kMicrophoneSettingsHint = "Allow microphone access for USB radio capture in macOS Privacy settings.";
#endif

shdigi::RadioAdapterRegistry builtInRadioRegistry() {
  shdigi::RadioAdapterRegistry registry;
  registry.registerAdapter(shdigi::k4::adapterDescriptor(), [] {
    return shdigi::k4::createNetworkSession();
  });
  registry.registerAdapter(shdigi::icom::ic705AdapterDescriptor(), [] {
    return shdigi::icom::createIC705NetworkSession();
  });
#ifdef SHDIGI_HAS_IC705_USB
  registry.registerAdapter(shdigi::icom::ic705AdapterDescriptor(), [] {
    return shdigi::icom::createIC705UsbSession();
  }, "usb-audio-cat");
#endif
  registry.registerAdapter(shdigi::yaesu::ftx1Descriptor(), [] {
    return std::make_unique<shdigi::yaesu::FTX1Session>();
  }, "usb-audio-cat");
  return registry;
}
}  // namespace

AppController::AppController(QObject* parent, const QString& databasePath,
    std::unique_ptr<shdigi::RadioEventSource> session)
    : QObject(parent), stationStore_(this, databasePath), countries_(this),
      radioRegistry_(builtInRadioRegistry()),
      selectedAdapterId_(stationStore_.activeProfile().value("adapterId", "elecraft.k4").toString().toStdString()),
      radioAdapter_(&radioRegistry_.descriptor(radioRegistry_.supportsPath(selectedAdapterId_, "network") ||
          radioRegistry_.supportsPath(selectedAdapterId_, "usb-audio-cat") ? selectedAdapterId_ : "elecraft.k4")),
      pipeline_(std::make_unique<shdigi::K4DualDecodePipeline>(decoder_, decodeReceiverId(true), decodeReceiverId(false))),
      radioSession_(session ? std::move(session) : radioRegistry_.createSession(radioAdapter_->id(),
          radioRegistry_.supportsPath(radioAdapter_->id(),
              stationStore_.activeProfile().value("pathId").toString().toStdString())
              ? stationStore_.activeProfile().value("pathId").toString().toStdString() : std::string{})),
      radioControl_(dynamic_cast<shdigi::IRadioControl*>(radioSession_.get())),
      radioAudioSink_(dynamic_cast<shdigi::IRadioAudioSink*>(radioSession_.get())),
      wsjtUdp_(this), mainDecodes_(this),
      subDecodes_(this) {
  loadAudioFrequencies();
  mainDecodeMode_ = digitalMode(savedMainMode());
  subDecodeMode_ = digitalMode(savedSubMode());
  pipeline_->setMainMode(mainDecodeMode_);
  pipeline_->setSubMode(subDecodeMode_);
  installApProviders();
  applyTextMode(true, textModeFor(savedMainMode()));
  applyTextMode(false, textModeFor(savedSubMode()));
  auto lookup = [this](const QString& call, qint64 utc) { return countries_.lookup(call, utc).value("country").toString(); };
  mainDecodes_.setCountryLookup(lookup);
  subDecodes_.setCountryLookup(lookup);
  connect(&countries_, &CountryDatabase::changed, this, [this] {
    mainDecodes_.refreshCountries(); subDecodes_.refreshCountries(); emit selectionChanged();
  });
  auto workedLookup = [this](QString call, const QString& band, shdigi::DigitalMode mode, qint64 utc) {
    DecodeListModel::WorkedStatus status;
    call.remove('<'); call.remove('>');
    if (call.isEmpty() || call == "..." || band.isEmpty()) return status;
    const auto name = modeName(mode);
    const auto dxcc = countries_.lookup(call, utc).value("dxcc").toInt();
    status.today = workedRecently(call, band, name);
    status.newCall = !stationStore_.worked(call, band, name);
    status.newDxcc = dxcc > 0 && !stationStore_.workedDxcc(dxcc, band, name);
    return status;
  };
  mainDecodes_.setWorkedLookup(workedLookup);
  subDecodes_.setWorkedLookup(workedLookup);
  auto gridResolver = [this](QString call, const QString& decodedGrid) {
    call.remove('<'); call.remove('>');
    if (call.isEmpty() || call.contains(QStringLiteral("..."))) return decodedGrid;
    if (aids::validGrid(decodedGrid)) {
      knownGrids_.insert(call, decodedGrid.toUpper());
      return decodedGrid.toUpper();
    }
    return knownGrids_.value(call);
  };
  mainDecodes_.setGridResolver(gridResolver);
  subDecodes_.setGridResolver(gridResolver);
  auto newGrid = [this](const QString& grid, const QString& band, shdigi::DigitalMode mode) {
    return !stationStore_.workedGrid(grid, band, modeName(mode));
  };
  mainDecodes_.setNewGridLookup(newGrid);
  subDecodes_.setNewGridLookup(newGrid);
  auto lotwUser = [this](const QString& call) { return lotwEnabled_ && lotw_.active(call); };
  mainDecodes_.setLotwLookup(lotwUser);
  subDecodes_.setLotwLookup(lotwUser);
  auto heard = [this](const QString& call, const QString& band) -> std::optional<DecodeListModel::Heard> {
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto report = heardMe_.report(call, band, now);
    if (!report) return std::nullopt;
    return DecodeListModel::Heard{report->snrDb, static_cast<int>(std::max<qint64>(0, now - report->utcMilliseconds) / 60'000)};
  };
  mainDecodes_.setHeardLookup(heard);
  subDecodes_.setHeardLookup(heard);
  connect(&heardMe_, &HeardMe::changed, this, [this] { mainDecodes_.refreshHeard(); subDecodes_.refreshHeard(); });
  connect(&lotw_, &LotwUsers::changed, this, [this] {
    mainDecodes_.refreshLotw(); subDecodes_.refreshLotw(); emit lotwChanged();
  });
  connect(this, &AppController::selectionChanged, this, &AppController::workedNoteChanged);
  connect(&stationStore_, &StationStore::logChanged, this, &AppController::workedNoteChanged);
  connect(&pskReporter_, &shdigi::psk::Reporter::error, this, [this](const QString& detail) {
    errorText_ = detail;
    emit errorTextChanged();
  });
  auto refreshWorked = [this] { mainDecodes_.refreshWorked(); subDecodes_.refreshWorked(); };
  connect(&stationStore_, &StationStore::logChanged, this, refreshWorked);
  connect(&stationStore_, &StationStore::qsoReadyForBroadcast, this, [this](const QVariantMap& entry) {
    if (!wsjtUdp_.enabled()) return;
    shdigi::wsjt::LoggedQso qso;
    qso.timeOn = QDateTime::fromMSecsSinceEpoch(entry.value("started").toLongLong(), QTimeZone::UTC);
    qso.timeOff = QDateTime::fromMSecsSinceEpoch(entry.value("ended").toLongLong(), QTimeZone::UTC);
    qso.dxCall = entry.value("call").toString();
    qso.dxGrid = entry.value("grid").toString();
    qso.frequencyHz = entry.value("frequencyHz").toULongLong();
    qso.mode = entry.value("mode").toString();
    qso.reportSent = entry.value("reportSent").toString();
    qso.reportReceived = entry.value("reportReceived").toString();
    if (entry.value("powerWatts").toDouble() > 0)
      qso.txPower = QString::number(entry.value("powerWatts").toDouble(), 'g', 12);
    qso.comments = entry.value("notes", entry.value("comments")).toString();
    qso.name = entry.value("name").toString();
    qso.myCall = entry.value("stationCall").toString();
    qso.operatorCall = qso.myCall;
    qso.myGrid = entry.value("stationGrid").toString();
    wsjtUdp_.sendLoggedQso(qso, StationStore::qsoAdif(entry));
  });
  connect(&countries_, &CountryDatabase::changed, this, refreshWorked);
  connect(this, &AppController::txPreviewChanged, this, [this] {
    if (manualTxSettingsPending_ && !txPreviewRunning()) persistManualTxSettings();
  });
  // Refresh daily status across UTC midnight even when no new decodes arrive.
  auto* workedTimer = new QTimer(this);
  workedTimer->setInterval(1000);
  connect(workedTimer, &QTimer::timeout, this,
          [refreshWorked, date = QDateTime::currentDateTimeUtc().date()]() mutable {
    const auto today = QDateTime::currentDateTimeUtc().date();
    if (date != today) { date = today; refreshWorked(); }
  });
  workedTimer->start();
  stationCallsign_ = QSettings().value(QStringLiteral("station/callsign"))
                         .toString().trimmed().toUpper();
  stationGrid_ = QSettings().value(QStringLiteral("station/grid"))
                     .toString().trimmed().toUpper();
  txAudioLevelPercent_ = shdigi::validTxAudioLevel(
      QSettings().value(QStringLiteral("tx/audioLevelPercent"), 20).toInt());
  const QSettings settings;
  subEnabled_ = settings.value("display/subEnabled", true).toBool();
  if (profileLayout().contains("subEnabled")) subEnabled_ = profileLayout().value("subEnabled").toBool();
  if (!supportsSubReceiver()) subEnabled_ = false;
  pipeline_->setSubEnabled(subEnabled_);
  calibratedPeakAlc_ = settings.value(QStringLiteral("tx/calibratedPeakAlc"), 0).toInt();
  calibratedAtMilliseconds_ = settings.value(
      QStringLiteral("tx/calibratedAtMilliseconds"), 0).toLongLong();
  calibratedHost_ = settings.value(QStringLiteral("tx/calibratedHost")).toString();
  if (stationStore_.profiles().size() == 1 &&
      stationStore_.activeProfile().value("calibration").toMap().isEmpty() && calibratedAtMilliseconds_ > 0)
    saveRadioCalibration();
  loadRadioCalibration();
  wsjtUdpEnabled_ = settings.value(QStringLiteral("wsjtUdp/enabled"), false).toBool();
  wsjtUdpHost_ = settings.value(QStringLiteral("wsjtUdp/host"),
                                QStringLiteral("127.0.0.1")).toString();
  wsjtUdpPort_ = settings.value(QStringLiteral("wsjtUdp/port"), 2237).toInt();
  wsjtUdpRemoteTx_ = settings.value(QStringLiteral("wsjtUdp/remoteTx"), false).toBool();
  apDecoding_ = settings.value(QStringLiteral("decoder/apDecoding"), true).toBool();
  ntpClockCheck_ = settings.value(QStringLiteral("clock/ntpCheck"), true).toBool();
  decodeLog_ = settings.value(QStringLiteral("logging/decodeLog"), true).toBool();
  workNextCaller_ = settings.value(QStringLiteral("operating/workNextCaller"), true).toBool();
  cqClearFrequency_ = settings.value(QStringLiteral("operating/cqClearFrequency"), true).toBool();
  contest_ = static_cast<shdigi::FtxContest>(std::clamp(settings.value(QStringLiteral("contest/mode"), 0).toInt(), 0, 2));
  fieldDayExchange_ = settings.value(QStringLiteral("contest/fieldDayExchange")).toString();
  roundupExchange_ = settings.value(QStringLiteral("contest/roundupExchange")).toString();
  if (!validContestExchange(static_cast<int>(contest_), contest_ == shdigi::FtxContest::fieldDay ? fieldDayExchange_ : roundupExchange_))
    contest_ = shdigi::FtxContest::none;
  qsoSequencer_.setContest(contest_ != shdigi::FtxContest::none);
  connect(&ntpClock_, &NtpClock::offsetChanged, this, [this] {
    lastClockStatus_ = clockStatus();
    emit streamHealthChanged();
  });
  maximumCallAttempts_ = std::clamp(
      settings.value(QStringLiteral("qso/callAttempts"), 3).toInt(), 1, 10);
  callerPolicy_ = static_cast<aids::CallerPolicy>(
      std::clamp(settings.value(QStringLiteral("qso/callerPolicy"), 0).toInt(), 0, 2));
  txWatchdogMinutes_ = std::clamp(settings.value(QStringLiteral("qso/txWatchdogMinutes"), 6).toInt(), 0, 60);
  lotwEnabled_ = settings.value(QStringLiteral("aids/lotwUsers"), true).toBool();
  pskReporterEnabled_ = settings.value(QStringLiteral("aids/pskReporter"), false).toBool();
  heardMeEnabled_ = settings.value(QStringLiteral("aids/heardMe"), false).toBool();
  dxClusterEnabled_ = settings.value(QStringLiteral("cluster/enabled"), false).toBool();
  dxClusterHost_ = settings.value(QStringLiteral("cluster/host")).toString();
  dxClusterPort_ = std::clamp(settings.value(QStringLiteral("cluster/port"), 7300).toInt(), 1, 65535);
  connect(&cluster_, &DxCluster::statusChanged, this, &AppController::dxClusterStatusChanged);
  connect(&cluster_, &DxCluster::spotsChanged, this, [this] {
    ++clusterRevision_;
    emit clusterSpotsChanged();
  });
  mainDecodes_.setHomeGrid(stationGrid_);
  subDecodes_.setHomeGrid(stationGrid_);
  mainDecodes_.setStationCall(stationCallsign_);
  subDecodes_.setStationCall(stationCallsign_);
  configurePskReporter();
  wsjtUdp_.configure(wsjtUdpEnabled_, wsjtUdpHost_,
                     static_cast<quint16>(wsjtUdpPort_));
  connect(&wsjtUdp_, &shdigi::wsjt::UdpReporter::error, this,
          [this](const QString& detail) {
    errorText_ = detail;
    emit errorTextChanged();
  });
  connect(&wsjtUdp_, &shdigi::wsjt::UdpReporter::messageReceived, this,
          &AppController::handleWsjtMessage);
  decodePollTimer_.setInterval(50);
  connect(this, &AppController::selectionChanged,
          this, &AppController::txWorkflowChanged);
  connect(this, &AppController::benchSafetyChanged,
          this, &AppController::txWorkflowChanged);
  connect(this, &AppController::onAirSafetyChanged,
          this, &AppController::txWorkflowChanged);
  connect(this, &AppController::txPreviewChanged,
          this, &AppController::txWorkflowChanged);
  connect(this, &AppController::txAudioLevelChanged,
          this, &AppController::txWorkflowChanged);
  connect(&decodePollTimer_, &QTimer::timeout, this, &AppController::pollDecodes);
  decodePollTimer_.start();
  for (const auto signal : {&AppController::connectionStateChanged, &AppController::radioStateChanged,
                            &AppController::textModeChanged, &AppController::txWorkflowChanged,
                            &AppController::qsoMessagePlanChanged})
    connect(this, signal, this, &AppController::cwTxChanged);
  connect(&cwTx_, &CwTransmitter::sendingChanged, this, &AppController::cwTxChanged);
  connect(&cwTx_, &CwTransmitter::failed, this, [this](const QString& reason) {
    errorText_ = reason;
    emit errorTextChanged();
  });
  for (const auto signal : {&AppController::connectionStateChanged, &AppController::radioStateChanged,
                            &AppController::textModeChanged, &AppController::txWorkflowChanged,
                            &AppController::qsoMessagePlanChanged, &AppController::cwTxChanged})
    connect(this, signal, this, &AppController::rttyTxChanged);
  connect(&rttyKeyerTx_, &RttyKeyerTransmitter::sendingChanged, this, &AppController::rttyTxChanged);
  connect(&scp_, &SuperCheckPartial::changed, this, &AppController::scpChanged);
  connect(&rttyKeyerTx_, &RttyKeyerTransmitter::failed, this, [this](const QString& reason) {
    errorText_ = reason;
    emit errorTextChanged();
  });
  radioReconnectTimer_.setSingleShot(true);
  connect(&radioReconnectTimer_, &QTimer::timeout, this, &AppController::attemptRadioReconnect);

  bindRadioSession();
}

namespace {
constexpr int maximumRadioReconnectAttempts = 10;
}

void AppController::scheduleRadioReconnect() {
  // Only network sessions (K4, IC-705 LAN) drop and come back this way.
  if (stationStore_.activeProfile().value("connectionMethod").toString() != QStringLiteral("Network")) {
    cancelRadioReconnect();
    return;
  }
  if (radioReconnectAttempts_ >= maximumRadioReconnectAttempts) {
    cancelRadioReconnect();
    errorText_ = radioFailureText_ +
        QStringLiteral(" · Automatic reconnect gave up after %1 tries; click Connect to try again.")
            .arg(maximumRadioReconnectAttempts);
    logSequenceEvent(QStringLiteral("note   Radio reconnect gave up after %1 tries")
                         .arg(maximumRadioReconnectAttempts));
    emit errorTextChanged();
    return;
  }
  static constexpr int delaysSeconds[] = {2, 5, 10, 20, 30};
  const auto delay = delaysSeconds[std::min<std::size_t>(radioReconnectAttempts_, std::size(delaysSeconds) - 1)];
  ++radioReconnectAttempts_;
  radioReconnecting_ = true;
  radioReconnectTimer_.start(delay * 1000);
  logSequenceEvent(QStringLiteral("note   Radio connection lost; reconnecting in %1 s (try %2/%3, receive only)")
                       .arg(delay).arg(radioReconnectAttempts_).arg(maximumRadioReconnectAttempts));
  errorText_ = (radioFailureText_.isEmpty() ? QStringLiteral("Radio connection lost") : radioFailureText_) +
      QStringLiteral(" · Reconnecting in %1 s (try %2/%3)…")
          .arg(delay).arg(radioReconnectAttempts_).arg(maximumRadioReconnectAttempts);
  emit errorTextChanged();
}

void AppController::cancelRadioReconnect() {
  radioReconnectTimer_.stop();
  radioReconnecting_ = false;
  radioSessionWasReady_ = false;
  radioReconnectAttempts_ = 0;
}

void AppController::attemptRadioReconnect() {
  if (!radioReconnecting_) return;
  const auto state = radioControl_->connectionState();
  if (state != shdigi::RadioConnectionState::disconnected &&
      state != shdigi::RadioConnectionState::error) return;
  // Receive only: the drop already stopped CQ / Auto Reply / any exchange,
  // and connecting never starts a transmission.
  connectRadio();
  if (radioControl_->connectionState() == shdigi::RadioConnectionState::ready) return;
  errorText_ = QStringLiteral("Reconnecting to the radio (try %1/%2)…")
                   .arg(radioReconnectAttempts_).arg(maximumRadioReconnectAttempts);
  emit errorTextChanged();
}

void AppController::bindRadioSession() {
  cwTx_.setKeyer(dynamic_cast<shdigi::IRadioCwKeyer*>(radioSession_.get()));
  rttyKeyerTx_.setKeyer(dynamic_cast<shdigi::IRadioRttyKeyer*>(radioSession_.get()));
  rttyAfskQueue_.clear();
  k4FskSelected_ = false;
  radioCwPitchHz_.reset(); radioRttyMarkHz_.reset(); radioRttyShiftHz_.reset();
  k4DataSubMode_.reset(); radioRttyMode_.reset(); radioRttySpaceAboveMark_.reset();
  appliedRttyTones_.clear(); radioToneNote_.clear();
  emit cwTxChanged();
  connect(radioSession_.get(), &shdigi::RadioEventSource::connectionStateChanged, this,
          [this](const auto state) {
    connectionState_ = stateName(state);
    if (state != shdigi::RadioConnectionState::ready) haltTx();
    if (state == shdigi::RadioConnectionState::ready) {
      if (radioReconnecting_)
        logSequenceEvent(QStringLiteral("note   Radio connection restored (receive only)"));
      radioReconnectTimer_.stop();
      radioReconnecting_ = false;
      radioReconnectAttempts_ = 0;
      radioSessionWasReady_ = true;
      radioFailureText_.clear();
    } else if (state == shdigi::RadioConnectionState::error &&
               (radioSessionWasReady_ || radioReconnecting_)) {
      // An established session dropped (or a reconnect try failed). A first
      // connection that never reached ready is left to the operator.
      radioSessionWasReady_ = false;
      scheduleRadioReconnect();
    }
    emit connectionStateChanged();
  });
  connect(radioSession_.get(), &shdigi::RadioEventSource::connected, this, [this] {
    static_cast<void>(radioControl_->setSecondaryReceiverEnabled(subEnabled_));
    errorText_.clear();
    emit errorTextChanged();
  });
  connect(radioSession_.get(), &shdigi::RadioEventSource::failure, this,
          [this](const QString& detail) {
    if (hound_.active()) haltTx();
    radioFailureText_ = detail;
    errorText_ = detail;
    if (radioReconnectTimer_.isActive())
      errorText_ += QStringLiteral(" · Reconnecting in %1 s (try %2/%3)…")
                        .arg((radioReconnectTimer_.remainingTime() + 999) / 1000)
                        .arg(radioReconnectAttempts_).arg(maximumRadioReconnectAttempts);
    emit errorTextChanged();
  });
  connect(radioSession_.get(), &shdigi::RadioEventSource::telemetryUpdated,
          this, &AppController::handleTelemetry);
  connect(radioSession_.get(), &shdigi::RadioEventSource::panadapterFrame,
          this, &AppController::handlePanadapter);
  connect(radioSession_.get(), &shdigi::RadioEventSource::receiveAudioFrame, this,
          [this](const shdigi::RadioPcmFrame& frame) {
    ++audioPackets_;
    auto result = pipeline_->ingest(frame);
    if (!result) {
      if (hound_.active()) haltTx();
      errorText_ = QString::fromStdString(result.audioError);
      emit errorTextChanged();
    } else {
      updateSpectrum(true, result.mainAudio);
      if (subEnabled_) updateSpectrum(false, result.subAudio);
      for (const bool main : {true, false}) {
        const auto mode = main ? mainTextMode_ : subTextMode_;
        if (mode == TextMode::none || (!main && !subEnabled_)) continue;
        TextModeReceiver& receiver = mode == TextMode::cw
            ? static_cast<TextModeReceiver&>(main ? mainCw_ : subCw_)
            : static_cast<TextModeReceiver&>(main ? mainRtty_ : subRtty_);
        if (result.audioDiscontinuity) receiver.resetAudio();
        receiver.feed(main ? result.mainAudio : result.subAudio);
      }
      if (result.audioDiscontinuity)
        droppedPackets_ += result.droppedAudioPackets;
      if (result.main.decoderQueueFull || result.sub.decoderQueueFull) {
        droppedDecodeWindows_ += (result.main.decoderQueueFull ? 1 : 0) +
                                 (result.sub.decoderQueueFull ? 1 : 0);
        errorText_ = QStringLiteral("Decoder is falling behind: %1 receive period(s) skipped.")
                         .arg(droppedDecodeWindows_);
        emit errorTextChanged();
      }
      if (result.main.decode)
        pending_.push_back({std::move(*result.main.decode), generation_,
                            mainModeGeneration_, true, mainFrequencyHz_});
      if (result.sub.decode)
        pending_.push_back({std::move(*result.sub.decode), generation_,
                            subModeGeneration_, false, subFrequencyHz_});
    }
    emit streamHealthChanged();
  });
}

AppController::~AppController() {
  radioControl_->disconnect();
  decoder_.shutdown();
}

QString AppController::savedHost() const {
  return stationStore_.activeProfile().value("host").toString();
}

int AppController::savedPort() const {
  return stationStore_.activeProfile().value("port", 9205).toInt();
}

QString AppController::selectedDialFrequency() const {
  if (!decodeSelected_) return {};
  return selectedMainReceiver_ ? mainFrequency_ : subFrequency_;
}

QString AppController::selectedQsoMessage() const {
  if (houndMode_) return hound_.active() && houndTx_ ? QString::fromStdString(houndTx_->message) : QString{};
  if (qsoMessageIndex_ == shdigi::QsoSequencer::cqMessageIndex && !qsoMessages_.isEmpty()) return qsoMessages_.front();
  return qsoMessageIndex_ >= 0 && qsoMessageIndex_ < qsoMessages_.size()
      ? qsoMessages_[qsoMessageIndex_] : QString{};
}

QString AppController::qsoSequenceStatus() const {
  if (houndMode_) return QString::fromStdString(hound_.status()) + (qsoLogSaved_ ? " · logged" : "");
  return QString::fromStdString(qsoSequencer_.status()) +
      (qsoLogSaved_ ? " · logged" : "");
}

bool AppController::transmitSupported() const {
  const auto* tx = dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get());
  if (tx) return tx->waveformTransmitAvailable();
  return radioAdapter_->capabilities().networkTxAudio;
}

bool AppController::txPreviewRunning() const {
  if (waveformTransmission_) return true;
  return txPreview_.state() == shdigi::TxSequenceState::waiting ||
         txPreview_.state() == shdigi::TxSequenceState::active;
}

QString AppController::txPreviewStatus() const {
  if (dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get()) && !waveformTxStatus_.isEmpty()) return waveformTxStatus_;
  using State = shdigi::TxSequenceState;
  const auto state = txPreview_.state();
  if (state == State::idle) return QStringLiteral("Dry run ready — no RF");
  if (state == State::cancelled) return QStringLiteral("Dry run cancelled — no RF");
  if (state == State::complete) return QStringLiteral("Dry run complete — no RF");
  const auto& plan = *txPreview_.plan();
  const auto slotDuration = shdigi::slotNanoseconds(plan.route.mode);
  const auto slotIndex = plan.slotStartEpochNanoseconds / slotDuration;
  const auto parity = ((slotIndex % 2) + 2) % 2 == 0
      ? QStringLiteral("even") : QStringLiteral("odd");
  const auto remaining = static_cast<double>(txPreview_.nanosecondsUntilTransition(
      QDateTime::currentMSecsSinceEpoch() * 1'000'000LL)) / 1.0e9;
  const auto packets = QStringLiteral("%1/%2 packets")
      .arg(txPreviewPacketsConsumed_).arg(txPreviewPackets_.size());
  if (state == State::waiting)
    return QStringLiteral("Waiting for %1 slot: %2 s · %3")
        .arg(parity).arg(remaining, 0, 'f', 1).arg(packets);
  const auto kind = txOnAirPhysical_ ? QStringLiteral("On-air TX")
      : txBenchPhysical_ ? QStringLiteral("TEST TX")
                         : QStringLiteral("TX preview");
  return QStringLiteral("%1 (%2) %3 s · %4")
      .arg(kind)
      .arg(parity).arg(remaining, 0, 'f', 1).arg(packets);
}

bool AppController::routeTestRunning() const {
  return routeTestPhase_ == RouteTestPhase::preparing ||
         routeTestPhase_ == RouteTestPhase::holding ||
         routeTestPhase_ == RouteTestPhase::restoring;
}

QString AppController::routeTestStatus() const {
  switch (routeTestPhase_) {
    case RouteTestPhase::preparing: return QStringLiteral("Confirming route…");
    case RouteTestPhase::holding: return QStringLiteral("Route confirmed — no PTT");
    case RouteTestPhase::restoring: return QStringLiteral("Restoring radio…");
    case RouteTestPhase::complete: return QStringLiteral("Route restored");
    case RouteTestPhase::fault: return QStringLiteral("Route test failed");
    case RouteTestPhase::idle: return QStringLiteral("Test route");
  }
  return {};
}

bool AppController::txSafetyArmed() const {
  return txSafety_.state() == shdigi::TxSafetyState::armed ||
         txSafety_.state() == shdigi::TxSafetyState::streaming;
}

QString AppController::txSafetyStatus() const {
  if (radioAdapter_->id() == "icom.ic705") return QStringLiteral("IC-705");
  if (txSafety_.state() == shdigi::TxSafetyState::streaming)
    return txOnAirPhysical_ ? QStringLiteral("K4 ON AIR · %1 W")
                                 .arg(exactPowerWatts_, 0, 'f', 1)
         : txBenchPhysical_ ? QStringLiteral("K4 TEST TX · 0 W")
                            : QStringLiteral("TX stream active");
  if (txSafetyArmed()) return QStringLiteral("ARMED · waiting for slot");
  if (!txSafety_.failures().empty()) {
    QStringList failures;
    for (const auto failure : txSafety_.failures())
      failures.push_back(QString::fromStdString(shdigi::txGuardFailureText(failure)));
    return QStringLiteral("TX locked · ") + failures.join(QStringLiteral(", "));
  }
  return QStringLiteral("TX locked");
}

QString AppController::txFeedbackStatus() const {
  if (radioAdapter_->capabilities().localTxAudio) {
    const auto now=QDateTime::currentMSecsSinceEpoch();
    auto reading=[now](double value,qint64 at,int decimals) {
      return at>0 && now>=at && now-at<=2500 ? QString::number(value,'f',decimals) : QStringLiteral("—");
    };
    return QStringLiteral("ALC %1 · SWR %2:1 · Forward %3 W")
      .arg(reading(liveAlc_,localAlcAt_,0),reading(liveSwr_,localSwrAt_,1),reading(livePower_,localForwardAt_,1));
  }
  if (radioAdapter_->id() != "icom.ic705") return {};
  const auto now = QDateTime::currentMSecsSinceEpoch();
  auto reading = [now](std::optional<double> value, qint64 at, int decimals) {
    return value && at > 0 && now >= at && now - at <= 2500
        ? QString::number(*value, 'f', decimals) : QStringLiteral("—");
  };
  return QStringLiteral("ALC %1 · SWR %2:1 · Forward %3 W")
      .arg(reading(ic705Alc_, ic705AlcAt_, 2), reading(ic705Swr_, ic705SwrAt_, 1),
           reading(ic705ForwardPower_, ic705ForwardPowerAt_, 1));
}

QString AppController::txAlcStatus() const {
  if (radioAdapter_->capabilities().localTxAudio)
    return QStringLiteral("TX audio %1% · ALC %2 (reference %3)").arg(txAudioLevelPercent_).arg(liveAlc_).arg(radioAdapter_->capabilities().alcReference);
  if (radioAdapter_->id() == "icom.ic705")
    return QStringLiteral("TX audio %1% · ALC limit %2%").arg(txAudioLevelPercent_).arg(ic705AlcLimitPercent_);
  const auto meter = benchAlcReports_ > 0
      ? QStringLiteral("ALC %1/7").arg(benchPeakAlc_)
      : QStringLiteral("ALC —");
  if (txLevelResult_.isEmpty())
    return QStringLiteral("TX %1% · %2").arg(txAudioLevelPercent_).arg(meter);
  return QStringLiteral("TX %1% · %2 · %3")
      .arg(txAudioLevelPercent_).arg(meter, txLevelResult_);
}

void AppController::setTxAudioLevel(const int percent) {
  if (txPreviewRunning() && !ic705ManualLevelTest()) return;
  const auto level = shdigi::validTxAudioLevel(percent);
  if (level == txAudioLevelPercent_) return;
  if (ic705ManualLevelTest()) {
    auto& pending = *waveformTransmission_;
    auto& tx = dynamic_cast<shdigi::IRadioWaveformTransport&>(*radioSession_);
    if (pending.started && !tx.setTransmitAudioGain(std::min(0.95, shdigi::txAudioGain(level)) / 0.95)) return;
    pending.calibrationLevel = level;
  } else haltTx();
  txAudioLevelPercent_ = level;
  calibratedPeakAlc_ = 0;
  calibratedAtMilliseconds_ = 0;
  calibratedHost_.clear();
  txLevelResult_ = QStringLiteral("manual");
  // Profile writes can block longer than an audio packet deadline.
  manualTxSettingsPending_ = true;
  if (!ic705ManualLevelTest()) persistManualTxSettings();
  emit txAudioLevelChanged();
  emit onAirSafetyChanged();
}

void AppController::persistManualTxSettings() {
  manualTxSettingsPending_ = false;
  QSettings().setValue(QStringLiteral("tx/audioLevelPercent"), txAudioLevelPercent_);
  QSettings().remove(QStringLiteral("tx/calibratedPeakAlc"));
  QSettings().remove(QStringLiteral("tx/calibratedAtMilliseconds"));
  QSettings().remove(QStringLiteral("tx/calibratedHost"));
  saveRadioCalibration();
}

bool AppController::benchCanConfirm() const {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  return connected() && testModeEnabled_ && exactPowerWatts_ == 0.0 &&
         testModeTelemetryMilliseconds_ > 0 &&
         powerTelemetryMilliseconds_ > 0 &&
         now - testModeTelemetryMilliseconds_ <= 2500 &&
         now - powerTelemetryMilliseconds_ <= 2500;
}

bool AppController::benchConfirmed() const {
  return benchCanConfirm() && benchConfirmationMilliseconds_ > 0 &&
         QDateTime::currentMSecsSinceEpoch() - benchConfirmationMilliseconds_ <=
             10 * 60 * 1000;
}

QString AppController::benchSafetyStatus() const {
  if (benchConfirmed()) return QStringLiteral("BENCH READY · TEST · 0 W");
  if (!connected()) return QStringLiteral("Bench locked · radio offline");
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (testModeTelemetryMilliseconds_ == 0 ||
      now - testModeTelemetryMilliseconds_ > 2500)
    return QStringLiteral("Bench locked · TEST mode unknown");
  if (!testModeEnabled_) return QStringLiteral("Bench locked · TEST mode off");
  if (powerTelemetryMilliseconds_ == 0 ||
      now - powerTelemetryMilliseconds_ > 2500)
    return QStringLiteral("Bench locked · power unknown");
  if (exactPowerWatts_ != 0.0)
    return QStringLiteral("Bench locked · set K4 power to 0 W");
  return QStringLiteral("TEST · 0 W · confirmation required");
}

bool AppController::onAirCanConfirm() const {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  auto safety = txSafetySnapshot();
  return txCalibrationCurrent() && !testModeEnabled_ &&
         testModeTelemetryMilliseconds_ > 0 &&
         now - testModeTelemetryMilliseconds_ <= 2500 &&
         shdigi::amateurEmissionAllowed(selectedDialFrequencyHz_,
                                        selectedAudioFrequencyHz_, safety.route.mode) &&
         shdigi::evaluateTxGuards(safety).empty();
}

bool AppController::txCalibrationCurrent() const {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (radioAdapter_->id() == "icom.ic705")
    return calibratedAtMilliseconds_ > 0 && calibratedHost_ == savedHost() &&
        ic705CalibratedTargetWatts_ > 0 &&
        std::abs(exactPowerWatts_ - ic705CalibratedTargetWatts_) < 0.05 &&
        ic705CalibratedPowerWatts_ >= 0.5;
  return calibratedPeakAlc_ >= 4 && calibratedPeakAlc_ <= 5 &&
      calibratedHost_ == savedHost() && calibratedAtMilliseconds_ > 0 &&
      now - calibratedAtMilliseconds_ <= 30LL * 24 * 60 * 60 * 1000;
}

QString AppController::txWorkflowAction() const {
  if (!transmitSupported()) return QStringLiteral("Receive only");
  if (automaticQso()) return QStringLiteral("Stop auto QSO");
  if (txPreviewRunning()) return (autoCalibrationRunning_ || (waveformTransmission_ && waveformTransmission_->calibration))
      ? QStringLiteral("Cancel calibration") : QStringLiteral("Cancel TX");
  if (dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get())) {
    if (stationCallsign_.isEmpty() || stationGrid_.isEmpty()) return QStringLiteral("Set callsign/grid");
    return decodeSelected_ ? QStringLiteral("Transmit") : QStringLiteral("Select a decode");
  }
  if (!decodeSelected_) return QStringLiteral("Select a decode");
  if (!txCalibrationCurrent()) return QStringLiteral("Calibrate");
  if (!onAirCanConfirm()) return QStringLiteral("Prepare TX");
  return QStringLiteral("Transmit");
}

QString AppController::txWorkflowStatus() const {
  if (dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get()) && !waveformTxStatus_.isEmpty())
    return waveformTxStatus_;
  if (radioAdapter_->id() == "icom.ic705") {
    // DATA MOD must be WLAN on the network path and USB on the USB path.
    const bool usb = stationStore_.activeProfile().value("pathId").toString() == QStringLiteral("usb-audio-cat");
    auto* transport = dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get());
    if (usb && decodeSelected_ && transport && transmitSupported()) {
      const auto reason = transport->transmitReadiness(txSafetySnapshot());
      if (!reason.empty()) return QString::fromStdString(reason);
    }
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const QString required = usb ? QStringLiteral("USB") : QStringLiteral("WLAN");
    const auto input = dataModeNetworkInput_ && now - dataInputAt_ <= 2500
        ? (*dataModeNetworkInput_ ? required : QStringLiteral("not ") + required)
        : QStringLiteral("unknown");
    const auto power = configuredPowerLevel_ && now - powerLevelAt_ <= 2500
        ? QString::number(qRound(*configuredPowerLevel_ * 100.0 / 255.0)) + "%"
        : QStringLiteral("unknown");
    return QStringLiteral("%1 · DATA input: %2 · RF power setting: %3")
        .arg(transmitSupported() ? QStringLiteral("Manual TX audio") : QStringLiteral("Receive only"), input, power);
  }
  if (radioAdapter_->capabilities().localTxAudio) {
    if (!transmitSupported()) return QStringLiteral("Select a USB radio output device to enable transmit");
    auto* transport=dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get());
    if (decodeSelected_ && transport) {
      const auto reason=transport->transmitReadiness(txSafetySnapshot());
      if (!reason.empty()) return QString::fromStdString(reason);
    }
    return QStringLiteral("USB TX audio %1% · RF power is set on the radio").arg(txAudioLevelPercent_);
  }
  if (!transmitSupported())
    return QStringLiteral("Transmit is not enabled for the selected radio adapter.");
  if (autoCalibrationRunning_)
    return QStringLiteral("Automatic TEST calibration · pass %1/8 · %2")
        .arg(autoCalibrationPass_).arg(txAlcStatus());
  if (!decodeSelected_) return QStringLiteral("Select a decoded station");
  if (!txCalibrationCurrent()) return benchSafetyStatus();
  return onAirSafetyStatus();
}

void AppController::startAutomaticCalibrationPass() {
  if (!autoCalibrationRunning_ || txPreviewRunning()) return;
  if (!benchConfirmed()) {
    autoCalibrationRunning_ = false;
    restoreBenchPower();
    emit txWorkflowChanged();
    return;
  }
  const shdigi::TxRouteIntent intent{
      .radio = std::string(radioAdapter_->id()), .receiver = selectedMainReceiver_ ? "main" : "sub",
      .vfoOrSlice = selectedMainReceiver_ ? "A" : "B",
      .dialFrequencyHz = selectedDialFrequencyHz_,
      .audioFrequencyHz = selectedAudioFrequencyHz_,
      .mode = selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_};
  if (!radioAdapter_->routeMatches(routeSnapshot(), intent)) {
    if (++calibrationRouteConfirmationAttempts_ > 8) {
      autoCalibrationRunning_ = false;
      restoreBenchPower();
      errorText_ = QStringLiteral(
          "Calibration could not confirm the selected K4 transmit route.");
      emit errorTextChanged();
      emit txWorkflowChanged();
      return;
    }
    const auto plan = radioAdapter_->buildRoutePlan(routeSnapshot(), intent);
    if (!plan.succeeded()) {
      autoCalibrationRunning_ = false;
      restoreBenchPower();
      errorText_ = QStringLiteral("Calibration route preparation failed: ") +
                   QString::fromStdString(plan.error);
      emit errorTextChanged();
      emit txWorkflowChanged();
      return;
    }
    for (const auto& command : plan.prepareCommands)
      if (!radioControl_->sendGuardedControl(command)) {
        autoCalibrationRunning_ = false;
        restoreBenchPower();
        errorText_ = QStringLiteral(
            "K4 rejected a calibration route command.");
        emit errorTextChanged();
        emit txWorkflowChanged();
        return;
      }
    for (const auto& query : plan.confirmationQueries)
      if (!radioControl_->sendGuardedControl(query)) {
        autoCalibrationRunning_ = false;
        restoreBenchPower();
        errorText_ = QStringLiteral(
            "K4 calibration route confirmation query failed.");
        emit errorTextChanged();
        emit txWorkflowChanged();
        return;
      }
    QTimer::singleShot(250, this, [this] { startAutomaticCalibrationPass(); });
    return;
  }
  calibrationRouteConfirmationAttempts_ = 0;
  if (++autoCalibrationPass_ > 8) {
    autoCalibrationRunning_ = false;
    restoreBenchPower();
    errorText_ = QStringLiteral("Automatic calibration did not reach ALC 4–5 after 8 passes.");
    emit errorTextChanged();
    emit txWorkflowChanged();
    return;
  }
  if (!txSafetyArmed()) toggleTxSafetyArm();
  if (!txSafetyArmed()) {
    autoCalibrationRunning_ = false;
    restoreBenchPower();
    errorText_ = QStringLiteral("Calibration could not arm: ") + txSafetyStatus();
    emit errorTextChanged();
    emit txWorkflowChanged();
    return;
  }
  startBenchTransmission();
  emit txWorkflowChanged();
}

void AppController::loadAudioFrequencies() {
  const auto layout = profileLayout();
  mainTxAudioHz_ = std::clamp(layout.value("mainTxAudioHz", 1500).toInt(), 200, 2900);
  subTxAudioHz_ = std::clamp(layout.value("subTxAudioHz", 1500).toInt(), 200, 2900);
  mainRxAudioHz_ = subRxAudioHz_ = 1500;
  emit audioFrequencyChanged();
}

void AppController::setWaterfallFrequency(bool mainReceiver, int hz, bool transmit) {
  if (!mainReceiver && !supportsSubReceiver()) return;
  if (!transmit) {
    if (hz < 0 || hz > 3000) return;
    (mainReceiver ? mainRxAudioHz_ : subRxAudioHz_) = hz;
    emit audioFrequencyChanged();
    return;
  }
  setTxAudioFrequency(mainReceiver, hz, false);
}

void AppController::setTxAudioFrequency(bool mainReceiver, int hz, bool keepSequence) {
  if (!mainReceiver && !supportsSubReceiver()) return;
  const auto dial = mainReceiver ? mainFrequencyHz_ : subFrequencyHz_;
  const auto mode = mainReceiver ? mainDecodeMode_ : subDecodeMode_;
  // Reserve the complete FT4/FT8 emission inside the waterfall/audio passband.
  if (hz < 200 || hz > 2900 || (dial && !shdigi::amateurEmissionAllowed(dial, hz, mode))) {
    errorText_ = QStringLiteral("TX audio must be 200–2900 Hz with the full emission inside the amateur band.");
    emit errorTextChanged();
    return;
  }
  auto& offset = mainReceiver ? mainTxAudioHz_ : subTxAudioHz_;
  if (offset == hz && !hound_.active()) return;
  // Like WSJT-X, Clear TX between transmissions keeps CQ / Auto Reply and the
  // contact running: the next message goes out on the new spot.
  if (!(keepSequence && !hound_.active() && sequenceRunning() && !txPreviewRunning())) {
    haltTx(); // Revoke queued waveforms; changing a marker never starts TX.
    if (txPreviewRunning()) cancelTxPreview();
  }
  offset = hz;
  if (decodeSelected_ && selectedMainReceiver_ == mainReceiver) {
    selectedAudioFrequencyHz_ = hz;
    selectedAudioFrequency_ = QStringLiteral("%1 Hz").arg(hz);
    if (qsoLogDraft_.value("started").toLongLong() == 0 && !qsoLogDraft_.isEmpty()) {
      qsoLogDraft_["audioFrequencyHz"] = hz;
      qsoLogDraft_["frequencyHz"] = static_cast<qulonglong>(selectedDialFrequencyHz_ + hz);
      emit logDraftChanged();
    }
    emit selectionChanged();
  }
  auto layout = profileLayout();
  layout[mainReceiver ? "mainTxAudioHz" : "subTxAudioHz"] = hz;
  saveLayout(layout);
  emit audioFrequencyChanged();
  emit onAirSafetyChanged();
}

void AppController::setOperatingMode(OperatingMode mode) {
  operatingMode_ = mode;
  emit qsoMessagePlanChanged();
  emit txWorkflowChanged();
}

void AppController::stopAutomaticOperation() {
  txRetrySkipPartialSlot_ = false;
  if (hound_.active()) stopHound("Stopped; click Fox to call again");
  clearExchangeTimers();
  autoReplyAttemptedCalls_.clear();
  setOperatingMode(OperatingMode::off);
}

void AppController::clearExchangeTimers() {
  qsoSequencer_.stopAutomatic();
  requestedTxDeadline_ = 0;
  sequenceProgressDeadline_ = 0;
  cqResumeAtMilliseconds_ = 0;
  cqResumeAfterSlot_ = 0;
}

void AppController::endExchange() {
  clearExchangeTimers();
  stopTransmitting();
}

void AppController::abandonExchange(const QString& reason) {
  const auto target = selectedTarget_;
  endExchange();
  resetSelection();
  if (!target.isEmpty() && target != QStringLiteral("CQ")) {
    callerQueue_.remove(target);
    // A reply that was just too late (they did answer) resumes the contact.
    callerQueue_.noteAbandoned(target, QDateTime::currentMSecsSinceEpoch());
    emit callersChanged();
  }
  errorText_ = reason + (callingCq() ? QStringLiteral("; resuming CQ.")
                                     : QStringLiteral("; looking for the next station."));
  emit errorTextChanged();
  // Resumed on the next poll, once a cancelled transmission has restored RX.
  if (callingCq()) cqResumeAtMilliseconds_ = QDateTime::currentMSecsSinceEpoch();
}

void AppController::giveUpManualCall() {
  const auto target = selectedTarget_;
  endExchange();
  // A reply that was just too late (they did answer) resumes the contact.
  if (!target.isEmpty() && target != QStringLiteral("CQ"))
    callerQueue_.noteAbandoned(target, QDateTime::currentMSecsSinceEpoch());
  errorText_ = QStringLiteral("No reply from %1 after %2 calls; stopped calling. Transmit to try again.")
                   .arg(target).arg(maximumCallAttempts_);
  emit errorTextChanged();
  emit qsoMessagePlanChanged();
  emit txWorkflowChanged();
}

bool AppController::recentlyAttempted(const QString& call) const {
  const auto attempt = autoReplyAttemptedCalls_.constFind(call);
  return attempt != autoReplyAttemptedCalls_.cend() &&
      QDateTime::currentMSecsSinceEpoch() - *attempt < autoReplyRetryAfterMilliseconds;
}

void AppController::noteAttempted(const QString& call) {
  autoReplyAttemptedCalls_.insert(call, QDateTime::currentMSecsSinceEpoch());
}

void AppController::callCq() {
  if (houndMode_) return;
  noteTxProgress();
  if (callingCq()) { haltTx(); return; }
  if (const auto block = textModeTransmitBlock(true); !block.isEmpty()) {
    errorText_ = block; emit errorTextChanged(); return;
  }
  haltTx();
  if (!connected() || txPreviewRunning()) return;
  // Starting CQ on top of another station costs replies: move to a clear
  // spot first (only when the current one is busy).
  if (cqClearFrequency_) moveToClearFrequency();
  startCqCycle();
}

void AppController::startCqCycle() {
  prepareCq();
  if (qsoMessageIndex_ != shdigi::QsoSequencer::cqMessageIndex) return;
  setOperatingMode(OperatingMode::callingCq);
  requestSelectedTransmission();
}

void AppController::toggleAutoReply() {
  if (houndMode_) return;
  noteTxProgress();
  const bool wasEnabled = autoReply();
  haltTx();
  if (!wasEnabled) {
    if (const auto block = textModeTransmitBlock(true); !block.isEmpty()) {
      errorText_ = block; emit errorTextChanged(); return;
    }
  }
  if (!wasEnabled && connected() && transmitSupported()) {
    setOperatingMode(OperatingMode::autoReply);
  }
}

void AppController::activateDecode(bool mainReceiver, int row) {
  noteTxProgress();
  if (!textModeTransmitBlock(mainReceiver).isEmpty()) return;
  if (houndMode_) { activateHoundDecode(mainReceiver, row); return; }
  if (!(mainReceiver ? mainDecodes_ : subDecodes_).selectionAt(row)) return;
  endExchange();  // A new target keeps CQ / Auto Reply running.
  showDecode(mainReceiver, row);
  requestSelectedTransmission();
}

bool AppController::ensureTargetAvailable() {
  if (houndMode_) return hound_.active() && houndTx_.has_value();
  if (qsoMessageIndex_ == shdigi::QsoSequencer::cqMessageIndex ||
      (!qsoSequencer_.pausedForOtherQso() && !targetBusy(selectedMainReceiver_, selectedTarget_))) return true;
  const auto reason = QStringLiteral("Not calling %1: station is working someone else").arg(selectedTarget_);
  if (autoReply() || callingCq()) { abandonExchange(reason); return false; }
  stopAutomaticOperation();
  errorText_ = reason + QLatin1Char('.');
  emit errorTextChanged();
  return false;
}

void AppController::requestSelectedTransmission() {
  if (!ensureTargetAvailable()) return;
  if (!connected() || !transmitSupported() || selectedQsoMessage().isEmpty()) {
    // Name the actual cause: a USB radio receives fine without a TX audio output.
    if (!connected())
      errorText_ = QStringLiteral("Connect to the radio before transmitting.");
    else if (!transmitSupported())
      errorText_ = radioAdapter_->capabilities().localTxAudio
          ? QStringLiteral("No USB transmit output: choose the radio's USB audio device in Radio profiles, then reconnect.")
          : QStringLiteral("Transmit is not available for this radio connection.");
    else if (stationCallsign_.isEmpty() || stationGrid_.size() < 4)
      errorText_ = QStringLiteral("Set your callsign and grid in Settings before transmitting.");
    else
      errorText_ = QStringLiteral("No message to send: select a decoded station or call CQ.");
    emit errorTextChanged();
    stopAutomaticOperation();
    return;
  }
  requestedTxDeadline_ = QDateTime::currentMSecsSinceEpoch() + 5000;
  requestedRoutePrepared_ = false;
  emit qsoMessagePlanChanged();
  updateRequestedTransmission();
}

void AppController::updateRequestedTransmission() {
  if (sequenceProgressDeadline_ && QDateTime::currentMSecsSinceEpoch() >= sequenceProgressDeadline_) {
    // The partner stopped answering (or stayed busy with others): abandon the
    // contact and find the next one, or, for a call started by hand, stop.
    if (autoReply() || callingCq()) abandonExchange(QStringLiteral("No reply from %1").arg(selectedTarget_));
    else giveUpManualCall();
  }
  if (cqResumeAtMilliseconds_ && QDateTime::currentMSecsSinceEpoch() >= cqResumeAtMilliseconds_)
    resumeCqOrWorkCaller();
  if (!requestedTxDeadline_) return;
  if (QDateTime::currentMSecsSinceEpoch() >= requestedTxDeadline_) {
    stopAutomaticOperation();
    errorText_ = QStringLiteral("TX request stopped: radio did not become ready.");
    emit errorTextChanged();
    return;
  }
  if (txPreviewRunning()) return; // Wait for a cancelled transmission to restore RX.
  if (!dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get())) {
    if (!txCalibrationCurrent()) {
      stopAutomaticOperation();
      startTxWorkflow(); // Retain the existing K4 calibration interlocks.
      return;
    }
    if (!onAirCanConfirm()) {
      if (!requestedRoutePrepared_) {
        // Prepare from receive, keeping the pending request and its mode.
        const bool preparingHound = houndMode_ && hound_.active();
        if (preparingHound) prepareOnAirRoute();
        else if (transmitSupported()) { stopTransmitting(); prepareOnAirRoute(); }
        if (preparingHound && !hound_.active()) return;
        requestedRoutePrepared_ = true;
      }
      return;
    }
  }
  requestedTxDeadline_ = 0;
  startOnAirTransmission();
}

void AppController::prepareCq() {
  if (houndMode_) return;
  if (txPreviewRunning() || automaticQso() || routeTestRunning()) return;
  const auto message = QStringLiteral("%1 %2 %3").arg(QString::fromStdString(shdigi::cqWord(contest_)),
                                                     stationCallsign_, stationGrid_.left(4));
  if (!shdigi::ftx::encodeMessage(mainDecodeMode_, message.toStdString()).succeeded() ||
      stationCallsign_.isEmpty() || stationGrid_.size() < 4) {
    errorText_ = QStringLiteral("Set a valid callsign and grid in Settings before calling CQ.");
    emit errorTextChanged();
    return;
  }
  clearSelection();
  decodeSelected_ = true; // A prepared route intent, also used for directed exchanges.
  selectedMainReceiver_ = true;
  selectedReceiver_ = QStringLiteral("Main / VFO A");
  selectedTxRoute_ = QStringLiteral("VFO A");
  selectedTarget_ = QStringLiteral("CQ");
  selectedDialFrequencyHz_ = mainFrequencyHz_;
  selectedAudioFrequencyHz_ = mainTxAudioHz_;
  selectedAudioFrequency_ = QStringLiteral("%1 Hz").arg(mainTxAudioHz_);
  const qint64 duration = shdigi::slotNanoseconds(mainDecodeMode_);
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  // Transmit on even periods, using the shared partial-slot planner.
  selectedRxSlotEpochNanoseconds_ = ((now / duration) / 2 * 2 - 1) * duration;
  qsoMessages_ = {message};
  qsoMessageIndex_ = shdigi::QsoSequencer::cqMessageIndex;
  static_cast<void>(qsoSequencer_.startCq(stationCallsign_.toStdString()));
  qsoLogDraft_.clear();
  qsoLogSaved_ = false;
  errorText_.clear();
  emit errorTextChanged();
  emit logDraftChanged();
  emit qsoMessagePlanChanged();
  emit selectionChanged();
  emit onAirSafetyChanged();
  emit txWorkflowChanged();
}

void AppController::startTxWorkflow() {
  noteTxProgress();
  if (!automaticQso() && decodeSelected_) {
    if (const auto block = textModeTransmitBlock(selectedMainReceiver_); !block.isEmpty()) {
      errorText_ = block; emit errorTextChanged(); return;
    }
  }
  if (houndMode_ && !hound_.active()) { errorText_ = "Hound: click a fresh Fox decode to authorize calling."; emit errorTextChanged(); return; }
  if (automaticQso()) { haltTx(); return; }
  if (dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get()) && transmitSupported()) {
    if (waveformTransmission_) cancelTxPreview();
    else startOnAirTransmission();
    return;
  }
  if (!transmitSupported()) {
    errorText_ = QStringLiteral(
        "Transmit is not enabled for the selected radio adapter.");
    emit errorTextChanged();
    return;
  }
  if (txPreviewRunning()) {
    autoCalibrationRunning_ = false;
    cancelTxPreview();
    emit txWorkflowChanged();
    return;
  }
  if (!decodeSelected_) return;
  if (qsoMessages().isEmpty()) {
    errorText_ = QStringLiteral(
        "Set your callsign and grid in Settings before calibrating or transmitting.");
    emit errorTextChanged();
    return;
  }
  if (!txCalibrationCurrent()) {
    if (!benchConfirmed()) {
      if (benchCanConfirm())
        emit benchConfirmationRequested();
      else
        prepareBenchTest();
      emit txWorkflowChanged();
      return;
    }
    autoCalibrationRunning_ = true;
    autoCalibrationPass_ = 0;
    calibrationRouteConfirmationAttempts_ = 0;
    startAutomaticCalibrationPass();
    return;
  }
  if (!onAirCanConfirm()) prepareOnAir();
  else startOnAirTransmission();
  emit txWorkflowChanged();
}

bool AppController::onAirConfirmed() const {
  return onAirCanConfirm();
}

QString AppController::onAirSafetyStatus() const {
  if (txOnAirPhysical_ && txSafety_.state() == shdigi::TxSafetyState::streaming)
    return QStringLiteral("K4 ON AIR · %1 W").arg(exactPowerWatts_, 0, 'f', 1);
  if (onAirConfirmed()) return QStringLiteral("ON-AIR READY · %1 W")
      .arg(exactPowerWatts_, 0, 'f', 1);
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (!connected()) return QStringLiteral("On-air locked · radio offline");
  if (testModeTelemetryMilliseconds_ == 0 ||
      now - testModeTelemetryMilliseconds_ > 2500)
    return QStringLiteral("On-air locked · TEST state unknown");
  if (testModeEnabled_) return QStringLiteral("On-air locked · exit TEST mode");
  if (calibratedPeakAlc_ < 4 || calibratedPeakAlc_ > 5 ||
      calibratedHost_ != savedHost() || calibratedAtMilliseconds_ == 0 ||
      now - calibratedAtMilliseconds_ > 30LL * 24 * 60 * 60 * 1000)
    return QStringLiteral("On-air locked · run ALC 4–5 TEST calibration");
  if (powerTelemetryMilliseconds_ == 0 ||
      now - powerTelemetryMilliseconds_ > 2500)
    return QStringLiteral("On-air locked · power unknown");
  if (!decodeSelected_)
    return QStringLiteral("On-air locked · select a decode");
  if (!shdigi::amateurEmissionAllowed(selectedDialFrequencyHz_,
                                      selectedAudioFrequencyHz_, selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_))
    return QStringLiteral("On-air locked · emission outside band");
  auto safety = txSafetySnapshot();
  const auto failures = shdigi::evaluateTxGuards(safety);
  if (!failures.empty()) return QStringLiteral("On-air locked · ") +
      QString::fromStdString(shdigi::txGuardFailureText(failures.front()));
  return QStringLiteral("ON-AIR READY · %1 W").arg(exactPowerWatts_, 0, 'f', 1);
}

void AppController::prepareOnAir() {
  if (dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get())) return;
  if (!transmitSupported()) return;
  haltTx();
  prepareOnAirRoute();
}

void AppController::prepareOnAirRoute() {
  benchConfirmationMilliseconds_ = 0;
  if (!radioControl_->prepareTransmitEnvironment(shdigi::TransmitEnvironment::onAir)) {
    errorText_ = QStringLiteral("Connect the K4 before preparing on-air operation.");
    emit errorTextChanged();
  } else if (decodeSelected_) {
    const shdigi::TxRouteIntent intent{
        .radio = std::string(radioAdapter_->id()), .receiver = selectedMainReceiver_ ? "main" : "sub",
        .vfoOrSlice = selectedMainReceiver_ ? "A" : "B",
        .dialFrequencyHz = selectedDialFrequencyHz_,
        .audioFrequencyHz = selectedAudioFrequencyHz_,
        .mode = selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_};
    const auto plan = radioAdapter_->buildRoutePlan(routeSnapshot(), intent);
    if (!plan.succeeded()) {
      errorText_ = QStringLiteral("On-air route preparation failed: ") +
                   QString::fromStdString(plan.error);
      emit errorTextChanged();
    } else {
      for (const auto& command : plan.prepareCommands)
        if (!radioControl_->sendGuardedControl(command)) {
          errorText_ = QStringLiteral("K4 rejected an on-air route command.");
          emit errorTextChanged();
          break;
        }
      for (const auto& query : plan.confirmationQueries)
        if (!radioControl_->sendGuardedControl(query)) {
          errorText_ = QStringLiteral(
              "K4 on-air route confirmation query failed.");
          emit errorTextChanged();
          break;
        }
    }
  }
  emit benchSafetyChanged();
  emit onAirSafetyChanged();
}

void AppController::confirmOnAir() {
  // Retained for older QML builds; on-air readiness is telemetry-driven.
}

void AppController::restoreBenchPower() {
  if (!benchPowerRestorePending_) return;
  if (radioAudioSink_) radioAudioSink_->endTransmitAudio();
  if (radioControl_->prepareTransmitEnvironment(shdigi::TransmitEnvironment::onAir)) {
    benchPowerRestorePending_ = false;
    benchConfirmationMilliseconds_ = 0;
  } else {
    errorText_ = QStringLiteral("Could not restore pre-calibration power; check the radio power setting.");
    emit errorTextChanged();
  }
}

void AppController::prepareBenchTest() {
  if (dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get())) return;
  if (!transmitSupported()) return;
  benchConfirmationMilliseconds_ = 0;
  if (!radioControl_->prepareTransmitEnvironment(shdigi::TransmitEnvironment::noRfTest)) {
    errorText_ = QStringLiteral("Connect the K4 and wait for fresh power telemetry before preparing a bench test.");
    emit errorTextChanged();
  } else {
    benchPowerRestorePending_ = true;
  }
  emit benchSafetyChanged();
}

void AppController::confirmBenchTest() {
  if (!benchCanConfirm()) return;
  benchConfirmationMilliseconds_ = QDateTime::currentMSecsSinceEpoch();
  emit benchSafetyChanged();
  autoCalibrationRunning_ = true;
  autoCalibrationPass_ = 0;
  calibrationRouteConfirmationAttempts_ = 0;
  startAutomaticCalibrationPass();
}

void AppController::startBenchTransmission() {
  if (!benchConfirmed() || txSafety_.state() != shdigi::TxSafetyState::armed ||
      txPreviewRunning()) return;
  txBenchPhysical_ = true;
  benchPeakAlc_ = 0;
  benchAlcReports_ = 0;
  txLevelResult_.clear();
  emit txAudioLevelChanged();
  startTxPreview();
  if (!txPreviewRunning()) {
    txBenchPhysical_ = false;
    autoCalibrationRunning_ = false;
    restoreBenchPower();
  }
  emit txPreviewChanged();
}

void AppController::startOnAirTransmission() {
  if (clockBlocksTx()) {
    stopAutomaticOperation();
    errorText_ = QStringLiteral("TX blocked: %1. Set the PC clock (NTP) before transmitting.")
                     .arg(clockHealth().reason);
    emit errorTextChanged();
    emit qsoMessagePlanChanged();
    emit txWorkflowChanged();
    return;
  }
  if (!ensureTargetAvailable()) return;
  if (dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get())) {
    if (txPreviewRunning()) return;
    startWaveformTransmission();
    if (!waveformTransmission_) {
      if (automaticQso()) {
        errorText_ = QStringLiteral("Auto QSO stopped: ") +
            (errorText_.isEmpty() ? QStringLiteral("Radio is not ready to transmit") : errorText_);
        emit errorTextChanged();
      }
      stopAutomaticOperation();
    } else if (!houndMode_ && !automaticQso()) {
      qsoSequencer_.selectMessage(qsoMessageIndex_);
      qsoSequencer_.enableAutomatic(maximumCallAttempts_);
    }
    emit qsoMessagePlanChanged();
    emit txWorkflowChanged();
    return;
  }
  if (txPreviewRunning()) return;
  if (!onAirCanConfirm()) {
    if (automaticQso()) {
      stopAutomaticOperation();
      errorText_ = QStringLiteral("Auto QSO stopped: ") + onAirSafetyStatus();
      emit errorTextChanged();
      emit qsoMessagePlanChanged();
      emit txWorkflowChanged();
    }
    return;
  }
  if (!txSafetyArmed()) toggleTxSafetyArm();
  if (!txSafetyArmed()) {
    stopAutomaticOperation();
    emit qsoMessagePlanChanged();
    errorText_ = QStringLiteral("On-air transmission could not arm: ") +
                 txSafetyStatus();
    emit errorTextChanged();
    return;
  }
  txOnAirPhysical_ = true;
  startTxPreview();
  if (!txPreviewRunning()) {
    txOnAirPhysical_ = false;
    stopAutomaticOperation();
  } else if (!houndMode_ && !automaticQso()) {
    qsoSequencer_.selectMessage(qsoMessageIndex_);
    qsoSequencer_.enableAutomatic(maximumCallAttempts_);
  }
  emit qsoMessagePlanChanged();
  emit txPreviewChanged();
}

bool AppController::connected() const {
  return radioControl_->connectionState() == shdigi::RadioConnectionState::ready;
}

QString AppController::modeName(const shdigi::DigitalMode mode) {
  switch (mode) {
    case shdigi::DigitalMode::ft4: return QStringLiteral("FT4");
    case shdigi::DigitalMode::ft2: return QStringLiteral("FT2");
    case shdigi::DigitalMode::rtty: return QStringLiteral("RTTY");
    case shdigi::DigitalMode::ft8: break;
  }
  return QStringLiteral("FT8");
}

shdigi::DigitalMode AppController::digitalMode(const QString& mode) {
  if (mode.compare(QStringLiteral("FT4"), Qt::CaseInsensitive) == 0) return shdigi::DigitalMode::ft4;
  if (mode.compare(QStringLiteral("FT2"), Qt::CaseInsensitive) == 0) return shdigi::DigitalMode::ft2;
  return shdigi::DigitalMode::ft8;
}

QString AppController::stateName(const shdigi::RadioConnectionState state) {
  using State = shdigi::RadioConnectionState;
  switch (state) {
    case State::disconnected: return QStringLiteral("Disconnected");
    case State::connecting: return QStringLiteral("Connecting");
    case State::authenticating: return QStringLiteral("Authenticating");
    case State::initializing: return QStringLiteral("Initializing");
    case State::ready: return QStringLiteral("Connected");
    case State::error: return QStringLiteral("Error");
  }
  return QStringLiteral("Unknown");
}

QString AppController::formatFrequency(const QString& digits) {
  bool ok = false;
  const auto hz = digits.toULongLong(&ok);
  if (!ok) return QStringLiteral("—");
  return QString::number(static_cast<double>(hz) / 1'000'000.0, 'f', 6) +
         QStringLiteral(" MHz");
}

void AppController::connectK4(const QString& host, const int port,
                              const QString& password,
                              const QString& mainMode,
                              const QString& subMode) {
  if (host.trimmed().isEmpty() || port < 1 || port > 65'535 ||
      password.isEmpty()) {
    errorText_ = QStringLiteral("Host, port, and network password are required.");
    emit errorTextChanged();
    return;
  }
  if (radioControl_->connectionState() != shdigi::RadioConnectionState::disconnected &&
      radioControl_->connectionState() != shdigi::RadioConnectionState::error) return;
  const auto adapterName = radioAdapter_->displayName();
  if (stationStore_.activeProfile().value("radioType").toString() !=
          QString::fromLatin1(adapterName.data(),
                              static_cast<qsizetype>(adapterName.size())) ||
      stationStore_.activeProfile().value("connectionMethod").toString() != "Network") {
    errorText_ = "Select a Network profile matching the active radio adapter.";
    emit errorTextChanged(); return;
  }
  auto profile = stationStore_.activeProfile();
  profile["host"] = host.trimmed(); profile["port"] = port; profile["password"] = password;
  profile["mainMode"] = mainMode; profile["subMode"] = subMode;
  stationStore_.saveProfile(profile);
  ++generation_;
  ++mainModeGeneration_;
  ++subModeGeneration_;
  pipeline_->reset();
  mainDecodeMode_ = digitalMode(mainMode);
  subDecodeMode_ = digitalMode(subMode);
  pipeline_->setMainMode(mainDecodeMode_);
  pipeline_->setSubMode(subDecodeMode_);
  applyTextMode(true, textModeFor(mainMode));
  applyTextMode(false, textModeFor(subMode));
  resetSessionData();
  QSettings settings;
  settings.setValue(QStringLiteral("k4/host"), host.trimmed());
  settings.setValue(QStringLiteral("k4/port"), port);
  const shdigi::RadioConnectionOptions options{
    .pathId = "network", .host = host.trimmed().toStdString(),
    .port = static_cast<std::uint16_t>(port),
    .username = profile.value("username").toString().toStdString(),
    .credential = password.toStdString()};
  if (!radioControl_->connectRadio(options)) {
    errorText_ = "Unsupported radio connection options"; emit errorTextChanged();
  }
  emit passwordConsumed();
}

void AppController::disconnectK4() {
  cancelRadioReconnect();
  haltTx();
  benchConfirmationMilliseconds_ = 0;
  cancelTxPreview();
  ++generation_;
  radioControl_->disconnect();
  pipeline_->reset();
  clearSelection();
}

std::optional<quint64> AppController::defaultDialFrequency(
    const quint64 currentHz, const shdigi::DigitalMode mode) {
  // Match actual band limits rather than jumping to the nearest band.
  // FT2 frequencies follow Decodium's defaults.
  struct Band { quint64 low, high, ft8, ft4, ft2; };
  static constexpr Band bands[] = {
      {1'800'000, 2'000'000, 1'840'000, 1'840'000, 1'843'000},
      {3'500'000, 4'000'000, 3'573'000, 3'575'000, 3'578'000},
      {5'250'000, 5'450'000, 5'357'000, 0, 5'360'000},
      {7'000'000, 7'300'000, 7'074'000, 7'047'500, 7'062'000},
      {10'100'000, 10'150'000, 10'136'000, 10'140'000, 10'144'000},
      {14'000'000, 14'350'000, 14'074'000, 14'080'000, 14'084'000},
      {18'068'000, 18'168'000, 18'100'000, 18'104'000, 18'108'000},
      {21'000'000, 21'450'000, 21'074'000, 21'140'000, 21'144'000},
      {24'890'000, 24'990'000, 24'915'000, 24'919'000, 24'923'000},
      {28'000'000, 29'700'000, 28'074'000, 28'180'000, 28'184'000},
      {50'000'000, 54'000'000, 50'313'000, 50'318'000, 50'316'000},
      {144'000'000, 148'000'000, 144'174'000, 144'170'000, 144'177'000}};
  for (const auto& band : bands) {
    if (currentHz < band.low || currentHz > band.high) continue;
    const auto hz = mode == shdigi::DigitalMode::ft4 ? band.ft4
                  : mode == shdigi::DigitalMode::ft2 ? band.ft2 : band.ft8;
    if (hz) return hz;
    break;
  }
  return std::nullopt;
}

AppController::TextMode AppController::textModeFor(const QString& mode) {
  if (mode.compare(QStringLiteral("CW"), Qt::CaseInsensitive) == 0) return TextMode::cw;
  if (mode.compare(QStringLiteral("RTTY"), Qt::CaseInsensitive) == 0) return TextMode::rtty;
  return TextMode::none;
}

void AppController::applyTextMode(const bool mainReceiver, const TextMode mode) {
  auto& current = mainReceiver ? mainTextMode_ : subTextMode_;
  auto& cw = mainReceiver ? mainCw_ : subCw_;
  auto& rtty = mainReceiver ? mainRtty_ : subRtty_;
  pipeline_->setSlotDecodeEnabled(mainReceiver, mode == TextMode::none);
  const bool changed = current != mode;
  // Each CW session starts at the radio's CW pitch when it reports one,
  // otherwise with a wide automatic tone search.
  if (changed && mode == TextMode::cw)
    cw.setPitchCenter(radioCwPitchHz_.value_or(0));
  const bool leftRtty = changed && mainReceiver && current == TextMode::rtty;
  // Callsign highlighting in CW/RTTY text uses Super Check Partial; fetch
  // it the first time a text mode is used (then weekly).
  if (mode != TextMode::none) scp_.updateIfNeeded();
  current = mode;
  cw.setActive(mode == TextMode::cw);
  rtty.setActive(mode == TextMode::rtty);
  if (changed && mainReceiver && mode == TextMode::rtty) applyRadioRttyTones(true);
  if (leftRtty) {
    rttyAfskQueue_.clear();
    rttyKeyerTx_.stop();
    // Put the K4 back to DATA A for FT8 if this app chose FSK D.
    if (k4FskSelected_ && rttyKeyerTx_.keyer() && connected())
      static_cast<void>(rttyKeyerTx_.keyer()->selectRttyMode(false));
    k4FskSelected_ = false;
  }
  if (changed) emit textModeChanged();
}

QString AppController::decodeModeName(const bool mainReceiver) const {
  switch (mainReceiver ? mainTextMode_ : subTextMode_) {
    case TextMode::cw: return QStringLiteral("CW");
    case TextMode::rtty: return QStringLiteral("RTTY");
    case TextMode::none: break;
  }
  return modeName(mainReceiver ? mainDecodeMode_ : subDecodeMode_);
}

QString AppController::textModeTransmitBlock(const bool mainReceiver) const {
  if ((mainReceiver ? mainTextMode_ : subTextMode_) == TextMode::none) return {};
  return QStringLiteral("%1 is in %2 receive mode. Switch %1 to FT8 or FT4 to transmit.")
      .arg(mainReceiver ? QStringLiteral("Main") : QStringLiteral("Sub"), decodeModeName(mainReceiver));
}

QString AppController::cwTransmitStatus() const {
  if (!connected()) return QStringLiteral("Connect to the radio to send CW.");
  auto* keyer = cwTx_.keyer();
  if (!keyer) return QStringLiteral("This radio connection cannot send CW.");
  if (mainTextMode_ != TextMode::cw) return QStringLiteral("Switch Main to CW to send.");
  if (waveformTransmission_ || txPreviewRunning() || automaticQso() ||
      operatingMode_ != OperatingMode::off)
    return QStringLiteral("Stop FT8/FT4 transmit before sending CW.");
  if (!radioInCwMode()) return QStringLiteral("Set the radio to CW to send.");
  if (splitKnown_ && splitEnabled_) return QStringLiteral("Turn split off: CW is sent on VFO A.");
  if (!keyer->cwKeyerReady()) return QStringLiteral("The radio's CW keyer is busy.");
  return {};
}

bool AppController::sendCwText(const QString& text) {
  if (const auto block = cwTransmitStatus(); !block.isEmpty()) {
    errorText_ = block;
    emit errorTextChanged();
    return false;
  }
  const auto normalized = QString::fromStdString(shdigi::normalizeCwText(text.toStdString()));
  if (normalized.isEmpty()) return false;
  QString error;
  if (!cwTx_.send(normalized, keyboard_.cwSpeed(), error)) {
    errorText_ = error;
    emit errorTextChanged();
    return false;
  }
  noteTxProgress();
  mainCw_.appendTransmitted(normalized);
  if (!errorText_.isEmpty()) {
    errorText_.clear();
    emit errorTextChanged();
  }
  return true;
}

bool AppController::sendCwMacro(const int index) { return sendKeyboardMacro(QStringLiteral("CW"), index); }

bool AppController::sendRttyMacro(const int index) { return sendKeyboardMacro(QStringLiteral("RTTY"), index); }

bool AppController::sendKeyboardMacro(const QString& mode, const int index) {
  const auto macro = keyboard_.macroText(mode, index);
  if (macro.trimmed().isEmpty()) {
    errorText_ = QStringLiteral("F%1 has no text. Edit the macros to define it.").arg(index + 1);
    emit errorTextChanged();
    return false;
  }
  const auto expansion = shdigi::expandMacro(macro.toStdString(),
                                             keyboard_.context(stationCallsign_, stationGrid_));
  if (!expansion.ok()) {
    static const QHash<QString, QString> names{
        {"MYCALL", "your callsign (Settings)"}, {"MYGRID", "your grid (Settings)"},
        {"MYNAME", "your name (macro editor)"}, {"CALL", "Call"}, {"NAME", "Name"},
        {"RST", "Sent RST"}, {"RSTR", "Rcvd RST"}, {"EXCH", "Exch"}};
    QStringList parts;
    for (const auto& token : expansion.missing)
      parts << names.value(QString::fromStdString(token), QString::fromStdString(token));
    errorText_ = !expansion.unknown.empty()
        ? QStringLiteral("F%1 uses an unknown token {%2}.").arg(index + 1)
              .arg(QString::fromStdString(expansion.unknown.front()))
        : QStringLiteral("Fill in %1 before sending F%2.").arg(parts.join(", ")).arg(index + 1);
    emit errorTextChanged();
    return false;
  }
  const auto text = QString::fromStdString(expansion.text);
  if (!(mode == QStringLiteral("RTTY") ? sendRttyText(text) : sendCwText(text))) return false;
  if (macro.contains(QStringLiteral("{NR}"), Qt::CaseInsensitive) ||
      macro.contains(QStringLiteral("{CUTNR}"), Qt::CaseInsensitive))
    keyboard_.noteSerialSent();
  if (expansion.logQso) logKeyboardQso(mode);
  return true;
}

void AppController::stopCw() { cwTx_.stop(); }

void AppController::setRadioCwMode() {
  auto* keyer = cwTx_.keyer();
  if (!connected() || !keyer) {
    errorText_ = QStringLiteral("Connect to a radio with a CW keyer first.");
  } else if (radioTransmitting_ || waveformTransmission_ || txPreviewRunning()) {
    errorText_ = QStringLiteral("Return to receive before changing mode.");
  } else if (!keyer->selectCwMode()) {
    errorText_ = QStringLiteral("The radio did not accept the change to CW.");
  } else {
    errorText_.clear();
  }
  emit errorTextChanged();
}

int AppController::callsignClass(const QString& word) const {
  QString call = word.trimmed().toUpper();
  // Punctuation a decoder leaves attached, e.g. "K1ABC?" or "<K1ABC>".
  while (!call.isEmpty() && !call.back().isLetterOrNumber()) call.chop(1);
  while (!call.isEmpty() && !call.front().isLetterOrNumber()) call.remove(0, 1);
  if (call.size() < 3) return 0;
  if (!stationCallsign_.isEmpty()) {
    if (call == stationCallsign_) return 3;
    // Portable forms of your call: the longest part is the base call.
    QString base;
    for (const auto& part : call.split(QLatin1Char('/')))
      if (part.size() > base.size()) base = part;
    if (call.contains(QLatin1Char('/')) && base == stationCallsign_) return 3;
  }
  if (!KeyboardOperator::looksLikeCallsign(call)) return 0;
  return scp_.contains(call) ? 2 : 1;
}

bool AppController::rttyTransmitting() const {
  return rttyKeyerTx_.sending() || (waveformTransmission_ && waveformTransmission_->keyboard) ||
      !rttyAfskQueue_.isEmpty();
}

bool AppController::rttyTransmitAvailable() const {
  // The K4's own encoder, or AFSK through a radio's waveform transport.
  const auto* tx = dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get());
  return rttyKeyerTx_.keyer() != nullptr || (tx && tx->waveformTransmitAvailable());
}

QString AppController::rttyRadioModeLabel() const {
  if (rttyKeyerTx_.keyer()) return QStringLiteral("DATA / FSK D");
  if (radioAdapter_->id() == "icom.ic705") return QStringLiteral("USB-D");
  return QStringLiteral("DATA-U");
}

bool AppController::radioInRttyTxMode() const {
  // K4: DATA (or DATA REV) with the FSK D sub-mode. AFSK radios: the same
  // data mode FT8 uses, not the radio's own RTTY mode.
  if (rttyKeyerTx_.keyer())
    return (mainModeValue_ == 6 || mainModeValue_ == 9) && k4DataSubMode_ == 2;
  if (radioAdapter_->id() == "icom.ic705")
    return mainModeValue_ == 6 && !radioRttyMode_.value_or(false);
  return mainModeValue_ == 12;
}

QString AppController::rttyTransmitStatus() const {
  if (!connected()) return QStringLiteral("Connect to the radio to send RTTY.");
  if (!rttyTransmitAvailable()) return QStringLiteral("This radio connection cannot send RTTY.");
  if (mainTextMode_ != TextMode::rtty) return QStringLiteral("Switch Main to RTTY to send.");
  // An RTTY transmission in progress is fine: typed text queues behind it.
  const bool keyboardWaveform = waveformTransmission_ && waveformTransmission_->keyboard;
  if ((!keyboardWaveform && txPreviewRunning()) || automaticQso() ||
      operatingMode_ != OperatingMode::off)
    return QStringLiteral("Stop FT8/FT4 transmit before sending RTTY.");
  if (cwTx_.sending()) return QStringLiteral("Wait for CW to finish.");
  if (!radioInRttyTxMode())
    return QStringLiteral("Set the radio to %1 to send RTTY.").arg(rttyRadioModeLabel());
  if (splitKnown_ && splitEnabled_) return QStringLiteral("Turn split off: RTTY is sent on VFO A.");
  if (rttyKeyerTx_.keyer() && !rttyKeyerTx_.keyer()->rttyKeyerReady())
    return QStringLiteral("The radio's RTTY encoder is busy.");
  return {};
}

bool AppController::sendRttyText(const QString& text) {
  if (const auto block = rttyTransmitStatus(); !block.isEmpty()) {
    errorText_ = block;
    emit errorTextChanged();
    return false;
  }
  QString shown;
  if (rttyKeyerTx_.keyer()) {
    QString error;
    if (!rttyKeyerTx_.send(text, mainRtty_.baud(), error)) {
      errorText_ = error;
      emit errorTextChanged();
      return false;
    }
    shown = RttyKeyerTransmitter::keyerText(text);
  } else {
    const auto prepared = QString::fromStdString(shdigi::rtty::prepareRttyText(text.toStdString()));
    if (prepared.trimmed().isEmpty()) return false;
    if (waveformTransmission_ && waveformTransmission_->keyboard) {
      // Sent as the next transmission once this one ends.
      if (!rttyAfskQueue_.isEmpty() && !rttyAfskQueue_.endsWith(QLatin1Char('\n')))
        rttyAfskQueue_ += QLatin1Char(' ');
      rttyAfskQueue_ += prepared;
      emit rttyTxChanged();
    } else if (!startRttyWaveform(prepared)) {
      return false;
    }
    shown = prepared;
  }
  noteTxProgress();
  mainRtty_.appendTransmitted(shown.replace(QStringLiteral("\r\n"), QStringLiteral("\n")) +
                              QLatin1Char(' '));
  if (!errorText_.isEmpty()) {
    errorText_.clear();
    emit errorTextChanged();
  }
  emit rttyTxChanged();
  return true;
}

bool AppController::startRttyWaveform(const QString& text) {
  if (waveformTransmission_ || !connected() ||
      !dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get()) || !transmitSupported())
    return false;
  const auto prepared = shdigi::rtty::prepareRttyText(text.toStdString());
  const double baud = mainRtty_.baud();
  const double seconds = shdigi::rtty::rttyTextSeconds(prepared, baud) + 0.7;
  if (seconds * 1e9 > static_cast<double>(shdigi::maximumTransmitNanoseconds(shdigi::DigitalMode::rtty))) {
    errorText_ = QStringLiteral("That text takes %1 s to send; RTTY transmissions are limited to 60 s.")
        .arg(seconds, 0, 'f', 0);
    emit errorTextChanged();
    return false;
  }
  auto safety = txSafetySnapshot();
  const double center = mainRtty_.center();
  safety.route.receiver = "main";
  safety.route.vfoOrSlice = "A";
  safety.route.dialFrequencyHz = mainFrequencyHz_;
  safety.route.audioFrequencyHz = static_cast<std::uint32_t>(std::lround(center));
  safety.route.mode = shdigi::DigitalMode::rtty;
  safety.routeConfirmed = radioAdapter_->routeMatches(routeSnapshot(), safety.route);
  safety.payloadReady = !prepared.empty();
  if (!shdigi::amateurEmissionAllowed(safety.route.dialFrequencyHz,
                                     safety.route.audioFrequencyHz, safety.route.mode)) {
    errorText_ = QStringLiteral("Radio TX requires an amateur-band frequency.");
    emit errorTextChanged();
    return false;
  }
  if (const auto failure = waveformPreflightFailure(safety, false)) {
    if (!failure->isEmpty()) { errorText_ = *failure; emit errorTextChanged(); }
    return false;
  }
  // Mark is the higher tone unless the receiver is reversed: transmit the
  // same tones being decoded.
  const double half = mainRtty_.shift() / 2.0;
  shdigi::rtty::RttyTxSettings tx;
  tx.markHz = mainRtty_.reverse() ? center - half : center + half;
  tx.spaceHz = mainRtty_.reverse() ? center + half : center - half;
  tx.baud = baud;
  tx.amplitude = std::min(0.95, shdigi::txAudioGain(txAudioLevelPercent_));
  auto samples = shdigi::rtty::rttyWaveform(prepared, tx);
  if (samples.empty()) {
    errorText_ = QStringLiteral("The RTTY waveform could not be built for these tones.");
    emit errorTextChanged();
    return false;
  }
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  WaveformTransmission transmission;
  transmission.plan = {.route = safety.route, .message = QString::fromStdString(prepared).simplified().toStdString(),
      .slotStartEpochNanoseconds = now + 800'000'000,
      .transmitDurationNanoseconds = static_cast<qint64>(samples.size()) * 1'000'000'000LL / 12000};
  transmission.safety = safety;
  transmission.samples = std::move(samples);
  transmission.keyboard = true;
  transmission.epochBaseline = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  transmission.clock.start();
  waveformTransmission_ = std::move(transmission);
  waveformTxStatus_ = QStringLiteral("Radio preparing RTTY transmission");
  emit txPreviewChanged();
  emit rttyTxChanged();
  return true;
}

void AppController::stopRtty() {
  rttyAfskQueue_.clear();
  rttyKeyerTx_.stop();
  if (waveformTransmission_ && waveformTransmission_->keyboard) cancelTxPreview();
  emit rttyTxChanged();
}

void AppController::setRadioRttyMode() {
  if (!connected() || !rttyTransmitAvailable()) {
    errorText_ = QStringLiteral("Connect to a radio that can send RTTY first.");
  } else if (radioTransmitting_ || waveformTransmission_ || txPreviewRunning()) {
    errorText_ = QStringLiteral("Return to receive before changing mode.");
  } else if (auto* keyer = rttyKeyerTx_.keyer()) {
    if (keyer->selectRttyMode(true)) {
      k4FskSelected_ = true;
      errorText_.clear();
    } else {
      errorText_ = QStringLiteral("The radio did not accept the change to FSK D.");
    }
  } else {
    // Retune to the same dial: the adapter's tune commands select the data
    // mode FT8 uses (IC-705 USB-D, FTX-1 DATA-U) and report any problem.
    tuneDial(true, QString::number(mainFrequencyHz_), true);
    return;
  }
  emit errorTextChanged();
}

void AppController::applyRadioCwPitch(const bool force) {
  if (!radioCwPitchHz_) return;
  for (auto* cw : {&mainCw_, &subCw_}) {
    const bool active = cw == &mainCw_ ? mainTextMode_ == TextMode::cw : subTextMode_ == TextMode::cw;
    if (active && (force || cw->pitchCenter() != *radioCwPitchHz_)) cw->setPitchCenter(*radioCwPitchHz_);
  }
}

void AppController::applyRadioRttyTones(const bool force) {
  if (mainTextMode_ != TextMode::rtty || !radioRttyMode_.value_or(false) || !radioRttyMarkHz_ ||
      !radioRttyShiftHz_ || !radioRttySpaceAboveMark_)
    return;
  const int mark = *radioRttyMarkHz_, shift = *radioRttyShiftHz_;
  const bool spaceAbove = *radioRttySpaceAboveMark_;
  const auto key = QStringLiteral("%1/%2/%3").arg(mark).arg(shift).arg(spaceAbove);
  if (!force && key == appliedRttyTones_) return;
  appliedRttyTones_ = key;
  mainRtty_.setShift(shift);
  // The demodulator takes mark as the higher tone unless reversed.
  mainRtty_.setReverse(spaceAbove);
  mainRtty_.tune(static_cast<int>(std::lround(mark + (spaceAbove ? shift : -shift) / 2.0)), false);
}

void AppController::updateRadioToneNote() {
  QString note;
  if (radioRttyMode_.value_or(false) && radioRttyMarkHz_ && radioRttyShiftHz_)
    note = QStringLiteral("Radio RTTY: mark %1 Hz, shift %2 Hz").arg(*radioRttyMarkHz_).arg(*radioRttyShiftHz_);
  else if (radioRttyMode_.value_or(false))
    note = QStringLiteral("Radio RTTY mode: mark tone not reported; click the signal to tune");
  if (radioCwPitchHz_) {
    if (!note.isEmpty()) note += QStringLiteral(" · ");
    note += QStringLiteral("CW pitch %1 Hz").arg(*radioCwPitchHz_);
  }
  if (note == radioToneNote_) return;
  radioToneNote_ = note;
  emit rttyTxChanged();
}

bool AppController::logKeyboardQso(const QString& mode) {
  const auto call = keyboard_.call();
  if (!KeyboardOperator::looksLikeCallsign(call)) {
    errorText_ = QStringLiteral("Enter the other station's call before logging.");
    emit errorTextChanged();
    return false;
  }
  const bool rtty = mode == QStringLiteral("RTTY");
  // Log the receiver running this mode; Main when both or neither do.
  const auto wanted = rtty ? TextMode::rtty : TextMode::cw;
  const bool onMain = mainTextMode_ == wanted || subTextMode_ != wanted;
  const quint64 dial = onMain ? mainFrequencyHz_ : subFrequencyHz_;
  if (dial == 0) {
    errorText_ = QStringLiteral("The radio frequency is not known yet; log from the logbook instead.");
    emit errorTextChanged();
    return false;
  }
  // In the radio's own RTTY mode the dial shows the mark frequency; in a
  // data mode RTTY tones are audio offsets from the dial. CW mode reports
  // the carrier.
  const bool radioShowsMark = onMain && radioRttyMode_.value_or(false);
  const auto frequency = rtty && !radioShowsMark
      ? dial + static_cast<quint64>(std::llround((onMain ? mainRtty_ : subRtty_).center()))
      : dial;
  const auto now = QDateTime::currentMSecsSinceEpoch();
  QVariantMap entry{{"call", call}, {"mode", rtty ? "RTTY" : "CW"},
                    {"frequencyHz", static_cast<qulonglong>(frequency)},
                    {"started", keyboard_.qsoStartedMs() ? keyboard_.qsoStartedMs() : now},
                    {"ended", now}, {"reportSent", keyboard_.reportSent()},
                    {"reportReceived", keyboard_.reportReceived()},
                    {"stationCall", stationCallsign_}, {"stationGrid", stationGrid_}};
  if (!keyboard_.name().isEmpty()) entry["name"] = keyboard_.name();
  if (keyboard_.serialSent()) entry["serialSent"] = QString::fromStdString(shdigi::formatSerial(keyboard_.serial()));
  if (const auto exchange = keyboard_.exchange(); !exchange.isEmpty()) {
    static const QRegularExpression digits(QStringLiteral("^[0-9]+$"));
    entry[digits.match(exchange).hasMatch() ? "serialReceived" : "exchangeReceived"] = exchange;
  }
  if (!saveQsoLog(entry)) return false;
  keyboard_.completeQso();
  errorText_ = QStringLiteral("Logged %1 on %2 %3.").arg(call, rtty ? "RTTY" : "CW",
      QString::number(frequency / 1e6, 'f', 4));
  emit errorTextChanged();
  return true;
}

void AppController::retuneForDecodeMode(const bool mainReceiver) {
  if (!connected()) return;
  const auto currentHz = mainReceiver ? mainFrequencyHz_ : subFrequencyHz_;
  const auto mode = mainReceiver ? mainDecodeMode_ : subDecodeMode_;
  if (const auto hz = defaultDialFrequency(currentHz, mode))
    tuneReceiver(mainReceiver, QString::number(*hz));
}

void AppController::setMainDecodeMode(const QString& mode) { setDecodeMode(true, mode); }

void AppController::setSubDecodeMode(const QString& mode) { setDecodeMode(false, mode); }

void AppController::setDecodeMode(const bool mainReceiver, const QString& mode) {
  const auto textMode = textModeFor(mode);
  if (houndMode_ && (mode == "FT4" || mode == "FT2" || textMode != TextMode::none)) setHoundMode(false);
  const auto nextMode = digitalMode(mode);
  auto& digital = mainReceiver ? mainDecodeMode_ : subDecodeMode_;
  const auto currentText = mainReceiver ? mainTextMode_ : subTextMode_;
  if (textMode == currentText && (textMode != TextMode::none || nextMode == digital)) return;
  if (radioTransmitting_ || txPreviewRunning()) {
    errorText_ = QStringLiteral("Return to receive before changing mode.");
    emit errorTextChanged(); return;
  }
  if (connected() && radioOperationStatus() == QStringLiteral("RX/TX unknown")) {
    errorText_ = QStringLiteral("Waiting for a fresh radio RX state before changing mode.");
    emit errorTextChanged(); return;
  }
  ++(mainReceiver ? mainModeGeneration_ : subModeGeneration_);
  if (textMode != TextMode::none) {
    // Receive-only text modes: stop FT8/FT4 automation that could use this receiver.
    if (callingCq() || autoReply() || automaticQso() || replyListening()) haltTx();
    if (decodeSelected_ && selectedMainReceiver_ == mainReceiver) clearSelection();
    applyTextMode(mainReceiver, textMode);
    // Main (VFO A) is where CW and RTTY are sent: put the radio in the
    // matching mode. A radio already in its own RTTY mode (IC-705 RTTY,
    // FTX-1 RTTY-L/U) is left there for listening; the K4 always uses FSK D.
    if (mainReceiver && connected()) {
      if (textMode == TextMode::cw && cwTx_.keyer() && !radioInCwMode()) {
        setRadioCwMode();
      } else if (textMode == TextMode::rtty && rttyTransmitAvailable() && !radioInRttyTxMode() &&
                 (rttyKeyerTx_.keyer() || !radioRttyMode_.value_or(false))) {
        setRadioRttyMode();
      }
    }
    return;
  }
  applyTextMode(mainReceiver, TextMode::none);
  digital = nextMode;
  if (mainReceiver) pipeline_->setMainMode(digital);
  else pipeline_->setSubMode(digital);
  if (decodeSelected_ && selectedMainReceiver_ == mainReceiver) clearSelection();
  retuneForDecodeMode(mainReceiver);
}

QString AppController::radioOperationStatus() const {
  if (!connected()) return QStringLiteral("—");
  if (txTelemetryMilliseconds_ == 0 ||
      QDateTime::currentMSecsSinceEpoch() - txTelemetryMilliseconds_ > 2500)
    return QStringLiteral("RX/TX unknown");
  if (radioTransmitting_) return QStringLiteral("TX");
  return splitKnown_ && splitEnabled_ ? QStringLiteral("RX · Split") : QStringLiteral("RX");
}

void AppController::tuneReceiver(const bool mainReceiver,
                                 const QString& frequency) {
  // A CW or RTTY receiver keeps the radio's mode (CW, FSK D, RTTY); only the
  // digital modes put the radio in DATA.
  const auto textMode = mainReceiver ? mainTextMode_ : subTextMode_;
  tuneDial(mainReceiver, frequency, textMode == TextMode::none);
}

void AppController::tuneDial(const bool mainReceiver, const QString& frequency,
                             const bool selectDataMode) {
  if (!connected()) {
    errorText_ = QStringLiteral("Connect to the radio before changing frequency.");
    emit errorTextChanged();
    return;
  }
  if (radioTransmitting_ || txPreviewRunning()) {
    errorText_ = QStringLiteral("Return to receive before changing frequency.");
    emit errorTextChanged();
    return;
  }

  auto text = frequency.trimmed();
  text.remove(QStringLiteral("MHz"), Qt::CaseInsensitive);
  text.remove(',');
  text = text.trimmed();
  bool valid = false;
  const auto entered = text.toDouble(&valid);
  if (!valid || !std::isfinite(entered) || entered <= 0.0) {
    errorText_ = QStringLiteral(
        "Enter a frequency in MHz (for example 14.074) or Hz.");
    emit errorTextChanged();
    return;
  }
  const auto hz = entered >= 100'000.0
      ? static_cast<quint64>(std::llround(entered))
      : static_cast<quint64>(std::llround(entered * 1'000'000.0));
  if (hz < 100'000 || hz > 500'000'000) {
    errorText_ = QStringLiteral(
        "Enter a frequency in MHz (for example 14.074) or Hz.");
    emit errorTextChanged();
    return;
  }

  if (txTelemetryMilliseconds_ == 0 ||
      QDateTime::currentMSecsSinceEpoch() - txTelemetryMilliseconds_ > 2500) {
    errorText_ = QStringLiteral("Waiting for a fresh radio RX state before changing frequency.");
    emit errorTextChanged(); return;
  }
  clearSelection();
  const auto plan = radioAdapter_->tuneReceiver(
      mainReceiver ? "main" : "sub", hz, selectDataMode);
  if (!plan.succeeded()) {
    errorText_ = QString::fromStdString(plan.error);
    emit errorTextChanged();
    return;
  }
  bool accepted = true;
  for (const auto& command : plan.commands)
    accepted = radioControl_->sendGuardedControl(command) && accepted;
  for (const auto& query : plan.confirmationQueries)
    accepted = radioControl_->sendGuardedControl(query) && accepted;
  if (!accepted) {
    const auto name = radioAdapter_->displayName();
    errorText_ = QStringLiteral("Could not send the frequency change to %1.")
        .arg(QString::fromUtf8(name.data(), name.size()));
    emit errorTextChanged();
    return;
  }
  if (!errorText_.isEmpty()) {
    errorText_.clear();
    emit errorTextChanged();
  }
}

AppController::AudioToRf AppController::audioToRf(const bool main) const {
  // RF of an audio tone a: dial + sign * (a - offset).
  const auto mode = main ? mainModeValue_ : subModeValue_;
  if (main && radioRttyMode_.value_or(false) && radioRttyMarkHz_)
    return {static_cast<double>(*radioRttyMarkHz_),
            radioRttySpaceAboveMark_.value_or(true) ? -1.0 : 1.0};
  const double pitch = radioCwPitchHz_.value_or(600);
  if (mode == 3) return {pitch, 1.0};
  if (mode == 7) return {pitch, -1.0};
  if (mode == 1 || mode == 9) return {0.0, -1.0};
  return {0.0, 1.0};
}

double AppController::listenAudioHz(const bool main) const {
  const auto mode = main ? mainTextMode_ : subTextMode_;
  if (mode == TextMode::rtty) return (main ? mainRtty_ : subRtty_).center();
  if (mode == TextMode::cw) {
    // A narrowed decoder window wins; otherwise the radio's sidetone pitch.
    const auto& cw = main ? mainCw_ : subCw_;
    if (cw.pitchCenter() > 0) return cw.pitchCenter();
    return radioCwPitchHz_.value_or(600);
  }
  return main ? mainRxAudioHz_ : subRxAudioHz_;
}

void AppController::handlePanadapter(const shdigi::RadioPanadapterFrame& frame) {
  if (frame.levelsDb.empty() || frame.highHz <= frame.lowHz) return;
  if (!frame.main && !subEnabled_) return;
  const auto now = QDateTime::currentMSecsSinceEpoch();
  auto& at = frame.main ? mainPanadapterAt_ : subPanadapterAt_;
  if (now - at < 66) return;
  at = now;
  const auto dial = static_cast<double>(frame.main ? mainFrequencyHz_ : subFrequencyHz_);
  const auto map = audioToRf(frame.main);
  const auto rf = [&](double audio) { return dial + map.sign * (audio - map.offsetHz); };
  QVariantMap info{{QStringLiteral("lowHz"), static_cast<double>(frame.lowHz)},
                   {QStringLiteral("highHz"), static_cast<double>(frame.highHz)},
                   {QStringLiteral("dialHz"), dial}};
  if (dial > 0) {
    info.insert(QStringLiteral("audioLowHz"), std::min(rf(0), rf(3000)));
    info.insert(QStringLiteral("audioHighHz"), std::max(rf(0), rf(3000)));
    info.insert(QStringLiteral("listenHz"), rf(listenAudioHz(frame.main)));
  }
  QVariantList levels;
  levels.reserve(static_cast<qsizetype>(frame.levelsDb.size()));
  for (const auto level : frame.levelsDb) levels.append(level);
  emit panadapterReady(frame.main, info, levels);
}

void AppController::tuneToRf(const bool mainReceiver, const double hz) {
  if (!std::isfinite(hz) || hz <= 0) return;
  const auto map = audioToRf(mainReceiver);
  const auto dial = hz - map.sign * (listenAudioHz(mainReceiver) - map.offsetHz);
  // Elecraft and Icom tune in 10 Hz steps comfortably; round to that.
  const auto rounded = std::llround(dial / 10.0) * 10;
  tuneReceiver(mainReceiver, QString::number(rounded));
}

void AppController::setStationIdentity(const QString& callsign,
                                       const QString& grid) {
  const auto normalizedCall = callsign.trimmed().toUpper();
  const auto normalizedGrid = grid.trimmed().toUpper();
  if (normalizedCall == stationCallsign_ && normalizedGrid == stationGrid_) return;
  haltTx();
  if (qsoMessageIndex_ == shdigi::QsoSequencer::cqMessageIndex) clearSelection();
  stationCallsign_ = normalizedCall;
  stationGrid_ = normalizedGrid;
  QSettings settings;
  settings.setValue(QStringLiteral("station/callsign"), stationCallsign_);
  settings.setValue(QStringLiteral("station/grid"), stationGrid_);
  mainDecodes_.setHomeGrid(stationGrid_);
  subDecodes_.setHomeGrid(stationGrid_);
  mainDecodes_.setStationCall(stationCallsign_);
  subDecodes_.setStationCall(stationCallsign_);
  configurePskReporter();
  configureDxCluster();
  emit stationIdentityChanged();
  rebuildQsoMessagePlan();
}

void AppController::setWsjtUdpSettings(const bool enabled, const QString& host,
                                       const int port) {
  const auto normalizedHost = host.trimmed();
  if (normalizedHost.isEmpty() || port < 1 || port > 65535) {
    errorText_ = QStringLiteral("Enter a valid WSJT-X UDP address and port.");
    emit errorTextChanged();
    return;
  }
  wsjtUdpEnabled_ = enabled;
  wsjtUdpHost_ = normalizedHost;
  wsjtUdpPort_ = port;
  QSettings settings;
  settings.setValue(QStringLiteral("wsjtUdp/enabled"), enabled);
  settings.setValue(QStringLiteral("wsjtUdp/host"), wsjtUdpHost_);
  settings.setValue(QStringLiteral("wsjtUdp/port"), wsjtUdpPort_);
  wsjtUdp_.configure(enabled, wsjtUdpHost_, static_cast<quint16>(wsjtUdpPort_));
  if (!enabled && !wsjtHighlights_.isEmpty()) {
    wsjtHighlights_.clear();
    emit wsjtHighlightsChanged();
  }
  emit wsjtUdpSettingsChanged();
}

void AppController::setWsjtUdpRemoteTx(const bool allowed) {
  wsjtUdpRemoteTx_ = allowed;
  QSettings().setValue(QStringLiteral("wsjtUdp/remoteTx"), allowed);
  emit wsjtUdpSettingsChanged();
}

void AppController::setApDecoding(const bool enabled) {
  apDecoding_ = enabled;
  if (pipeline_) pipeline_->setPreviousPeriodDecoding(enabled);
  QSettings().setValue(QStringLiteral("decoder/apDecoding"), enabled);
  emit operatingSettingsChanged();
}

void AppController::setNtpClockCheck(const bool enabled) {
  ntpClockCheck_ = enabled;
  QSettings().setValue(QStringLiteral("clock/ntpCheck"), enabled);
  if (!enabled) ntpClock_.stop();
  else if (clockCheckStarted_ && !ntpClock_.running()) ntpClock_.start();
  emit operatingSettingsChanged();
  emit streamHealthChanged();
}

void AppController::enableLogFiles(const QString& folder) {
  const auto root = folder.isEmpty()
      ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) : folder;
  if (root.isEmpty() || !QDir().mkpath(root)) return;
  sequenceLogPath_ = root + QStringLiteral("/sequence.log");
  decodeLogPath_ = root + QStringLiteral("/ALL.TXT");
  logSequenceEvent(QStringLiteral("shDigital %1 started").arg(QStringLiteral(SHDIGI_VERSION)));
}

void AppController::appendLogFile(const QString& path, const QByteArray& text, const qint64 rotateBytes) {
  // Keep the current file and one previous (name.1) once it grows past the limit.
  if (QFileInfo(path).size() > rotateBytes) {
    QFile::remove(path + QStringLiteral(".1"));
    QFile::rename(path, path + QStringLiteral(".1"));
  }
  QFile file(path);
  if (file.open(QIODevice::Append | QIODevice::Text)) file.write(text);
}

void AppController::logSequenceEvent(const QString& text) {
  if (sequenceLogPath_.isEmpty()) return;
  appendLogFile(sequenceLogPath_,
                (QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")) +
                 QStringLiteral("  ") + text + QLatin1Char('\n')).toUtf8(),
                2LL * 1024 * 1024);
}

QString AppController::decodeLogLine(const qint64 slotMilliseconds, const quint64 dialHz, const bool transmit,
                                     const shdigi::DigitalMode mode, const int snrDb,
                                     const double deltaTimeSeconds, const int audioHz, const QString& text) {
  const auto time = QDateTime::fromMSecsSinceEpoch(slotMilliseconds, QTimeZone::UTC)
                        .toString(QStringLiteral("yyMMdd_HHmmss"));
  return QString::asprintf("%s %10.3f %s %-6s %4d %4.1f %4d ", qPrintable(time), dialHz / 1e6,
                           transmit ? "Tx" : "Rx", qPrintable(modeName(mode)), snrDb,
                           deltaTimeSeconds, audioHz) + text;
}

void AppController::appendDecodeLog(const QStringList& lines) {
  if (!decodeLog_ || decodeLogPath_.isEmpty() || lines.isEmpty()) return;
  // Large like WSJT-X's ALL.TXT; one previous file is kept past 100 MB.
  appendLogFile(decodeLogPath_, (lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8(),
                100LL * 1024 * 1024);
}

bool AppController::validContestExchange(const int contest, const QString& exchange) const {
  if (contest == 0) return true;
  if (contest < 0 || contest > 2) return false;
  return shdigi::validContestExchange(static_cast<shdigi::FtxContest>(contest),
                                      exchange.simplified().toUpper().toStdString());
}

QString AppController::contestName() const {
  switch (contest_) {
    case shdigi::FtxContest::fieldDay: return QStringLiteral("ARRL Field Day");
    case shdigi::FtxContest::rttyRoundup: return QStringLiteral("RTTY Roundup");
    case shdigi::FtxContest::none: break;
  }
  return {};
}

QString AppController::setContest(const int contest, const QString& fieldDayExchange,
                                  const QString& roundupExchange) {
  const auto fieldDay = fieldDayExchange.simplified().toUpper();
  const auto roundup = roundupExchange.simplified().toUpper();
  QString error;
  if (contest < 0 || contest > 2) error = QStringLiteral("Unknown contest.");
  else if (contest == 1 && !validContestExchange(1, fieldDay))
    error = QStringLiteral("Contest not changed: Field Day exchange must be transmitters and class, then section (e.g. 1D STX).");
  else if (contest == 2 && !validContestExchange(2, roundup))
    error = QStringLiteral("Contest not changed: RTTY Roundup exchange must be a state, province or serial number (e.g. TX).");
  if (!error.isEmpty()) {
    errorText_ = error;
    emit errorTextChanged();
    return error;
  }
  QSettings settings;
  settings.setValue(QStringLiteral("contest/mode"), contest);
  settings.setValue(QStringLiteral("contest/fieldDayExchange"), fieldDay);
  settings.setValue(QStringLiteral("contest/roundupExchange"), roundup);
  const bool changed = static_cast<int>(contest_) != contest ||
      (contest == 1 && fieldDay != fieldDayExchange_) || (contest == 2 && roundup != roundupExchange_);
  contest_ = static_cast<shdigi::FtxContest>(contest);
  fieldDayExchange_ = fieldDay;
  roundupExchange_ = roundup;
  qsoSequencer_.setContest(contest_ != shdigi::FtxContest::none);
  // A contact not yet transmitting picks up the new messages.
  if (changed && decodeSelected_ && !transmitRequested() && !txPreviewRunning() &&
      qsoMessageIndex_ != shdigi::QsoSequencer::cqMessageIndex && operatingMode_ == OperatingMode::off)
    rebuildQsoMessagePlan();
  emit operatingSettingsChanged();
  return {};
}

shdigi::StationIdentity AppController::stationIdentity() const {
  return {.callsign = stationCallsign_.toStdString(), .grid = stationGrid_.toStdString(), .contest = contest_,
          .exchange = (contest_ == shdigi::FtxContest::fieldDay ? fieldDayExchange_ : roundupExchange_).toStdString()};
}

bool AppController::workedRecently(const QString& call, const QString& band, const QString& mode) const {
  const auto today = QDateTime::currentDateTimeUtc().date();
  return stationStore_.workedOnUtcDate(call, band, mode, today) ||
      (contest_ != shdigi::FtxContest::none && stationStore_.workedOnUtcDate(call, band, mode, today.addDays(-1)));
}

void AppController::setCqClearFrequency(const bool enabled) {
  cqClearFrequency_ = enabled;
  QSettings().setValue(QStringLiteral("operating/cqClearFrequency"), enabled);
  emit operatingSettingsChanged();
}

// Width above the lowest tone: 8 tones of 6.25 Hz (FT8), 4 of 20.8 Hz (FT4),
// 4 of 41.7 Hz (FT2).
static int ftxSignalWidthHz(const shdigi::DigitalMode mode) {
  return mode == shdigi::DigitalMode::ft2 ? 167 : mode == shdigi::DigitalMode::ft4 ? 84 : 50;
}

std::optional<int> AppController::clearMainTxFrequency() const {
  const auto mode = mainDecodeMode_;
  if (mode == shdigi::DigitalMode::rtty) return std::nullopt;
  const qint64 period = shdigi::slotMilliseconds(mode);
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  // The last four periods: both T/R sequences, as stations in ours would
  // collide with us and stations in the other with our callers' replies.
  std::vector<aids::BusySignal> busy;
  for (int row = 0; row < mainDecodes_.rowCount(); ++row) {
    const auto selection = mainDecodes_.selectionAt(row);
    if (!selection || selection->mode == shdigi::DigitalMode::rtty ||
        selection->slotMilliseconds > now || now - selection->slotMilliseconds > 4 * period ||
        !std::isfinite(selection->message.frequencyHz))
      continue;
    // Stations answering us are ours to keep, not signals to avoid.
    if (QString::fromStdString(selection->message.call1).compare(stationCallsign_, Qt::CaseInsensitive) == 0 &&
        !stationCallsign_.isEmpty())
      continue;
    busy.push_back({selection->message.frequencyHz, static_cast<double>(ftxSignalWidthHz(selection->mode))});
  }
  const int width = ftxSignalWidthHz(mode);
  return aids::clearTxFrequency(busy, width, mainTxAudioHz_, 300, 2800 - width, [&](int hz) {
    return !mainFrequencyHz_ || shdigi::amateurEmissionAllowed(mainFrequencyHz_, static_cast<std::uint32_t>(hz), mode);
  });
}

void AppController::moveToClearFrequency() {
  const auto hz = clearMainTxFrequency();
  if (!hz) return;
  if (*hz == mainTxAudioHz_) return;
  const int from = mainTxAudioHz_;
  setTxAudioFrequency(true, *hz, true);
  if (mainTxAudioHz_ == *hz)
    logSequenceEvent(QStringLiteral("note   TX moved from %1 to %2 Hz (clear)").arg(from).arg(*hz));
}

void AppController::setWorkNextCaller(const bool enabled) {
  workNextCaller_ = enabled;
  QSettings().setValue(QStringLiteral("operating/workNextCaller"), enabled);
  emit operatingSettingsChanged();
}

void AppController::setDecodeLog(const bool enabled) {
  decodeLog_ = enabled;
  QSettings().setValue(QStringLiteral("logging/decodeLog"), enabled);
  emit operatingSettingsChanged();
}

void AppController::openLogFolder() const {
  const auto folder = QFileInfo(decodeLogPath_.isEmpty() ? sequenceLogPath_ : decodeLogPath_).absolutePath();
  if (!folder.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

QString AppController::noticeText() const {
  QFile file(QStringLiteral(":/legal/NOTICE"));
  return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

void AppController::startClockCheck() {
  clockCheckStarted_ = true;
  if (ntpClockCheck_ && !ntpClock_.running()) ntpClock_.start();
}

aids::ClockHealth AppController::clockHealth() const {
  // The shortest period in use sets how far off the clock may be.
  auto period = shdigi::slotMilliseconds(mainDecodeMode_);
  if (subEnabled_) period = std::min(period, shdigi::slotMilliseconds(subDecodeMode_));
  return aids::clockHealth(dtMonitor_, ntpClock_.offsetSeconds(), aids::clockLimits(period));
}

void AppController::installApProviders() {
  // WSJT-X runs its "a7" next-message decoding only with AP enabled.
  pipeline_->setPreviousPeriodDecoding(apDecoding_);
  for (const bool main : {true, false})
    pipeline_->setApHypothesisProvider(main, [this, main](const shdigi::DigitalMode mode) {
      return apHypotheses(main, mode);
    });
}

std::vector<shdigi::ApHypothesis> AppController::apHypotheses(
    const bool mainReceiver, const shdigi::DigitalMode mode) const {
  std::vector<shdigi::ApHypothesis> hypotheses;
  // Only while this receiver is in use for a CQ or an exchange (Hound has its
  // own message forms), and only with a call that fits a standard message.
  if (!apDecoding_ || !decodeSelected_ || selectedMainReceiver_ != mainReceiver ||
      houndMode_ || stationCallsign_.isEmpty())
    return hypotheses;
  const auto standard = [&](const QString& text) -> std::vector<std::uint8_t> {
    auto encoded = shdigi::ftx::encodeMessage(mode, text.toStdString());
    const auto& bits = encoded.payload;
    if (!encoded.succeeded() || bits.size() != 77 || bits[74] || bits[75] || !bits[76]) return {};
    return std::move(encoded.payload);  // i3 = 1: call1, call2, report.
  };
  const auto myCall = stationCallsign_.trimmed().toUpper();
  // A reply from the partner: both calls known, near the partner's frequency.
  const auto target = selectedTarget_.trimmed().toUpper();
  if (!qsoSequencer_.targetCall().empty() && !target.isEmpty() && target != QStringLiteral("CQ")) {
    const auto payload = standard(myCall + ' ' + target + QStringLiteral(" RRR"));
    const int partnerHz = mainReceiver ? mainRxAudioHz_ : subRxAudioHz_;
    // Once our R-report (or RR73) is out, the partner's next message is
    // known in full: it is checked directly against the received bits,
    // which reaches about 2 dB below normal decoding near their frequency.
    if (partnerHz > 0 && (qsoMessageIndex_ == 2 || qsoMessageIndex_ == 3)) {
      const QStringList endings = qsoMessageIndex_ == 2
          ? QStringList{QStringLiteral("RRR"), QStringLiteral("RR73"), QStringLiteral("73")}
          : QStringList{QStringLiteral("73")};
      for (const auto& ending : endings)
        if (const auto closing = standard(myCall + ' ' + target + ' ' + ending); !closing.empty())
          hypotheses.push_back(shdigi::makeApHypothesis(
              closing, shdigi::ApFields::fullMessage, static_cast<float>(partnerHz) - 50.0F,
              static_cast<float>(partnerHz) + 50.0F));
    }
    if (!payload.empty())
      hypotheses.push_back(partnerHz > 0
          ? shdigi::makeApHypothesis(payload, shdigi::ApFields::call1AndCall2,
                                     static_cast<float>(partnerHz) - 50.0F,
                                     static_cast<float>(partnerHz) + 50.0F)
          : shdigi::makeApHypothesis(payload, shdigi::ApFields::call1AndCall2));
  }
  // Anyone answering us, anywhere in the passband.
  if (const auto payload = standard(myCall + QStringLiteral(" K1ABC RRR")); !payload.empty())
    hypotheses.push_back(shdigi::makeApHypothesis(payload, shdigi::ApFields::call1));
  return hypotheses;
}

void AppController::handleWsjtMessage(const shdigi::wsjt::InboundMessage& message) {
  using shdigi::wsjt::InboundType;
  switch (message.type) {
    case InboundType::haltTx:
      // Halt is always honoured: stopping TX is never the unsafe choice.
      if (message.autoTxOnly) stopAutomaticOperation();  // The current period may finish.
      else haltTx();
      errorText_ = message.autoTxOnly ? QStringLiteral("Automatic TX stopped by another app.")
                                      : QStringLiteral("TX halted by another app.");
      emit errorTextChanged();
      emit qsoMessagePlanChanged();
      emit txWorkflowChanged();
      return;
    case InboundType::reply: {
      // Find the decode the other app double-clicked: same text, same period.
      const auto text = message.text.trimmed();
      const qint64 timeOfDay = message.time.isValid() ? message.time.msecsSinceStartOfDay() : -1;
      std::optional<std::pair<bool, int>> found;
      qint64 newest = -1;
      for (const bool main : {true, false}) {
        const auto& model = main ? mainDecodes_ : subDecodes_;
        for (int row = 0; row < model.rowCount(); ++row) {
          const auto candidate = model.selectionAt(row);
          if (!candidate || QString::fromStdString(candidate->message.text).trimmed() != text) continue;
          if (timeOfDay >= 0 &&
              std::abs(candidate->slotMilliseconds % 86'400'000LL - timeOfDay) > 1'000) continue;
          if (candidate->slotMilliseconds > newest) {
            newest = candidate->slotMilliseconds;
            found = std::pair{main, row};
          }
        }
      }
      if (!found) {
        errorText_ = QStringLiteral("Reply from another app ignored: %1 is not in the decode list.").arg(text);
        emit errorTextChanged();
        return;
      }
      if (wsjtUdpRemoteTx_) { activateDecode(found->first, found->second); return; }
      // Without permission a Reply only selects, and never interrupts TX.
      if (transmitRequested() || txPreviewRunning() || automaticQso() ||
          operatingMode_ != OperatingMode::off) {
        errorText_ = QStringLiteral("Reply from another app ignored while transmitting. "
                                    "Allow other apps to start calls in Settings.");
        emit errorTextChanged();
        return;
      }
      selectDecode(found->first, found->second);
      return;
    }
    case InboundType::clear:
      if (message.window == 1) return;  // No separate Rx-frequency window here.
      mainDecodes_.clear();
      subDecodes_.clear();
      return;
    case InboundType::replay:
      for (const bool main : {true, false}) {
        const auto& model = main ? mainDecodes_ : subDecodes_;
        for (int row = 0; row < model.rowCount(); ++row) {
          const auto decoded = model.selectionAt(row);
          if (!decoded) continue;
          wsjtUdp_.sendDecode({
              .time = QDateTime::fromMSecsSinceEpoch(decoded->slotMilliseconds, QTimeZone::UTC).time(),
              .snr = static_cast<qint32>(std::lround(decoded->message.estimatedSnrDb)),
              .deltaTimeSeconds = decoded->message.deltaTimeSeconds,
              .deltaFrequencyHz = static_cast<quint32>(std::max(0.0F, decoded->message.frequencyHz)),
              .mode = modeName(decoded->mode),
              .text = QString::fromStdString(decoded->message.text)}, false);
        }
      }
      return;
    case InboundType::highlightCallsign: {
      const auto call = message.callsign.trimmed().toUpper();
      if (call.isEmpty()) return;
      const auto color = message.background.isEmpty() ? message.foreground : message.background;
      if (color.isEmpty()) {
        if (wsjtHighlights_.remove(call) == 0) return;
      } else {
        if (!wsjtHighlights_.contains(call) && wsjtHighlights_.size() >= 5000) return;
        wsjtHighlights_.insert(call, color);
      }
      emit wsjtHighlightsChanged();
      return;
    }
    default:
      return;  // Close, FreeText, Location and configuration changes are not acted on.
  }
}

void AppController::setCallAttempts(const int callAttempts) {
  maximumCallAttempts_ = std::clamp(callAttempts, 1, 10);
  QSettings settings;
  settings.setValue(QStringLiteral("qso/callAttempts"), maximumCallAttempts_);
  emit operatingSettingsChanged();
  emit onAirSafetyChanged();
  emit txWorkflowChanged();
}

void AppController::selectDecode(const bool mainReceiver, const int row) {
  if (!(mainReceiver ? mainDecodes_ : subDecodes_).selectionAt(row)) return;
  haltTx();
  showDecode(mainReceiver, row);
}

void AppController::showDecode(const bool mainReceiver, const int row) {
  const auto selected = mainReceiver ? mainDecodes_.selectionAt(row)
                                     : subDecodes_.selectionAt(row);
  if (!selected) return;
  if (txPreviewRunning()) abortTxPreview();
  mainDecodes_.setSelectedRow(mainReceiver ? row : -1);
  subDecodes_.setSelectedRow(mainReceiver ? -1 : row);
  selectStation(mainReceiver, *selected);
}

void AppController::selectStation(bool mainReceiver, const DecodeListModel::Selection& selection) {
  const auto* selected = &selection;
  selectedMainReceiver_ = mainReceiver;
  selectedReceiver_ = mainReceiver ? QStringLiteral("Main / VFO A")
                                   : QStringLiteral("Sub / VFO B");
  selectedTxRoute_ = mainReceiver ? QStringLiteral("VFO A")
                                  : QStringLiteral("VFO B");
  selectedTarget_ = targetCall(selected->message);
  selectedMessage_ = QString::fromStdString(selected->message.text);
  noteFoxActivity(selected->message, mainReceiver ? mainDecodeMode_ : subDecodeMode_);
  callerQueue_.remove(selectedTarget_);
  emit callersChanged();
  selectedSnrDb_ = selected->message.estimatedSnrDb;
  selectedRxSlotEpochNanoseconds_ = selected->slotMilliseconds * 1'000'000LL;
  selectedDialFrequencyHz_ = mainReceiver ? mainFrequencyHz_ : subFrequencyHz_;
  selectedAudioFrequencyHz_ = mainReceiver ? mainTxAudioHz_ : subTxAudioHz_;
  selectedAudioFrequency_ = QStringLiteral("%1 Hz").arg(selectedAudioFrequencyHz_);
  if (std::isfinite(selected->message.frequencyHz) && selected->message.frequencyHz > 0)
    (mainReceiver ? mainRxAudioHz_ : subRxAudioHz_) = std::clamp(qRound(selected->message.frequencyHz), 0, 3000);
  emit audioFrequencyChanged();
  decodeSelected_ = true;
  rebuildQsoMessagePlan();
  // Seed busy-target protection even when an operator clicks a directed decode.
  static_cast<void>(qsoSequencer_.observeDecode(selectedMessage_.toStdString()));
  qsoLogSaved_ = false;
  qsoLogDraft_ = {{"eventKey", QUuid::createUuid().toString(QUuid::WithoutBraces)},
      {"call", selectedTarget_}, {"grid", QString::fromStdString(selected->message.grid)},
      {"stationCall", stationCallsign_}, {"stationGrid", stationGrid_},
      {"mode", modeName(mainReceiver ? mainDecodeMode_ : subDecodeMode_)},
      {"frequencyHz", static_cast<qulonglong>(selectedDialFrequencyHz_ + selectedAudioFrequencyHz_)},
      {"dialFrequencyHz", static_cast<qulonglong>(selectedDialFrequencyHz_)},
      {"audioFrequencyHz", selectedAudioFrequencyHz_}, {"started", 0}, {"ended", 0},
      {"profileId", stationStore_.activeProfile().value("id")}};
  captureQsoReply(selectedMessage_);
  emit logDraftChanged();
  emit selectionChanged();
  emit onAirSafetyChanged();
  if (transmitSupported() && !dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get()) && !txCalibrationCurrent()) prepareBenchTest();
}

void AppController::clearSelection() {
  haltTx();
  resetSelection();
}

void AppController::resetSelection() {
  if (txPreviewRunning()) abortTxPreview();
  mainDecodes_.setSelectedRow(-1);
  subDecodes_.setSelectedRow(-1);
  decodeSelected_ = false;
  selectedMainReceiver_ = false;
  selectedReceiver_.clear();
  selectedTarget_.clear();
  selectedMessage_.clear();
  selectedAudioFrequency_.clear();
  selectedTxRoute_.clear();
  selectedSnrDb_ = 0.0F;
  selectedDialFrequencyHz_ = 0;
  selectedAudioFrequencyHz_ = 0;
  selectedRxSlotEpochNanoseconds_ = 0;
  qsoMessages_.clear();
  qsoMessageIndex_ = -1;
  qsoSequencer_.reset();
  if (!foxSuggestion_.isEmpty()) { foxSuggestion_.clear(); emit foxSuggestionChanged(); }
  emit qsoMessagePlanChanged();
  emit selectionChanged();
  emit onAirSafetyChanged();
}

void AppController::setQsoMessageIndex(const int index) {
  if (houndMode_) return;
  if ((qsoMessageIndex_ == shdigi::QsoSequencer::cqMessageIndex && index != shdigi::QsoSequencer::cqMessageIndex) || index < 0 || index >= qsoMessages_.size() || index == qsoMessageIndex_)
    return;
  if (txPreviewRunning()) cancelTxPreview();
  haltTx();
  qsoMessageIndex_ = index;
  qsoSequencer_.selectMessage(index);
  emit qsoMessagePlanChanged();
  emit onAirSafetyChanged();
}

void AppController::startIC705Calibration(int alcLimitPercent, bool autoFind) {
  if (radioAdapter_->id() != "icom.ic705" || txPreviewRunning()) return;
  const int limit = alcLimitPercent == 0 ? ic705AlcLimitPercent_ : alcLimitPercent;
  if (limit != 10 && limit != 15 && limit != 20 && limit != 25) return;
  auto* tx = dynamic_cast<shdigi::icom::IC705WaveformTransport*>(radioSession_.get());
  if (!tx || !tx->setTransmitAlcLimit(limit / 100.0)) return;
  if (limit != ic705AlcLimitPercent_) {
    ic705AlcLimitPercent_ = limit;
    calibratedAtMilliseconds_ = 0;
    saveRadioCalibration();
    emit txAudioLevelChanged();
  }
  haltTx();
  startWaveformTransmission(true, autoFind);
}

void AppController::startTxLevelTest(bool autoFind) {
  if (radioAdapter_->id() == "icom.ic705") { startIC705Calibration(0, autoFind); return; }
  if (radioAdapter_->id() != "yaesu.ftx1" || txPreviewRunning()) return;
  haltTx();
  startWaveformTransmission(true, autoFind);
}

std::optional<QString> AppController::waveformPreflightFailure(
    const shdigi::TxSafetySnapshot& safety, const bool calibration) {
  if (radioAdapter_->id() == "icom.ic705") {
    const auto* source = dynamic_cast<const shdigi::icom::IC705TxPreflightSource*>(radioSession_.get());
    if (!source) return QString();
    const auto actual = source->transmitObservation(safety);
    const auto failures = shdigi::evaluateTxGuards(actual.safety);
    if ((calibration && (!actual.safety.powerFresh || exactPowerWatts_ <= 0)) ||
        !failures.empty() || !actual.networkInputConfirmed ||
        !actual.feedbackFresh || !std::isfinite(actual.swr) || actual.swr < 1 || actual.swr > 2 ||
        !std::isfinite(actual.alcFraction) || actual.alcFraction < 0 || actual.alcFraction > actual.maximumAlcFraction) {
      QStringList reasons;
      if (calibration && exactPowerWatts_ <= 0) reasons << QStringLiteral("Set RF power above zero");
      for (auto failure : failures) reasons << QString::fromStdString(shdigi::txGuardFailureText(failure));
      if (!actual.networkInputConfirmed)
        reasons << (stationStore_.activeProfile().value("pathId").toString() == QStringLiteral("usb-audio-cat")
            ? QStringLiteral("DATA MOD must be USB") : QStringLiteral("DATA input must be WLAN"));
      if (!actual.feedbackFresh) reasons << QStringLiteral("ALC/SWR/forward power stale");
      if (!std::isfinite(actual.swr) || actual.swr < 1 || actual.swr > 2) reasons << QStringLiteral("SWR must be at most 2:1");
      if (!std::isfinite(actual.alcFraction) || actual.alcFraction < 0 || actual.alcFraction > actual.maximumAlcFraction) reasons << QStringLiteral("ALC must be at most %1%").arg(ic705AlcLimitPercent_);
      if (!actual.readbackProblems.empty())
        reasons << QStringLiteral("Readbacks: ") + QString::fromStdString(actual.readbackProblems);
      reasons << QStringLiteral("Dial selected %1 Hz / radio %2 Hz")
          .arg(safety.route.dialFrequencyHz).arg(actual.dialFrequencyHz);
      return QStringLiteral("Radio TX blocked: ") + reasons.join(QStringLiteral(" · "));
    }
  } else {
    if (calibration && radioAdapter_->id() != "yaesu.ftx1") return QString();
    if (calibration && exactPowerWatts_ <= 0)
      return QStringLiteral("Radio TX blocked: Set RF power above zero");
    auto* transport = dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get());
    if (!transport) return QString();
    const auto reason = transport->transmitReadiness(safety);
    if (!reason.empty()) return QString::fromStdString(reason);
  }
  return std::nullopt;
}

void AppController::startWaveformTransmission(bool calibration, bool autoFind) {
  if (waveformTransmission_ || !transmitSupported() || !connected() || routeTestRunning() ||
      (!calibration && (!decodeSelected_ || selectedRxSlotEpochNanoseconds_ <= 0))) return;
  if (!calibration && (stationCallsign_.isEmpty() || stationGrid_.isEmpty() || selectedQsoMessage().trimmed().isEmpty())) {
    errorText_ = QStringLiteral("Radio TX needs a reply message. Set your callsign and grid in Settings, then select a station and TX message.");
    emit errorTextChanged(); return;
  }
  // A decode can be selected before the first frequency readback arrives.
  // Resolve only an unknown dial; preserve a known selection across retuning.
  if (selectedDialFrequencyHz_ == 0)
    selectedDialFrequencyHz_ = selectedMainReceiver_ ? mainFrequencyHz_ : subFrequencyHz_;
  auto safety = txSafetySnapshot();
  if (calibration) {
    safety.route.receiver = "main";
    safety.route.vfoOrSlice = "A";
    safety.route.dialFrequencyHz = mainFrequencyHz_;
    safety.route.audioFrequencyHz = 1500;
    safety.route.mode = mainDecodeMode_;
    safety.payloadReady = true;
  }
  if (!shdigi::amateurEmissionAllowed(safety.route.dialFrequencyHz,
                                     safety.route.audioFrequencyHz, safety.route.mode)) {
    errorText_ = QStringLiteral("Radio TX requires an amateur-band frequency.");
    emit errorTextChanged(); return;
  }
  if (const auto failure = waveformPreflightFailure(safety, calibration)) {
    if (!failure->isEmpty()) { errorText_ = *failure; emit errorTextChanged(); }
    return;
  }
  const auto message = calibration ? std::string("Calibration tone") : selectedQsoMessage().toStdString();
  std::vector<float> samples;
  if (calibration) {
    // 14 s on the FTX-1 (limit 15 s): its search ends with settle-and-check steps.
    samples.resize((radioAdapter_->id() == "yaesu.ftx1" ? 14 : 12) * 12000);
    for (std::size_t i = 0; i < samples.size(); ++i) {
      const double fade = std::min({1.0, i / 60.0, (samples.size() - 1 - i) / 60.0});
      samples[i] = static_cast<float>(0.95 * fade * std::sin(2 * std::numbers::pi * 1500 * i / 12000.0));
    }
  } else {
    const auto encoded = shdigi::ftx::encodeMessage(safety.route.mode, message);
    if (!encoded.succeeded()) { errorText_ = QString::fromStdString(encoded.error); emit errorTextChanged(); return; }
    // Fake-it split: the radio shifts its dial; the audio stays mid-passband.
    const auto* transport = dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get());
    if (const auto fakeIt = transport ? transport->fakeItAudioFrequencyHz() : 0U)
      safety.waveformAudioFrequencyHz = fakeIt;
    const auto waveformAudioHz = safety.waveformAudioFrequencyHz ? safety.waveformAudioFrequencyHz : safety.route.audioFrequencyHz;
    auto waveform = shdigi::ftx::generateWaveform(safety.route.mode, encoded.tones,
        waveformAudioHz, std::min(0.95, shdigi::txAudioGain(txAudioLevelPercent_)));
    if (waveform.samples.empty()) {
      errorText_ = QStringLiteral("Radio waveform rejected: %1, %2 Hz, audio %3%, %4 tones.")
          .arg(modeName(safety.route.mode))
          .arg(safety.route.audioFrequencyHz).arg(txAudioLevelPercent_).arg(encoded.tones.size());
      emit errorTextChanged(); return;
    }
    waveform.samples.insert(waveform.samples.begin(), shdigi::isFt4Family(safety.route.mode) ? 3600 : 6000, 0.0F);
    samples = std::move(waveform.samples);
  }
  const qint64 duration = shdigi::slotNanoseconds(safety.route.mode);
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  const auto parity = houndMode_ ? 1 : 1 - (selectedRxSlotEpochNanoseconds_ / duration) % 2;
  WaveformTransmission transmission;
  if (calibration) {
    // Give the radio its full preparation lead (FTX-1: 1.5 s) before the tone.
    const auto* transport = dynamic_cast<const shdigi::IRadioWaveformTransport*>(radioSession_.get());
    const qint64 lead = std::max<qint64>(800'000'000, transport ? transport->preparationLeadNanoseconds() + 200'000'000 : 0);
    transmission.plan = {.route = safety.route, .message = message,
        .slotStartEpochNanoseconds = now + lead,
        .transmitDurationNanoseconds = static_cast<qint64>(samples.size()) * 1'000'000'000LL / 12000};
  } else {
    // Share K4 timing: resume the current matching slot while its waveform
    // is active; otherwise wait for the next matching slot.
    shdigi::DryRunTxSequencer timing;
    if (!timing.arm(now, safety.route, message, static_cast<int>(parity))) return;
    transmission.plan = *timing.plan();
    transmission.partialStart = timing.state() == shdigi::TxSequenceState::active;
  }
  transmission.safety = safety;
  transmission.samples = std::move(samples);
  transmission.calibration = calibration;
  transmission.autoFind = autoFind;
  transmission.calibrationLevel = autoFind ? std::min(txAudioLevelPercent_, 20) : txAudioLevelPercent_;
  transmission.calibrationTargetWatts = exactPowerWatts_;
  if (calibration && autoFind) {
    // A new search invalidates the previous plateau marker.
    calibratedAtMilliseconds_ = 0;
    saveRadioCalibration();
    emit txWorkflowChanged();
  }
  transmission.messageIndex = qsoMessageIndex_;
  // Sample both clocks together after settings writes and signal handlers;
  // their execution time must not look like a system-clock adjustment.
  transmission.epochBaseline = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  transmission.clock.start();
  waveformTransmission_ = std::move(transmission);
  errorText_.clear(); emit errorTextChanged();
  waveformTxStatus_ = calibration ? QStringLiteral("Radio preparing %1 · audio %2%")
      .arg(autoFind ? "power plateau search" : "manual level test").arg(waveformTransmission_->calibrationLevel)
      : waveformTransmission_->partialStart ? QStringLiteral("Radio preparing remaining portion of current slot")
      : QStringLiteral("Radio waiting for next %1 slot")
      .arg(parity == 0 ? "even" : "odd");
  emit txPreviewChanged();
}

void AppController::updateWaveformTransmission() {
  if (!waveformTransmission_) return;
  auto& pending = *waveformTransmission_;
  auto& tx = dynamic_cast<shdigi::IRadioWaveformTransport&>(*radioSession_);
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  const bool healthy = std::abs(now - pending.epochBaseline - pending.clock.nsecsElapsed()) <= 100'000'000;
  if (!connected()) {
    waveformTxStatus_ = QStringLiteral("Radio TX stopped · connection lost");
    stopAutomaticOperation(); emit qsoMessagePlanChanged();
    waveformTransmission_.reset(); emit txPreviewChanged(); return;
  }
  if (!healthy && !pending.cancelled) {
    errorText_ = QStringLiteral("Radio TX stopped: system clock changed."); emit errorTextChanged();
    cancelTxPreview();
    if (!waveformTransmission_) return;
  }
  if (!pending.started && now >= pending.plan.slotStartEpochNanoseconds - tx.preparationLeadNanoseconds()) {
    pending.safety.clockHealthy = healthy;
    pending.started = true;
    if (!tx.startTransmitWaveform(pending.samples, 12000,
                                 pending.calibration ? std::min(0.95, shdigi::txAudioGain(pending.calibrationLevel)) / 0.95 : 1.0,
                                 pending.safety, pending.plan.slotStartEpochNanoseconds, pending.partialStart)) {
      errorText_ = tx.transmitError().empty()
          ? QStringLiteral("Radio TX preflight or slot timing changed; transmission was not started.")
          : QString::fromStdString(tx.transmitError());
      emit errorTextChanged();
      stopAutomaticOperation(); emit qsoMessagePlanChanged();
      waveformTxStatus_ = errorText_; waveformTransmission_.reset(); emit txPreviewChanged(); return;
    }
    pending.started = true;
    pending.samples.clear();
  }
  if (!pending.started) return;
  tx.refreshTransmitClockHealth(healthy);
  using State = shdigi::WaveformTransmitState;
  const auto state = tx.transmitState();
  if (!pending.calibration && !pending.keyboard && !pending.loggedStart && state == State::streaming &&
      now >= pending.plan.slotStartEpochNanoseconds) {
    pending.loggedStart = true;
    noteQsoTransmissionStarted(now / 1'000'000LL);
    showSentMessage(pending.plan);
  }
  if (!pending.calibration && state == State::fault) {
    stopAutomaticOperation();
    emit qsoMessagePlanChanged();
  }
  if (pending.calibration && state == State::streaming && !pending.cancelled && pending.calibrationResult.isEmpty()) {
    const auto ms = QDateTime::currentMSecsSinceEpoch();
    if (!pending.calibrationStepAt)
      pending.calibrationStepAt = std::max(ms, pending.plan.slotStartEpochNanoseconds / 1'000'000LL);
    // The FTX-1 polls power several times per ALC/SWR readback; pace on power.
    const bool ftx1 = radioAdapter_->id() == "yaesu.ftx1";
    // IC-705 over USB: the USB codec is hot, so power reaches the RF setting
    // in a few coarse steps and ALC climbs past the limit before power
    // plateaus. Stop on ALC instead, as on the FTX-1.
    const bool ic705Usb = radioAdapter_->id() == "icom.ic705" &&
        stationStore_.activeProfile().value("pathId").toString() == QStringLiteral("usb-audio-cat");
    const auto feedbackAt = ftx1 ? std::min(ic705ForwardPowerAt_, ic705AlcAt_) : std::min({ic705AlcAt_, ic705SwrAt_, ic705ForwardPowerAt_});
    if (pending.autoFind && std::abs(exactPowerWatts_ - pending.calibrationTargetWatts) >= 0.05) {
      pending.calibrationResult = QStringLiteral("Level search stopped: RF power setting changed");
    } else if (pending.autoFind && ms - pending.calibrationStepAt >= (ftx1 && pending.plateauChecking ? 500 : 200) &&
               feedbackAt > pending.calibrationFeedbackAt && feedbackAt > pending.calibrationStepAt + 100 &&
               ms - feedbackAt < 500 && ic705ForwardPower_ && ic705Alc_ && ic705Swr_) {
      pending.calibrationFeedbackAt = feedbackAt;
      pending.calibrationStepPower.push_back(*ic705ForwardPower_);
      // Average two distinct reports at each level before comparing steps.
      if (pending.calibrationStepPower.size() >= 2) {
        const double power = (pending.calibrationStepPower[0] + pending.calibrationStepPower[1]) / 2;
        pending.calibrationStepPower.clear();
        if (ftx1) {
          // Raw ALC relative to this test's own baseline; the radio's meter
          // reads zero while the raw value sits near 20.
          pending.calibrationAlcBaseline = std::min(pending.calibrationAlcBaseline, liveAlc_);
          logSequenceEvent(QStringLiteral("cal    %1 audio %2% · %3 W of %4 W · ALC raw %5 (baseline %6)")
              .arg(pending.plateauChecking ? "check" : "step").arg(pending.calibrationLevel)
              .arg(power, 0, 'f', 1).arg(exactPowerWatts_, 0, 'f', 0).arg(liveAlc_).arg(pending.calibrationAlcBaseline));
        }
        if (ic705Usb) {
          logSequenceEvent(QStringLiteral("cal    %1 audio %2% · %3 W of %4 W · ALC %5 (limit %6)")
              .arg(pending.plateauChecking ? "check" : "step").arg(pending.calibrationLevel)
              .arg(power, 0, 'f', 1).arg(exactPowerWatts_, 0, 'f', 1).arg(*ic705Alc_, 0, 'f', 3)
              .arg(ic705AlcLimitPercent_ / 100.0, 0, 'f', 2));
        }
        const double alcLimit = ic705AlcLimitPercent_ / 100.0;
        if (ic705Usb && pending.plateauChecking) {
          // Confirm: ALC back under half the limit. Step down 1% at a time.
          if (*ic705Alc_ > alcLimit * 0.5 && pending.calibrationBackoffs >= 6)
            pending.calibrationResult = QStringLiteral("ALC still active at %1%; lower MENU › SET › Connectors › USB MOD Level and run the test again").arg(pending.calibrationLevel);
          else if (*ic705Alc_ > alcLimit * 0.5) {
            ++pending.calibrationBackoffs;
            pending.calibrationLevel = std::max(1, pending.calibrationLevel - 1);
            pending.calibrationStepAt = ms;
            if (!tx.setTransmitAudioGain(std::min(0.95, shdigi::txAudioGain(pending.calibrationLevel)) / 0.95))
              pending.calibrationResult = QStringLiteral("Level test stopped: audio level update failed");
          } else {
            pending.calibrationReached = true;
            pending.calibrationPowerWatts = power;
            pending.calibrationResult = QStringLiteral("TX level saved · audio %1% · %2 W · ALC %3")
                .arg(pending.calibrationLevel).arg(power, 0, 'f', 1).arg(*ic705Alc_, 0, 'f', 2);
          }
        } else if (ic705Usb) {
          // 1% steps. At 90% of the RF setting with ALC still low, keep this
          // level (one step lower loses ~1 dB). Once ALC reaches 40% of the
          // limit, back off one step and confirm.
          const bool full = exactPowerWatts_ > 0 && power >= exactPowerWatts_ * 0.9;
          if (full && *ic705Alc_ < alcLimit * 0.4) {
            pending.calibrationReached = true;
            pending.calibrationPowerWatts = power;
            pending.calibrationResult = QStringLiteral("TX level saved · audio %1% · %2 W · ALC %3")
                .arg(pending.calibrationLevel).arg(power, 0, 'f', 1).arg(*ic705Alc_, 0, 'f', 2);
          } else if (*ic705Alc_ >= alcLimit * 0.4) {
            pending.plateauChecking = true;
            pending.plateauReferencePower = power;
            pending.calibrationLevel = std::max(1, pending.calibrationLevel - 1);
          } else if (pending.calibrationLevel >= 100) {
            pending.calibrationResult = QStringLiteral("Full power not reached at 100% audio; raise MENU › SET › Connectors › USB MOD Level and run the test again");
          } else ++pending.calibrationLevel;
          if (pending.calibrationResult.isEmpty()) {
            pending.calibrationStepAt = ms;
            if (!tx.setTransmitAudioGain(std::min(0.95, shdigi::txAudioGain(pending.calibrationLevel)) / 0.95))
              pending.calibrationResult = QStringLiteral("Level test stopped: audio level update failed");
          }
        } else if (ftx1 && pending.plateauChecking) {
          // Confirm the chosen level: full power without ALC climbing.
          // The FTX-1's ALC acts as output reaches the power setting; step
          // down 1% at a time (meters settle 500 ms) until it is back near its
          // baseline.
          const int alcRise = liveAlc_ - pending.calibrationAlcBaseline;
          if (alcRise >= 8 && pending.calibrationBackoffs >= 6)
            pending.calibrationResult = QStringLiteral("ALC still active at %1%; lower the FTX-1 MOD gain and run the test again").arg(pending.calibrationLevel);
          else if (alcRise >= 8) {
            ++pending.calibrationBackoffs;
            pending.calibrationLevel = std::max(1, pending.calibrationLevel - 1);
            pending.calibrationStepAt = ms;
            if (!tx.setTransmitAudioGain(std::min(0.95, shdigi::txAudioGain(pending.calibrationLevel)) / 0.95))
              pending.calibrationResult = QStringLiteral("Level test stopped: audio level update failed");
          } else {
            pending.calibrationReached = true;
            pending.calibrationPowerWatts = power;
            pending.calibrationResult = QStringLiteral("TX level saved · audio %1% · %2 W · ALC raw %3 (baseline %4)")
                .arg(pending.calibrationLevel).arg(power, 0, 'f', 1).arg(liveAlc_).arg(pending.calibrationAlcBaseline);
          }
        } else if (ftx1) {
          // FTX-1: 3% steps until 60% of the RF power setting, then 1%. At
          // 90% of the setting, or when ALC starts to climb, back off one step
          // and confirm: on the FTX-1, ALC jumps right at full power.
          const int alcRise = liveAlc_ - pending.calibrationAlcBaseline;
          const bool fine = exactPowerWatts_ > 0 && power >= exactPowerWatts_ * 0.6;
          const bool idle = power < std::max(0.5, exactPowerWatts_ * 0.1);
          const bool full = exactPowerWatts_ > 0 && power >= exactPowerWatts_ * 0.9;
          if (full || alcRise >= 8) {
            pending.plateauChecking = true;
            pending.plateauReferencePower = power;
            pending.calibrationLevel = std::max(1, pending.calibrationLevel - (fine ? 1 : 3));
          } else if (pending.calibrationLevel >= 100) {
            pending.calibrationResult = QStringLiteral("Full power not reached at 100% audio; raise the FTX-1 MOD gain and run the test again");
          } else pending.calibrationLevel = std::min(100, pending.calibrationLevel + (fine ? 1 : idle ? 5 : 3));
          if (pending.calibrationResult.isEmpty()) {
            pending.calibrationStepAt = ms;
            if (!tx.setTransmitAudioGain(std::min(0.95, shdigi::txAudioGain(pending.calibrationLevel)) / 0.95))
              pending.calibrationResult = QStringLiteral("Level test stopped: audio level update failed");
          }
        } else if (pending.plateauChecking) {
          if (power >= pending.plateauReferencePower * 0.9 && power <= pending.plateauReferencePower * 1.1) {
            pending.calibrationReached = true;
            pending.calibrationPowerWatts = power;
            pending.calibrationResult = QStringLiteral("TX level saved · audio %1% · plateau %2 W · ALC %3")
                .arg(pending.calibrationLevel).arg(power, 0, 'f', 1).arg(*ic705Alc_, 0, 'f', 2);
          } else pending.calibrationResult = QStringLiteral("Power changed after backing off; set TX audio manually");
        } else {
          pending.calibrationMeasurements.emplace_back(pending.calibrationLevel, power);
          const auto count = pending.calibrationMeasurements.size();
          bool plateau = false;
          if (count >= 3) {
            const auto& a = pending.calibrationMeasurements[count - 3];
            const auto& b = pending.calibrationMeasurements[count - 2];
            const auto& c = pending.calibrationMeasurements[count - 1];
            const double low = std::min({a.second, b.second, c.second});
            const double high = std::max({a.second, b.second, c.second});
            plateau = low >= 0.5 && high - low <= std::max(0.1, high * 0.05);
            if (plateau) {
              pending.plateauChecking = true;
              pending.plateauReferencePower = (a.second + b.second + c.second) / 3;
              pending.calibrationLevel = a.first;
            }
          }
          if (!plateau) {
            if (pending.calibrationLevel >= 100)
              pending.calibrationResult = QStringLiteral("No power plateau found; set TX audio manually");
            else ++pending.calibrationLevel;
          }
          if (pending.calibrationResult.isEmpty()) {
            pending.calibrationStepAt = ms;
            if (!tx.setTransmitAudioGain(std::min(0.95, shdigi::txAudioGain(pending.calibrationLevel)) / 0.95))
              pending.calibrationResult = QStringLiteral("Level test stopped: audio level update failed");
          }
        }
      }
    }
    if (!pending.calibrationResult.isEmpty()) tx.haltTransmitWaveform();
    waveformTxStatus_ = QStringLiteral("%1 · audio %2% · %3 W · ALC %4")
        .arg(!pending.autoFind ? "Manual level test" : pending.plateauChecking ? "Checking lower plateau level" : "Finding power plateau")
        .arg(pending.calibrationLevel).arg(ic705ForwardPower_.value_or(0), 0, 'f', 1).arg(ic705Alc_.value_or(0), 0, 'f', 2);
    emit txPreviewChanged();
    return;
  }
  if (state == State::complete || state == State::fault) {
    if (!tx.receiveRestored()) {
      waveformTxStatus_ = QStringLiteral("Radio restoring receive stream"); emit txPreviewChanged(); return;
    }
    const bool complete = state == State::complete && !pending.cancelled;
    if (complete && !pending.calibration && !pending.keyboard) {
      completeQsoTransmission(pending.messageIndex, pending.plan.slotStartEpochNanoseconds);
    }
    waveformTxStatus_ = complete ? QStringLiteral("Radio TX complete · receive restored")
        : pending.cancelled ? QStringLiteral("Radio TX cancelled · receive restored")
                            : QStringLiteral("Radio TX stopped by guard · receive restored");
    if (!pending.calibration && state==State::fault && !tx.transmitError().empty()) {
      waveformTxStatus_ += QStringLiteral(" · ")+QString::fromStdString(tx.transmitError());
      errorText_=waveformTxStatus_; emit errorTextChanged();
    }
    if (pending.calibration) {
      if (state == State::fault && !tx.transmitError().empty())
        pending.calibrationResult = QStringLiteral("Calibration stopped: ") + QString::fromStdString(tx.transmitError());
      if (!pending.calibrationReached && !pending.cancelled && (pending.autoFind || state == State::fault)) {
        if (pending.calibrationResult.isEmpty())
          pending.calibrationResult = QStringLiteral("No power plateau found before the test ended; set TX audio manually");
        pending.calibrationResult += QStringLiteral(" · audio %1% · peak %2 W / RF setting %3 W · peak ALC %4")
            .arg(pending.calibrationLevel).arg(pending.calibrationPeakPowerWatts, 0, 'f', 1)
            .arg(pending.calibrationTargetWatts, 0, 'f', 1).arg(pending.calibrationPeakAlc, 0, 'f', 2);
      }
      const bool success = pending.calibrationReached && !pending.cancelled && state != State::fault;
      if (success) {
        txAudioLevelPercent_ = pending.calibrationLevel;
        ic705CalibratedTargetWatts_ = pending.calibrationTargetWatts;
        ic705CalibratedPowerWatts_ = pending.calibrationPowerWatts;
        calibratedHost_ = savedHost();
        calibratedAtMilliseconds_ = QDateTime::currentMSecsSinceEpoch();
        saveRadioCalibration();
        emit txAudioLevelChanged();
      }
      waveformTxStatus_ = pending.cancelled ? QStringLiteral("Level test cancelled · receive restored")
          : !pending.autoFind && state == State::complete ? QStringLiteral("Manual level test complete · audio %1% saved · receive restored").arg(txAudioLevelPercent_)
          : success ? pending.calibrationResult + QStringLiteral(" · receive restored")
          : pending.calibrationResult.isEmpty() ? QStringLiteral("No power plateau found · receive restored")
                                               : pending.calibrationResult + QStringLiteral(" · receive restored");
      if (!success && !pending.cancelled && (pending.autoFind || state == State::fault)) { errorText_ = waveformTxStatus_; emit errorTextChanged(); }
    }
    const bool keyboardDone = pending.keyboard;
    const bool keyboardOk = keyboardDone && complete;
    waveformTransmission_.reset(); emit txPreviewChanged();
    if (keyboardDone) {
      emit rttyTxChanged();
      // Text typed while sending goes out next, unless this one failed.
      const auto queued = std::exchange(rttyAfskQueue_, QString());
      if (keyboardOk && !queued.isEmpty()) startRttyWaveform(queued);
    }
    return;
  }
  if (!pending.cancelled) waveformTxStatus_ = state == State::streaming
      ? QStringLiteral("Radio transmitting · %1").arg(QString::fromStdString(pending.plan.message))
      : state == State::stopping ? QStringLiteral("Radio waiting for receive confirmation")
                                : QStringLiteral("Radio preparing transmit stream");
  emit txPreviewChanged();
}

void AppController::startTxPreview() {
  if (dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get())) return;
  if (routeTestRunning()) return;
  if (!connected() || !decodeSelected_ || selectedQsoMessage().isEmpty() ||
      selectedRxSlotEpochNanoseconds_ == 0) {
    errorText_ = QStringLiteral(
        "Connect, select a decode, and set your callsign/grid before previewing TX.");
    emit errorTextChanged();
    return;
  }
  const shdigi::TxRouteIntent route{
      .radio = std::string(radioAdapter_->id()), .receiver = selectedMainReceiver_ ? "main" : "sub",
      .vfoOrSlice = selectedMainReceiver_ ? "A" : "B",
      .dialFrequencyHz = selectedDialFrequencyHz_,
      .audioFrequencyHz = selectedAudioFrequencyHz_,
      .mode = selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_};
  if (shdigi::TxRoutePolicy::validate(
          std::string(radioAdapter_->id()), radioAdapter_->capabilities(),
          route, false)) {
    errorText_ = QStringLiteral("The selected decode does not have a safe TX route.");
    emit errorTextChanged();
    return;
  }
  errorText_.clear();
  emit errorTextChanged();
  const auto encoded = shdigi::ftx::encodeMessage(
      route.mode, selectedQsoMessage().toStdString());
  if (!encoded.succeeded()) {
    errorText_ = QString::fromStdString(encoded.error);
    emit errorTextChanged();
    return;
  }
  auto waveform = shdigi::ftx::generateWaveform(
      route.mode, encoded.tones, route.audioFrequencyHz,
      shdigi::txAudioGain(txAudioLevelPercent_));
  if (waveform.samples.empty()) {
    errorText_ = QStringLiteral("The selected message did not produce a valid waveform.");
    emit errorTextChanged();
    return;
  }
  txPreview_.reset();
  const auto slotDuration = shdigi::slotNanoseconds(route.mode);
  const auto rxSlotIndex = selectedRxSlotEpochNanoseconds_ / slotDuration;
  const int oppositeParity = static_cast<int>(1 - ((rxSlotIndex % 2 + 2) % 2));
  // A retry after a late-packet abort waits for our next full period rather
  // than starting late (and stalling) again in the current one.
  const bool allowPartialStart = !txRetrySkipPartialSlot_;
  txRetrySkipPartialSlot_ = false;
  if (!txPreview_.arm(QDateTime::currentMSecsSinceEpoch() * 1'000'000LL,
                      route, selectedQsoMessage().toStdString(),
                      houndMode_ ? 1 : oppositeParity, allowPartialStart)) {
    errorText_ = QStringLiteral("The TX timing preview could not be armed.");
    emit errorTextChanged();
    return;
  }
  // WSJT-X Modulator: FT8 starts at +500 ms; FT4 at +300 ms.
  // Keep silence in the slot timeline so late starts trim the correct samples.
  waveform.samples.insert(waveform.samples.begin(),
      shdigi::isFt4Family(route.mode) ? 3'600 : 6'000, 0.0F);
  txPreviewWaveform_ = std::move(waveform.samples);
  const auto& plan = *txPreview_.plan();
  const auto firstSample = static_cast<std::size_t>(
      plan.waveformOffsetNanoseconds * shdigi::ftx::sampleRate /
      1'000'000'000LL);
  const shdigi::k4::TxAudioPacketizer packetizer;
  auto packetized = packetizer.packetize(txPreviewWaveform_, firstSample);
  if (!packetized.succeeded()) {
    txPreview_.cancel();
    txPreviewWaveform_.clear();
    errorText_ = QString::fromStdString(packetized.error);
    emit errorTextChanged();
    emit txPreviewChanged();
    return;
  }
  txPreviewPackets_ = std::move(packetized.packets);
  txPreviewPacketsConsumed_ = 0;
  txPreviewGuarded_ = txSafety_.state() == shdigi::TxSafetyState::armed;
  txPreviewPacketEpochNanoseconds_ = plan.waveformOffsetNanoseconds > 0
      ? QDateTime::currentMSecsSinceEpoch() * 1'000'000LL
      : plan.slotStartEpochNanoseconds;
  emit txPreviewChanged();
}

shdigi::RadioRouteSnapshot AppController::routeSnapshot() const {
  return {.mainFrequencyHz = mainFrequencyHz_,
          .subFrequencyHz = subFrequencyHz_,
          .mainMode = mainModeValue_,
          .subMode = subModeValue_,
          .split = splitEnabled_,
          .complete = mainFrequencyHz_ != 0 && mainModeValue_ >= 0 && splitKnown_ &&
                      (!supportsSubReceiver() || (subFrequencyHz_ != 0 && subModeValue_ >= 0))};
}

shdigi::TxSafetySnapshot AppController::txSafetySnapshot() const {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  const auto route = shdigi::TxRouteIntent{
      .radio = std::string(radioAdapter_->id()), .receiver = selectedMainReceiver_ ? "main" : "sub",
      .vfoOrSlice = selectedMainReceiver_ ? "A" : "B",
      .dialFrequencyHz = selectedDialFrequencyHz_,
      .audioFrequencyHz = selectedAudioFrequencyHz_,
      .mode = selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_};
  const auto encoded = shdigi::ftx::encodeMessage(
      route.mode, selectedQsoMessage().toStdString());
  return {.connected = connected(),
          .telemetryFresh = routeTelemetryMilliseconds_ > 0 &&
              txTelemetryMilliseconds_ > 0 &&
              now - routeTelemetryMilliseconds_ <= 2500 &&
              now - txTelemetryMilliseconds_ <= 2500,
          // A K4 left in AFSK/FSK D would not send FT8 audio: DATA A only.
          .routeConfirmed = radioAdapter_->routeMatches(routeSnapshot(), route) &&
              (!k4DataSubMode_ || *k4DataSubMode_ == 0),
          .radioTransmitting = radioTransmitting_,
          .clockHealthy = QDateTime::currentDateTimeUtc().date().year() >= 2024,
          .payloadReady = decodeSelected_ && encoded.succeeded(),
          .powerFresh = powerTelemetryMilliseconds_ > 0 &&
              now - powerTelemetryMilliseconds_ <= 2500,
          .powerWatts = powerWatts_,
          .route = route};
}

void AppController::toggleTxSafetyArm() {
  if (dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get())) return;
  if (txSafetyArmed()) {
    haltTx();
    return;
  }
  if (routeTestRunning() || txPreviewRunning()) return;
  static_cast<void>(txSafety_.arm(txSafetySnapshot()));
  emit txSafetyChanged();
}

void AppController::haltTx() {
  stopAutomaticOperation();
  stopTransmitting();
}

void AppController::stopTransmitting() {
  cwTx_.stop();
  rttyAfskQueue_.clear();
  rttyKeyerTx_.stop();
  if (waveformTransmission_) abortTxPreview();
  emit qsoMessagePlanChanged();
  emit txWorkflowChanged();
  const bool calibrationWasRunning = autoCalibrationRunning_;
  autoCalibrationRunning_ = false;
  if (txPreviewGuarded_ && txPreviewRunning()) abortTxPreview();
  restoreBenchPower();
  if (txSafety_.state() == shdigi::TxSafetyState::disarmed) {
    if (calibrationWasRunning) emit txWorkflowChanged();
    return;
  }
  if (radioAudioSink_) radioAudioSink_->endTransmitAudio();
  txSafety_.halt();
  // No route or transport is owned yet, so mock restoration is immediate.
  txSafety_.restorationComplete(true);
  emit txSafetyChanged();
  emit txWorkflowChanged();
}

void AppController::testSelectedRoute() {
  if (dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get())) return;
  if (!connected() || !decodeSelected_ || txPreviewRunning() ||
      routeTestRunning()) return;
  const shdigi::TxRouteIntent intent{
      .radio = std::string(radioAdapter_->id()), .receiver = selectedMainReceiver_ ? "main" : "sub",
      .vfoOrSlice = selectedMainReceiver_ ? "A" : "B",
      .dialFrequencyHz = selectedDialFrequencyHz_,
      .audioFrequencyHz = selectedAudioFrequencyHz_,
      .mode = selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_};
  routeTestPlan_ = radioAdapter_->buildRoutePlan(routeSnapshot(), intent);
  if (!routeTestPlan_.succeeded()) {
    errorText_ = QString::fromStdString(routeTestPlan_.error);
    routeTestPhase_ = RouteTestPhase::fault;
    emit errorTextChanged();
    emit routeTestChanged();
    return;
  }
  for (const auto& command : routeTestPlan_.prepareCommands)
    if (!radioControl_->sendGuardedControl(command)) {
      errorText_ = QStringLiteral("K4 rejected a route-only CAT command.");
      routeTestPhase_ = RouteTestPhase::fault;
      emit errorTextChanged();
      emit routeTestChanged();
      return;
  }
  for (const auto& query : routeTestPlan_.confirmationQueries)
    if (!radioControl_->sendGuardedControl(query)) {
      errorText_ = QStringLiteral("K4 route confirmation query failed.");
      routeTestPhase_ = RouteTestPhase::fault;
      emit errorTextChanged();
      emit routeTestChanged();
      return;
    }
  routeTestPhase_ = RouteTestPhase::preparing;
  routeTestDeadlineMilliseconds_ = QDateTime::currentMSecsSinceEpoch() + 2000;
  emit routeTestChanged();
  updateRouteTest();
}

void AppController::restoreRouteTest() {
  for (const auto& command : routeTestPlan_.restoreCommands)
    if (!radioControl_->sendGuardedControl(command)) {
      routeTestPhase_ = RouteTestPhase::fault;
      errorText_ = QStringLiteral("K4 route restoration command failed.");
      emit errorTextChanged();
      emit routeTestChanged();
      return;
    }
  for (const auto& query : routeTestPlan_.confirmationQueries)
    if (!radioControl_->sendGuardedControl(query)) {
      routeTestPhase_ = RouteTestPhase::fault;
      errorText_ = QStringLiteral("K4 route restoration query failed.");
      emit errorTextChanged();
      emit routeTestChanged();
      return;
    }
  routeTestPhase_ = RouteTestPhase::restoring;
  routeTestDeadlineMilliseconds_ = QDateTime::currentMSecsSinceEpoch() + 2000;
  emit routeTestChanged();
}

void AppController::updateRouteTest() {
  if (!routeTestRunning()) return;
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (!connected()) {
    routeTestPhase_ = RouteTestPhase::fault;
  } else if (routeTestPhase_ == RouteTestPhase::preparing &&
             radioAdapter_->routeMatches(routeSnapshot(), routeTestPlan_.intent)) {
    routeTestPhase_ = RouteTestPhase::holding;
    routeTestDeadlineMilliseconds_ = now + 750;
  } else if (routeTestPhase_ == RouteTestPhase::holding &&
             now >= routeTestDeadlineMilliseconds_) {
    restoreRouteTest();
    return;
  } else if (routeTestPhase_ == RouteTestPhase::restoring) {
    const auto current = routeSnapshot();
    const auto& saved = routeTestPlan_.snapshot;
    if (current.complete && current.mainFrequencyHz == saved.mainFrequencyHz &&
        current.subFrequencyHz == saved.subFrequencyHz &&
        current.mainMode == saved.mainMode && current.subMode == saved.subMode &&
        current.split == saved.split) {
      routeTestPhase_ = RouteTestPhase::complete;
    }
  }
  if (routeTestRunning() && now >= routeTestDeadlineMilliseconds_ &&
      routeTestPhase_ != RouteTestPhase::holding) {
    errorText_ = QStringLiteral("K4 route telemetry confirmation timed out.");
    emit errorTextChanged();
    if (routeTestPhase_ == RouteTestPhase::preparing) restoreRouteTest();
    else routeTestPhase_ = RouteTestPhase::fault;
  }
  emit routeTestChanged();
}

void AppController::cancelTxPreview() {
  stopAutomaticOperation();
  abortTxPreview();
}

void AppController::abortTxPreview() {
  emit qsoMessagePlanChanged();
  emit txWorkflowChanged();
  if (waveformTransmission_) {
    if (waveformTransmission_->cancelled) return;
    waveformTransmission_->cancelled = true;
    waveformTxStatus_ = QStringLiteral("Cancelling · waiting for receive confirmation");
    if (waveformTransmission_->started)
      dynamic_cast<shdigi::IRadioWaveformTransport&>(*radioSession_).haltTransmitWaveform();
    else {
      waveformTransmission_.reset();
      waveformTxStatus_ = QStringLiteral("TX cancelled");
    }
    emit txPreviewChanged();
    return;
  }
  if (!txPreviewRunning()) return;
  if (radioAudioSink_) radioAudioSink_->endTransmitAudio();
  txPreview_.cancel();
  txPreviewWaveform_.clear();
  txPreviewPackets_.clear();
  txPreviewPacketsConsumed_ = 0;
  if (txPreviewGuarded_) {
    txSafety_.halt();
    txSafety_.restorationComplete(true);
    txPreviewGuarded_ = false;
    emit txSafetyChanged();
  }
  txBenchPhysical_ = false;
  txOnAirPhysical_ = false;
  if (benchPowerRestorePending_) {
    autoCalibrationRunning_ = false;
    restoreBenchPower();
  }
  emit txPreviewChanged();
}

void AppController::clearDecodes() {
  clearSelection();
  mainDecodes_.clear();
  subDecodes_.clear();
  wsjtUdp_.sendClear();
}

void AppController::handleTelemetry(
    const shdigi::RadioTelemetryUpdate& update) {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  bool routeChanged = false;
  if (update.mainFrequencyHz) {
    mainFrequencyHz_ = *update.mainFrequencyHz;
    mainFrequency_ = formatFrequency(QString::number(mainFrequencyHz_));
    routeChanged = true;
  }
  if (update.subFrequencyHz) {
    subFrequencyHz_ = *update.subFrequencyHz;
    subFrequency_ = formatFrequency(QString::number(subFrequencyHz_));
    routeChanged = true;
  }
  if (update.mainMode) {
    mainModeValue_ = *update.mainMode;
    mainRadioMode_ = QString::number(mainModeValue_);
    routeChanged = true;
  }
  if (update.subMode) {
    subModeValue_ = *update.subMode;
    subRadioMode_ = QString::number(subModeValue_);
    routeChanged = true;
  }
  if (update.cwPitchHz) {
    const bool changed = radioCwPitchHz_ != update.cwPitchHz;
    radioCwPitchHz_ = update.cwPitchHz;
    if (changed) applyRadioCwPitch(true);
  }
  if (update.mainDataSubMode) {
    k4DataSubMode_ = update.mainDataSubMode;
    emit rttyTxChanged();
  }
  if (update.rttyRadioMode || update.rttyMarkHz || update.rttyShiftHz || update.rttySpaceAboveMark) {
    if (update.rttyRadioMode) radioRttyMode_ = update.rttyRadioMode;
    if (update.rttyMarkHz) radioRttyMarkHz_ = update.rttyMarkHz;
    if (update.rttyShiftHz) radioRttyShiftHz_ = update.rttyShiftHz;
    if (update.rttySpaceAboveMark) radioRttySpaceAboveMark_ = update.rttySpaceAboveMark;
    applyRadioRttyTones(false);
    emit rttyTxChanged();
  }
  if (update.cwPitchHz || update.rttyRadioMode || update.rttyMarkHz || update.rttyShiftHz)
    updateRadioToneNote();
  if (update.splitEnabled) {
    splitEnabled_ = *update.splitEnabled;
    splitKnown_ = true;
    routeTelemetryMilliseconds_ = now;
    routeChanged = true;
  }
  if (update.transmitting) {
    radioTransmitting_ = *update.transmitting;
    txTelemetryMilliseconds_ = now;
    emit radioStateChanged();
    emit txSafetyChanged();
  }
  if (update.configuredPowerWatts) {
    exactPowerWatts_ = *update.configuredPowerWatts;
    powerWatts_ = static_cast<std::uint32_t>(std::ceil(exactPowerWatts_));
    powerTelemetryMilliseconds_ = now;
    if (exactPowerWatts_ != 0.0) benchConfirmationMilliseconds_ = 0;
    emit txSafetyChanged();
    emit benchSafetyChanged();
    emit onAirSafetyChanged();
  }
  if (update.configuredPowerLevel) {
    configuredPowerLevel_ = update.configuredPowerLevel;
    powerLevelAt_ = now;
    emit txWorkflowChanged();
  }
  if (update.dataModeNetworkInput) {
    dataModeNetworkInput_ = update.dataModeNetworkInput;
    dataInputAt_ = now;
    emit txWorkflowChanged();
  }
  if (update.testModeEnabled) {
    testModeEnabled_ = *update.testModeEnabled;
    testModeTelemetryMilliseconds_ = now;
    if (!testModeEnabled_) benchConfirmationMilliseconds_ = 0;
    emit benchSafetyChanged();
    emit onAirSafetyChanged();
  }
  if (update.mainSignalLevel) {
    mainSignalDbAboveS9_.reset();
    signalMain_ = std::clamp(*update.mainSignalLevel, 0, radioAdapter_->capabilities().rawSignalMaximum);
    mainMeterAt_ = now;
    emit displayChanged();
  }
  if (update.subSignalLevel) {
    subSignalDbAboveS9_.reset();
    signalSub_ = std::clamp(*update.subSignalLevel, 0, radioAdapter_->capabilities().rawSignalMaximum);
    subMeterAt_ = now;
    emit displayChanged();
  }
  if (update.mainSignalDbAboveS9 && std::isfinite(*update.mainSignalDbAboveS9)) {
    mainSignalDbAboveS9_ = update.mainSignalDbAboveS9;
    mainMeterAt_ = now; emit displayChanged();
  }
  if (update.subSignalDbAboveS9 && std::isfinite(*update.subSignalDbAboveS9)) {
    subSignalDbAboveS9_ = update.subSignalDbAboveS9;
    subMeterAt_ = now; emit displayChanged();
  }
  if (radioAdapter_->id() == "icom.ic705" || radioAdapter_->id() == "yaesu.ftx1") {
    auto store = [now](std::optional<double> value, std::optional<double>& target, qint64& at) {
      if (value && std::isfinite(*value)) { target = value; at = now; }
    };
    // FTX-1 reports raw ALC 0-255; its TX guard stops at 64 (alcReference).
    const auto alcFraction = update.alcFraction ? update.alcFraction
        : update.alcLevel && radioAdapter_->id() == "yaesu.ftx1" ? std::optional<double>(*update.alcLevel / 255.0)
                                                                  : std::nullopt;
    store(alcFraction, ic705Alc_, ic705AlcAt_);
    store(update.swr, ic705Swr_, ic705SwrAt_);
    store(update.forwardPowerWatts, ic705ForwardPower_, ic705ForwardPowerAt_);
    if (waveformTransmission_ && waveformTransmission_->calibration && waveformTransmission_->started) {
      // Capture brief peaks as replies arrive, even if RX is restored before
      // the next 50 ms workflow update.
      if (alcFraction && std::isfinite(*alcFraction))
        waveformTransmission_->calibrationPeakAlc = std::max(waveformTransmission_->calibrationPeakAlc, *alcFraction);
      if (update.forwardPowerWatts && std::isfinite(*update.forwardPowerWatts))
        waveformTransmission_->calibrationPeakPowerWatts = std::max(waveformTransmission_->calibrationPeakPowerWatts, *update.forwardPowerWatts);
    }
    emit displayChanged();
  }
  if (radioAdapter_->capabilities().localTxAudio) {
    if (update.alcLevel) { liveAlc_=*update.alcLevel; localAlcAt_=now; }
    if (update.forwardPowerWatts) { livePower_=*update.forwardPowerWatts; localForwardAt_=now; }
    if (update.swr) { liveSwr_=*update.swr; localSwrAt_=now; }
    emit displayChanged();
  }
  if (update.alcLevel && update.forwardPowerWatts && update.swr) {
    liveAlc_ = std::clamp(*update.alcLevel, 0, 7);
    livePower_ = *update.forwardPowerWatts;
    liveSwr_ = std::max(1.0, *update.swr);
    txMeterAt_ = now;
    emit displayChanged();
    if (txBenchPhysical_) {
      benchPeakAlc_ = std::max(benchPeakAlc_, liveAlc_);
      ++benchAlcReports_;
      emit txAudioLevelChanged();
    }
    if (txOnAirPhysical_ && liveSwr_ > 2.0) {
      errorText_ = QStringLiteral("On-air transmission stopped: SWR %1:1.")
          .arg(liveSwr_, 0, 'f', 1);
      emit errorTextChanged();
      cancelTxPreview();
      return;
    }
  }
  if (routeChanged) emit radioStateChanged();
  if (routeChanged && decodeSelected_) emit selectionChanged();
  if (routeChanged && routeTestRunning()) updateRouteTest();
  if (txSafetyArmed() && !txSafety_.revalidate(txSafetySnapshot())) {
    if (houndMode_) { cancelTxPreview(); return; }
    stopAutomaticOperation();
    emit qsoMessagePlanChanged();
    txSafety_.restorationComplete(false);
    emit txSafetyChanged();
  }
}

QString AppController::targetCall(
    const shdigi::DecodedMessage& message) const {
  const auto call1 = QString::fromStdString(message.call1).trimmed().toUpper();
  const auto call2 = QString::fromStdString(message.call2).trimmed().toUpper();
  // For an operator-selected decode the second decoded call is the calling
  // station/target. This also covers CQ messages (CQ <call> <grid>).
  // An unresolved hashed call is no target: if it is the current partner's
  // hash, keep the partner; otherwise prefer any explicit call.
  // DXpedition "A RR73; B <FOX> +NN": both calls are hounds; the sender is
  // the fox, whose 10-bit hash resolveHashedCalls writes into the text.
  if (message.messageType == 0 && message.subtype == 1) {
    const auto words = QString::fromStdString(message.text).trimmed().toUpper().split(' ', Qt::SkipEmptyParts);
    auto fox = words.size() == 5 ? words[3] : QString{};
    fox.remove('<');
    fox.remove('>');
    if (!fox.isEmpty() && fox != QStringLiteral("...")) return fox;
    if (!selectedTarget_.isEmpty() && selectedTarget_ != QStringLiteral("CQ") &&
        shdigi::ft8CallHash(selectedTarget_.toStdString(), 10) == message.hash2)
      return selectedTarget_;
    return QStringLiteral("<...>");
  }
  if (call2 == QStringLiteral("<...>")) {
    const unsigned width = message.messageType == 4 ? 12 : 22;
    const auto partner = selectedTarget_.toStdString();
    if (!selectedTarget_.isEmpty() && selectedTarget_ != QStringLiteral("CQ") &&
        shdigi::ft8CallHash(partner, width) == message.hash2)
      return selectedTarget_;
    if (!call1.isEmpty() && call1 != QStringLiteral("<...>") && call1 != stationCallsign_ && call1 != QStringLiteral("CQ"))
      return call1;
    return selectedTarget_.isEmpty() ? call2 : selectedTarget_;
  }
  if (!call2.isEmpty()) return call2;
  const auto words = QString::fromStdString(message.text)
                         .trimmed().split(' ', Qt::SkipEmptyParts);
  // Free text: "CQ K1ABC", "CQ K1ABC FN42", "CQ DX K1ABC FN42" and
  // "CQ WV W1AW/8" (a directed CQ from a compound call, which no
  // structured message can carry).
  if (words.size() >= 2 && words.front() == QStringLiteral("CQ")) {
    static const QRegularExpression grid(QStringLiteral("^[A-R]{2}[0-9]{2}$"));
    static const QRegularExpression modifier(QStringLiteral("^([A-Z]{1,4}|[0-9]{3})$"));
    auto rest = words.mid(1);
    if (rest.size() >= 2 && grid.match(rest.back()).hasMatch()) rest.removeLast();
    if (rest.size() >= 2 && modifier.match(rest.front()).hasMatch()) rest.removeFirst();
    return rest.front();
  }
  if (words.size() >= 3) return words[1];
  return call1;
}

void AppController::rebuildQsoMessagePlan() {
  qsoMessages_.clear();
  qsoMessageIndex_ = -1;
  qsoSequencer_.reset();
  if (decodeSelected_) {
    const auto plan = shdigi::buildQsoMessagePlan(stationIdentity(), selectedTarget_.toStdString(), selectedSnrDb_);
    for (const auto& option : plan)
      qsoMessages_.push_back(QString::fromStdString(option.text));
    if (!qsoMessages_.isEmpty()) {
      qsoMessageIndex_ = initialQsoMessageIndex();
      static_cast<void>(qsoSequencer_.start(
          stationCallsign_.toStdString(), selectedTarget_.toStdString(),
          qsoMessageIndex_));
    }
  }
  emit qsoMessagePlanChanged();
}

int AppController::initialQsoMessageIndex() const {
  const auto words = selectedMessage_.trimmed().toUpper()
                         .split(' ', Qt::SkipEmptyParts);
  if (words.isEmpty() || words.front() == QStringLiteral("CQ")) return 1;
  auto destination = words.front();
  destination.remove('<').remove('>');
  // Only messages addressed to us may select an advanced exchange stage.
  if (destination != stationCallsign_) return 1;
  const auto last = words.back();
  if (last == QStringLiteral("RRR") || last == QStringLiteral("RR73") ||
      last == QStringLiteral("73")) return 4;
  if (last.startsWith(QStringLiteral("R+")) ||
      last.startsWith(QStringLiteral("R-"))) return 3;
  if (last.startsWith('+') || last.startsWith('-')) return 2;
  return 1;
}

void AppController::pollDecodes() {
  checkHoundHealth();
  checkTxWatchdog();
  if (!sequenceLogPath_.isEmpty()) {
    const auto mode = autoReply() ? QStringLiteral("Auto Reply") : callingCq() ? QStringLiteral("CQ")
                                                                 : QStringLiteral("manual");
    const auto sequence = QStringLiteral("%1 · %2 · target %3 · message %4")
        .arg(mode, qsoSequenceStatus(), decodeSelected_ ? selectedTarget_ : QStringLiteral("-"),
             selectedQsoMessage());
    if (sequence != lastLoggedSequence_) {
      lastLoggedSequence_ = sequence;
      logSequenceEvent(QStringLiteral("state  ") + sequence);
    }
    if (errorText_ != lastLoggedError_) {
      lastLoggedError_ = errorText_;
      if (!errorText_.isEmpty()) logSequenceEvent(QStringLiteral("note   ") + errorText_);
    }
  }
  dtMonitor_.prune(QDateTime::currentMSecsSinceEpoch());
  if (const auto clock = clockStatus(); clock != lastClockStatus_) {
    lastClockStatus_ = clock;
    emit streamHealthChanged();
  }
  const auto workflowStatus = txWorkflowStatus();
  if (workflowStatus != lastTxWorkflowStatus_) {
    lastTxWorkflowStatus_ = workflowStatus;
    emit txWorkflowChanged();
  }
  const auto status = radioOperationStatus();
  if (status != lastRadioOperationStatus_) {
    lastRadioOperationStatus_ = status;
    emit radioStateChanged();
  }
  updateTxPreview();
  updateRequestedTransmission();
  updateRouteTest();
  emit displayChanged();
  for (auto iterator = pending_.begin(); iterator != pending_.end();) {
    if (iterator->future.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready) {
      ++iterator;
      continue;
    }
    shdigi::DecodeBatch batch;
    try {
      batch = iterator->future.get();
    } catch (const std::exception& error) {
      iterator = pending_.erase(iterator);
      errorText_ = QStringLiteral("Decoder error: %1").arg(QString::fromUtf8(error.what()));
      emit errorTextChanged();
      continue;
    } catch (...) {
      iterator = pending_.erase(iterator);
      errorText_ = QStringLiteral("Decoder error: unknown failure");
      emit errorTextChanged();
      continue;
    }
    const auto sessionGeneration = iterator->sessionGeneration;
    const auto modeGeneration = iterator->modeGeneration;
    const auto mainReceiver = iterator->mainReceiver;
    const auto capturedDial = iterator->dialFrequencyHz;
    iterator = pending_.erase(iterator);
    if (sessionGeneration != generation_ ||
        (mainReceiver && modeGeneration != mainModeGeneration_) ||
        (!mainReceiver && modeGeneration != subModeGeneration_)) continue;
    ++decodeBatches_;
    resolveHashedCalls(batch);
    (mainReceiver ? mainDecodeTiming_ : subDecodeTiming_) =
        QStringLiteral("%1 %2s").arg(mainReceiver ? "M" : "S")
            .arg(batch.decodeMilliseconds / 1000.0, 0, 'f', 1);
    (mainReceiver ? mainDecodeTimingDetail_ : subDecodeTimingDetail_) =
        QStringLiteral("%1 %2: queued %3 ms; decoding %4 ms; %5 candidates; %6 messages")
            .arg(mainReceiver ? "Main" : "Sub", modeName(batch.mode))
            .arg(batch.queuedMilliseconds, 0, 'f', 0).arg(batch.decodeMilliseconds, 0, 'f', 0)
            .arg(batch.candidatesExamined).arg(batch.messages.size());
    const auto batchDial = capturedDial ? capturedDial
        : batch.receiver == decodeReceiverId(true) ? mainFrequencyHz_ : subFrequencyHz_;
    std::vector<DecodeListModel::WorkedStatus> statuses;
    if (batch.receiver == decodeReceiverId(true)) statuses = mainDecodes_.append(batch, StationStore::bandForFrequency(batchDial));
    else if (batch.receiver == decodeReceiverId(false)) statuses = subDecodes_.append(batch, StationStore::bandForFrequency(batchDial));
    QStringList logLines;
    for (const auto& message : batch.messages)
      logLines.push_back(decodeLogLine(batch.slotStartEpochNanoseconds / 1'000'000LL, batchDial, false,
                                       batch.mode, qRound(message.estimatedSnrDb), message.deltaTimeSeconds,
                                       qRound(message.frequencyHz), QString::fromStdString(message.text)) +
                         (message.apDecoded() ? QStringLiteral(" AP") : QString()));
    appendDecodeLog(logLines);
    for (std::size_t i = 0; i < batch.messages.size(); ++i) {
      const auto& message = batch.messages[i];
      dtMonitor_.add(batch.slotStartEpochNanoseconds / 1'000'000LL, message.deltaTimeSeconds,
                     message.estimatedSnrDb, shdigi::slotMilliseconds(batch.mode));
      const auto status = i < statuses.size() ? statuses[i] : DecodeListModel::WorkedStatus{};
      emit decodeReceived(QString::fromStdString(message.text), status.newCall, status.newDxcc, status.newGrid);
    }
    observeCallers(batch);
    continueAfterContact(batch);
    reportSpots(batch, batchDial);
    const auto decodeTime = QDateTime::fromMSecsSinceEpoch(
        batch.slotStartEpochNanoseconds / 1'000'000LL, QTimeZone::UTC).time();
    const auto mode = modeName(batch.mode);
    const auto isMainReceiver = batch.receiver == decodeReceiverId(true);
    const auto activeMode = decodeSelected_
        ? (selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_)
        : mainDecodeMode_;
    const auto statusMode = modeName(activeMode);
    // Match the original shDigital/WSJT-X behavior: Status describes the one
    // active transmit dial. Decode messages only carry their audio offset.
    const auto dialFrequencyHz = decodeSelected_ ? selectedDialFrequencyHz_
                                                 : mainFrequencyHz_;
    const auto txFrequencyHz = decodeSelected_ &&
            selectedMainReceiver_ == isMainReceiver
        ? selectedAudioFrequencyHz_ : 0U;
    wsjtUdp_.sendStatus({
        .dialFrequencyHz = dialFrequencyHz,
        .mode = statusMode,
        .dxCall = decodeSelected_ && selectedMainReceiver_ == isMainReceiver
            ? selectedTarget_ : QString{},
        .txMode = statusMode,
        .txEnabled = onAirConfirmed(),
        .transmitting = radioTransmitting_,
        .decoding = false,
        .rxFrequencyHz = 0,
        .txFrequencyHz = txFrequencyHz,
        .deCall = stationCallsign_,
        .deGrid = stationGrid_,
        .fastMode = shdigi::isFt4Family(activeMode),
        .transmitReceivePeriod = static_cast<quint32>(shdigi::slotMilliseconds(activeMode) / 1000),
        .configurationName = QStringLiteral("Default"),
        .txMessage = selectedQsoMessage()});
    for (const auto& message : batch.messages) {
      wsjtUdp_.sendDecode({
          .time = decodeTime,
          .snr = static_cast<qint32>(std::lround(message.estimatedSnrDb)),
          .deltaTimeSeconds = message.deltaTimeSeconds,
          .deltaFrequencyHz = static_cast<quint32>(
              std::max(0.0F, message.frequencyHz)),
          .mode = mode,
          .text = QString::fromStdString(message.text),
          .lowConfidence = false,
          .offAir = false});
    }
    processQsoReceiveBatch(batch);
    processAutoReplyBatch(batch);
    // After a completed QSO while calling CQ, decide once the following
    // receive period is decoded so its callers are not ignored.
    if (cqResumeAtMilliseconds_ && batch.receiver == decodeReceiverId(true) &&
        batch.slotStartEpochNanoseconds >= cqResumeAfterSlot_)
      resumeCqOrWorkCaller();
    if (!batch.succeeded()) {
      errorText_ = QString::fromStdString(batch.error);
      emit errorTextChanged();
    }
    emit streamHealthChanged();
  }
}

void AppController::handleLateTxPacket(const std::int64_t lateNanoseconds,
                                       const std::int64_t tickGapNanoseconds) {
  const auto packetCount = txPreviewPackets_.size();
  const auto packetIndex = txPreviewPacketsConsumed_;
  const auto slotOffsetMs = txPreview_.plan()
      ? (lastTxPreviewUpdateNanoseconds_ - txPreview_.plan()->slotStartEpochNanoseconds) / 1'000'000LL
      : 0;
  logSequenceEvent(QStringLiteral("late   K4 TX packet %1/%2 late by %3 ms · %4 ms since previous TX tick · "
                                  "%5 ms into slot · late abort %6/%7")
                       .arg(packetIndex + 1).arg(packetCount)
                       .arg(lateNanoseconds / 1'000'000LL)
                       .arg(tickGapNanoseconds / 1'000'000LL)
                       .arg(slotOffsetMs)
                       .arg(consecutiveLateTxAborts_ + 1).arg(maximumLateTxAborts));
  // Bench (TEST) calibration keeps the strict stop; only on-air TX retries.
  const bool retry = txOnAirPhysical_ && !houndMode_ &&
                     ++consecutiveLateTxAborts_ < maximumLateTxAborts;
  if (!retry) {
    const bool repeated = consecutiveLateTxAborts_ >= maximumLateTxAborts;
    consecutiveLateTxAborts_ = 0;
    errorText_ = repeated
        ? QStringLiteral("K4 transmission stopped: packet scheduler late in %1 periods in a row.")
              .arg(maximumLateTxAborts)
        : QStringLiteral("K4 transmission stopped: packet scheduler late.");
    emit errorTextChanged();
    cancelTxPreview();
    return;
  }
  // Stop this transmission only; keep Auto Reply/CQ and send the same message
  // again in our next period. The aborted attempt is not counted.
  abortTxPreview();
  errorText_ = QStringLiteral("K4 TX packet late (%1 ms); retrying next period (%2/%3).")
                   .arg(lateNanoseconds / 1'000'000LL)
                   .arg(consecutiveLateTxAborts_).arg(maximumLateTxAborts);
  emit errorTextChanged();
  txRetrySkipPartialSlot_ = true;
  // Re-request outside the TX pump; stopping automation meanwhile clears the flag.
  QTimer::singleShot(0, this, [this] {
    if (txRetrySkipPartialSlot_ && !txPreviewRunning()) requestSelectedTransmission();
  });
}

void AppController::updateTxPreview() {
  if (!houndMode_ && txPreviewRunning() && (txOnAirPhysical_ || (waveformTransmission_ && !waveformTransmission_->calibration)) &&
      qsoMessageIndex_ != shdigi::QsoSequencer::cqMessageIndex &&
      targetBusy(selectedMainReceiver_, selectedTarget_)) {
    haltTx();
    errorText_ = QStringLiteral("TX stopped: %1 is working someone else.").arg(selectedTarget_);
    emit errorTextChanged();
    return;
  }
  if (waveformTransmission_) { updateWaveformTransmission(); return; }
  if (!txPreviewRunning()) return;
  if (txBenchPhysical_ && !benchConfirmed()) {
    errorText_ = QStringLiteral("K4 TEST transmission stopped: bench interlock changed.");
    emit errorTextChanged();
    cancelTxPreview();
    return;
  }
  const bool wasOnAir = txOnAirPhysical_;
  const int transmittedMessageIndex = qsoMessageIndex_;
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  const auto previousUpdate = lastTxPreviewUpdateNanoseconds_;
  lastTxPreviewUpdateNanoseconds_ = now;
  txPreview_.update(now);
  if (txPreview_.state() == shdigi::TxSequenceState::active &&
      now >= txPreviewPacketEpochNanoseconds_) {
    const auto due = static_cast<std::size_t>(
        (now - txPreviewPacketEpochNanoseconds_) /
        shdigi::k4::TxAudioPacketizer::packetDurationNanoseconds + 1);
    const auto target = std::min(due, txPreviewPackets_.size());
    if (txPreviewGuarded_) {
      if (txSafety_.state() == shdigi::TxSafetyState::armed &&
          !txSafety_.beginStreaming(txSafetySnapshot(),
                                    txPreviewPackets_.size())) {
        stopAutomaticOperation();
        emit qsoMessagePlanChanged();
        txPreview_.cancel();
        txPreviewWaveform_.clear();
        txPreviewPackets_.clear();
        txPreviewGuarded_ = false;
        emit txSafetyChanged();
        emit txPreviewChanged();
        return;
      }
      if (txBenchPhysical_ && txPreviewPacketsConsumed_ == 0 &&
          !radioAudioSink_->beginTransmitAudio(
              shdigi::TransmitEnvironment::noRfTest)) {
        errorText_ = QStringLiteral("K4 rejected the guarded TEST audio stream.");
        emit errorTextChanged();
        cancelTxPreview();
        return;
      }
      if (txOnAirPhysical_ && txPreviewPacketsConsumed_ == 0 &&
          !radioAudioSink_->beginTransmitAudio(
              shdigi::TransmitEnvironment::onAir)) {
        errorText_ = QStringLiteral("K4 rejected the guarded on-air audio stream.");
        emit errorTextChanged();
        cancelTxPreview();
        return;
      }
      while (txPreviewPacketsConsumed_ < target) {
        const auto& packet = txPreviewPackets_[txPreviewPacketsConsumed_];
        const auto deadline = txPreviewPacketEpochNanoseconds_ +
                              packet.deadlineOffsetNanoseconds;
        if ((txBenchPhysical_ || txOnAirPhysical_) &&
            now - deadline > 150'000'000LL) {
          handleLateTxPacket(now - deadline, previousUpdate ? now - previousUpdate : 0);
          return;
        }
        if (!txSafety_.authorizePacket(txSafetySnapshot())) {
          stopAutomaticOperation();
          emit qsoMessagePlanChanged();
          txPreview_.cancel();
          txPreviewWaveform_.clear();
          txPreviewPackets_.clear();
          txPreviewGuarded_ = false;
          txSafety_.restorationComplete(false);
          autoCalibrationRunning_ = false;
          restoreBenchPower();
          emit txSafetyChanged();
          emit txPreviewChanged();
          return;
        }
        if (txBenchPhysical_ &&
            !radioAudioSink_->sendTransmitAudio(
                shdigi::TransmitEnvironment::noRfTest, packet.framedPacket)) {
          errorText_ = QStringLiteral("K4 TEST transmission stopped: audio write rejected.");
          emit errorTextChanged();
          cancelTxPreview();
          return;
        }
        if (txOnAirPhysical_ &&
            !radioAudioSink_->sendTransmitAudio(
                shdigi::TransmitEnvironment::onAir, packet.framedPacket)) {
          errorText_ = QStringLiteral("On-air transmission stopped: audio write rejected.");
          emit errorTextChanged();
          cancelTxPreview();
          return;
        }
        if (txOnAirPhysical_ && txPreviewPacketsConsumed_ == 0) {
          noteQsoTransmissionStarted(now / 1'000'000LL);
          if (txPreview_.plan()) showSentMessage(*txPreview_.plan());
        }
        ++txPreviewPacketsConsumed_;
      }
    } else {
      txPreviewPacketsConsumed_ = target;
    }
  }
  if (!txPreviewRunning()) {
    if (wasOnAir && txPreview_.state() == shdigi::TxSequenceState::complete) {
      consecutiveLateTxAborts_ = 0;
      completeQsoTransmission(transmittedMessageIndex, txPreview_.plan()->slotStartEpochNanoseconds);
    }
    if (radioAudioSink_) radioAudioSink_->endTransmitAudio();
    if (txBenchPhysical_ && benchAlcReports_ > 0) {
      const auto previous = txAudioLevelPercent_;
      txAudioLevelPercent_ = shdigi::nextK4TxAudioLevel(
          txAudioLevelPercent_, benchPeakAlc_);
      if (txAudioLevelPercent_ != previous) {
        calibratedPeakAlc_ = 0;
        calibratedAtMilliseconds_ = 0;
        calibratedHost_.clear();
        txLevelResult_ = QStringLiteral("auto %1→%2 next TX")
            .arg(previous).arg(txAudioLevelPercent_);
        QSettings().setValue(QStringLiteral("tx/audioLevelPercent"),
                             txAudioLevelPercent_);
        QSettings().remove(QStringLiteral("tx/calibratedPeakAlc"));
        QSettings().remove(QStringLiteral("tx/calibratedAtMilliseconds"));
        QSettings().remove(QStringLiteral("tx/calibratedHost"));
        if (autoCalibrationRunning_) {
          QTimer::singleShot(750, this, [this] {
            startAutomaticCalibrationPass();
          });
        }
      } else {
        calibratedPeakAlc_ = benchPeakAlc_;
        calibratedAtMilliseconds_ = QDateTime::currentMSecsSinceEpoch();
        calibratedHost_ = savedHost();
        QSettings settings;
        settings.setValue(QStringLiteral("tx/calibratedPeakAlc"), calibratedPeakAlc_);
        settings.setValue(QStringLiteral("tx/calibratedAtMilliseconds"),
                          calibratedAtMilliseconds_);
        settings.setValue(QStringLiteral("tx/calibratedHost"), calibratedHost_);
        txLevelResult_ = QStringLiteral("auto target saved");
        if (autoCalibrationRunning_) {
          autoCalibrationRunning_ = false;
          restoreBenchPower();
          QTimer::singleShot(250, this, [this] { prepareOnAir(); });
        }
      }
      saveRadioCalibration();
      emit txAudioLevelChanged();
      emit onAirSafetyChanged();
      emit txWorkflowChanged();
    }
    if (txBenchPhysical_ && benchAlcReports_ == 0) {
      autoCalibrationRunning_ = false;
      restoreBenchPower();
    }
    if (txPreviewGuarded_) {
      txSafety_.finish();
      txSafety_.restorationComplete(true);
      txPreviewGuarded_ = false;
      emit txSafetyChanged();
    }
    txPreviewWaveform_.clear();
    txPreviewPackets_.clear();
    txBenchPhysical_ = false;
    txOnAirPhysical_ = false;
  }
  emit txPreviewChanged();
}

void AppController::resetSessionData() {
  if (hound_.active()) stopHound("Radio session changed");
  houndCalls_.clear();
  if (!connected()) {
    waveformTransmission_.reset(); waveformTxStatus_.clear();
    emit txPreviewChanged();
  }
  localAlcAt_=localSwrAt_=localForwardAt_=0;
  ic705Alc_.reset(); ic705Swr_.reset(); ic705ForwardPower_.reset();
  ic705AlcAt_ = ic705SwrAt_ = ic705ForwardPowerAt_ = 0;
  mainSignalDbAboveS9_.reset(); subSignalDbAboveS9_.reset();
  signalMain_ = signalSub_ = -1;
  mainMeterAt_ = subMeterAt_ = 0;
  mainDecodeTiming_ = "M —";
  subDecodeTiming_ = "S —";
  mainDecodeTimingDetail_ = "Main: no completed decode";
  subDecodeTimingDetail_ = "Sub: no completed decode";
  errorText_.clear();
  mainFrequency_ = QStringLiteral("—");
  subFrequency_ = QStringLiteral("—");
  mainRadioMode_ = QStringLiteral("—");
  subRadioMode_ = QStringLiteral("—");
  mainFrequencyHz_ = 0;
  subFrequencyHz_ = 0;
  mainModeValue_ = -1;
  subModeValue_ = -1;
  splitKnown_ = false;
  routeTelemetryMilliseconds_ = 0;
  txTelemetryMilliseconds_ = 0;
  powerTelemetryMilliseconds_ = 0;
  configuredPowerLevel_.reset();
  dataModeNetworkInput_.reset();
  powerLevelAt_ = dataInputAt_ = 0;
  radioTransmitting_ = false;
  powerWatts_ = 0;
  exactPowerWatts_ = 0.0;
  testModeEnabled_ = false;
  testModeTelemetryMilliseconds_ = 0;
  benchConfirmationMilliseconds_ = 0;
  audioPackets_ = 0;
  droppedPackets_ = 0;
  decodeBatches_ = 0;
  droppedDecodeWindows_ = 0;
  dtMonitor_.clear();
  callerQueue_.clear();
  emit callersChanged();
  emit errorTextChanged();
  emit radioStateChanged();
  emit streamHealthChanged();
  emit benchSafetyChanged();
  emit onAirSafetyChanged();
}

void AppController::setSubEnabled(bool enabled) {
  if (!supportsSubReceiver()) enabled = false;
  if (enabled == subEnabled_) return;
  if (!enabled && decodeSelected_ && !selectedMainReceiver_) clearSelection();
  subEnabled_ = enabled;
  ++subModeGeneration_;
  pipeline_->setSubEnabled(enabled);
  subSpectrumSamples_.clear();
  signalSub_ = -1;
  subSignalDbAboveS9_.reset();
  subMeterAt_ = 0;
  if (connected())
    static_cast<void>(radioControl_->setSecondaryReceiverEnabled(enabled));
  QSettings().setValue("display/subEnabled", enabled);
  emit displayChanged();
}

QString AppController::meterText(bool main) const {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (!connected()) return QStringLiteral("S —");
  if (radioTransmitting_ && now - txTelemetryMilliseconds_ < 2500) {
    if (radioAdapter_->id() == "icom.ic705" || radioAdapter_->capabilities().localTxAudio) return txFeedbackStatus();
    if (txMeterAt_ == 0 || now - txMeterAt_ > 2500) return QStringLiteral("P —  ALC —  SWR —");
    return QStringLiteral("%1 W  ALC %2/7  SWR %3")
        .arg(livePower_, 0, 'f', 1).arg(liveAlc_).arg(liveSwr_, 0, 'f', 1);
  }
  const auto level = main ? signalMain_ : signalSub_;
  const auto at = main ? mainMeterAt_ : subMeterAt_;
  const auto normalized = main ? mainSignalDbAboveS9_ : subSignalDbAboveS9_;
  if ((!normalized && level < 0) || at == 0 || now - at > 2500) return QStringLiteral("S —");
  if (!normalized && radioAdapter_->capabilities().rawSignalMaximum != 42)
    return QStringLiteral("S raw %1").arg(level);
  const double dbAboveS9 = normalized.value_or(-57.0 + level * 80.0 / 42.0);
  return dbAboveS9 <= 0 ? QStringLiteral("S%1").arg(std::clamp(qRound((dbAboveS9 + 54) / 6), 0, 9))
                        : QStringLiteral("S9+%1").arg(qRound(dbAboveS9));
}

void AppController::updateSpectrum(bool main, const std::vector<float>& samples) {
  auto& buffer = main ? mainSpectrumSamples_ : subSpectrumSamples_;
  buffer.insert(buffer.end(), samples.begin(), samples.end());
  constexpr int n = 2048;
  if (buffer.size() < n) return;
  const auto now = QDateTime::currentMSecsSinceEpoch();
  auto& at = main ? mainSpectrumAt_ : subSpectrumAt_;
  if (now - at < 100) {
    if (buffer.size() > n * 2) buffer.erase(buffer.begin(), buffer.end() - n);
    return;
  }
  at = now;
  QVariantList bins;
  const auto start = buffer.size() - n;
  std::vector<std::complex<double>> spectrum(n);
  for (int i = 0; i < n; ++i)
    spectrum[i] = buffer[start + i] * (0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / (n - 1)));
  for (int i = 1, j = 0; i < n; ++i) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(spectrum[i], spectrum[j]);
  }
  for (int length = 2; length <= n; length <<= 1) {
    const auto step = std::polar(1.0, -2 * std::numbers::pi / length);
    for (int base = 0; base < n; base += length) {
      std::complex<double> weight{1, 0};
      for (int j = 0; j < length / 2; ++j) {
        const auto a = spectrum[base + j];
        const auto b = spectrum[base + j + length / 2] * weight;
        spectrum[base + j] = a + b;
        spectrum[base + j + length / 2] = a - b;
        weight *= step;
      }
    }
  }
  for (int k = 0; k <= n / 4; ++k) {
    const double db = 10 * std::log10(std::norm(spectrum[k]) / (n * n) + 1e-12);
    bins.append(std::clamp((db + 100) / 80, 0.0, 1.0));
  }
  buffer.clear();
  emit spectrumReady(main, bins);
}

// Bar from the radio's idle reading (empty) to its TX guard (full).
double AppController::alcBarFraction(int raw) const {
  const auto& caps = radioAdapter_->capabilities();
  const int span = std::max(1, caps.alcReference - caps.alcIdle);
  return std::max(0, raw - caps.alcIdle) / static_cast<double>(span);
}

QVariantList AppController::meterBars(bool main) const {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  auto bar = [](QString label, double fraction) {
    return QVariantMap{{"label", label}, {"fraction", std::clamp(fraction, 0.0, 1.0)}};
  };
  if (connected() && radioTransmitting_ && now - txTelemetryMilliseconds_ < 2500) {
    if (radioAdapter_->id() == "icom.ic705") {
      auto fresh = [now](qint64 at) { return at > 0 && now >= at && now - at <= 2500; };
      return {bar(fresh(ic705ForwardPowerAt_) ? QStringLiteral("P %1 W").arg(*ic705ForwardPower_, 0, 'f', 1) : "P —", fresh(ic705ForwardPowerAt_) ? *ic705ForwardPower_ / 10 : 0),
              bar(fresh(ic705AlcAt_) ? QStringLiteral("ALC %1").arg(*ic705Alc_, 0, 'f', 2) : "ALC —", fresh(ic705AlcAt_) ? *ic705Alc_ : 0),
              bar(fresh(ic705SwrAt_) ? QStringLiteral("SWR %1").arg(*ic705Swr_, 0, 'f', 1) : "SWR —", fresh(ic705SwrAt_) ? (*ic705Swr_ - 1) / 2 : 0)};
    }
    if (radioAdapter_->capabilities().localTxAudio) {
      auto fresh=[now](qint64 at) { return at>0 && now>=at && now-at<=2500; };
      // Full scale is the radio's RF power setting (100 W until it is read).
      const double fullScale = exactPowerWatts_ > 0 ? exactPowerWatts_ : 100.0;
      return {bar(fresh(localForwardAt_) ? QStringLiteral("P %1 W").arg(livePower_,0,'f',1) : "P —",
                  fresh(localForwardAt_) ? livePower_ / fullScale : 0),
        bar(fresh(localAlcAt_) ? QStringLiteral("ALC %1").arg(liveAlc_) : "ALC —",fresh(localAlcAt_) ? alcBarFraction(liveAlc_) : 0),
        bar(fresh(localSwrAt_) ? QStringLiteral("SWR %1").arg(liveSwr_,0,'f',1) : "SWR —",fresh(localSwrAt_) ? (liveSwr_-1)/2 : 0)};
    }
    const bool fresh = txMeterAt_ > 0 && now - txMeterAt_ <= 2500;
    return {bar(fresh ? QStringLiteral("P %1 W").arg(livePower_, 0, 'f', 1) : "P —", fresh ? livePower_ / 100 : 0),
            bar(fresh ? QStringLiteral("ALC %1").arg(liveAlc_) : "ALC —", fresh ? liveAlc_ / 7.0 : 0),
            bar(fresh ? QStringLiteral("SWR %1").arg(liveSwr_, 0, 'f', 1) : "SWR —", fresh ? (liveSwr_ - 1) / 2 : 0)};
  }
  const auto at = main ? mainMeterAt_ : subMeterAt_;
  const bool fresh = connected() && at > 0 && now - at <= 2500;
  const auto normalized = main ? mainSignalDbAboveS9_ : subSignalDbAboveS9_;
  const auto fraction = normalized ? (*normalized + 54.0) / 114.0
                                   : (main ? signalMain_ : signalSub_) / static_cast<double>(radioAdapter_->capabilities().rawSignalMaximum);
  return {bar(meterText(main), fresh ? fraction : 0)};
}

shdigi::ReceiverId AppController::decodeReceiverId(bool main) const {
  const std::string adapter(radioAdapter_->id());
  return adapter.substr(adapter.find_last_of('.') + 1) + (main ? ".main" : ".sub");
}

void AppController::completeQsoTransmission(int messageIndex, qint64 slotStart) {
  if (houndMode_) {
    if (houndTx_ && hound_.transmitted(slotStart, houndTx_->acknowledgedReport)) {
      pipeline_->reset();
      emit qsoMessagePlanChanged();
      emit txWorkflowChanged();
    }
    return;
  }
  // Discard decode windows overlapping TX before accepting the next RX period.
  if (!qsoSequencer_.noteTransmitCompleted(messageIndex, slotStart)) return;
  pipeline_->reset();
  if (sequenceRunning() && messageIndex != shdigi::QsoSequencer::cqMessageIndex &&
      qsoSequencer_.state() != shdigi::QsoSequenceState::complete) {
    const qint64 period = shdigi::slotMilliseconds(selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_);
    const auto slotMs = slotStart / 1'000'000LL;
    // Cover every configured attempt plus its reply period, then one more
    // period so the last reply's decode is processed before giving up.
    if (!sequenceProgressDeadline_)
      sequenceProgressDeadline_ = slotMs + (2 * maximumCallAttempts_ + 1) * period;
    // A pause (partner busy with another station) delays later attempts:
    // each call actually sent still gets its reply period and that reply's
    // decode. Evenly spaced retries end exactly at the deadline above.
    sequenceProgressDeadline_ = std::max(sequenceProgressDeadline_, slotMs + 3 * period);
  }
  if (qsoSequencer_.state() == shdigi::QsoSequenceState::complete)
    sequenceProgressDeadline_ = 0;
  if (messageIndex == shdigi::QsoSequencer::cqMessageIndex) { emit qsoMessagePlanChanged(); emit txWorkflowChanged(); return; }
  qsoLogDraft_["ended"] = QDateTime::currentMSecsSinceEpoch();
  emit logDraftChanged();
  if (!qsoLogSaved_ && stationStore_.autoLog() &&
      qsoSequencer_.state() == shdigi::QsoSequenceState::complete)
    saveQsoLog(qsoLogDraft_);
  // Remember the RR73 so a repeated R-report (RR73 not copied) is answered.
  if (messageIndex == 3 && qsoSequencer_.state() == shdigi::QsoSequenceState::complete)
    callerQueue_.noteSignoff(selectedTarget_, slotStart / 1'000'000LL);
  emit qsoMessagePlanChanged();
  emit txWorkflowChanged();
  if (qsoSequencer_.state() == shdigi::QsoSequenceState::complete && callingCq()) {
    const qint64 duration = selectedMainReceiver_ ?
        shdigi::slotMilliseconds(mainDecodeMode_) : shdigi::slotMilliseconds(subDecodeMode_);
    // Wait for the next receive period's decode, so stations calling in it
    // are answered; fall back to CQ if that decode never arrives.
    cqResumeAfterSlot_ = slotStart + duration * 1'000'000LL;
    cqResumeAtMilliseconds_ = slotStart / 1'000'000LL + 2 * duration + 1500;
  }
}

void AppController::processQsoReceiveBatch(const shdigi::DecodeBatch& batch) {
  if (houndMode_) { processHoundBatch(batch); return; }
  if (batch.succeeded() && decodeSelected_ && batch.receiver == decodeReceiverId(selectedMainReceiver_))
    for (const auto& message : batch.messages) noteFoxActivity(message, batch.mode);
  if (!decodeSelected_ || !batch.succeeded() ||
      batch.receiver != decodeReceiverId(selectedMainReceiver_) ||
      batch.mode != (selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_)) return;
  // An in-flight decode can arrive after the next waveform has been queued.
  // Cancel that request if fresh activity shows the target working another call.
  if ((txPreviewRunning() || requestedTxDeadline_) &&
      batch.slotStartEpochNanoseconds > qsoSequencer_.lastTransmitSlot() &&
      targetBusy(selectedMainReceiver_, selectedTarget_, &batch)) {
    const auto reason = QStringLiteral("TX stopped: %1 is working someone else").arg(selectedTarget_);
    if (autoReply() || callingCq()) { abandonExchange(reason); return; }
    haltTx();
    errorText_ = reason + QLatin1Char('.');
    emit errorTextChanged();
    return;
  }
  if (!sequenceLogPath_.isEmpty()) {
    const auto slot = QDateTime::fromMSecsSinceEpoch(batch.slotStartEpochNanoseconds / 1'000'000LL, QTimeZone::UTC)
                          .toString(QStringLiteral("HH:mm:ss"));
    for (const auto& message : batch.messages) {
      const auto text = QString::fromStdString(message.text);
      const auto words = text.split(' ', Qt::SkipEmptyParts);
      if (words.contains(stationCallsign_) || (!selectedTarget_.isEmpty() && words.contains(selectedTarget_)))
        logSequenceEvent(QStringLiteral("RX     %1 %2 dB %3%4 · listening %5")
                             .arg(slot).arg(message.estimatedSnrDb, 0, 'f', 0).arg(text)
                             .arg(message.apDecoded() ? QStringLiteral(" (AP)") : QString())
                             .arg(qsoSequencer_.listening() ? QStringLiteral("yes") : QStringLiteral("no")));
    }
  }
  if (!qsoSequencer_.listening() || txPreviewRunning()) return;
  const auto slotDuration = shdigi::slotNanoseconds(batch.mode);
  if (!qsoSequencer_.beginReceivePeriod(batch.slotStartEpochNanoseconds, slotDuration)) return;
  // Evaluate competing activity before any reply, independent of decode order.
  // A clean decode of the target calling us means a multi-stream station
  // (one sending to several callers at once) is working us too: answer it.
  // An AP-only one could be invented from our own calls, so it still yields.
  const auto addressedUs = [&](const shdigi::DecodedMessage& message) {
    return !message.apDecoded() && shdigi::QsoSequencer::addressesMe(
        message.text, stationCallsign_.toStdString(), selectedTarget_.toStdString());
  };
  const bool workingUs = std::ranges::any_of(batch.messages, addressedUs);
  const auto otherActivity = [&](const shdigi::DecodedMessage& message) {
    const auto activity = shdigi::QsoSequencer::targetActivity(
        message.text, stationCallsign_.toStdString(), selectedTarget_.toStdString());
    return activity && !activity->empty();
  };
  bool busyInBatch = false;
  for (const auto& message : batch.messages) {
    if (otherActivity(message) && !workingUs) {
      static_cast<void>(qsoSequencer_.observeDecode(message.text));
      busyInBatch = true;
    }
  }
  if (workingUs && std::ranges::any_of(batch.messages, otherActivity))
    logSequenceEvent(QStringLiteral("note   %1 is calling us while working others (multi-stream)").arg(selectedTarget_));
  // When calling CQ, offer the best queued caller first (by the operator's
  // caller policy); otherwise decode order decides.
  std::optional<aids::Caller> preferred;
  std::vector<const shdigi::DecodedMessage*> ordered;
  if (qsoMessageIndex_ == shdigi::QsoSequencer::cqMessageIndex) {
    const auto periodMs = slotDuration / 1'000'000LL;
    preferred = callerQueue_.best(callerPolicy_, batch.slotStartEpochNanoseconds / 1'000'000LL - 2 * periodMs);
    if (preferred) ordered.push_back(&preferred->message);
  }
  // A partner that missed our RR73 gets it again before any new caller, and
  // one whose reply came just after we gave up is answered where it left off.
  if (preferred && (preferred->repeatSignoff || preferred->lateReply) && !busyInBatch &&
      shdigi::amateurEmissionAllowed(mainFrequencyHz_, mainTxAudioHz_, mainDecodeMode_)) {
    workCaller(*preferred);
    return;
  }
  for (const auto& message : batch.messages) ordered.push_back(&message);
  for (const auto* candidate : ordered) {
    const auto& message = *candidate;
    if (busyInBatch) break;
    if (workingUs && otherActivity(message)) continue;
    captureQsoReply(QString::fromStdString(message.text));
    if (const auto response = qsoSequencer_.observeDecode(message.text)) {
      noteTxProgress();
      if (*response != qsoMessageIndex_) sequenceProgressDeadline_ = 0;
      if (qsoMessageIndex_ == shdigi::QsoSequencer::cqMessageIndex) {
        // The sequencer compares base calls; keep the caller's full call
        // (a compound call such as HC1MD/2 needs hashed/type 4 messages).
        selectedTarget_ = QString::fromStdString(qsoSequencer_.targetCall());
        if (const auto full = QString::fromStdString(message.call2).remove('<').remove('>');
            full.startsWith(selectedTarget_) || full.contains(QLatin1Char('/') + selectedTarget_))
          selectedTarget_ = full;
        selectedMessage_ = QString::fromStdString(message.text);
        callerQueue_.remove(selectedTarget_);
        emit callersChanged();
        if (std::isfinite(message.frequencyHz) && message.frequencyHz > 0)
          (selectedMainReceiver_ ? mainRxAudioHz_ : subRxAudioHz_) = std::clamp(qRound(message.frequencyHz), 0, 3000);
        emit audioFrequencyChanged();
        selectedSnrDb_ = message.estimatedSnrDb;
        const auto plan = shdigi::buildQsoMessagePlan(stationIdentity(), selectedTarget_.toStdString(), selectedSnrDb_);
        qsoMessages_.clear();
        for (const auto& option : plan) qsoMessages_.push_back(QString::fromStdString(option.text));
        qsoLogSaved_ = false;
        qsoLogDraft_ = {{"eventKey", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"call", selectedTarget_}, {"stationCall", stationCallsign_}, {"stationGrid", stationGrid_},
            {"mode", modeName(batch.mode)},
            {"frequencyHz", static_cast<qulonglong>(selectedDialFrequencyHz_ + selectedAudioFrequencyHz_)},
            {"dialFrequencyHz", static_cast<qulonglong>(selectedDialFrequencyHz_)},
            {"audioFrequencyHz", selectedAudioFrequencyHz_}, {"started", 0}, {"ended", 0},
            {"profileId", stationStore_.activeProfile().value("id")}};
        captureQsoReply(selectedMessage_);
        emit logDraftChanged();
        emit selectionChanged();
      }
      // A received R-report, or RRR/RR73/73 after our R-report, confirms both
      // reports; logging does not wait for our own signoff.
      if (!qsoLogSaved_ && stationStore_.autoLog() &&
          (*response == 3 || *response == 4)) {
        // A partner that skipped our report message still needs one logged.
        if (qsoLogDraft_.value("reportSent").toString().isEmpty() && qsoMessages_.size() > 1) {
          auto report = qsoMessages_[1].section(' ', -1);
          if (report.startsWith('R')) report.remove(0, 1);
          if (QRegularExpression("^[+-][0-9]{2}$").match(report).hasMatch())
            qsoLogDraft_["reportSent"] = report;
        }
        qsoLogDraft_["ended"] = QDateTime::currentMSecsSinceEpoch();
        saveQsoLog(qsoLogDraft_);
      }
      break;
    }
  }
  selectedRxSlotEpochNanoseconds_ = batch.slotStartEpochNanoseconds;
  // A contest contact ends on the partner's RR73 with nothing more to send:
  // CQ carries on now (with any station already calling), as after our RR73.
  if (qsoSequencer_.contest() && qsoSequencer_.state() == shdigi::QsoSequenceState::complete &&
      callingCq() && !cqResumeAtMilliseconds_ && qsoMessageIndex_ != shdigi::QsoSequencer::cqMessageIndex &&
      batch.slotStartEpochNanoseconds > qsoSequencer_.lastTransmitSlot()) {
    cqResumeAfterSlot_ = batch.slotStartEpochNanoseconds;
    cqResumeAtMilliseconds_ = QDateTime::currentMSecsSinceEpoch();
  }
  const auto next = qsoSequencer_.nextAutomaticMessage();
  if (next && *next >= 0 && *next < qsoMessages_.size()) qsoMessageIndex_ = *next;
  // Progress cleared the deadline; re-arm it now so a reply we never manage
  // to send (target paused, TX not started) cannot stall the sequence.
  if (sequenceRunning() && !sequenceProgressDeadline_ &&
      qsoMessageIndex_ != shdigi::QsoSequencer::cqMessageIndex &&
      qsoSequencer_.state() != shdigi::QsoSequenceState::complete &&
      qsoSequencer_.state() != shdigi::QsoSequenceState::idle) {
    const qint64 periodMs = slotDuration / 1'000'000LL;
    // Our reply goes out next period; same window as completeQsoTransmission.
    sequenceProgressDeadline_ = batch.slotStartEpochNanoseconds / 1'000'000LL +
        (2 * maximumCallAttempts_ + 2) * periodMs;
  }
  emit qsoMessagePlanChanged();
  emit onAirSafetyChanged();
  emit txWorkflowChanged();
  if (next) startOnAirTransmission();
}

bool AppController::targetBusy(bool mainReceiver, const QString& target,
                               const shdigi::DecodeBatch* batch) const {
  const auto& model = mainReceiver ? mainDecodes_ : subDecodes_;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  const qint64 period = shdigi::slotMilliseconds(mainReceiver ? mainDecodeMode_ : subDecodeMode_);
  qint64 latest = -1;
  bool busy = false;
  bool workingUs = false;
  const auto inspect = [&](qint64 slot, const shdigi::DecodedMessage& message) {
    if (slot > now || now - slot > 2 * period || slot < latest) return;
    const auto activity = shdigi::QsoSequencer::targetActivity(
        message.text, stationCallsign_.toStdString(), target.toStdString());
    if (!activity) return;
    if (slot > latest) { latest = slot; busy = false; workingUs = false; }
    // Conflicting messages in one period: yield rather than call over a QSO,
    // unless a clean decode shows a multi-stream target calling us as well.
    busy = busy || !activity->empty();
    workingUs = workingUs || (!message.apDecoded() && shdigi::QsoSequencer::addressesMe(
        message.text, stationCallsign_.toStdString(), target.toStdString()));
  };
  for (int row = 0; row < model.rowCount(); ++row)
    if (const auto selection = model.selectionAt(row)) inspect(selection->slotMilliseconds, selection->message);
  if (batch) for (const auto& message : batch->messages)
    inspect(batch->slotStartEpochNanoseconds / 1'000'000LL, message);
  return busy && !workingUs;
}

void AppController::processAutoReplyBatch(const shdigi::DecodeBatch& batch) {
  if (houndMode_) return;
  if (!autoReply() || automaticQso() || requestedTxDeadline_ || txPreviewRunning() ||
      !connected() || !batch.succeeded() || batch.receiver != decodeReceiverId(true) ||
      batch.mode != mainDecodeMode_) return;
  const qint64 duration = shdigi::slotNanoseconds(batch.mode);
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  if (batch.slotStartEpochNanoseconds > now || now - batch.slotStartEpochNanoseconds > 2 * duration ||
      batch.slotStartEpochNanoseconds <= qsoSequencer_.lastTransmitSlot()) return;
  // A station calling this one comes before starting a new contact. Callers
  // are queued (and ordered by the caller policy) before this runs.
  if (const auto caller = callerQueue_.best(
          callerPolicy_, batch.slotStartEpochNanoseconds / 1'000'000LL - 2 * shdigi::slotMilliseconds(batch.mode));
      caller && shdigi::amateurEmissionAllowed(mainFrequencyHz_, mainTxAudioHz_, mainDecodeMode_)) {
    noteAttempted(caller->call);
    workCaller(*caller);
    return;
  }
  const auto utcDate = QDateTime::currentDateTimeUtc().date();
  const auto band = StationStore::bandForFrequency(mainFrequencyHz_);
  const auto mode = modeName(batch.mode);
  // Callers are ranked by the caller policy; CQs arrive together, so "first
  // to call" falls back to strongest, and "new DXCC first" ranks those ahead.
  const bool dxccFirst = callerPolicy_ == aids::CallerPolicy::newDxccFirst;
  const auto slotMs = batch.slotStartEpochNanoseconds / 1'000'000LL;
  const shdigi::DecodedMessage* best = nullptr;
  bool bestNewDxcc = false;
  for (const auto& message : batch.messages) {
    const auto text = QString::fromStdString(message.text).trimmed().toUpper();
    const auto words = text.split(' ', Qt::SkipEmptyParts);
    // In a contest only that contest's CQs are answered with an exchange.
    const bool available = contest_ != shdigi::FtxContest::none
        ? text.startsWith(QString::fromStdString(shdigi::cqWord(contest_)) + QLatin1Char(' '))
        : text.startsWith("CQ ") || (words.size() == 3 && (words.back() == "RR73" || words.back() == "73"));
    const auto target = targetCall(message);
    if (!std::isfinite(message.frequencyHz) || message.frequencyHz < 200 || message.frequencyHz > 3000 ||
        !shdigi::amateurEmissionAllowed(mainFrequencyHz_, mainTxAudioHz_, mainDecodeMode_)) continue;
    if (!available || target == stationCallsign_ ||
        recentlyAttempted(target) || targetBusy(true, target, &batch) ||
        workedRecently(target, band, mode) ||
        !std::isfinite(message.estimatedSnrDb)) continue;
    const auto plan = shdigi::buildQsoMessagePlan(stationIdentity(), target.toStdString(), message.estimatedSnrDb);
    if (plan.empty() || !shdigi::ftx::encodeMessage(batch.mode, plan.front().text).succeeded()) continue;
    bool newDxcc = false;
    if (dxccFirst) {
      const auto dxcc = countries_.lookup(target, slotMs).value("dxcc").toInt();
      newDxcc = dxcc > 0 && !band.isEmpty() && !stationStore_.workedDxcc(dxcc, band, mode);
    }
    if (best && (newDxcc != bestNewDxcc ? !newDxcc
                                        : message.estimatedSnrDb <= best->estimatedSnrDb)) continue;
    best = &message;
    bestNewDxcc = newDxcc;
  }
  if (!best) return;
  noteAttempted(targetCall(*best));
  endExchange();
  mainDecodes_.setSelectedRow(-1);
  subDecodes_.setSelectedRow(-1);
  selectStation(true, {slotMs, *best});
  // Auto Reply starts a new contact, including after a station's signoff.
  qsoMessageIndex_ = 1;
  qsoSequencer_.selectMessage(1);
  emit qsoMessagePlanChanged();
  requestSelectedTransmission();
}

QString AppController::savedPassword() const { return stationStore_.activeProfile().value("password").toString(); }
QString AppController::savedMainMode() const { return stationStore_.activeProfile().value("mainMode", "FT8").toString(); }
QString AppController::savedSubMode() const { return stationStore_.activeProfile().value("subMode", "FT8").toString(); }
QString AppController::selectedCountry() const {
  if (selectedTarget_.isEmpty() || selectedTarget_ == QStringLiteral("CQ")) return {};
  return countries_.lookup(selectedTarget_).value("country").toString();
}
QVariantList AppController::usbAudioInputs() const {
  QVariantList result;
  for (const auto& device : QMediaDevices::audioInputs())
    result.append(QVariantMap{{"id", QString::fromLatin1(device.id().toBase64())}, {"name", device.description()}});
  return result;
}
QVariantList AppController::usbAudioOutputs() const {
  QVariantList result;
  for (const auto& device : QMediaDevices::audioOutputs())
    result.append(QVariantMap{{"id", QString::fromLatin1(device.id().toBase64())}, {"name", device.description()}});
  return result;
}
QVariantList AppController::catPorts() const {
  QVariantList result;
  for (const auto& port : shdigi::usb::availableUsbSerialPorts())
    result.append(QVariantMap{{"id", port.id}, {"name", port.name}});
  return result;
}
void AppController::connectRadio() {
  const auto profile = stationStore_.activeProfile();
  const auto path = profile.value("pathId").toString().toStdString();
  if (!radioRegistry_.supportsPath(selectedAdapterId_, path)) {
    errorText_ = "This radio/connection path is not installed"; emit errorTextChanged(); return;
  }
  if (path == "usb-audio-cat") {
    if (radioControl_->connectionState() != shdigi::RadioConnectionState::disconnected &&
        radioControl_->connectionState() != shdigi::RadioConnectionState::error) return;
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    QMicrophonePermission capturePermission;
    const auto permission = qApp->checkPermission(capturePermission);
    if (permission == Qt::PermissionStatus::Undetermined) {
      const auto requestedGeneration = generation_;
      const auto requestedProfile = profile.value("id");
      qApp->requestPermission(capturePermission, this,
        [this, requestedGeneration, requestedProfile](const QPermission& result) {
          if (generation_ != requestedGeneration ||
              stationStore_.activeProfile().value("id") != requestedProfile) return;
          if (result.status() == Qt::PermissionStatus::Granted) connectRadio();
          else { errorText_ = kMicrophoneSettingsHint; emit errorTextChanged(); }
        });
      return;
    }
    if (permission != Qt::PermissionStatus::Granted) {
      errorText_ = kMicrophoneSettingsHint;
      emit errorTextChanged(); return;
    }
#endif
    ++generation_; ++mainModeGeneration_; ++subModeGeneration_;
    pipeline_->reset(); resetSessionData();
    const shdigi::RadioConnectionOptions options{
      .pathId = path, .serialPort = profile.value("serialPort").toString().toStdString(),
      .baudRate = profile.value("baudRate", 38400).toInt(),
      .audioInputId = profile.value("audioInput").toString().toStdString(),
      .audioOutputId = profile.value("audioOutput").toString().toStdString(),
      .outputChannel = profile.value("outputChannel",0).toInt(),
      .outputLatencyMilliseconds = profile.value("outputLatencyMs",0).toInt(),
      .mainChannel = profile.value("mainChannel", 0).toInt(),
      .subChannel = profile.value("subChannel", 1).toInt()};
    (void)radioControl_->setSecondaryReceiverEnabled(subEnabled_);
    (void)radioControl_->connectRadio(options);
    return;
  }
  connectK4(savedHost(), savedPort(), savedPassword(),
      decodeModeName(true), decodeModeName(false));
}

bool AppController::selectRadioProfile(const QString& id) {
  if (!activateRadioProfile(id)) return false;
  if (pendingProfileActivation_==id) { pendingProfileConnect_=true; return true; }
  connectRadio();
  return true;
}

bool AppController::activateRadioProfile(const QString& id) {
  const auto profiles = stationStore_.profiles();
  const auto found = std::find_if(profiles.begin(), profiles.end(), [&](const QVariant& value) {
    return value.toMap().value("id").toString() == id;
  });
  if (found == profiles.end()) return false;
  const auto requestedAdapter = found->toMap().value("adapterId").toString().toStdString();
  const auto requestedPath = found->toMap().value("pathId").toString().toStdString();
  if (!radioRegistry_.supportsPath(requestedAdapter, requestedPath)) {
    errorText_ = QStringLiteral("This radio/connection path has no installed adapter.");
    emit errorTextChanged();
    return false;
  }
  if (radioAdapter_->capabilities().localTxAudio && !pendingProfileActivation_.isEmpty() && !connected()) {
    auto* transport=dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get());
    if (transport && !transport->receiveRestored()) {
      pendingProfileActivation_.clear();
      errorText_="Profile switch stopped: USB radio receive restoration is unconfirmed.";
      emit errorTextChanged(); return false;
    }
  }
  if (radioAdapter_->capabilities().localTxAudio && waveformTransmission_ && waveformTransmission_->started) {
    auto* transport=dynamic_cast<shdigi::IRadioWaveformTransport*>(radioSession_.get());
    if (transport && !transport->receiveRestored()) {
      if (pendingProfileActivation_!=id) {
        pendingProfileActivation_=id; pendingProfileConnect_=false; pendingProfileDeadline_=QDateTime::currentMSecsSinceEpoch()+5000;
      }
      haltTx();
      if (!connected() || QDateTime::currentMSecsSinceEpoch()>=pendingProfileDeadline_) {
        pendingProfileActivation_.clear();
        errorText_="Profile switch stopped: USB radio receive restoration is unconfirmed.";
        emit errorTextChanged(); return false;
      }
      const auto requestedGeneration=generation_;
      QTimer::singleShot(100,this,[this,id,requestedGeneration] {
        if (generation_==requestedGeneration && pendingProfileActivation_==id) activateRadioProfile(id);
      });
      return true;
    }
  }
  const bool connectAfterSwitch=pendingProfileActivation_==id && pendingProfileConnect_;
  pendingProfileActivation_.clear(); pendingProfileConnect_=false;
  // Disconnect before replacing transport ownership or applying another profile.
  if (routeTestRunning()) restoreRouteTest();
  disconnectK4();
  routeTestPhase_ = RouteTestPhase::idle;
  routeTestPlan_ = {};
  routeTestDeadlineMilliseconds_ = 0;
  txSafety_ = {};
  txPreview_.reset();
  txPreviewGuarded_ = txBenchPhysical_ = txOnAirPhysical_ = false;
  emit routeTestChanged(); emit txSafetyChanged();
  QObject::disconnect(radioSession_.get(), nullptr, this, nullptr);
  if (!stationStore_.activateProfile(id)) { bindRadioSession(); return false; }
  selectedAdapterId_ = requestedAdapter;
  radioAdapter_ = &radioRegistry_.descriptor(selectedAdapterId_);
  radioSession_ = radioRegistry_.createSession(selectedAdapterId_, requestedPath);
  radioControl_ = dynamic_cast<shdigi::IRadioControl*>(radioSession_.get());
  radioAudioSink_ = dynamic_cast<shdigi::IRadioAudioSink*>(radioSession_.get());
  ++generation_; ++mainModeGeneration_; ++subModeGeneration_;
  pending_.clear();
  mainDecodeMode_ = digitalMode(savedMainMode());
  subDecodeMode_ = digitalMode(savedSubMode());
  pipeline_ = std::make_unique<shdigi::K4DualDecodePipeline>(decoder_,
      decodeReceiverId(true), decodeReceiverId(false), mainDecodeMode_, subDecodeMode_);
  installApProviders();
  subEnabled_ = supportsSubReceiver() && profileLayout().value("subEnabled", true).toBool();
  pipeline_->setSubEnabled(subEnabled_);
  // The new pipeline decodes FT8/FT4/FT2; text modes start over with the new
  // radio. The screen follows textModeChanged, so announce any difference
  // from the previous radio's modes (an RTTY view must not outlive it).
  const auto previousMainText = mainTextMode_, previousSubText = subTextMode_;
  mainTextMode_ = subTextMode_ = TextMode::none;
  rttyAfskQueue_.clear();
  k4FskSelected_ = false;
  applyTextMode(true, textModeFor(savedMainMode()));
  applyTextMode(false, textModeFor(savedSubMode()));
  if (mainTextMode_ != previousMainText || subTextMode_ != previousSubText) emit textModeChanged();
  loadAudioFrequencies();
  mainDecodes_.clear(); subDecodes_.clear();
  mainSpectrumSamples_.clear(); subSpectrumSamples_.clear();
  bindRadioSession();
  loadRadioCalibration();
  connectionState_ = stateName(radioControl_->connectionState());
  resetSessionData();
  emit profileChanged(); emit connectionStateChanged(); emit displayChanged();
  emit txAudioLevelChanged(); emit txWorkflowChanged();
  if (connectAfterSwitch) connectRadio();
  return true;
}

QString AppController::saveRadioProfile(QVariantMap profile) {
  if (!profileEditable()) { errorText_ = "Disconnect before editing radio profiles."; emit errorTextChanged(); return {}; }
  const auto id = stationStore_.saveProfile(std::move(profile));
  if (!id.isEmpty()) activateRadioProfile(id);
  return id;
}
bool AppController::deleteRadioProfile(const QString& id) {
  if (!profileEditable()) return false;
  if (!stationStore_.deleteProfile(id)) return false;
  return activateRadioProfile(stationStore_.activeProfile().value("id").toString());
}
void AppController::saveLayout(const QVariantMap& layout) {
  auto profile = stationStore_.activeProfile();
  auto mergedLayout = profileLayout();
  for (auto it = layout.cbegin(); it != layout.cend(); ++it) mergedLayout[it.key()] = it.value();
  profile["layout"] = mergedLayout;
  profile["mainMode"] = modeName(mainDecodeMode_);
  profile["subMode"] = modeName(subDecodeMode_);
  stationStore_.saveProfile(profile);
}
void AppController::captureQsoReply(const QString& message) {
  auto words = QString::fromStdString(shdigi::QsoSequencer::directedPart(
      message.toUpper().toStdString(), stationCallsign_.toStdString()));
  words.remove('<').remove('>');
  auto fields = words.simplified().split(' ');
  if (!fields.isEmpty() && fields.front() == QStringLiteral("TU;")) fields.removeFirst();
  if (fields.size() < 3 || fields[0] != stationCallsign_ || fields[1] != selectedTarget_) return;
  // Contest exchange: "6A WI" (Field Day) or "579 WI" / "559 0013" (Roundup).
  if (const auto exchange = fields.mid(fields[2] == QStringLiteral("R") ? 3 : 2);
      exchange.size() == 2 && shdigi::QsoSequencer::contestExchange(exchange[0].toStdString(), exchange[1].toStdString())) {
    qsoLogDraft_["exchangeReceived"] = exchange.join(QLatin1Char(' '));
    if (exchange[0].size() == 3 && exchange[0].startsWith('5') && exchange[0].endsWith('9')) {
      qsoLogDraft_["reportReceived"] = exchange[0];
      if (exchange[1].front().isDigit()) qsoLogDraft_["serialReceived"] = QString::number(exchange[1].toInt());
      else qsoLogDraft_["state"] = exchange[1];
    } else {
      qsoLogDraft_["contestClass"] = exchange[0];
      qsoLogDraft_["arrlSection"] = exchange[1];
    }
    emit logDraftChanged();
    return;
  }
  auto report = fields[2];
  if (QRegularExpression("^R?[+-][0-9]{2}$").match(report).hasMatch()) {
    if (report.startsWith('R')) report.remove(0, 1);
    qsoLogDraft_["reportReceived"] = report;
  } else if (QRegularExpression("^[A-R]{2}[0-9]{2}([A-X]{2})?$").match(report).hasMatch()) qsoLogDraft_["grid"] = report;
  else if (report == "73" || report == "RR73" || report == "RRR") qsoLogDraft_["signoffReceived"] = report;
  emit logDraftChanged();
}
void AppController::resolveHashedCalls(shdigi::DecodeBatch& batch) {
  const auto slot = batch.slotStartEpochNanoseconds;
  const auto learn = [&](std::string call) {
    if (call.empty() || call == "CQ" || call.find('<') != std::string::npos) return;
    hashCalls_.learn(std::move(call), slot);
  };
  learn(stationCallsign_.toStdString());
  if (!selectedTarget_.isEmpty() && selectedTarget_ != QStringLiteral("CQ"))
    learn(selectedTarget_.toStdString());
  for (const auto& message : batch.messages) {
    learn(message.call1);
    learn(message.call2);
  }
  // Decoder flags: call1/call2 hashed. Standard messages (types 1, 2) carry
  // 22-bit hashes; type 4 a 12-bit one.
  constexpr std::uint32_t call1Hashed = 1, call2Hashed = 2, thirdHashed = 512;
  for (auto& message : batch.messages) {
    // DXpedition "A RR73; B <...> +NN": the fox call is a 10-bit hash. The
    // current partner wins over the callbook, whose 10-bit hashes collide.
    if (message.messageType == 0 && message.subtype == 1 && (message.flags & thirdHashed)) {
      std::optional<std::string> fox;
      if (!selectedTarget_.isEmpty() && selectedTarget_ != QStringLiteral("CQ") &&
          shdigi::ft8CallHash(selectedTarget_.toStdString(), 10) == message.hash2)
        fox = selectedTarget_.toStdString();
      else
        fox = hashCalls_.resolve(message.hash2, 10, slot);
      if (const auto at = message.text.find("<...>"); fox && at != std::string::npos)
        message.text.replace(at, 5, "<" + *fox + ">");
      continue;
    }
    if (message.messageType != 1 && message.messageType != 2 && message.messageType != 4) continue;
    const unsigned width = message.messageType == 4 ? 12 : 22;
    std::vector<std::optional<std::string>> resolved;
    for (const auto& [field, flag, hash] : {std::tuple{&message.call1, call1Hashed, message.hash1},
                                            std::tuple{&message.call2, call2Hashed, message.hash2}}) {
      if (!(message.flags & flag) || *field != "<...>") continue;
      const auto call = hashCalls_.resolve(hash, width, slot);
      if (call) *field = *call;  // the text keeps WSJT-X's <CALL> form
      resolved.push_back(call);
    }
    if (resolved.empty()) continue;
    // "<...>" tokens appear in the text in call1, call2 order.
    std::istringstream input(message.text);
    std::string text, word;
    std::size_t next = 0;
    while (input >> word) {
      if (word == "<...>" && next < resolved.size()) {
        if (resolved[next]) word = "<" + *resolved[next] + ">";
        ++next;
      }
      if (!text.empty()) text += ' ';
      text += word;
    }
    message.text = text;
  }
}

void AppController::showSentMessage(const shdigi::TxSequencePlan& plan) {
  heardMe_.noteTransmission(QDateTime::currentMSecsSinceEpoch());
  auto& model = plan.route.receiver == "sub" ? subDecodes_ : mainDecodes_;
  model.appendTransmitted(plan.slotStartEpochNanoseconds / 1'000'000LL, QString::fromStdString(plan.message),
                          plan.route.audioFrequencyHz, plan.route.mode,
                          StationStore::bandForFrequency(plan.route.dialFrequencyHz));
}

void AppController::noteQsoTransmissionStarted(qint64 milliseconds) {
  logSequenceEvent(QStringLiteral("TX     %1").arg(selectedQsoMessage()));
  {
    const auto mode = selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_;
    const qint64 period = shdigi::slotMilliseconds(mode);
    appendDecodeLog({decodeLogLine(milliseconds / period * period, selectedDialFrequencyHz_, true, mode, 0, 0.0,
                                   static_cast<int>(selectedAudioFrequencyHz_), selectedQsoMessage())});
  }
  if (houndMode_ && hound_.active()) {
    qsoLogDraft_["frequencyHz"] = static_cast<qulonglong>(selectedDialFrequencyHz_ + selectedAudioFrequencyHz_);
    qsoLogDraft_["audioFrequencyHz"] = selectedAudioFrequencyHz_;
  }
  if (qsoMessageIndex_ == shdigi::QsoSequencer::cqMessageIndex) return;
  if (qsoLogDraft_.value("started").toLongLong() == 0) qsoLogDraft_["started"] = milliseconds;
  qsoLogDraft_["powerWatts"] = exactPowerWatts_;
  auto report = selectedQsoMessage().section(' ', -1);
  if (QRegularExpression("^R?[+-][0-9]{2}$").match(report).hasMatch()) {
    if (report.startsWith('R')) report.remove(0, 1);
    qsoLogDraft_["reportSent"] = report;
  }
  // Contest exchange sent: the last two words of "THEM ME [R] 1D STX".
  if (const auto sent = selectedQsoMessage().split(' ', Qt::SkipEmptyParts); contest_ != shdigi::FtxContest::none &&
      sent.size() >= 4 && shdigi::QsoSequencer::contestExchange(sent[sent.size() - 2].toStdString(), sent.back().toStdString())) {
    qsoLogDraft_["contestId"] = contest_ == shdigi::FtxContest::fieldDay ? QStringLiteral("ARRL-FD") : QStringLiteral("ARRL-RTTY");
    qsoLogDraft_["exchangeSent"] = sent.mid(sent.size() - 2).join(QLatin1Char(' '));
    if (contest_ == shdigi::FtxContest::rttyRoundup) {
      qsoLogDraft_["reportSent"] = sent[sent.size() - 2];
      if (sent.back().front().isDigit()) qsoLogDraft_["serialSent"] = QString::number(sent.back().toInt());
    }
  }
  emit logDraftChanged();
}
bool AppController::saveQsoLog(QVariantMap entry) {
  const auto entity = countries_.lookup(entry.value("call").toString(), entry.value("started").toLongLong());
  for (const auto* key : {"country", "dxcc", "continent", "cqZone", "validFrom", "validUntil"}) entry.remove(key);
  for (auto it = entity.cbegin(); it != entity.cend(); ++it) entry[it.key()] = it.value();
  if (!stationStore_.saveQso(entry)) {
    errorText_ = stationStore_.status(); emit errorTextChanged(); return false;
  }
  if (entry.value("eventKey") == qsoLogDraft_.value("eventKey")) {
    qsoLogSaved_ = true;
    emit qsoMessagePlanChanged();
  }
  return true;
}

bool AppController::importAdifLog(const QUrl& file) {
  // A large import holds up the thread that paces transmit audio.
  if (radioTransmitting_ || transmitRequested() || callingCq() || autoReply() || automaticQso() ||
      txPreviewRunning() || cwTransmitting() || rttyTransmitting()) {
    errorText_ = QStringLiteral("Press HALT TX before importing a log.");
    emit errorTextChanged();
    return false;
  }
  const bool imported = stationStore_.importAdif(file, [this](const QString& call, qint64 utc) {
    return countries_.lookup(call, utc);
  });
  errorText_ = stationStore_.status();
  emit errorTextChanged();
  return imported;
}

void AppController::loadRadioCalibration() {
  const auto profile = stationStore_.activeProfile();
  const auto calibration = profile.value("calibration").toMap();
  txAudioLevelPercent_ = shdigi::validTxAudioLevel(calibration.value("audioLevelPercent", 20).toInt());
  calibratedPeakAlc_ = calibration.value("peakAlc").toInt();
  calibratedAtMilliseconds_ = calibration.value("at").toLongLong();
  calibratedHost_ = calibration.value("host").toString();
  const int savedAlcLimit = calibration.value("ic705AlcLimitPercent", 10).toInt();
  ic705AlcLimitPercent_ = savedAlcLimit == 15 || savedAlcLimit == 20 || savedAlcLimit == 25 ? savedAlcLimit : 10;
  if (auto* tx = dynamic_cast<shdigi::icom::IC705WaveformTransport*>(radioSession_.get()))
    static_cast<void>(tx->setTransmitAlcLimit(ic705AlcLimitPercent_ / 100.0));
  ic705CalibratedTargetWatts_ = calibration.value("ic705TargetWatts").toDouble();
  ic705CalibratedPowerWatts_ = calibration.value("ic705PowerWatts").toDouble();
}
void AppController::saveRadioCalibration() {
  auto profile = stationStore_.activeProfile();
  profile["calibration"] = QVariantMap{{"audioLevelPercent", txAudioLevelPercent_},
      {"peakAlc", calibratedPeakAlc_}, {"at", calibratedAtMilliseconds_}, {"host", calibratedHost_},
      {"ic705AlcLimitPercent", ic705AlcLimitPercent_}, {"ic705TargetWatts", ic705CalibratedTargetWatts_}, {"ic705PowerWatts", ic705CalibratedPowerWatts_}};
  stationStore_.saveProfile(profile);
}

bool AppController::profileEditable() const {
  return radioControl_->connectionState() == shdigi::RadioConnectionState::disconnected ||
         radioControl_->connectionState() == shdigi::RadioConnectionState::error;
}

void AppController::noteFoxActivity(const shdigi::DecodedMessage& message, shdigi::DigitalMode mode) {
  // Only real Fox protocol counts: the DXpedition "A RR73; B <FOX> -NN"
  // (type 0.1) that WSJT-X Fox mode sends. A multi-stream station sending
  // ordinary messages (MSHV multi-answer) is worked in normal mode.
  if (houndMode_ || mode != shdigi::DigitalMode::ft8 || message.messageType != 0 || message.subtype != 1)
    return;
  const auto fox = targetCall(message);
  if (fox.isEmpty() || fox.startsWith('<') || fox != selectedTarget_ ||
      foxSuggestion_ == fox || foxSuggestionsDismissed_.contains(fox)) return;
  foxSuggestion_ = fox;
  logSequenceEvent(QStringLiteral("note   %1 is sending Fox (DXpedition) messages; Hound mode suggested").arg(fox));
  emit foxSuggestionChanged();
}

void AppController::acceptFoxSuggestion() {
  if (foxSuggestion_.isEmpty()) return;
  foxSuggestion_.clear();
  emit foxSuggestionChanged();
  setHoundMode(true);
  errorText_ = QStringLiteral("Hound mode: click a fresh Fox decode to call.");
  emit errorTextChanged();
}

void AppController::dismissFoxSuggestion() {
  if (foxSuggestion_.isEmpty()) return;
  foxSuggestionsDismissed_.append(foxSuggestion_);
  foxSuggestion_.clear();
  emit foxSuggestionChanged();
}

void AppController::setHoundMode(bool enabled) {
  if (enabled == houndMode_) return;
  if (!foxSuggestion_.isEmpty()) { foxSuggestion_.clear(); emit foxSuggestionChanged(); }
  haltTx();
  if (txPreviewRunning()) cancelTxPreview();
  houndMode_ = enabled;
  hound_ = shdigi::HoundSequencer{};
  houndTx_.reset();
  qsoLogSaved_ = false;
  clearSelection();
  // Entering Hound never changes a decoder mode or tunes a radio. Only FT8
  // clicks qualify.
  emit qsoMessagePlanChanged();
  emit audioFrequencyChanged();
  emit txWorkflowChanged();
}

void AppController::stopHound(const std::string& reason) {
  hound_.stop(reason);
  houndTx_.reset();
  if (decodeSelected_) {
    selectedAudioFrequencyHz_ =
        selectedMainReceiver_ ? mainTxAudioHz_ : subTxAudioHz_;
    selectedAudioFrequency_ =
        QStringLiteral("%1 Hz").arg(selectedAudioFrequencyHz_);
  }
  emit audioFrequencyChanged();
  emit selectionChanged();
  emit qsoMessagePlanChanged();
}

void AppController::activateHoundDecode(bool mainReceiver, int row) {
  const auto selection =
      (mainReceiver ? mainDecodes_ : subDecodes_).selectionAt(row);
  if (!selection) return;
  haltTx();  // A different click revokes the old exchange before authorizing
             // another.
  if (txPreviewRunning()) cancelTxPreview();
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  const auto slot = selection->slotMilliseconds * 1'000'000LL;
  const auto mode = mainReceiver ? mainDecodeMode_ : subDecodeMode_;
  auto fox = targetCall(selection->message);
  fox.remove('<');
  fox.remove('>');
  const auto& message = selection->message;
  if (message.messageType == 0 && message.subtype == 1) {
    const auto resolved = houndCalls_.resolve(message.hash2, 10, slot);
    fox = resolved ? QString::fromStdString(*resolved) : QString{};
  }
  if (!connected() || mode != shdigi::DigitalMode::ft8 || slot <= 0 ||
      slot / shdigi::HoundSequencer::period % 2 != 0 || now < slot ||
      now - slot > 60'000'000'000LL ||
      !std::isfinite(message.baseFrequencyHz) ||
      message.baseFrequencyHz < 200 || message.baseFrequencyHz > 900 ||
      !shdigi::houndFoxBase(fox.toStdString()) ||
      !shdigi::houndStandardCall(stationCallsign_.toStdString())) {
    errorText_ = QStringLiteral(
        "Hound needs a fresh even-period FT8 Fox decode and a standard station "
        "callsign; SuperFox is unsupported.");
    emit errorTextChanged();
    return;
  }
  auto chosen = *selection;
  chosen.message.call2 = fox.toStdString();
  selectStation(mainReceiver, chosen);
  qsoSequencer_.reset();
  const int held = mainReceiver ? mainTxAudioHz_ : subTxAudioHz_;
  const int callingHz = held > 1000 && held <= 2900 ? held : 1500;
  if (!hound_.start(stationCallsign_.toStdString(), stationGrid_.toStdString(),
                    fox.toStdString(), callingHz, maximumCallAttempts_, now)) {
    errorText_ = QString::fromStdString(hound_.status());
    emit errorTextChanged();
    return;
  }
  houndEpoch_ = now;
  houndClock_.start();
  houndCalls_.learn(fox.toStdString(), slot);
  houndCalls_.learn(stationCallsign_.toStdString(), slot);
  qsoLogDraft_["hound"] = true;
  qsoLogDraft_["initialAudioFrequencyHz"] = callingHz;
  requestHoundTransmission();
}

void AppController::requestHoundTransmission() {
  const auto next = hound_.nextTransmission();
  if (!next || txPreviewRunning() || requestedTxDeadline_) return;
  if (!shdigi::amateurEmissionAllowed(selectedDialFrequencyHz_, next->audioHz,
                                      shdigi::DigitalMode::ft8) ||
      next->audioHz < 200 || next->audioHz > 2900) {
    haltTx();
    errorText_ =
        "Hound emission is outside the supported passband or amateur band.";
    emit errorTextChanged();
    return;
  }
  houndTx_ = next;
  selectedAudioFrequencyHz_ = next->audioHz;
  selectedAudioFrequency_ = QStringLiteral("%1 Hz (Hound)").arg(next->audioHz);
  qsoMessageIndex_ = next->acknowledgedReport ? 2 : 0;
  emit audioFrequencyChanged();
  emit selectionChanged();
  emit qsoMessagePlanChanged();
  requestSelectedTransmission();
}

void AppController::processHoundBatch(const shdigi::DecodeBatch& batch,
                                      qint64 nowEpochNanoseconds) {
  if (!batch.succeeded() || batch.mode != shdigi::DigitalMode::ft8) return;
  const auto slot = batch.slotStartEpochNanoseconds;
  const auto now = nowEpochNanoseconds
                       ? nowEpochNanoseconds
                       : QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  if (slot <= 0 || slot > now || now - slot > 60'000'000'000LL) return;
  // Learn every explicit sender/recipient before resolving hashes; decode order
  // is irrelevant.
  for (const auto& m : batch.messages) {
    if (!(m.flags & 1)) houndCalls_.learn(m.call1, slot);
    if (!(m.flags & 2)) houndCalls_.learn(m.call2, slot);
  }
  if (!hound_.active() ||
      batch.receiver != decodeReceiverId(selectedMainReceiver_) ||
      txPreviewRunning() || requestedTxDeadline_)
    return;
  houndCalls_.learn(stationCallsign_.toStdString(), slot);
  std::vector<shdigi::HoundFoxMessage> messages;
  for (const auto& m : batch.messages) {
    if (!std::isfinite(m.estimatedSnrDb)) continue;
    const auto parsed = shdigi::parseHoundFoxMessage(
        {m.call1, m.call2, m.exchange, m.messageType, m.subtype, m.flags,
         m.hash1, m.hash2, m.reportDb, m.baseFrequencyHz,
         qRound(m.estimatedSnrDb)},
        houndCalls_, slot);
    if (parsed) messages.push_back(*parsed);
  }
  if (!hound_.observe(slot, now, messages)) return;
  noteTxProgress();
  if (hound_.reportReceived())
    qsoLogDraft_["reportReceived"] =
        QString::fromStdString(shdigi::houndReport(*hound_.reportReceived()));
  if (hound_.reportSent())
    qsoLogDraft_["reportSent"] =
        QString::fromStdString(shdigi::houndReport(*hound_.reportSent()));
  if (hound_.phase() == shdigi::HoundPhase::complete) {
    qsoLogDraft_["ended"] = slot / 1'000'000LL;
    qsoLogDraft_["signoffReceived"] = "RR73";
    if (!qsoLogSaved_ && stationStore_.autoLog()) saveQsoLog(qsoLogDraft_);
    houndTx_.reset();
    selectedAudioFrequencyHz_ =
        selectedMainReceiver_ ? mainTxAudioHz_ : subTxAudioHz_;
    selectedAudioFrequency_ =
        QStringLiteral("%1 Hz").arg(selectedAudioFrequencyHz_);
    emit audioFrequencyChanged();
    emit selectionChanged();
  } else if (!hound_.active()) {
    const auto reason = hound_.reason();
    stopHound(reason);
  } else
    requestHoundTransmission();
  emit logDraftChanged();
  emit qsoMessagePlanChanged();
  emit txWorkflowChanged();
}

void AppController::checkHoundHealth() {
  if (!hound_.active()) return;
  const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
  const bool clockHealthy =
      houndClock_.isValid() &&
      std::abs(now - houndEpoch_ - houndClock_.nsecsElapsed()) <= 100'000'000LL;
  const auto actualDial =
      selectedMainReceiver_ ? mainFrequencyHz_ : subFrequencyHz_;
  const auto mode = selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_;
  const int catMode = selectedMainReceiver_ ? mainModeValue_ : subModeValue_;
  // Route preparation may change USB to DATA-USB. Once listening again,
  // an operator CAT mode change must revoke authorization as well.
  const bool receiveModeReady =
      txPreviewRunning() || requestedTxDeadline_ ||
      (radioAdapter_->id() == "elecraft.k4"  ? catMode == 6
       : radioAdapter_->id() == "icom.ic705" ? catMode == 1
                                             : catMode == 2 || catMode == 12);
  hound_.checkHealth(
      now, clockHealthy,
      connected() && actualDial == selectedDialFrequencyHz_ &&
          mode == shdigi::DigitalMode::ft8 && receiveModeReady &&
          radioOperationStatus() != QStringLiteral("RX/TX unknown"));
  if (!hound_.active()) {
    const auto reason = hound_.reason();
    haltTx();
    stopHound(reason);
  }
}

void AppController::startBackgroundUpdates() {
  if (!stationStore_.backupDaily()) { errorText_ = stationStore_.status(); emit errorTextChanged(); }
  stationStore_.qrzLogbook()->sendNext();
  countries_.updateIfNeeded();
  if (lotwEnabled_) lotw_.updateIfNeeded();
  backgroundStarted_ = true;
  configureDxCluster();
}

void AppController::configureDxCluster() {
  // Like the other network services, wait until the window is up.
  if (!backgroundStarted_) return;
  cluster_.configure(dxClusterEnabled_, dxClusterHost_, static_cast<quint16>(dxClusterPort_), stationCallsign_);
}

void AppController::setDxCluster(const bool enabled, const QString& host, const int port) {
  dxClusterEnabled_ = enabled;
  dxClusterHost_ = host.trimmed();
  dxClusterPort_ = std::clamp(port, 1, 65535);
  QSettings settings;
  settings.setValue(QStringLiteral("cluster/enabled"), dxClusterEnabled_);
  settings.setValue(QStringLiteral("cluster/host"), dxClusterHost_);
  settings.setValue(QStringLiteral("cluster/port"), dxClusterPort_);
  configureDxCluster();
  emit operatingSettingsChanged();
}

QVariantList AppController::clusterSpots(const bool mainReceiver, const double lowHz, const double highHz) {
  QVariantList result;
  if (!(highHz > lowHz)) return result;
  const auto dial = mainReceiver ? mainFrequencyHz_ : subFrequencyHz_;
  const auto band = StationStore::bandForFrequency(dial);
  const auto mode = modeName(mainReceiver ? mainDecodeMode_ : subDecodeMode_);
  const auto now = QDateTime::currentDateTimeUtc();
  for (const auto& spot : cluster_.spotsBetween(lowHz, highHz, now)) {
    const auto dxcc = countries_.lookup(spot.call, now.toMSecsSinceEpoch()).value("dxcc").toInt();
    const bool newDxcc = dxcc > 0 && !band.isEmpty() && !stationStore_.workedDxcc(dxcc, band, mode);
    const bool worked = !band.isEmpty() && stationStore_.worked(spot.call, band, mode);
    const auto color = newDxcc ? QStringLiteral("#ff7ad9")
                       : worked ? QStringLiteral("#7d8896") : QStringLiteral("#ffd166");
    const auto minutes = std::max<qint64>(0, spot.heard.secsTo(now) / 60);
    const auto tip = QStringLiteral("%1  %2 kHz  %3 min ago by %4%5")
                         .arg(spot.call, QString::number(spot.hz / 1000.0, 'f', 1))
                         .arg(minutes).arg(spot.spotter,
                              spot.comment.isEmpty() ? QString() : QStringLiteral(" — ") + spot.comment);
    result.append(QVariantMap{{QStringLiteral("hz"), spot.hz},
                              {QStringLiteral("label"), spot.call},
                              {QStringLiteral("color"), color},
                              {QStringLiteral("tip"), tip}});
  }
  return result;
}

void AppController::setOperatingAids(int callerPolicy, int txWatchdogMinutes,
                                     bool lotwEnabled, bool pskReporterEnabled) {
  callerPolicy_ = static_cast<aids::CallerPolicy>(std::clamp(callerPolicy, 0, 2));
  txWatchdogMinutes_ = std::clamp(txWatchdogMinutes, 0, 60);
  const bool lotwTurnedOn = lotwEnabled && !lotwEnabled_;
  lotwEnabled_ = lotwEnabled;
  pskReporterEnabled_ = pskReporterEnabled;
  QSettings settings;
  settings.setValue(QStringLiteral("qso/callerPolicy"), static_cast<int>(callerPolicy_));
  settings.setValue(QStringLiteral("qso/txWatchdogMinutes"), txWatchdogMinutes_);
  settings.setValue(QStringLiteral("aids/lotwUsers"), lotwEnabled_);
  settings.setValue(QStringLiteral("aids/pskReporter"), pskReporterEnabled_);
  if (lotwTurnedOn) lotw_.updateIfNeeded();
  mainDecodes_.refreshLotw();
  subDecodes_.refreshLotw();
  configurePskReporter();
  emit operatingSettingsChanged();
  emit callersChanged();
}

void AppController::setHeardMeEnabled(const bool enabled) {
  if (enabled == heardMeEnabled_) return;
  heardMeEnabled_ = enabled;
  QSettings().setValue(QStringLiteral("aids/heardMe"), enabled);
  heardMe_.configure(heardMeEnabled_, stationCallsign_);
  emit operatingSettingsChanged();
}

void AppController::configurePskReporter() {
  heardMe_.configure(heardMeEnabled_, stationCallsign_);
  const bool valid = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8,
      QStringLiteral("CQ %1 %2").arg(stationCallsign_, stationGrid_.left(4)).toStdString()).succeeded();
  pskReporter_.configure(pskReporterEnabled_ && valid && aids::validGrid(stationGrid_),
      {stationCallsign_, stationGrid_, QStringLiteral("shDigital " SHDIGI_VERSION)});
}

void AppController::reportSpots(const shdigi::DecodeBatch& batch, std::uint64_t dialFrequencyHz) {
  if (!pskReporter_.enabled() || !dialFrequencyHz || !batch.succeeded()) return;
  const auto now = QDateTime::currentMSecsSinceEpoch();
  for (const auto& message : batch.messages) {
    auto call = QString::fromStdString(message.call2).trimmed().toUpper();
    call.remove('<'); call.remove('>');
    if (call.isEmpty() || call.contains(QStringLiteral("...")) || call == stationCallsign_ ||
        !std::isfinite(message.frequencyHz) || !std::isfinite(message.estimatedSnrDb)) continue;
    const auto grid = QString::fromStdString(message.grid).toUpper();
    pskReporter_.addSpot({.call = call,
        .frequencyHz = dialFrequencyHz + static_cast<quint64>(std::max(0L, std::lround(message.frequencyHz))),
        .snrDb = static_cast<int>(std::lround(message.estimatedSnrDb)),
        .mode = modeName(batch.mode),
        .locator = aids::validGrid(grid) ? grid : QString{},
        .utcSeconds = static_cast<quint32>(batch.slotStartEpochNanoseconds / 1'000'000'000LL)}, now);
  }
}

void AppController::observeCallers(const shdigi::DecodeBatch& batch) {
  if (!batch.succeeded() || batch.receiver != decodeReceiverId(true) || batch.mode != mainDecodeMode_) return;
  const auto slotMs = batch.slotStartEpochNanoseconds / 1'000'000LL;
  const qint64 periodMs = shdigi::slotMilliseconds(batch.mode);
  const auto band = StationStore::bandForFrequency(mainFrequencyHz_);
  const auto mode = modeName(batch.mode);
  const auto today = QDateTime::currentDateTimeUtc().date();
  bool changed = false;
  for (const auto& message : batch.messages) {
    auto call = aids::CallerQueue::callerOf(message, stationCallsign_);
    // A station we just sent RR73 to repeating its R-report missed the RR73.
    bool repeatSignoff = false;
    bool lateReply = false;
    if (!call) {
      const auto roger = aids::CallerQueue::rogerReportOf(message, stationCallsign_);
      if (roger && callerQueue_.recentlySignedOff(*roger, slotMs, 10 * periodMs)) {
        call = roger;
        repeatSignoff = true;
      } else if (roger && callerQueue_.recentlyAbandoned(*roger, slotMs, 10 * periodMs)) {
        // We gave up calling them, then their R-report arrived: carry on.
        call = roger;
        lateReply = true;
      }
    } else {
      lateReply = callerQueue_.recentlyAbandoned(*call, slotMs, 10 * periodMs);
    }
    if (!call) continue;
    // The current partner's replies belong to the exchange in progress,
    // that exchange is already over and they still need our RR73, or
    // we stopped calling them (still selected) and they answered after all.
    if (decodeSelected_ && *call == selectedTarget_ &&
        !(repeatSignoff && qsoSequencer_.state() == shdigi::QsoSequenceState::complete) &&
        !(lateReply && !qsoSequencer_.listening() && !automaticQso())) continue;
    const auto dxcc = countries_.lookup(*call, slotMs).value("dxcc").toInt();
    const auto grid = QString::fromStdString(message.grid).toUpper();
    callerQueue_.observe({.call = *call,
        .grid = aids::validGrid(grid) ? grid : knownGrids_.value(*call),
        .slotMilliseconds = slotMs, .snrDb = message.estimatedSnrDb,
        .newDxcc = dxcc > 0 && !band.isEmpty() && !stationStore_.workedDxcc(dxcc, band, mode),
        .workedToday = !band.isEmpty() && workedRecently(*call, band, mode),
        .repeatSignoff = repeatSignoff, .lateReply = lateReply, .order = 0, .message = message});
    changed = true;
  }
  const auto before = callerQueue_.callers().size();
  callerQueue_.prune(QDateTime::currentMSecsSinceEpoch(), 4 * periodMs);
  if (changed || callerQueue_.callers().size() != before) emit callersChanged();
}

QVariantList AppController::callers() const {
  QVariantList result;
  const auto now = QDateTime::currentMSecsSinceEpoch();
  for (const auto& caller : callerQueue_.ordered(callerPolicy_)) {
    const auto path = aids::path(stationGrid_, caller.grid);
    result.append(QVariantMap{{"call", caller.call}, {"snr", qRound(caller.snrDb)},
        {"grid", caller.grid}, {"newDxcc", caller.newDxcc}, {"workedToday", caller.workedToday},
        {"ageSeconds", (now - caller.slotMilliseconds) / 1000},
        {"country", countries_.lookup(caller.call).value("country").toString()},
        {"distanceKm", path ? qRound(path->kilometres) : -1},
        {"message", QString::fromStdString(caller.message.text)}});
  }
  return result;
}

void AppController::workCaller(const QString& call) {
  for (const auto& caller : callerQueue_.callers()) {
    if (caller.call != call) continue;
    noteTxProgress();
    workCaller(aids::Caller(caller));
    return;
  }
}

void AppController::workCaller(const aids::Caller& caller) {
  if (caller.lateReply)
    logSequenceEvent(QStringLiteral("note   %1 replied after we stopped calling: resuming the contact")
                         .arg(caller.call));
  callerQueue_.remove(caller.call);
  emit callersChanged();
  endExchange();  // CQ / Auto Reply carries on with this caller.
  if (txPreviewRunning()) abortTxPreview();
  mainDecodes_.setSelectedRow(-1);
  subDecodes_.setSelectedRow(-1);
  selectStation(true, {caller.slotMilliseconds, caller.message});
  // Resending RR73 to a partner already logged must not log it twice.
  if (caller.repeatSignoff && caller.workedToday) qsoLogSaved_ = true;
  requestSelectedTransmission();
}

// After a contact started by hand: a partner repeating its R-report missed
// our RR73 and gets it again (a few times at most); otherwise a station that
// called us during or right after the contact is answered, as CQ and Auto
// Reply do. A partner we stopped calling (attempts used up) that answers
// after all is answered where the contact stopped. CQ and Auto Reply handle
// their own callers.
void AppController::continueAfterContact(const shdigi::DecodeBatch& batch) {
  if (autoReply() || callingCq() || houndMode_ || !decodeSelected_ || !selectedMainReceiver_ ||
      !batch.succeeded() || batch.receiver != decodeReceiverId(true) || batch.mode != mainDecodeMode_ ||
      txPreviewRunning() || requestedTxDeadline_ ||
      batch.slotStartEpochNanoseconds <= qsoSequencer_.lastTransmitSlot())
    return;
  const auto periodMs = shdigi::slotMilliseconds(batch.mode);
  const auto slotMs = batch.slotStartEpochNanoseconds / 1'000'000LL;
  if (!shdigi::amateurEmissionAllowed(mainFrequencyHz_, mainTxAudioHz_, mainDecodeMode_)) return;
  const auto state = qsoSequencer_.state();
  if (state != shdigi::QsoSequenceState::complete) {
    if (state == shdigi::QsoSequenceState::idle || qsoSequencer_.listening() || automaticQso()) return;
    if (const auto caller = callerQueue_.best(callerPolicy_, slotMs - periodMs);
        caller && caller->lateReply && caller->call == selectedTarget_ &&
        !targetBusy(true, caller->call, &batch)) {
      noteTxProgress();
      workCaller(*caller);
    }
    return;
  }
  if (const auto caller = callerQueue_.best(callerPolicy_, slotMs - periodMs);
      caller && caller->repeatSignoff && caller->call == selectedTarget_) {
    if (signoffResendCall_ != caller->call) { signoffResendCall_ = caller->call; signoffResends_ = 0; }
    if (signoffResends_ >= maximumSignoffResends) return;
    ++signoffResends_;
    logSequenceEvent(QStringLiteral("note   %1 repeated the R-report: sending RR73 again (%2/%3)")
                         .arg(caller->call).arg(signoffResends_).arg(maximumSignoffResends));
    workCaller(*caller);
    return;
  }
  // Only right after the contact: a station calling long after the operator
  // stopped is left for the operator. The decode of the period after our
  // last transmission (or the one after, if that decode was late) decides.
  if (!workNextCaller_ ||
      batch.slotStartEpochNanoseconds - qsoSequencer_.lastTransmitSlot() > 3 * periodMs * 1'000'000LL)
    return;
  for (const auto& caller : callerQueue_.ordered(callerPolicy_)) {
    if (caller.slotMilliseconds < slotMs - 2 * periodMs || caller.repeatSignoff || caller.workedToday ||
        caller.call == selectedTarget_)
      continue;
    // Calling us in a busy period: wait rather than call over their QSO.
    if (targetBusy(true, caller.call, &batch)) return;
    logSequenceEvent(QStringLiteral("note   contact with %1 complete: answering %2, who called")
                         .arg(selectedTarget_, caller.call));
    noteTxProgress();
    workCaller(caller);
    return;
  }
}

void AppController::resumeCqOrWorkCaller() {
  if (!callingCq()) { cqResumeAtMilliseconds_ = 0; cqResumeAfterSlot_ = 0; return; }
  if (txPreviewRunning() || !connected()) return;  // Retried on the next poll.
  cqResumeAtMilliseconds_ = 0;
  cqResumeAfterSlot_ = 0;
  const qint64 periodMs = shdigi::slotMilliseconds(mainDecodeMode_);
  if (const auto caller = callerQueue_.best(callerPolicy_, QDateTime::currentMSecsSinceEpoch() - 3 * periodMs)) {
    workCaller(*caller);
    return;
  }
  startCqCycle();
}

void AppController::noteTxProgress() { lastTxProgressMs_ = QDateTime::currentMSecsSinceEpoch(); }

void AppController::checkTxWatchdog() {
  // Only calling CQ can run unattended forever. Auto Reply waits silently
  // until someone calls, and every call it or the operator starts gives up
  // after the set number of attempts, so neither needs a watchdog.
  const bool calibrating = autoCalibrationRunning_ || txBenchPhysical_ ||
                           (waveformTransmission_ && waveformTransmission_->calibration);
  if (calibrating || !callingCq() || txWatchdogMinutes_ <= 0) { lastTxProgressMs_ = 0; return; }
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (!lastTxProgressMs_) { lastTxProgressMs_ = now; return; }
  if (now - lastTxProgressMs_ < txWatchdogMinutes_ * 60'000LL) return;
  lastTxProgressMs_ = 0;
  haltTx();
  errorText_ = QStringLiteral("TX watchdog: stopped calling CQ after %1 min without a reply. Start again when ready.")
                   .arg(txWatchdogMinutes_);
  emit errorTextChanged();
}

QString AppController::selectedWorkedNote() const {
  if (!decodeSelected_ || qsoLogSaved_ || selectedTarget_.isEmpty() || selectedTarget_ == QStringLiteral("CQ"))
    return {};
  const auto band = StationStore::bandForFrequency(selectedDialFrequencyHz_);
  if (band.isEmpty()) return {};
  const auto mode = modeName(selectedMainReceiver_ ? mainDecodeMode_ : subDecodeMode_);
  if (workedRecently(selectedTarget_, band, mode))
    return contest_ != shdigi::FtxContest::none ? QStringLiteral("Dupe: worked in this contest on %1 %2").arg(band, mode)
                                                : QStringLiteral("Worked today on %1 %2").arg(band, mode);
  if (stationStore_.worked(selectedTarget_, band, mode))
    return QStringLiteral("Worked before on %1 %2").arg(band, mode);
  return {};
}

void AppController::playAlert() {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  // Never sound while transmitting; at most one alert every five seconds.
  if (radioTransmitting_ || txPreviewRunning() || now - lastAlertMs_ < 5000) return;
  if (alertSound_.play(stationStore_.activeProfile().value("audioOutput").toString())) lastAlertMs_ = now;
}
