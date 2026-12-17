// SPDX-License-Identifier: GPL-3.0-or-later
// Query guide: https://pskreporter.info/pskdev.html
#include "HeardMe.hpp"
#include "StationStore.hpp"

#include <QDateTime>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QXmlStreamReader>

#include <algorithm>
#include <utility>

namespace {
constexpr qint64 minute = 60'000;
constexpr qint64 keptFor = 30 * minute;
constexpr qint64 queryInterval = 5 * minute;  // the most PSK Reporter allows
constexpr qint64 firstQueryDelay = 90'000;
// Receivers send their reports in batches, so keep asking for a while.
constexpr qint64 queryAfterLast = 11 * minute;
}  // namespace

HeardMe::HeardMe(QObject* parent, QNetworkAccessManager* network)
    : QObject(parent), network_(network ? network : new QNetworkAccessManager(this)) {
  timer_.setInterval(15'000);
  connect(&timer_, &QTimer::timeout, this, [this] { tick(QDateTime::currentMSecsSinceEpoch()); });
}

void HeardMe::configure(bool enabled, const QString& stationCall) {
  const auto call = stationCall.trimmed().toUpper();
  enabled = enabled && StationStore::validCallsign(call);
  if (enabled == enabled_ && call == call_) return;
  enabled_ = enabled;
  call_ = call;
  if (auto* reply = std::exchange(reply_, nullptr)) reply->abort();
  // nextQuery_ stays, so changing settings cannot query more often.
  firstTransmission_ = lastTransmission_ = 0;
  timer_.stop();
  reports_.clear();
  emit changed();
}

void HeardMe::noteTransmission(qint64 now) {
  if (!enabled_) return;
  if (!lastTransmission_ || now - lastTransmission_ > queryAfterLast) firstTransmission_ = now;
  lastTransmission_ = now;
  if (!timer_.isActive()) timer_.start();
}

std::optional<HeardMe::Report> HeardMe::report(const QString& decodedCall, const QString& band, qint64 now) const {
  if (!enabled_ || reports_.isEmpty() || band.isEmpty()) return std::nullopt;
  auto call = decodedCall.trimmed().toUpper();
  call.remove('<').remove('>');
  const auto found = reports_.constFind(key(call, band));
  if (found == reports_.cend() || now - found->utcMilliseconds > keptFor) return std::nullopt;
  return *found;
}

void HeardMe::tick(qint64 now) {
  if (!enabled_) return;
  if (reports_.removeIf([now](const auto& item) { return now - item.value().utcMilliseconds > keptFor; })) emit changed();
  const bool operating = lastTransmission_ && now - lastTransmission_ <= queryAfterLast;
  if (!operating && reports_.isEmpty() && !reply_) { timer_.stop(); return; }
  if (!operating || reply_ || now < nextQuery_ || now < firstTransmission_ + firstQueryDelay) return;
  nextQuery_ = now + queryInterval;

  QUrl url(QStringLiteral("https://retrieve.pskreporter.info/query"));
  QUrlQuery query;
  query.addQueryItem("senderCallsign", call_);
  query.addQueryItem("flowStartSeconds", QString::number(-keptFor / 1000));
  query.addQueryItem("rptlimit", "2000");
  query.addQueryItem("rronly", "1");
  url.setQuery(query);
  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("shDigital/" SHDIGI_VERSION));
  request.setTransferTimeout(30'000);
  auto* reply = network_->get(request);
  reply_ = reply;
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    reply->deleteLater();
    if (reply != reply_) return;
    reply_ = nullptr;
    // A busy or refusing server gets a longer rest. Earlier reports stay.
    if (reply->error() != QNetworkReply::NoError || !load(reply->readAll())) nextQuery_ += queryInterval;
  });
}

bool HeardMe::load(const QByteArray& body) {
  QXmlStreamReader xml(body);
  if (!xml.readNextStartElement() || xml.name() != QLatin1String("receptionReports")) return false;
  // Stations with several receivers number them: K1ABC-2 is K1ABC on the air.
  static const QRegularExpression receiverNumber(QStringLiteral("-[0-9]+$"));
  QHash<QString, Report> reports;
  while (xml.readNextStartElement()) {
    if (xml.name() == QLatin1String("receptionReport")) {
      const auto item = xml.attributes();
      const auto band = StationStore::bandForFrequency(item.value("frequency").toULongLong());
      const auto receiver = item.value("receiverCallsign").toString().trimmed().toUpper().remove(receiverNumber);
      const Report report{[&]() -> std::optional<int> {
                            bool ok = false;
                            const int snr = item.value("sNR").toInt(&ok);
                            return ok ? std::optional(snr) : std::nullopt;
                          }(), item.value("flowStartSeconds").toLongLong() * 1000};
      if (!band.isEmpty() && !receiver.isEmpty() && report.utcMilliseconds > 0 &&
          item.value("senderCallsign").compare(call_, Qt::CaseInsensitive) == 0) {
        auto& kept = reports[key(receiver, band)];
        if (report.utcMilliseconds >= kept.utcMilliseconds) kept = report;
      }
    }
    xml.skipCurrentElement();
  }
  if (xml.hasError()) return false;
  reports_ = std::move(reports);
  emit changed();
  return true;
}
