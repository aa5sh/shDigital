// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/usb/UsbAudioPcm.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
namespace shdigi::usb {
const std::array<double, 63>& decimationTaps48k() {
  static const auto taps = [] {
    std::array<double, 63> result{};
    double sum = 0;
    for (int i = 0; i < 63; ++i) {
      const int n = i - 31;
      result[i] = (n == 0 ? 10000.0 / 48000.0 :
        std::sin(2 * std::numbers::pi * 5000 * n / 48000) / (std::numbers::pi * n)) *
        (0.54 - 0.46 * std::cos(2 * std::numbers::pi * i / 62));
      sum += result[i];
    }
    for (auto& v : result) v /= sum;
    return result;
  }();
  return taps;
}
QByteArray encodeUsbOutputPcm(std::span<const float> samples,
    const QAudioFormat& format, int channel, float& previousSample) {
  if ((format.sampleRate()!=12000 && format.sampleRate()!=48000) ||
      (format.channelCount()!=1 && format.channelCount()!=2) || channel<kAllChannels ||
      channel>=format.channelCount() || (format.sampleFormat()!=QAudioFormat::Float &&
      format.sampleFormat()!=QAudioFormat::Int16) || samples.empty() || samples.size()>12000)
    return {};
  for (float sample:samples) if (!std::isfinite(sample)) return {};
  const int factor=format.sampleRate()/12000;
  QByteArray bytes(samples.size()*factor*format.bytesPerFrame(),0);
  qsizetype index=0;
  for (float sample:samples) {
    for (int j=0;j<factor;++j) {
      const float value=previousSample+(sample-previousSample)*(j+1)/factor;
      const qint16 integer=static_cast<qint16>(std::clamp(value,-1.0f,1.0f)*32767);
      for (int ch=channel==kAllChannels ? 0 : channel;
           ch<(channel==kAllChannels ? format.channelCount() : channel+1);++ch) {
        const auto offset=(index*format.channelCount()+ch)*format.bytesPerSample();
        if (format.sampleFormat()==QAudioFormat::Float) std::memcpy(bytes.data()+offset,&value,4);
        else std::memcpy(bytes.data()+offset,&integer,2);
      }
      ++index;
    }
    previousSample=sample;
  }
  return bytes;
}
}
