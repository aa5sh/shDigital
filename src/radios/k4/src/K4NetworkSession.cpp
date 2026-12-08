// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4NetworkSession.hpp"

#include <algorithm>
#include <cstdio>

#include "shdigi/radios/k4/K4SessionProtocol.hpp"
#include "shdigi/radios/k4/K4RoutePlan.hpp"

#include <QCryptographicHash>
#include <QDateTime>

#include <cmath>


namespace shdigi::k4 {

NetworkSession::NetworkSession(QObject* parent) : RadioEventSource(parent) {
  qRegisterMetaType<RadioConnectionState>();
  qRegisterMetaType<RadioPcmFrame>();
  qRegisterMetaType<RadioTelemetryUpdate>();
  qRegisterMetaType<RadioPanadapterFrame>();
  connectionTimer_.setSingleShot(true);
  authenticationTimer_.setSingleShot(true);
  retryTimer_.setSingleShot(true);
  keepaliveTimer_.setInterval(1000);
  safetyTelemetryTimer_.setInterval(1000);
  connect(this, &NetworkSession::stateChanged, this, [this](State) {
    emit connectionStateChanged(connectionState());
  });
  connect(this, &NetworkSession::ready, this, &RadioEventSource::connected);
  connect(this, &NetworkSession::failed, this, &RadioEventSource::failure);
  connect(&socket_, &QTcpSocket::connected, this, &NetworkSession::socketConnected);
  connect(&socket_, &QTcpSocket::readyRead, this, &NetworkSession::socketReadyRead);
  connect(&socket_, &QTcpSocket::errorOccurred, this, &NetworkSession::socketError);
  connect(&socket_, &QTcpSocket::disconnected, this,
          &NetworkSession::socketDisconnected);
  connect(&connectionTimer_, &QTimer::timeout, this, [this] {
    socket_.abort();
    setState(State::error);
    emit failed("K4 connection timed out");
  });
  connect(&authenticationTimer_, &QTimer::timeout, this, [this] {
    socket_.abort();
    setState(State::error);
    emit failed("K4 authentication timed out");
  });
  connect(&keepaliveTimer_, &QTimer::timeout, this,
          [this] { sendCat("PING;"); });
  connect(&safetyTelemetryTimer_, &QTimer::timeout, this, [this] {
    // Read-only polling keeps every transmit interlock based on current data.
    for (const auto command : {"FA;", "FB;", "MD;", "MD$;", "FT;",
                               "TQ;", "PCX;", "TS;", "SM;", "SM$;"})
      sendCat(command);
    if (telemetryTicks_++ % 5 == 0) pollTextModeSettings();
  });
  connect(&retryTimer_, &QTimer::timeout, this, [this] {
    if (userDisconnect_) return;
    retryPending_ = false;
    frameCodec_.reset();
    catCodec_.reset();
    connectionTimer_.start(10'000);
    socket_.connectToHost(host_, port_);
  });
}

QByteArray NetworkSession::authenticationHash(const QString& password) {
  return QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Sha384)
      .toHex().toLower();
}

RadioConnectionState NetworkSession::connectionState() const noexcept {
  switch (state_) {
    case State::disconnected: return RadioConnectionState::disconnected;
    case State::connecting: return RadioConnectionState::connecting;
    case State::authenticating: return RadioConnectionState::authenticating;
    case State::initializing: return RadioConnectionState::initializing;
    case State::ready: return RadioConnectionState::ready;
    case State::error: return RadioConnectionState::error;
  }
  return RadioConnectionState::error;
}

void NetworkSession::connectNetwork(const std::string_view host,
                                    const std::uint16_t port,
                                    const std::string_view credential) {
  connectToRadio(QString::fromUtf8(host.data(), static_cast<qsizetype>(host.size())),
                 port,
                 QString::fromUtf8(credential.data(),
                                   static_cast<qsizetype>(credential.size())));
}

void NetworkSession::disconnect() { disconnectFromRadio(); }

bool NetworkSession::setSecondaryReceiverEnabled(const bool enabled) {
  return setSubReceiverEnabled(enabled);
}

bool NetworkSession::sendGuardedControl(const std::string_view command) {
  return sendRouteCat(command);
}

bool NetworkSession::prepareTransmitEnvironment(
    const TransmitEnvironment environment) {
  return environment == TransmitEnvironment::noRfTest
      ? requestBenchTestMode() : requestOnAirMode();
}

bool NetworkSession::beginTransmitAudio(
    const TransmitEnvironment environment) {
  return environment == TransmitEnvironment::noRfTest
      ? beginBenchAudioStream() : beginOnAirAudioStream();
}

bool NetworkSession::sendTransmitAudio(
    const TransmitEnvironment environment,
    const std::span<const std::uint8_t> packet) {
  return environment == TransmitEnvironment::noRfTest
      ? sendBenchAudioPacket(packet) : sendOnAirAudioPacket(packet);
}

void NetworkSession::endTransmitAudio() { endBenchAudioStream(); }

// K4 Programmer's Reference: "KY text;" queues up to 60 characters for the
// CW keyer; "@" terminates any CW message; KSnnn sets 8-100 WPM; MD3 is CW.
bool NetworkSession::sendCwText(const std::string_view encoded) {
  if (state_ != State::ready || !cwTextAllowed(CwKeyerDialect::elecraftK4, encoded))
    return false;
  sendCat("KY " + std::string(encoded) + ";");
  return true;
}

bool NetworkSession::stopCw() {
  if (state_ != State::ready) return false;
  sendCat("KY @;");
  sendCat("RX;");
  return true;
}

bool NetworkSession::setCwSpeed(const int wpm) {
  if (state_ != State::ready) return false;
  const auto limits = cwKeyerLimits(CwKeyerDialect::elecraftK4);
  char command[12];
  std::snprintf(command, sizeof command, "KS%03d;", std::clamp(wpm, limits.minWpm, limits.maxWpm));
  sendCat(command);
  return true;
}

bool NetworkSession::selectCwMode() {
  if (state_ != State::ready) return false;
  sendCat("MD3;");
  sendCat("MD;");
  return true;
}

// K4 Programmer's Reference / Operating Manual: KY also sends text in FSK D
// through the K4's own encoder; "|" (EOT) ends the transmission instead of
// the usual 4 s of idle. MD6 is DATA; DT2 its FSK D sub-mode, DT0 DATA A;
// DR0/DR1 select 45/75 baud for AFSK/FSK.
bool NetworkSession::sendRttyText(const std::string_view text) {
  if (state_ != State::ready || !k4::rttyTextAllowed(text)) return false;
  sendCat("KY " + std::string(text) + ";");
  return true;
}

bool NetworkSession::stopRtty() {
  if (state_ != State::ready) return false;
  sendCat("RX;");
  return true;
}

bool NetworkSession::endRttyTransmit() {
  if (state_ != State::ready) return false;
  sendCat("RX;");
  return true;
}

bool NetworkSession::setRttyBaud(const double baud) {
  if (state_ != State::ready) return false;
  if (std::abs(baud - 45.45) < 0.1) sendCat("DR0;");
  else if (std::abs(baud - 75.0) < 0.1) sendCat("DR1;");
  else return false;
  return true;
}

bool NetworkSession::selectRttyMode(const bool fsk) {
  if (state_ != State::ready) return false;
  if (fsk) {
    sendCat("MD6;");
    sendCat("DT2;");
  } else {
    sendCat("DT0;");
  }
  sendCat("MD;");
  sendCat("DT;");
  return true;
}

void NetworkSession::pollTextModeSettings() {
  sendCat("CW;");
  sendCat("DT;");
  sendCat("ME0085;");
  if (!markDefinitionRequested_) {
    markDefinitionRequested_ = true;
    sendCat("MEDF0085;");
  }
}

void NetworkSession::publishRttyTones() {
  RadioTelemetryUpdate update;
  const bool dataMode = mainMode_ && (*mainMode_ == 6 || *mainMode_ == 9);
  const bool rtty = dataMode && dataSubMode_ && (*dataSubMode_ == 1 || *dataSubMode_ == 2);
  update.rttyRadioMode = rtty;
  if (dataSubMode_) update.mainDataSubMode = *dataSubMode_;
  if (markMenuValue_) {
    if (const auto mark = k4::markToneFromMenu(*markMenuValue_, markTones_)) {
      update.rttyMarkHz = *mark;
      update.rttyShiftHz = 170;
      // Operating Manual: space is 170 Hz higher in pitch (LSB is normal);
      // DATA REV is taken to swap them.
      update.rttySpaceAboveMark = !mainMode_ || *mainMode_ != 9;
    }
  }
  emit telemetryUpdated(update);
}

bool NetworkSession::sendRouteCat(const std::string_view command) {
  if (state_ != State::ready || !isRouteOnlyCatCommand(command)) return false;
  sendCat(command);
  return true;
}

bool NetworkSession::setSubReceiverEnabled(const bool enabled) {
  if (state_ != State::ready) return false;
  sendCat(enabled ? "SB1;" : "SB0;");
  if (enabled) sendCat("SM$;");
  return true;
}

bool NetworkSession::requestBenchTestMode() {
  if (state_ != State::ready) return false;
  // Capture the exact value and range once, before any pass sets zero power.
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (calibrationPowerCommand_.empty()) {
    if (observedPowerCommand_.empty() || powerObservedMilliseconds_ == 0 ||
        now - powerObservedMilliseconds_ > 2500) {
      sendCat("PCX;");
      return false;
    }
    calibrationPowerCommand_ = observedPowerCommand_;
  }
  // Fixed no-RF calibration setup: TEST mode and zero configured power.
  sendCat("TS1;");
  sendCat("PC000L;");
  sendCat("TS;");
  sendCat("PCX;");
  return true;
}

bool NetworkSession::requestOnAirMode() {
  if (state_ != State::ready || benchAudioActive_) return false;
  // Return to RX and restore the pre-calibration power while still in TEST.
  // This never keys the transmitter.
  if (!calibrationPowerCommand_.empty()) {
    sendCat("RX;");
    sendCat(calibrationPowerCommand_);
    calibrationPowerCommand_.clear();
    // Require readback before another calibration can capture a power setting
    // or an on-air stream can use the old TEST/0 W observation.
    observedPowerCommand_.clear();
    powerObservedMilliseconds_ = 0;
  }
  sendCat("TS0;");
  sendCat("TS;");
  sendCat("PCX;");
  sendCat("TQ;");
  return true;
}

bool NetworkSession::beginBenchAudioStream() {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (state_ != State::ready || benchAudioActive_ || !observedTestMode_ ||
      observedTransmitting_ || observedPowerWatts_ != 0.0 ||
      now - testModeObservedMilliseconds_ > 2500 ||
      now - txObservedMilliseconds_ > 2500 ||
      now - powerObservedMilliseconds_ > 2500)
    return false;
  benchAudioActive_ = true;
  benchAudioDeadlineMilliseconds_ = now + 14'000;
  // The network audio tunnel does not key the K4 by itself.  Key only after
  // the fresh TEST/0 W/TQ guards above have passed; endBenchAudioStream()
  // always returns the radio to RX.
  sendCat("TX;");
  return true;
}

bool NetworkSession::sendBenchAudioPacket(
    const std::span<const std::uint8_t> packet) {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (!benchAudioActive_ || state_ != State::ready ||
      now > benchAudioDeadlineMilliseconds_ || !observedTestMode_ ||
      observedPowerWatts_ != 0.0 ||
      now - testModeObservedMilliseconds_ > 2500 ||
      now - powerObservedMilliseconds_ > 2500) {
    endBenchAudioStream();
    return false;
  }
  FrameCodec validator;
  validator.append(packet);
  const auto frames = validator.takeFrames();
  if (frames.size() != 1 || frames.front().size() < 8) {
    endBenchAudioStream();
    return false;
  }
  const auto& payload = frames.front();
  if (payload[0] != 1 || payload[1] != 1 || payload[3] != 3 ||
      payload[4] != 0xd0 || payload[5] != 0x02 || payload[6] != 0) {
    endBenchAudioStream();
    return false;
  }
  const auto accepted = socket_.write(
      reinterpret_cast<const char*>(packet.data()),
      static_cast<qint64>(packet.size()));
  if (accepted == static_cast<qint64>(packet.size())) return true;
  endBenchAudioStream();
  return false;
}

bool NetworkSession::beginOnAirAudioStream() {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (state_ != State::ready || benchAudioActive_ || onAirAudioActive_ ||
      observedTestMode_ || observedTransmitting_ ||
      now - testModeObservedMilliseconds_ > 2500 ||
      now - txObservedMilliseconds_ > 2500 ||
      now - powerObservedMilliseconds_ > 2500)
    return false;
  onAirAudioActive_ = true;
  benchAudioDeadlineMilliseconds_ = now + 14'000;
  // As with TEST calibration, audio packets alone do not assert PTT.  The
  // caller has already armed the route and this method has rechecked current
  // TEST, TQ, and power telemetry before keying.
  sendCat("TX;");
  return true;
}

bool NetworkSession::sendOnAirAudioPacket(
    const std::span<const std::uint8_t> packet) {
  const auto now = QDateTime::currentMSecsSinceEpoch();
  if (!onAirAudioActive_ || state_ != State::ready || observedTestMode_ ||
      now > benchAudioDeadlineMilliseconds_ ||
      now - testModeObservedMilliseconds_ > 2500 ||
      now - powerObservedMilliseconds_ > 2500) {
    endBenchAudioStream();
    return false;
  }
  FrameCodec validator;
  validator.append(packet);
  const auto frames = validator.takeFrames();
  if (frames.size() != 1 || frames.front().size() < 8) {
    endBenchAudioStream();
    return false;
  }
  const auto& payload = frames.front();
  if (payload[0] != 1 || payload[1] != 1 || payload[3] != 3 ||
      payload[4] != 0xd0 || payload[5] != 0x02 || payload[6] != 0) {
    endBenchAudioStream();
    return false;
  }
  const auto accepted = socket_.write(
      reinterpret_cast<const char*>(packet.data()),
      static_cast<qint64>(packet.size()));
  if (accepted == static_cast<qint64>(packet.size())) return true;
  endBenchAudioStream();
  return false;
}

void NetworkSession::endBenchAudioStream() {
  if (!benchAudioActive_ && !onAirAudioActive_) return;
  benchAudioActive_ = false;
  onAirAudioActive_ = false;
  benchAudioDeadlineMilliseconds_ = 0;
  sendCat("RX;");
  sendCat("TQ;");
  sendCat("PCX;");
  sendCat("TS;");
}

void NetworkSession::connectToRadio(const QString& host, const quint16 port,
                                    const QString& password) {
  if (state_ != State::disconnected && state_ != State::error) return;
  if (host.trimmed().isEmpty() || port == 0) {
    setState(State::error);
    emit failed("Invalid K4 endpoint");
    return;
  }
  host_ = host.trimmed();
  port_ = port;
  password_ = password;
  userDisconnect_ = false;
  retryPending_ = false;
  connectionRetryCount_ = 0;
  frameCodec_.reset();
  catCodec_.reset();
  receiveAudioStream_.reset();
  benchAudioActive_ = false;
  onAirAudioActive_ = false;
  observedTestMode_ = false;
  observedTransmitting_ = false;
  observedPowerCommand_.clear();
  calibrationPowerCommand_.clear();
  observedPowerWatts_ = -1.0;
  observedPowerScale_ = 1.0;
  testModeObservedMilliseconds_ = 0;
  txObservedMilliseconds_ = 0;
  powerObservedMilliseconds_ = 0;
  setState(State::connecting);
  connectionTimer_.start(10'000);
  socket_.connectToHost(host_, port_);
}

void NetworkSession::disconnectFromRadio() {
  userDisconnect_ = true;
  connectionTimer_.stop();
  authenticationTimer_.stop();
  keepaliveTimer_.stop();
  safetyTelemetryTimer_.stop();
  retryTimer_.stop();
  retryPending_ = false;
  endBenchAudioStream();
  if (state_ == State::ready) {
    if (!calibrationPowerCommand_.empty()) static_cast<void>(requestOnAirMode());
    sendCat("RRN;");
  }
  socket_.disconnectFromHost();
  if (socket_.state() == QAbstractSocket::UnconnectedState)
    setState(State::disconnected);
}

void NetworkSession::setState(const State state) {
  if (state_ == state) return;
  state_ = state;
  emit stateChanged(state_);
}

void NetworkSession::socketConnected() {
  connectionTimer_.stop();
  setState(State::authenticating);
  const auto hash = authenticationHash(password_);
  password_.clear();
  socket_.write(hash);
  authenticationTimer_.start(6000);
}

void NetworkSession::socketReadyRead() {
  const auto incoming = socket_.readAll();
  frameCodec_.append(std::span(
      reinterpret_cast<const std::uint8_t*>(incoming.constData()),
      static_cast<std::size_t>(incoming.size())));
  for (const auto& payload : frameCodec_.takeFrames()) processPayload(payload);
}

void NetworkSession::processPayload(const Bytes& payload) {
  if (state_ == State::authenticating) {
    authenticationTimer_.stop();
    setState(State::initializing);
    sendInitialization();
    keepaliveTimer_.start();
    telemetryTicks_ = 0;
    mainMode_.reset(); dataSubMode_.reset(); markMenuValue_.reset();
    markTones_.clear(); markDefinitionRequested_ = false;
    safetyTelemetryTimer_.start();
    setState(State::ready);
    emit ready();
  }
  const auto type = SessionProtocol::payloadType(payload);
  if (!type) return;
  if (*type == PayloadType::cat && payload.size() > 3) {
    catCodec_.append(std::string_view(
        reinterpret_cast<const char*>(payload.data() + 3), payload.size() - 3));
    for (const auto& response : catCodec_.takeResponses()) {
      const auto text = QString::fromLatin1(response);
      observeBenchTelemetry(text);
      publishTelemetry(text);
      emit catResponse(text);
    }
  } else if (*type == PayloadType::pan) {
    if (const auto frame = SessionProtocol::decodePanadapter(payload))
      emit panadapterFrame(*frame);
  } else if (*type == PayloadType::audio && payload.size() >= 7) {
    const auto arrival = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    auto decoded = receiveAudioStream_.ingest(payload, arrival);
    if (!decoded) {
      emit failed(QStringLiteral("K4 receive audio: ") +
                  QString::fromStdString(decoded.error));
      return;
    }
    RadioPcmFrame frame{
        .main = decoded.pcm.frame.main,
        .sub = decoded.pcm.frame.sub,
        .firstSampleEpochNanoseconds = decoded.pcm.firstSampleEpochNanoseconds,
        .sampleRate = static_cast<std::uint32_t>(ReceiverPcmFrame::sampleRate),
        .droppedPackets = decoded.pcm.droppedPackets,
        .discontinuity = decoded.pcm.discontinuity};
    emit receiveAudioFrame(frame);
    emit audioPayload(QByteArray(
        reinterpret_cast<const char*>(payload.data()),
        static_cast<qsizetype>(payload.size())));
  }
}

void NetworkSession::observeBenchTelemetry(const QString& response) {
  const auto token = CatCodec::decodeToken(response.toStdString());
  if (!token) return;
  const auto now = QDateTime::currentMSecsSinceEpoch();
  const auto command = QString::fromStdString(token->command);
  auto value = QString::fromStdString(token->value);
  if (command == QStringLiteral("TS")) {
    observedTestMode_ = value.startsWith(QStringLiteral("1"));
    testModeObservedMilliseconds_ = now;
    if ((!observedTestMode_ && benchAudioActive_) ||
        (observedTestMode_ && onAirAudioActive_)) endBenchAudioStream();
  } else if (command == QStringLiteral("TQ") ||
             command == QStringLiteral("TQX")) {
    observedTransmitting_ = value.startsWith(QStringLiteral("1"));
    txObservedMilliseconds_ = now;
  } else if (command == QStringLiteral("PC") ||
             command == QStringLiteral("PCX")) {
    QChar range = QLatin1Char('H');
    if (!value.isEmpty() && value.back().isLetter()) {
      range = value.back();
      value.chop(1);
    }
    bool ok = false;
    const auto wire = value.toUInt(&ok);
    if (!ok) return;
    observedPowerCommand_ = "PC" + token->value + ";";
    observedPowerWatts_ = range == QLatin1Char('L') ? wire / 10.0
        : range == QLatin1Char('X') ? wire / 10000.0 : wire;
    observedPowerScale_ = range == QLatin1Char('L') ? 0.1
        : range == QLatin1Char('X') ? 0.0001 : 1.0;
    powerObservedMilliseconds_ = now;
    if (benchAudioActive_ && observedPowerWatts_ != 0.0)
      endBenchAudioStream();
  }
}

void NetworkSession::publishTelemetry(const QString& response) {
  const auto token = CatCodec::decodeToken(response.toStdString());
  if (!token) return;
  const auto command = QString::fromStdString(token->command);
  auto value = QString::fromStdString(token->value);
  RadioTelemetryUpdate update;
  if (command == QStringLiteral("FA") || command == QStringLiteral("FB")) {
    bool ok = false;
    const auto hz = value.toULongLong(&ok);
    if (!ok) return;
    if (command == QStringLiteral("FA")) update.mainFrequencyHz = hz;
    else update.subFrequencyHz = hz;
  } else if (command == QStringLiteral("MD") || command == QStringLiteral("MD$")) {
    bool ok = false;
    const auto mode = value.toInt(&ok);
    if (!ok) return;
    if (command == QStringLiteral("MD")) {
      update.mainMode = mode;
      if (mainMode_ != mode) { mainMode_ = mode; publishRttyTones(); }
    } else {
      update.subMode = mode;
    }
  } else if (command == QStringLiteral("CW")) {
    bool ok = false;
    const auto tens = value.toInt(&ok);
    if (!ok || tens < 25 || tens > 95) return;
    update.cwPitchHz = tens * 10;
  } else if (command == QStringLiteral("DT")) {
    bool ok = false;
    const auto sub = value.toInt(&ok);
    if (!ok || sub < 0 || sub > 3) return;
    dataSubMode_ = sub;
    publishRttyTones();
    return;
  } else if (command == QStringLiteral("ME0085")) {
    bool ok = false;
    const auto number = value.startsWith(QLatin1Char('.')) ? value.mid(1).toInt(&ok) : value.toInt(&ok);
    if (!ok) return;
    markMenuValue_ = number;
    publishRttyTones();
    return;
  } else if (command == QStringLiteral("MEDF0085")) {
    markTones_ = k4::tonesFromMenuDefinition(value.toStdString());
    publishRttyTones();
    return;
  } else if (command == QStringLiteral("FT")) {
    update.splitEnabled = value == QStringLiteral("1");
  } else if (command == QStringLiteral("TQ") || command == QStringLiteral("TQX")) {
    update.transmitting = value.startsWith(QStringLiteral("1"));
  } else if (command == QStringLiteral("PC") || command == QStringLiteral("PCX")) {
    QChar range = QLatin1Char('H');
    if (!value.isEmpty() && value.back().isLetter()) {
      range = value.back();
      value.chop(1);
    }
    bool ok = false;
    const auto wire = value.toUInt(&ok);
    if (!ok) return;
    update.configuredPowerWatts = range == QLatin1Char('L') ? wire / 10.0
        : range == QLatin1Char('X') ? wire / 10000.0 : wire;
  } else if (command == QStringLiteral("TS")) {
    update.testModeEnabled = value.startsWith(QStringLiteral("1"));
  } else if (command == QStringLiteral("SM") || command == QStringLiteral("SM$")) {
    bool ok = false;
    const auto level = value.toInt(&ok);
    if (!ok) return;
    if (command == QStringLiteral("SM")) update.mainSignalLevel = level;
    else update.subSignalLevel = level;
  } else if (command == QStringLiteral("TM") && value.size() >= 12) {
    bool alcOk = false;
    bool powerOk = false;
    bool swrOk = false;
    const auto alc = value.left(3).toInt(&alcOk);
    const auto power = value.mid(6, 3).toDouble(&powerOk);
    const auto swr = value.mid(9, 3).toInt(&swrOk) / 10.0;
    if (!alcOk || !powerOk || !swrOk) return;
    update.alcLevel = alc;
    update.forwardPowerWatts = power * observedPowerScale_;
    update.swr = swr;
  } else {
    return;
  }
  emit telemetryUpdated(update);
}

void NetworkSession::sendInitialization() {
  for (const auto command : SessionProtocol::startupCommands()) sendCat(command);
}

void NetworkSession::sendCat(const std::string_view command) {
  if (socket_.state() != QAbstractSocket::ConnectedState) return;
  const auto frame = SessionProtocol::encodeCat(command);
  if (!frame.empty()) socket_.write(reinterpret_cast<const char*>(frame.data()),
                                    static_cast<qint64>(frame.size()));
}

void NetworkSession::socketError(const QAbstractSocket::SocketError error) {
  const auto failedState = state_;
  connectionTimer_.stop();
  authenticationTimer_.stop();
  keepaliveTimer_.stop();
  safetyTelemetryTimer_.stop();
  if (userDisconnect_) return;
  // macOS can report EHOSTUNREACH on the first connection to a local IPv4
  // peer while ARP resolution is still completing. The ARP request has been
  // sent, so a bounded retry succeeds once the cache is populated.
  if (failedState == State::connecting &&
      error == QAbstractSocket::NetworkError && connectionRetryCount_ < 2) {
    ++connectionRetryCount_;
    retryPending_ = true;
    retryTimer_.start(500);
    return;
  }
  setState(State::error);
  if (failedState == State::authenticating &&
      socket_.error() == QAbstractSocket::RemoteHostClosedError) {
    emit failed("The K4 closed the connection during authentication. Verify "
                "the port 9205 server password and close any other or stale "
                "remote-radio session.");
  } else {
    emit failed(socket_.errorString());
  }
}

void NetworkSession::socketDisconnected() {
  connectionTimer_.stop();
  authenticationTimer_.stop();
  keepaliveTimer_.stop();
  safetyTelemetryTimer_.stop();
  if (retryPending_) return;
  if (userDisconnect_) setState(State::disconnected);
  else if (state_ != State::error) {
    setState(State::error);
    emit failed("K4 disconnected");
  }
}

}  // namespace shdigi::k4
