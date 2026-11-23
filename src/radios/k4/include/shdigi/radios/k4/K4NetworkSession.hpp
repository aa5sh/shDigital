// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/k4/K4CatCodec.hpp"
#include "shdigi/radios/k4/K4FrameCodec.hpp"
#include "shdigi/radios/k4/K4AudioStream.hpp"
#include "shdigi/core/RadioSession.hpp"
#include "shdigi/radios/RadioEventSource.hpp"

#include <QObject>
#include <QTcpSocket>
#include <QTimer>

#include <optional>
#include <span>
#include <vector>

namespace shdigi::k4 {

class NetworkSession final : public RadioEventSource, public IRadioControl,
                             public IRadioAudioSink, public IRadioCwKeyer,
                             public IRadioRttyKeyer {
  Q_OBJECT

 public:
  enum class State { disconnected, connecting, authenticating, initializing,
                     ready, error };
  Q_ENUM(State)

  explicit NetworkSession(QObject* parent = nullptr);
  void connectToRadio(const QString& host, quint16 port, const QString& password);
  void disconnectFromRadio();

  [[nodiscard]] RadioConnectionState connectionState() const noexcept override;
  void connectNetwork(std::string_view host, std::uint16_t port,
                      std::string_view credential) override;
  void disconnect() override;
  [[nodiscard]] bool setSecondaryReceiverEnabled(bool enabled) override;
  [[nodiscard]] bool sendGuardedControl(std::string_view command) override;
  [[nodiscard]] bool prepareTransmitEnvironment(
      TransmitEnvironment environment) override;
  [[nodiscard]] bool beginTransmitAudio(TransmitEnvironment environment) override;
  [[nodiscard]] bool sendTransmitAudio(
      TransmitEnvironment environment,
      std::span<const std::uint8_t> packet) override;
  void endTransmitAudio() override;
  [[nodiscard]] CwKeyerDialect cwDialect() const noexcept override {
    return CwKeyerDialect::elecraftK4;
  }
  [[nodiscard]] bool cwKeyerReady() const override { return state_ == State::ready; }
  [[nodiscard]] bool sendCwText(std::string_view encoded) override;
  bool stopCw() override;
  [[nodiscard]] bool setCwSpeed(int wpm) override;
  [[nodiscard]] bool selectCwMode() override;
  [[nodiscard]] bool rttyKeyerReady() const override { return state_ == State::ready; }
  [[nodiscard]] bool sendRttyText(std::string_view text) override;
  bool stopRtty() override;
  bool endRttyTransmit() override;
  [[nodiscard]] bool setRttyBaud(double baud) override;
  [[nodiscard]] bool selectRttyMode(bool fsk) override;

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] static QByteArray authenticationHash(const QString& password);
  [[nodiscard]] bool sendRouteCat(std::string_view command);
  [[nodiscard]] bool setSubReceiverEnabled(bool enabled);
  [[nodiscard]] bool requestBenchTestMode();
  [[nodiscard]] bool requestOnAirMode();
  [[nodiscard]] bool beginBenchAudioStream();
  [[nodiscard]] bool sendBenchAudioPacket(std::span<const std::uint8_t> packet);
  [[nodiscard]] bool beginOnAirAudioStream();
  [[nodiscard]] bool sendOnAirAudioPacket(std::span<const std::uint8_t> packet);
  void endBenchAudioStream();

 signals:
  void stateChanged(shdigi::k4::NetworkSession::State state);
  void ready();
  void catResponse(const QString& response);
  void audioPayload(const QByteArray& payload);
  void failed(const QString& detail);

 private:
  void setState(State state);
  void socketConnected();
  void socketReadyRead();
  void socketError(QAbstractSocket::SocketError error);
  void socketDisconnected();
  void processPayload(const Bytes& payload);
  void observeBenchTelemetry(const QString& response);
  void publishTelemetry(const QString& response);
  void sendInitialization();
  void sendCat(std::string_view command);
  void pollTextModeSettings();
  void publishRttyTones();

  QTcpSocket socket_;
  QTimer connectionTimer_;
  QTimer authenticationTimer_;
  QTimer keepaliveTimer_;
  QTimer safetyTelemetryTimer_;
  QTimer retryTimer_;
  FrameCodec frameCodec_;
  CatCodec catCodec_;
  AudioStream receiveAudioStream_;
  QString host_;
  quint16 port_{0};
  QString password_;
  State state_{State::disconnected};
  bool userDisconnect_{false};
  bool retryPending_{false};
  int connectionRetryCount_{0};
  bool benchAudioActive_{false};
  bool onAirAudioActive_{false};
  bool observedTestMode_{false};
  bool observedTransmitting_{false};
  std::string observedPowerCommand_;
  std::string calibrationPowerCommand_;
  double observedPowerWatts_{-1.0};
  double observedPowerScale_{1.0};
  qint64 testModeObservedMilliseconds_{};
  qint64 txObservedMilliseconds_{};
  qint64 powerObservedMilliseconds_{};
  qint64 benchAudioDeadlineMilliseconds_{};
  int telemetryTicks_{0};
  std::optional<int> mainMode_, dataSubMode_, markMenuValue_;
  std::vector<int> markTones_;
  bool markDefinitionRequested_{false};
};

}  // namespace shdigi::k4

Q_DECLARE_METATYPE(shdigi::k4::NetworkSession::State)
