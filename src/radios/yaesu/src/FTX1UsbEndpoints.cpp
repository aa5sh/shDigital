// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include "shdigi/radios/yaesu/FTX1UsbAudio.hpp"
#include <QSerialPort>
#include <QAudioSource>
#include <QAudioSink>
#include <QThread>
#include <QSignalBlocker>
#include <QElapsedTimer>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QIODevice>
#include <chrono>
#include <algorithm>
#include <cstring>

namespace shdigi::yaesu {
namespace {
qint64 monotonicNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();
}
class UsbEndpoints final : public FTX1Endpoints {
 public:
  UsbEndpoints() {
    connect(&serial_, &QSerialPort::readyRead, this, [this] { emit catBytes(serial_.readAll()); });
    connect(&serial_, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError e) {
      if (opened_ && e != QSerialPort::NoError) emit endpointError("FTX-1 serial: " + serial_.errorString());
    });
    connect(&devices_, &QMediaDevices::audioInputsChanged, this, [this] {
      if (!opened_) return;
      for (const auto& device : QMediaDevices::audioInputs()) if (device.id() == deviceId_) return;
      emit endpointError("FTX-1 USB input device was removed");
    });
    connect(&devices_, &QMediaDevices::audioOutputsChanged, this, [this] {
      if (output_ && !outputAvailable()) emit endpointError("FTX-1 USB output device was removed");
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
    QAudioFormat format;
    format.setChannelCount(2);
    for (int rate : {48000, 12000}) {
      format.setSampleRate(rate);
      for (auto sample : {QAudioFormat::Float, QAudioFormat::Int16}) {
        format.setSampleFormat(sample);
        if (selected.isFormatSupported(format)) { format_ = format; break; }
      }
      if (format_.isValid()) break;
    }
    if (!format_.isValid()) { error = "USB input must support stereo float or signed 16-bit PCM at 48 or 12 kHz"; return false; }
    serial_.setPortName(QString::fromStdString(options.serialPort));
    serial_.setBaudRate(options.baudRate); serial_.setDataBits(QSerialPort::Data8);
    serial_.setParity(QSerialPort::NoParity); serial_.setStopBits(QSerialPort::OneStop);
    serial_.setFlowControl(QSerialPort::NoFlowControl);
    if (!serial_.open(QIODevice::ReadWrite)) { error = "FTX-1 CAT-1: " + serial_.errorString(); close(); return false; }
    // Use Enhanced CAT-1. Disable hardware PTT/keying in the radio menus too.
    serial_.setDataTerminalReady(false); serial_.setRequestToSend(false);
    deviceId_ = selected.id();
    audio_ = std::make_unique<QAudioSource>(selected, format_);
    audio_->setBufferSize(format_.bytesForDuration(100000));
    connect(audio_.get(), &QAudioSource::stateChanged, this, [this](QAudio::State s) {
      if (opened_ && s == QAudio::StoppedState && audio_->error() != QAudio::NoError)
        emit endpointError(QString("FTX-1 USB capture failed (%1)").arg(static_cast<int>(audio_->error())));
    });
    auto* io = audio_->start();
    captureIo_ = io;
    if (!io || audio_->error() != QAudio::NoError) { error = "Cannot start USB capture: device busy or capture permission denied"; close(); return false; }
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
      std::vector<float> pcm(frames * 2);
      for (qsizetype i = 0; i < frames * 2; ++i) {
        if (format_.sampleFormat() == QAudioFormat::Float) std::memcpy(&pcm[i], pending_.constData()+i*4,4);
        else { qint16 value; std::memcpy(&value,pending_.constData()+i*2,2); pcm[i] = value / 32768.0f; }
      }
      pending_.remove(0,bytes);
      emit audioBlock(pcm,format_.sampleRate(),first);
    });
    opened_ = true; return true;
  }
  bool writeCat(const QByteArray& bytes) override {
    return opened_ && serial_.bytesToWrite() < 256 && serial_.write(bytes) == bytes.size();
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
    if (selected.isNull()) { error="Saved FTX-1 USB output device is unavailable"; return false; }
    if (options_.outputChannel<0 || options_.outputChannel>1) { error="Invalid USB output channel"; return false; }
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
    output_->setBufferSize(outputFormat_.bytesForDuration(60000));
    outputIo_=output_->start();
    if (!outputIo_ || output_->error()!=QAudio::NoError) {
      error="Cannot open USB output (device busy or permission denied)"; stopOutput(); return false;
    }
    outputFramesWritten_=0; previousSample_=0; return true;
  }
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
    if (!serial_.isOpen()) return false;
    const QSignalBlocker blocker(&serial_);
    if (serial_.bytesToWrite() && !serial_.waitForBytesWritten(100)) return false;
    QThread::msleep(55);
    if (serial_.write("TX0;")!=4 || (!serial_.waitForBytesWritten(100) && serial_.bytesToWrite())) return false;
    QThread::msleep(55); serial_.readAll(); // discard any setter echo before issuing the query
    if (serial_.write("TX;")!=3 || (!serial_.waitForBytesWritten(100) && serial_.bytesToWrite())) return false;
    QByteArray answer;
    QElapsedTimer timeout; timeout.start();
    while (timeout.elapsed()<350) {
      if (serial_.bytesAvailable() || serial_.waitForReadyRead(35)) {
        answer+=serial_.readAll();
        const auto frames=answer.split(';');
        for (qsizetype i=0;i+1<frames.size();++i) if (frames[i].trimmed()=="TX0") return true;
        if (answer.size()>512) return false;
      }
    }
    return false;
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
    serial_.close(); format_ = {}; pending_.clear(); captureOrigin_ = captured_ = lastCallback_ = 0;
  }
 private:
  RadioConnectionOptions options_;
  std::unique_ptr<QAudioSink> output_;
  QIODevice* outputIo_{};
  QAudioFormat outputFormat_;
  qint64 outputFramesWritten_{};
  float previousSample_{};
  QIODevice* captureIo_{};
  QSerialPort serial_;
  QMediaDevices devices_;
  std::unique_ptr<QAudioSource> audio_;
  QAudioFormat format_;
  QByteArray deviceId_, pending_;
  bool opened_{};
  qint64 captureOrigin_{}, captured_{}, lastCallback_{};
};
}
std::unique_ptr<FTX1Endpoints> createFTX1UsbEndpoints() { return std::make_unique<UsbEndpoints>(); }
} // namespace shdigi::yaesu
