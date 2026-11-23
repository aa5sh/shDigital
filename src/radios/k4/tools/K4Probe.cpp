// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4NetworkSession.hpp"
#if SHDIGI_HAS_K4_AUDIO
#include "shdigi/radios/k4/K4AudioDecoder.hpp"
#endif

#include <QCoreApplication>
#include <QTextStream>
#include <QTimer>

#include <cmath>
#include <cstdint>
#include <span>

namespace {
QString stateName(const shdigi::k4::NetworkSession::State state) {
  using State = shdigi::k4::NetworkSession::State;
  switch (state) {
    case State::disconnected: return "disconnected";
    case State::connecting: return "connecting";
    case State::authenticating: return "authenticating";
    case State::initializing: return "initializing";
    case State::ready: return "ready";
    case State::error: return "error";
  }
  return "unknown";
}
}  // namespace

int main(int argc, char* argv[]) {
  QCoreApplication app(argc, argv);
  QTextStream output(stdout);
  QTextStream error(stderr);
  const QString host = qEnvironmentVariable("SHDIGI_K4_HOST").trimmed();
  QString password = qEnvironmentVariable("SHDIGI_K4_PASSWORD");
  bool validPort = false;
  const int configuredPort =
      qEnvironmentVariableIntValue("SHDIGI_K4_PORT", &validPort);
  const quint16 port = validPort && configuredPort > 0 && configuredPort <= 65535
      ? static_cast<quint16>(configuredPort) : 9205;
  bool validDuration = false;
  const int configuredDuration =
      qEnvironmentVariableIntValue("SHDIGI_K4_SECONDS", &validDuration);
  const int durationSeconds = validDuration
      ? qBound(3, configuredDuration, 60) : 10;

  if (host.isEmpty() || password.isEmpty()) {
    error << "Set SHDIGI_K4_HOST and SHDIGI_K4_PASSWORD. Optional: "
             "SHDIGI_K4_PORT (default 9205), SHDIGI_K4_SECONDS (3-60).\n";
    return 2;
  }
  qputenv("SHDIGI_K4_PASSWORD", QByteArray());

  shdigi::k4::NetworkSession session;
  int audioPackets = 0;
  int catResponses = 0;
#if SHDIGI_HAS_K4_AUDIO
  shdigi::k4::AudioDecoder audioDecoder;
  std::uint64_t decodedFrames = 0;
  double mainSquareSum = 0.0;
  double subSquareSum = 0.0;
  int audioDecodeErrors = 0;
#endif
  int exitCode = 1;
  QObject::connect(&session, &shdigi::k4::NetworkSession::stateChanged,
                   &app, [&](const auto state) {
    output << "STATE " << stateName(state) << '\n';
    output.flush();
  });
  QObject::connect(&session, &shdigi::k4::NetworkSession::catResponse,
                   &app, [&](const QString& response) {
    ++catResponses;
    output << "CAT " << response.trimmed() << '\n';
    output.flush();
  });
  QObject::connect(&session, &shdigi::k4::NetworkSession::audioPayload,
                   &app, [&](const QByteArray& payload) {
    ++audioPackets;
#if SHDIGI_HAS_K4_AUDIO
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(payload.constData());
    const auto decoded = audioDecoder.decode(std::span(bytes,
        static_cast<std::size_t>(payload.size())));
    if (!decoded) {
      ++audioDecodeErrors;
      if (audioDecodeErrors == 1) {
        error << "AUDIO_ERROR " << QString::fromStdString(decoded.error) << '\n';
        error.flush();
      }
      return;
    }
    decodedFrames += decoded.frame.main.size();
    for (const float sample : decoded.frame.main)
      mainSquareSum += static_cast<double>(sample) * sample;
    for (const float sample : decoded.frame.sub)
      subSquareSum += static_cast<double>(sample) * sample;
#endif
  });
  QObject::connect(&session, &shdigi::k4::NetworkSession::failed,
                   &app, [&](const QString& detail) {
    error << "ERROR " << detail << '\n';
    error.flush();
    exitCode = 1;
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
  });
  QObject::connect(&session, &shdigi::k4::NetworkSession::ready,
                   &app, [&] {
    output << "READY receive-only probe for " << durationSeconds << " seconds\n";
    output.flush();
    QTimer::singleShot(durationSeconds * 1000, &app, [&] {
      output << "SUMMARY cat_responses=" << catResponses
             << " audio_packets=" << audioPackets;
#if SHDIGI_HAS_K4_AUDIO
      const double divisor = decodedFrames > 0
          ? static_cast<double>(decodedFrames) : 1.0;
      output << " decoded_frames=" << decodedFrames
             << " audio_errors=" << audioDecodeErrors
             << " main_rms=" << std::sqrt(mainSquareSum / divisor)
             << " sub_rms=" << std::sqrt(subSquareSum / divisor);
#endif
      output << '\n';
      output.flush();
      exitCode = catResponses > 0
#if SHDIGI_HAS_K4_AUDIO
          && decodedFrames > 0 && audioDecodeErrors == 0
#endif
          ? 0 : 1;
      session.disconnectFromRadio();
      QTimer::singleShot(100, &app, &QCoreApplication::quit);
    });
  });

  QTimer::singleShot(20'000, &app, [&] {
    error << "ERROR probe deadline expired\n";
    error.flush();
    session.disconnectFromRadio();
    app.quit();
  });
  session.connectToRadio(host, port, password);
  password.fill(QChar('\0'));
  password.clear();
  app.exec();
  return exitCode;
}
