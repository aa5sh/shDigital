// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/yaesu/FTX1UsbAudio.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace shdigi::yaesu {
QByteArray encodeUsbOutputPcm(std::span<const float> samples,
    const QAudioFormat& format, int channel, float& previousSample) {
  if ((format.sampleRate()!=12000 && format.sampleRate()!=48000) ||
      (format.channelCount()!=1 && format.channelCount()!=2) || channel<0 ||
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
      const auto offset=(index*format.channelCount()+channel)*format.bytesPerSample();
      if (format.sampleFormat()==QAudioFormat::Float) std::memcpy(bytes.data()+offset,&value,4);
      else { const qint16 integer=static_cast<qint16>(std::clamp(value,-1.0f,1.0f)*32767); std::memcpy(bytes.data()+offset,&integer,2); }
      ++index;
    }
    previousSample=sample;
  }
  return bytes;
}
}
