// SPDX-License-Identifier: GPL-3.0-or-later
#include "AlertSound.hpp"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QMediaDevices>

#include <algorithm>
#include <cmath>
#include <numbers>

AlertSound::AlertSound(QObject* parent) : QObject(parent) {}
AlertSound::~AlertSound() = default;

bool AlertSound::play(const QString& radioOutputId) {
  const auto device = QMediaDevices::defaultAudioOutput();
  if (device.isNull()) return false;
  if (!radioOutputId.isEmpty() && QString::fromLatin1(device.id().toBase64()) == radioOutputId) return false;
  if (sink_ && sink_->state() == QAudio::ActiveState) return false;
  auto format = device.preferredFormat();
  if (format.sampleFormat() != QAudioFormat::Int16 && format.sampleFormat() != QAudioFormat::Float) {
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format)) return false;
  }
  const int rate = format.sampleRate() > 0 ? format.sampleRate() : 48000;
  const int channels = std::max(1, format.channelCount());
  pcm_.clear();
  // Two 110 ms tones (880 Hz, 1320 Hz) with soft edges.
  for (const double tone : {880.0, 1320.0}) {
    const int samples = rate * 110 / 1000;
    for (int i = 0; i < samples; ++i) {
      const double edge = std::min({1.0, i / (rate * 0.005), (samples - 1 - i) / (rate * 0.005)});
      const double value = 0.25 * edge * std::sin(2 * std::numbers::pi * tone * i / rate);
      for (int c = 0; c < channels; ++c) {
        if (format.sampleFormat() == QAudioFormat::Float) {
          const float sample = static_cast<float>(value);
          pcm_.append(reinterpret_cast<const char*>(&sample), sizeof sample);
        } else {
          const auto sample = static_cast<qint16>(value * 32767);
          pcm_.append(reinterpret_cast<const char*>(&sample), sizeof sample);
        }
      }
    }
    pcm_.append(QByteArray(rate * 40 / 1000 * channels * format.bytesPerSample(), '\0'));
  }
  if (sink_) sink_->stop();
  buffer_.close();
  buffer_.setData(pcm_);
  buffer_.open(QIODevice::ReadOnly);
  sink_ = std::make_unique<QAudioSink>(device, format);
  sink_->start(&buffer_);
  return true;
}
