// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/icom/IcomTxAudioStream.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QThread>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <string>

class QHostAddress;

namespace shdigi::icom {

[[nodiscard]] qint64 sendIC705AudioDatagram(qintptr descriptor, std::span<const std::uint8_t> bytes,
    const QHostAddress& address, std::uint16_t port, int& nativeError);

// Sends IC-705 transmit audio every 20 ms from its own high-priority thread, so
// drawing or file writes on the session's thread cannot make a packet late.
//
// It makes no safety decisions. The session checks its guards and approves
// packets a short way ahead; without fresh approval the audio stops by itself.
// All public functions are for the session's thread. After cancel() returns,
// nothing more is sent.
class IC705TxAudioPacer {
 public:
  struct SendResult { qint64 sent{}; int nativeError{}; };
  using Sender = std::function<SendResult(std::span<const std::uint8_t>)>;
  struct Status {
    TxAudioState state{TxAudioState::idle};
    std::string error;
    std::size_t approvedAhead{};      // Approved packets not yet sent.
    std::uint16_t nextSequence{};     // Transport sequence after the last packet.
    bool sendFailed{};
    SendResult sendResult;
    std::size_t sendSize{};
  };

  IC705TxAudioPacer();
  ~IC705TxAudioPacer();
  IC705TxAudioPacer(const IC705TxAudioPacer&) = delete;
  IC705TxAudioPacer& operator=(const IC705TxAudioPacer&) = delete;

  // Starts the thread ahead of time so the first packet does not wait for it.
  void prepare();
  // Until cancel(), the pacer alone numbers and sends the channel's data packets.
  [[nodiscard]] bool start(std::span<const float> samples, double gain,
      std::int64_t startNanoseconds, std::uint32_t senderId, std::uint32_t receiverId,
      std::uint16_t transportSequence, const QElapsedTimer& clock, Sender sender);
  void approve(std::size_t packets);
  [[nodiscard]] bool setGain(double gain);
  void cancel();
  [[nodiscard]] Status status() const;

 private:
  void tick();
  void send(const Bytes& packet);

  mutable std::mutex mutex_;  // Guards everything below except the thread objects.
  TxAudioStream stream_;
  Status status_;
  Sender sender_;
  QElapsedTimer clock_;
  std::size_t packetsLeft_{};
  std::int64_t lastSent_{};
  std::uint32_t senderId_{}, receiverId_{};

  QThread thread_;
  QTimer* timer_{};  // Lives in thread_.
};

}  // namespace shdigi::icom
