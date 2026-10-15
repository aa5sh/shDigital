// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/radios/k4/K4CatCodec.hpp"
#include "shdigi/radios/k4/K4FrameCodec.hpp"

#include <QObject>
#include <QTcpSocket>
#include <QTimer>

#include <span>

namespace shdigi::k4 {

class NetworkSession final : public QObject {
  Q_OBJECT

 public:
  enum class State { disconnected, connecting, authenticating, initializing,
                     ready, error };
  Q_ENUM(State)

  explicit NetworkSession(QObject* parent = nullptr);
  void connectToRadio(const QString& host, quint16 port, const QString& password);
  void disconnectFromRadio();

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] static QByteArray authenticationHash(const QString& password);
  [[nodiscard]] bool sendRouteCat(std::string_view command);
  [[nodiscard]] bool requestBenchTestMode();
  [[nodiscard]] bool requestOnAirMode();
  [[nodiscard]] bool beginBenchAudioStream();
  [[nodiscard]] bool sendBenchAudioPacket(std::span<const std::uint8_t> packet);
  [[nodiscard]] bool beginOnAirAudioStream(double maximumPowerWatts);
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
  void sendInitialization();
  void sendCat(std::string_view command);

  QTcpSocket socket_;
  QTimer connectionTimer_;
  QTimer authenticationTimer_;
  QTimer keepaliveTimer_;
  QTimer safetyTelemetryTimer_;
  QTimer retryTimer_;
  FrameCodec frameCodec_;
  CatCodec catCodec_;
  QString host_;
  quint16 port_{0};
  QString password_;
  State state_{State::disconnected};
  bool userDisconnect_{false};
  bool retryPending_{false};
  int connectionRetryCount_{0};
  bool benchAudioActive_{false};
  bool onAirAudioActive_{false};
  double onAirAuthorizedPowerWatts_{};
  bool observedTestMode_{false};
  bool observedTransmitting_{false};
  double observedPowerWatts_{-1.0};
  qint64 testModeObservedMilliseconds_{};
  qint64 txObservedMilliseconds_{};
  qint64 powerObservedMilliseconds_{};
  qint64 benchAudioDeadlineMilliseconds_{};
};

}  // namespace shdigi::k4

Q_DECLARE_METATYPE(shdigi::k4::NetworkSession::State)
