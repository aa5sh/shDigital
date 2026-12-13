// SPDX-License-Identifier: GPL-3.0-or-later
#include "FTX1IosAudioRoute.hpp"
#import <AVFoundation/AVFoundation.h>
#include <QStringList>
#include <cmath>

namespace shdigi::yaesu::ios {
namespace {
QString str(NSString* s) { return s ? QString::fromNSString(s) : QString(); }

QString ports(NSArray<AVAudioSessionPortDescription*>* list) {
  QStringList names;
  for (AVAudioSessionPortDescription* port in list)
    names << QStringLiteral("%1 [%2]").arg(str(port.portName), str(port.portType));
  return names.isEmpty() ? QStringLiteral("none") : names.join(QStringLiteral(", "));
}

// Ports a radio's codec can appear as. Built-in, Bluetooth, AirPlay, HDMI and
// car audio are never the radio.
bool isWiredInput(AVAudioSessionPortDescription* port) {
  NSString* type = port.portType;
  return [type isEqualToString:AVAudioSessionPortUSBAudio] ||
         [type isEqualToString:AVAudioSessionPortHeadsetMic] ||
         [type isEqualToString:AVAudioSessionPortLineIn];
}
bool isWiredOutput(AVAudioSessionPortDescription* port) {
  NSString* type = port.portType;
  return [type isEqualToString:AVAudioSessionPortUSBAudio] ||
         [type isEqualToString:AVAudioSessionPortHeadphones] ||
         [type isEqualToString:AVAudioSessionPortLineOut];
}
} // namespace

AudioRoute currentAudioRoute() {
  @autoreleasepool {
    AVAudioSession* session = [AVAudioSession sharedInstance];
    AVAudioSessionRouteDescription* route = session.currentRoute;
    AudioRoute result;
    result.outputVolume = session.outputVolume;
    for (AVAudioSessionPortDescription* input in route.inputs) {
      if (!isWiredInput(input)) continue;
      result.radioInput = true;
      for (AVAudioSessionPortDescription* output in route.outputs)
        if (isWiredOutput(output) && [output.portName isEqualToString:input.portName]) result.radioOutput = true;
    }
    result.description = QStringLiteral("mode %10, category %1, options 0x%2, iPad volume %3%, %4 Hz, IO buffer %5 ms, "
                                        "output latency %6 ms; available inputs: %7; current inputs: %8; current outputs: %9")
        .arg(str(session.category))
        .arg(static_cast<qulonglong>(session.categoryOptions), 0, 16)
        .arg(std::lround(result.outputVolume * 100))
        .arg(session.sampleRate, 0, 'f', 0)
        .arg(session.IOBufferDuration * 1000, 0, 'f', 1)
        .arg(session.outputLatency * 1000, 0, 'f', 1)
        .arg(ports(session.availableInputs), ports(route.inputs), ports(route.outputs))
        .arg(str(session.mode));
    return result;
  }
}

bool preferRadioAudioRoute(const QString& nameHint, QString& error) {
  @autoreleasepool {
    AVAudioSession* session = [AVAudioSession sharedInstance];
    AVAudioSessionPortDescription* radio = nil;
    int wired = 0;
    for (AVAudioSessionPortDescription* port in session.availableInputs) {
      if (!isWiredInput(port)) continue;
      ++wired;
      if (!radio || str(port.portName).compare(nameHint, Qt::CaseInsensitive) == 0) radio = port;
    }
    if (!radio) {
      error = QStringLiteral("iPadOS lists no wired or USB audio input (%1)").arg(currentAudioRoute().description);
      return false;
    }
    if (wired > 1 && str(radio.portName).compare(nameHint, Qt::CaseInsensitive) != 0) {
      error = QStringLiteral("several wired/USB audio inputs and none named \"%1\" (%2)")
          .arg(nameHint, currentAudioRoute().description);
      return false;
    }
    NSError* nsError = nil;
    if (![session setPreferredInput:radio error:&nsError]) {
      error = QStringLiteral("iPadOS refused the radio audio input: %1").arg(str(nsError.localizedDescription));
      return false;
    }
    // Undo any "default to speaker" override so output follows the radio's codec.
    nsError = nil;
    if (![session overrideOutputAudioPort:AVAudioSessionPortOverrideNone error:&nsError]) {
      error = QStringLiteral("iPadOS refused to clear the speaker override: %1").arg(str(nsError.localizedDescription));
      return false;
    }
    return true;
  }
}

void requestIoBufferDuration(double seconds) {
  @autoreleasepool {
    NSError* nsError = nil;
    [[AVAudioSession sharedInstance] setPreferredIOBufferDuration:seconds error:&nsError];
  }
}

void requestSampleRate(double hz) {
  @autoreleasepool {
    NSError* nsError = nil;
    [[AVAudioSession sharedInstance] setPreferredSampleRate:hz error:&nsError];
  }
}

} // namespace shdigi::yaesu::ios
