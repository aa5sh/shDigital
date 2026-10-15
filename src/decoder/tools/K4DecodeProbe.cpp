// SPDX-License-Identifier: Apache-2.0
#include "shdigi/decoder/K4DualDecodePipeline.hpp"
#include "shdigi/radios/k4/K4NetworkSession.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QTextStream>
#include <QTimer>

#include <cstdint>
#include <future>
#include <span>
#include <vector>

namespace {
shdigi::DigitalMode modeFromEnvironment(const char* name) {
  return qEnvironmentVariable(name).trimmed().compare(
             QStringLiteral("FT4"), Qt::CaseInsensitive) == 0
      ? shdigi::DigitalMode::ft4 : shdigi::DigitalMode::ft8;
}

QString modeName(const shdigi::DigitalMode mode) {
  return mode == shdigi::DigitalMode::ft4 ? QStringLiteral("FT4")
                                           : QStringLiteral("FT8");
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
      ? qBound(20, configuredDuration, 60) : 35;
  const auto mainMode = modeFromEnvironment("SHDIGI_K4_MAIN_MODE");
  const auto subMode = modeFromEnvironment("SHDIGI_K4_SUB_MODE");

  if (host.isEmpty() || password.isEmpty()) {
    error << "Set SHDIGI_K4_HOST and SHDIGI_K4_PASSWORD. Optional: "
             "SHDIGI_K4_PORT, SHDIGI_K4_SECONDS (20-60), "
             "SHDIGI_K4_MAIN_MODE and SHDIGI_K4_SUB_MODE (FT8 or FT4).\n";
    return 2;
  }
  qputenv("SHDIGI_K4_PASSWORD", QByteArray());

  shdigi::AsyncDecoder decoder(2, 4);
  shdigi::K4DualDecodePipeline pipeline(
      decoder, "k4.main", "k4.sub", mainMode, subMode);
  shdigi::k4::NetworkSession session;
  std::vector<std::future<shdigi::DecodeBatch>> pending;
  int audioPackets = 0;
  int audioErrors = 0;
  int discontinuities = 0;
  int droppedPackets = 0;
  int exitCode = 1;

  QObject::connect(&session, &shdigi::k4::NetworkSession::failed,
                   &app, [&](const QString& detail) {
    error << "ERROR " << detail << '\n';
    error.flush();
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
  });
  QObject::connect(&session, &shdigi::k4::NetworkSession::audioPayload,
                   &app, [&](const QByteArray& payload) {
    ++audioPackets;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(payload.constData());
    auto result = pipeline.ingest(
        std::span(bytes, static_cast<std::size_t>(payload.size())),
        QDateTime::currentMSecsSinceEpoch() * 1'000'000LL);
    if (!result) {
      ++audioErrors;
      if (audioErrors == 1)
        error << "AUDIO_ERROR " << QString::fromStdString(result.audioError) << '\n';
      return;
    }
    if (result.audioDiscontinuity) {
      ++discontinuities;
      droppedPackets += result.droppedAudioPackets;
    }
    if (result.main.decode) pending.push_back(std::move(*result.main.decode));
    if (result.sub.decode) pending.push_back(std::move(*result.sub.decode));
  });
  QObject::connect(&session, &shdigi::k4::NetworkSession::ready,
                   &app, [&] {
    output << "READY receive-only dual decode: Main=" << modeName(mainMode)
           << " Sub=" << modeName(subMode)
           << " duration=" << durationSeconds << "s\n";
    output.flush();
    QTimer::singleShot(durationSeconds * 1000, &app, [&] {
      session.disconnectFromRadio();
      int batches = 0;
      int messages = 0;
      for (auto& future : pending) {
        const auto batch = future.get();
        ++batches;
        for (const auto& message : batch.messages) {
          ++messages;
          output << "DECODE receiver=" << QString::fromStdString(batch.receiver)
                 << " mode=" << modeName(batch.mode)
                 << " snr=" << message.estimatedSnrDb
                 << " dt=" << message.deltaTimeSeconds
                 << " hz=" << message.frequencyHz
                 << " text=" << QString::fromStdString(message.text) << '\n';
        }
      }
      output << "SUMMARY audio_packets=" << audioPackets
             << " audio_errors=" << audioErrors
             << " discontinuities=" << discontinuities
             << " dropped_packets=" << droppedPackets
             << " decode_batches=" << batches
             << " messages=" << messages << '\n';
      output.flush();
      exitCode = audioErrors == 0 && audioPackets > 0 && batches > 0 ? 0 : 1;
      QTimer::singleShot(100, &app, &QCoreApplication::quit);
    });
  });
  QTimer::singleShot(80'000, &app, [&] {
    error << "ERROR probe deadline expired\n";
    session.disconnectFromRadio();
    app.quit();
  });

  session.connectToRadio(host, port, password);
  password.fill(QChar('\0'));
  password.clear();
  app.exec();
  decoder.shutdown();
  return exitCode;
}
