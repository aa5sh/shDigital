// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioSession.hpp"

#include <QObject>
#include <QString>

namespace shdigi {

class RadioEventSource : public QObject {
  Q_OBJECT

 public:
  using QObject::QObject;
  ~RadioEventSource() override = default;

 signals:
  void connectionStateChanged(shdigi::RadioConnectionState state);
  void connected();
  void telemetryUpdated(const shdigi::RadioTelemetryUpdate& update);
  void receiveAudioFrame(const shdigi::RadioPcmFrame& frame);
  // The radio's own panadapter / band scope, where the radio provides one.
  void panadapterFrame(const shdigi::RadioPanadapterFrame& frame);
  void failure(const QString& detail);
};

}  // namespace shdigi

Q_DECLARE_METATYPE(shdigi::RadioConnectionState)
Q_DECLARE_METATYPE(shdigi::RadioPcmFrame)
Q_DECLARE_METATYPE(shdigi::RadioTelemetryUpdate)
Q_DECLARE_METATYPE(shdigi::RadioPanadapterFrame)
