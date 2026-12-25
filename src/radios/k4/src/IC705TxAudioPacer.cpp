// SPDX-License-Identifier: GPL-3.0-or-later
#include "IC705TxAudioPacer.hpp"

#include <QHostAddress>
#include <QtEndian>

#include <cerrno>
#include <utility>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#ifdef Q_OS_DARWIN
#include <pthread/qos.h>
#endif

namespace shdigi::icom {

// QUdpSocket belongs to the session's thread, so the audio thread sends on the
// same bound socket through the operating system, which allows it.
qint64 sendIC705AudioDatagram(qintptr descriptor, std::span<const std::uint8_t> bytes,
                              const QHostAddress& address, std::uint16_t port, int& nativeError) {
  sockaddr_in target{};
  target.sin_family = AF_INET;
  target.sin_port = qToBigEndian(port);
  target.sin_addr.s_addr = qToBigEndian(address.toIPv4Address());
#ifdef Q_OS_WIN
  const auto sent = ::sendto(static_cast<SOCKET>(descriptor),
      reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
      reinterpret_cast<const sockaddr*>(&target), sizeof target);
  nativeError = sent < 0 ? WSAGetLastError() : 0;
#else
  ssize_t sent;
  do {
    sent = ::sendto(static_cast<int>(descriptor), bytes.data(), bytes.size(), 0,
        reinterpret_cast<const sockaddr*>(&target), sizeof target);
  } while (sent < 0 && errno == EINTR);
  nativeError = sent < 0 ? errno : 0;
#endif
  return sent;
}

IC705TxAudioPacer::IC705TxAudioPacer() {
  thread_.setObjectName(QStringLiteral("IC-705 TX audio"));
  timer_ = new QTimer;
  timer_->setInterval(5);
  timer_->setTimerType(Qt::PreciseTimer);
  timer_->moveToThread(&thread_);
  QObject::connect(timer_, &QTimer::timeout, timer_, [this] { tick(); });
  QObject::connect(&thread_, &QThread::finished, timer_, &QObject::deleteLater);
#ifdef Q_OS_DARWIN
  // Thread priority alone does not exempt a thread from macOS timer coalescing.
  QObject::connect(&thread_, &QThread::started, timer_,
                   [] { pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); });
#endif
}

IC705TxAudioPacer::~IC705TxAudioPacer() {
  cancel();
  if (thread_.isRunning()) {
    thread_.quit();
    thread_.wait();
  } else {
    delete timer_;
  }
}

void IC705TxAudioPacer::prepare() {
  if (!thread_.isRunning()) thread_.start(QThread::TimeCriticalPriority);
}

bool IC705TxAudioPacer::start(const std::span<const float> samples, const double gain,
    const std::int64_t startNanoseconds, const std::uint32_t senderId,
    const std::uint32_t receiverId, const std::uint16_t transportSequence,
    const QElapsedTimer& clock, Sender sender) {
  prepare();
  {
    const std::lock_guard lock(mutex_);
    if (!stream_.start(samples, 12'000, gain, startNanoseconds, senderId, receiverId))
      return false;
    status_ = {.state = TxAudioState::active, .nextSequence = transportSequence};
    packetsLeft_ = (samples.size() + NetworkPacketCodec::transmitSamplesPerPacket - 1) /
        NetworkPacketCodec::transmitSamplesPerPacket;
    clock_ = clock;
    lastSent_ = clock_.nsecsElapsed();
    senderId_ = senderId;
    receiverId_ = receiverId;
    sender_ = std::move(sender);
  }
  QMetaObject::invokeMethod(timer_, [this] { timer_->start(); tick(); }, Qt::QueuedConnection);
  return true;
}

void IC705TxAudioPacer::approve(const std::size_t packets) {
  const std::lock_guard lock(mutex_);
  status_.approvedAhead += packets;
}

bool IC705TxAudioPacer::setGain(const double gain) {
  const std::lock_guard lock(mutex_);
  return stream_.setGain(gain);
}

void IC705TxAudioPacer::cancel() {
  const std::lock_guard lock(mutex_);
  stream_.cancel();
  if (status_.state == TxAudioState::active) status_.state = TxAudioState::cancelled;
  status_.approvedAhead = 0;
  sender_ = {};
}

IC705TxAudioPacer::Status IC705TxAudioPacer::status() const {
  const std::lock_guard lock(mutex_);
  return status_;
}

void IC705TxAudioPacer::tick() {
  const std::lock_guard lock(mutex_);
  if (status_.state != TxAudioState::active) { timer_->stop(); return; }
  const auto now = clock_.nsecsElapsed();
  const auto deadline = stream_.nextDeadline().value_or(now);
  if (now < deadline) {
    // Keep the channel alive while keyed and waiting for the transmit slot.
    if (now - lastSent_ >= 100'000'000)
      send(NetworkPacketCodec::controlPacket(0, status_.nextSequence, senderId_, receiverId_));
    return;
  }
  if (packetsLeft_ && !status_.approvedAhead) {
    if (now - deadline < TxAudioStream::frameNanoseconds) return;
    status_.state = TxAudioState::fault;
    status_.error = "the computer was too busy to keep checking the radio";
    stream_.cancel();
    return;
  }
  const auto packet = stream_.poll(now, status_.nextSequence);
  if (!packet) {
    status_.state = stream_.state();
    status_.error = stream_.error();
    return;
  }
  --status_.approvedAhead;
  --packetsLeft_;
  send(*packet);
}

void IC705TxAudioPacer::send(const Bytes& packet) {
  const auto result = sender_(packet);
  if (result.sent != static_cast<qint64>(packet.size())) {
    status_.state = TxAudioState::fault;
    status_.sendFailed = true;
    status_.sendResult = result;
    status_.sendSize = packet.size();
    stream_.cancel();
    return;
  }
  ++status_.nextSequence;
  lastSent_ = clock_.nsecsElapsed();
}

}  // namespace shdigi::icom
