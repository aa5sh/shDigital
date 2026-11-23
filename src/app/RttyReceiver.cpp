// SPDX-License-Identifier: GPL-3.0-or-later
#include "RttyReceiver.hpp"

#include <QSettings>

#include <algorithm>
#include <cmath>

namespace {

class RttyEngine final : public TextModeEngine {
 public:
  explicit RttyEngine(const shdigi::rtty::RttySettings& settings) : demod_(settings) {}

  void process(std::span<const float> samples, std::vector<Text>& out) override {
    texts_.clear();
    demod_.process(samples, texts_);
    for (const auto& text : texts_)
      out.push_back({QString::fromLatin1(text.text.data(), static_cast<qsizetype>(text.text.size())),
                     static_cast<double>(text.cost)});
  }

  void reset() override { demod_.reset(); }

  [[nodiscard]] Stats stats() const override {
    return {demod_.centerHz(), 0.0, static_cast<double>(demod_.quality())};
  }

  shdigi::rtty::RttyDemodulator& demodulator() { return demod_; }

 private:
  shdigi::rtty::RttyDemodulator demod_;
  std::vector<shdigi::rtty::RttyText> texts_;
};

}  // namespace

RttyReceiver::RttyReceiver(QString settingsKey, QObject* parent)
    : TextModeReceiver(true, parent), settingsKey_(std::move(settingsKey)) {
  QSettings stored;
  stored.beginGroup(QStringLiteral("rtty/%1").arg(settingsKey_));
  settings_.centerHz = stored.value(QStringLiteral("center"), 1500.0).toDouble();
  settings_.shiftHz = stored.value(QStringLiteral("shift"), 170.0).toDouble();
  settings_.baud = stored.value(QStringLiteral("baud"), 45.45).toDouble();
  settings_.reverse = stored.value(QStringLiteral("reverse"), false).toBool();
  settings_.afc = stored.value(QStringLiteral("afc"), true).toBool();
  // Let the demodulator clamp stored values into range.
  settings_ = shdigi::rtty::RttyDemodulator(settings_).settings();
  center_ = settings_.centerHz;
}

RttyReceiver::~RttyReceiver() { setActive(false); }

void RttyReceiver::save() const {
  QSettings stored;
  stored.beginGroup(QStringLiteral("rtty/%1").arg(settingsKey_));
  stored.setValue(QStringLiteral("center"), settings_.centerHz);
  stored.setValue(QStringLiteral("shift"), settings_.shiftHz);
  stored.setValue(QStringLiteral("baud"), settings_.baud);
  stored.setValue(QStringLiteral("reverse"), settings_.reverse);
  stored.setValue(QStringLiteral("afc"), settings_.afc);
}

std::unique_ptr<TextModeEngine> RttyReceiver::createEngine(QString&) {
  return std::make_unique<RttyEngine>(settings_);
}

void RttyReceiver::applyStats(const TextModeEngine::Stats& stats) {
  center_ = stats.frequencyHz;
  settings_.centerHz = center_;  // keep AFC's correction for the next start
  quality_ = stats.quality;
}

void RttyReceiver::end() {
  quality_ = 0.0;
  save();
  emit statsChanged();
}

void RttyReceiver::publishShape() {
  postToEngine([shape = settings_](TextModeEngine& engine) {
    auto& demod = static_cast<RttyEngine&>(engine).demodulator();
    auto next = shape;
    next.centerHz = demod.centerHz();
    demod.configure(next);
  });
  save();
  emit settingsChanged();
}

void RttyReceiver::setShift(const int hz) {
  if (hz == shift() || hz < 50 || hz > 1000) return;
  settings_.shiftHz = hz;
  publishShape();
}

void RttyReceiver::setBaud(const double baud) {
  if (std::abs(baud - settings_.baud) < 0.01 || baud < 20.0 || baud > 110.0) return;
  settings_.baud = baud;
  publishShape();
}

void RttyReceiver::setReverse(const bool reverse) {
  if (reverse == settings_.reverse) return;
  settings_.reverse = reverse;
  publishShape();
}

void RttyReceiver::setAfc(const bool afc) {
  if (afc == settings_.afc) return;
  settings_.afc = afc;
  publishShape();
}

void RttyReceiver::tune(const int hz, const bool snap) {
  const double half = settings_.shiftHz / 2.0;
  settings_.centerHz = std::clamp(static_cast<double>(hz), half + 100.0, 3000.0 - half);
  center_ = settings_.centerHz;
  emit statsChanged();
  save();
  postToEngine([settings = settings_, snap](TextModeEngine& engine) {
    auto& demod = static_cast<RttyEngine&>(engine).demodulator();
    auto next = settings;
    if (snap) next.centerHz = demod.locate(settings.centerHz, 75.0);
    demod.configure(next);
  });
}
