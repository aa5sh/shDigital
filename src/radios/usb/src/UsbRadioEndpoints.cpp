// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/usb/UsbRadioEndpoints.hpp"
#include "shdigi/radios/usb/UsbAudioPcm.hpp"
#include "shdigi/radios/usb/UsbSerialPort.hpp"
#ifdef Q_OS_IOS
#include "IosAudioRoute.hpp"
#endif
#include <QDebug>
#include <QAudioSource>
#include <QAudioSink>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QIODevice>
#include <chrono>
#include <algorithm>
#include <cstring>
#include <utility>

namespace shdigi::usb {
namespace {
qint64 monotonicNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();
}
class UsbEndpoints final : public UsbRadioEndpoints {
 public:
  explicit UsbEndpoints(UsbRadioConfig config) : config_(std::move(config)) {
    cat_->onBytes = [this](const QByteArray& bytes) { emit catBytes(bytes); };
    cat_->onError = [this](const QString& error) { if (opened_) emit endpointError(error); };
    connect(&devices_, &QMediaDevices::audioInputsChanged, this, [this] {
      if (!opened_) return;
      for (const auto& device : QMediaDevices::audioInputs()) if (device.id() == deviceId_) return;
      emit endpointError(config_.name + " USB input device was removed");
    });
    connect(&devices_, &QMediaDevices::audioOutputsChanged, this, [this] {
      if (output_ && !outputAvailable()) emit endpointError(config_.name + " USB output device was removed");
    });
  }
  ~UsbEndpoints() override { close(); }
  bool open(const RadioConnectionOptions& options, QString& error) override {
    close();
    options_=options;
    QAudioDevice selected;
    for (const auto& device : QMediaDevices::audioInputs())
      if (device.id().toBase64().toStdString() == options.audioInputId) { selected = device; break; }
    if (selected.isNull()) { error = "Saved USB input device is unavailable; select its device ID in Radio profiles"; return false; }
    // Stereo first (the FTX-1 carries Main and Sub); a mono codec is upmixed.
    for (int channels : {2, 1}) {
      for (int rate : {48000, 12000}) {
        QAudioFormat format;
        format.setChannelCount(channels);
        format.setSampleRate(rate);
        for (auto sample : {QAudioFormat::Float, QAudioFormat::Int16}) {
          format.setSampleFormat(sample);
          if (selected.isFormatSupported(format)) { format_ = format; break; }
        }
        if (format_.isValid()) break;
      }
      if (format_.isValid()) break;
    }
    if (!format_.isValid()) { error = "USB input must support float or signed 16-bit PCM at 48 or 12 kHz"; return false; }
    if (!cat_->open(options, error)) { close(); return false; }
    deviceId_ = selected.id();
#ifdef Q_OS_IOS
    // Set before capture starts so iPadOS configures the codec once.
    ios::requestIoBufferDuration(0.010);
    ios::requestSampleRate(48000); // the codec defaults to 44.1 kHz on iPadOS; avoid resampling
#endif
    audio_ = std::make_unique<QAudioSource>(selected, format_);
    audio_->setBufferSize(format_.bytesForDuration(100000));
    connect(audio_.get(), &QAudioSource::stateChanged, this, [this](QAudio::State s) {
      if (opened_ && s == QAudio::StoppedState && audio_->error() != QAudio::NoError)
        emit endpointError(QString("%1 USB capture failed (%2)").arg(config_.name).arg(static_cast<int>(audio_->error())));
    });
    auto* io = audio_->start();
    captureIo_ = io;
    if (!io || audio_->error() != QAudio::NoError) { error = "Cannot start USB capture: device busy or capture permission denied"; close(); return false; }
#ifdef Q_OS_IOS
    // iPadOS routes by session, not by device: pin the route to the radio's USB codec.
    // Not fatal here: receive works on the device Qt opened, and beginOutput()
    // refuses to key unless the output route is the radio's codec.
    inputName_ = selected.description();
    if (QString routeError; !ios::preferRadioAudioRoute(inputName_, routeError))
      qWarning().noquote() << config_.name << "audio route:" << routeError;
    qInfo().noquote() << config_.name << "audio route after open:" << ios::currentAudioRoute().description;
#endif
    connect(io, &QIODevice::readyRead, this, [this, io] {
      pending_ += io->readAll();
      const auto bytes = (pending_.size() / format_.bytesPerFrame()) * format_.bytesPerFrame();
      if (!bytes) return;
      const auto frames = bytes / format_.bytesPerFrame();
      const auto now = monotonicNs();
      bool newEpoch = !captureOrigin_ || now - lastCallback_ > 250000000LL;
      if (newEpoch) { captureOrigin_ = now - frames * 1000000000LL / format_.sampleRate(); captured_ = 0; }
      lastCallback_ = now;
      const auto first = captureOrigin_ + captured_ * 1000000000LL / format_.sampleRate();
      captured_ += frames;
      // Always stereo out; a mono input feeds both channels.
      const int channels = format_.channelCount();
      std::vector<float> pcm(frames * 2);
      for (qsizetype i = 0; i < frames * 2; ++i) {
        const qsizetype source = (i / 2) * channels + std::min<qsizetype>(i % 2, channels - 1);
        if (format_.sampleFormat() == QAudioFormat::Float) std::memcpy(&pcm[i], pending_.constData()+source*4,4);
        else { qint16 value; std::memcpy(&value,pending_.constData()+source*2,2); pcm[i] = value / 32768.0f; }
      }
      pending_.remove(0,bytes);
      emit audioBlock(pcm,format_.sampleRate(),first);
    });
    opened_ = true; return true;
  }
  bool writeCat(const QByteArray& bytes) override {
    return opened_ && cat_->write(bytes);
  }
  bool outputAvailable() const override {
    for (const auto& device:QMediaDevices::audioOutputs())
      if (device.id().toBase64().toStdString()==options_.audioOutputId) return true;
    return false;
  }
  bool beginOutput(QString& error) override {
    stopOutput();
    QAudioDevice selected;
    for (const auto& device:QMediaDevices::audioOutputs())
      if (device.id().toBase64().toStdString()==options_.audioOutputId) { selected=device; break; }
    if (selected.isNull()) { error="Saved "+config_.name+" USB output device is unavailable"; return false; }
    if (options_.outputChannel<kAllChannels || options_.outputChannel>1) { error="Invalid USB output channel"; return false; }
    for (int rate:{48000,12000}) {
      for (int channels:{2,1}) {
        if (options_.outputChannel>=channels) continue;
        QAudioFormat candidate; candidate.setSampleRate(rate); candidate.setChannelCount(channels);
        for (auto sample:{QAudioFormat::Float,QAudioFormat::Int16}) {
          candidate.setSampleFormat(sample);
          if (selected.isFormatSupported(candidate)) { outputFormat_=candidate; break; }
        }
        if (outputFormat_.isValid()) break;
      }
      if (outputFormat_.isValid()) break;
    }
    if (!outputFormat_.isValid()) { error="USB output needs 12/48 kHz float/int16 and the selected channel"; return false; }
    output_=std::make_unique<QAudioSink>(selected,outputFormat_);
#ifdef Q_OS_IOS
    output_->setBufferSize(outputFormat_.bytesForDuration(300000)); // holds the 150 ms lead
#else
    output_->setBufferSize(outputFormat_.bytesForDuration(60000));
#endif
    outputIo_=output_->start();
    if (!outputIo_ || output_->error()!=QAudio::NoError) {
      error="Cannot open USB output (device busy or permission denied)"; stopOutput(); return false;
    }
#ifdef Q_OS_IOS
    // Qt offers one output on iPadOS, the current route. Never key the radio
    // unless that route is the USB codec, or it would transmit silence.
    auto route=ios::currentAudioRoute();
    if (!route.radioOutput) {
      QString ignored;
      (void)ios::preferRadioAudioRoute(inputName_, ignored);
      route=ios::currentAudioRoute();
    }
    qInfo().noquote() << config_.name << "audio route for TX:" << route.description;
    if (!route.radioOutput) {
      error="iPad audio output is not the "+config_.name+" ("+route.description+")";
      stopOutput(); return false;
    }
    // iPadOS applies its system volume to a wired codec; at zero the radio
    // would key with no modulation.
    if (route.outputVolume<0.01f) {
      error="iPad volume is at zero; raise it with the volume buttons while shDigital is open";
      stopOutput(); return false;
    }
#endif
    outputFramesWritten_=0; previousSample_=0;
    return true;
  }
#ifdef Q_OS_IOS
  // iPadOS write timing slips ~30 ms during UI work; 150 ms rides it out.
  qint64 outputLeadFrames() const override { return 1800; }
#endif
  qint64 outputCapacityFrames() const override {
    return output_ ? output_->bytesFree()/outputFormat_.bytesPerFrame()/(outputFormat_.sampleRate()/12000) : 0;
  }
  qint64 outputQueuedFrames() const override {
    if (!output_) return 0;
    return std::max<qint64>(0,output_->bufferSize()-output_->bytesFree())/
      outputFormat_.bytesPerFrame()/(outputFormat_.sampleRate()/12000);
  }
  bool outputUnderrun() const override {
    return output_ && outputFramesWritten_>0 &&
      ((output_->state()==QAudio::IdleState && output_->error()==QAudio::UnderrunError) ||
       output_->state()==QAudio::StoppedState);
  }
  bool writeOutput(std::span<const float> samples) override {
    if (!output_ || !outputIo_ || samples.size()>static_cast<std::size_t>(outputCapacityFrames())) return false;
    const auto bytes=encodeUsbOutputPcm(samples,outputFormat_,options_.outputChannel,previousSample_);
    if (bytes.isEmpty()) return false;
    if (outputIo_->write(bytes)!=bytes.size()) return false;
    outputFramesWritten_+=samples.size(); return true;
  }
  void stopOutput() override {
    outputIo_=nullptr;
    if (output_) { output_->reset(); output_.reset(); }
    outputFormat_={}; outputFramesWritten_=0; previousSample_=0;
  }
  bool forceReceive() override {
    stopOutput();
    if (!cat_->isOpen() || !config_.emergencyUnkey) return false;
    struct Suppress {
      UsbSerialPort& port;
      explicit Suppress(UsbSerialPort& p) : port(p) { port.setCallbacksSuppressed(true); }
      ~Suppress() { port.setCallbacksSuppressed(false); }
    } suppress(*cat_);
    if (!cat_->drain(100)) return false;
    return config_.emergencyUnkey(*cat_);
  }
  void close() override {
    opened_ = false;
    stopOutput();
    if (captureIo_) { QObject::disconnect(captureIo_, nullptr, this, nullptr); captureIo_ = nullptr; }
    if (audio_) {
      QObject::disconnect(audio_.get(), nullptr, this, nullptr);
      audio_->stop();
      // Signals can request cleanup from inside an audio callback.
      audio_.release()->deleteLater();
    }
    cat_->close(); format_ = {}; pending_.clear(); captureOrigin_ = captured_ = lastCallback_ = 0;
  }
 private:
  UsbRadioConfig config_;
  RadioConnectionOptions options_;
  std::unique_ptr<QAudioSink> output_;
  QIODevice* outputIo_{};
  QAudioFormat outputFormat_;
  qint64 outputFramesWritten_{};
  float previousSample_{};
  QIODevice* captureIo_{};
  std::unique_ptr<UsbSerialPort> cat_{createUsbSerialPort()};
  QMediaDevices devices_;
  std::unique_ptr<QAudioSource> audio_;
  QAudioFormat format_;
  QByteArray deviceId_, pending_;
  QString inputName_;
  bool opened_{};
  qint64 captureOrigin_{}, captured_{}, lastCallback_{};
};
}
std::unique_ptr<UsbRadioEndpoints> createUsbRadioEndpoints(UsbRadioConfig config) {
  return std::make_unique<UsbEndpoints>(std::move(config));
}
} // namespace shdigi::usb
