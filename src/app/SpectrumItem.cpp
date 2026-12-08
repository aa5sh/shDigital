// SPDX-License-Identifier: GPL-3.0-or-later
#include "SpectrumItem.hpp"

#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace {
QRgb waterfallColor(const float rawValue) {
  struct Stop { float at; int r, g, b; };
  static constexpr Stop stops[] = {
      {0.00F, 3, 8, 24},    {0.20F, 32, 15, 82},  {0.40F, 38, 52, 170},
      {0.58F, 0, 151, 220}, {0.74F, 0, 218, 190}, {0.86F, 244, 221, 46},
      {1.00F, 255, 250, 224},
  };
  const auto value = std::clamp(rawValue, 0.0F, 1.0F);
  for (std::size_t i = 1; i < std::size(stops); ++i) {
    if (value > stops[i].at) continue;
    const auto& lo = stops[i - 1];
    const auto& hi = stops[i];
    const auto mix = (value - lo.at) / (hi.at - lo.at);
    const auto channel = [mix](int a, int b) {
      return static_cast<int>(std::lround(a + (b - a) * mix));
    };
    return qRgb(channel(lo.r, hi.r), channel(lo.g, hi.g), channel(lo.b, hi.b));
  }
  return qRgb(255, 250, 224);
}

double gridStep(const double span) {
  static constexpr double steps[] = {100, 200, 500, 1000, 2000, 5000,
                                     10000, 20000, 50000, 100000, 200000};
  for (const auto step : steps)
    if (span / step <= 7) return step;
  return 500000;
}

// The strongest bin within +/- halfWidthHz of hz, so a narrow CW signal
// still shows when one pixel covers several bins.
float levelAt(const QVector<float>& levels, const double lowHz,
              const double highHz, const double hz, const double halfWidthHz) {
  if (levels.isEmpty() || hz < lowHz || hz > highHz) return NAN;
  const auto scale = (levels.size() - 1) / (highHz - lowHz);
  const auto last = levels.size() - 1;
  const auto first = std::clamp(static_cast<qsizetype>(std::floor((hz - halfWidthHz - lowHz) * scale)),
                                qsizetype{0}, last);
  const auto end = std::clamp(static_cast<qsizetype>(std::ceil((hz + halfWidthHz - lowHz) * scale)),
                              first, last);
  return *std::max_element(levels.begin() + first, levels.begin() + end + 1);
}
}  // namespace

SpectrumItem::SpectrumItem(QQuickItem* parent) : QQuickItem(parent) {
  setFlag(ItemHasContents, true);
}

qreal SpectrumItem::maxZoom() const {
  if (rows_.isEmpty()) return 1.0;
  const auto span = rows_.front().highHz - rows_.front().lowHz;
  return std::clamp(span / 4000.0, 1.0, 32.0);
}

void SpectrumItem::setZoom(const qreal zoom) {
  const auto bounded = std::clamp(zoom, 1.0, rows_.isEmpty() ? 32.0 : maxZoom());
  if (qFuzzyCompare(zoom_, bounded)) return;
  zoom_ = bounded;
  emit zoomChanged();
  updateView();
  update();
}

void SpectrumItem::setSpots(const QVariantList& spots) {
  spots_ = spots;
  emit spotsChanged();
  update();
}

void SpectrumItem::setTraceFraction(const qreal fraction) {
  const auto bounded = std::clamp(fraction, 0.2, 1.0);
  if (qFuzzyCompare(traceFraction_, bounded)) return;
  traceFraction_ = bounded;
  emit traceFractionChanged();
  update();
}

void SpectrumItem::setFrame(const QVariantMap& info, const QVariantList& levels) {
  const auto low = info.value(QStringLiteral("lowHz")).toDouble();
  const auto high = info.value(QStringLiteral("highHz")).toDouble();
  if (levels.size() < 16 || !(high > low)) return;
  Row row{low, high, {}};
  row.levels.reserve(levels.size());
  for (const auto& level : levels) {
    bool valid = false;
    const auto value = level.toFloat(&valid);
    row.levels.push_back(valid && std::isfinite(value) ? value : -200.0F);
  }
  dialHz_ = info.value(QStringLiteral("dialHz")).toDouble();
  audioLowHz_ = info.value(QStringLiteral("audioLowHz")).toDouble();
  audioHighHz_ = info.value(QStringLiteral("audioHighHz")).toDouble();
  listenHz_ = info.value(QStringLiteral("listenHz")).toDouble();

  // Range from the noise floor (20th percentile) to the strongest signals.
  auto sorted = row.levels;
  std::sort(sorted.begin(), sorted.end());
  const auto percentile = [&sorted](const double fraction) {
    return sorted[std::clamp(static_cast<qsizetype>(fraction * (sorted.size() - 1)),
                             qsizetype{0}, sorted.size() - 1)];
  };
  const auto targetFloor = percentile(0.20) - 4.0F;
  const auto targetCeiling = std::max(percentile(0.995) + 6.0F, targetFloor + 30.0F);
  if (!rangeInitialized_) {
    floor_ = targetFloor;
    ceiling_ = targetCeiling;
    rangeInitialized_ = true;
  } else {
    floor_ += (targetFloor - floor_) * 0.1F;
    ceiling_ += (targetCeiling - ceiling_) * 0.1F;
  }

  if (smoothed_.size() != row.levels.size() || rows_.isEmpty() ||
      rows_.front().lowHz != low || rows_.front().highHz != high) {
    smoothed_ = row.levels;
  } else {
    for (qsizetype i = 0; i < smoothed_.size(); ++i)
      smoothed_[i] += (row.levels[i] - smoothed_[i]) * 0.5F;
  }
  const bool wasEmpty = rows_.isEmpty();
  rows_.prepend(std::move(row));
  if (rows_.size() > historyDepth_) rows_.resize(historyDepth_);
  if (wasEmpty) emit hasDataChanged();
  if (zoom_ > maxZoom()) setZoom(maxZoom());
  updateView();
  update();
}

void SpectrumItem::clear() {
  if (rows_.isEmpty()) return;
  rows_.clear();
  smoothed_.clear();
  rangeInitialized_ = false;
  viewLow_ = viewHigh_ = 0;
  emit hasDataChanged();
  emit viewChanged();
  update();
}

void SpectrumItem::updateView() {
  if (rows_.isEmpty()) return;
  const auto low = rows_.front().lowHz;
  const auto high = rows_.front().highHz;
  const auto width = (high - low) / zoom_;
  auto center = dialHz_ > low && dialHz_ < high ? dialHz_ : (low + high) / 2;
  center = std::clamp(center, low + width / 2, high - width / 2);
  const auto newLow = center - width / 2;
  const auto newHigh = center + width / 2;
  if (newLow == viewLow_ && newHigh == viewHigh_) return;
  viewLow_ = newLow;
  viewHigh_ = newHigh;
  emit viewChanged();
}

double SpectrumItem::frequencyAt(const qreal x) const {
  if (width() <= 0 || viewHigh_ <= viewLow_) return 0;
  return viewLow_ + std::clamp(x / width(), 0.0, 1.0) * (viewHigh_ - viewLow_);
}

QVariantMap SpectrumItem::spotAt(const qreal x, const qreal y) const {
  // The label itself, else the nearest tick within a few pixels.
  for (const auto& [box, index] : spotHits_) {
    if (box.adjusted(-2, -2, 2, 2).contains(QPointF(x, y)) && index < spots_.size()) return spots_.at(index).toMap();
  }
  if (width() <= 0 || viewHigh_ <= viewLow_) return {};
  int best = -1;
  double bestDistance = 6.0;
  for (const auto& [box, index] : spotHits_) {
    if (index >= spots_.size()) continue;
    const auto hz = spots_.at(index).toMap().value(QStringLiteral("hz")).toDouble();
    const auto distance = std::abs((hz - viewLow_) / (viewHigh_ - viewLow_) * width() - x);
    if (distance < bestDistance) {
      bestDistance = distance;
      best = index;
    }
  }
  return best >= 0 ? spots_.at(best).toMap() : QVariantMap{};
}

void SpectrumItem::geometryChange(const QRectF& newGeometry,
                                  const QRectF& oldGeometry) {
  QQuickItem::geometryChange(newGeometry, oldGeometry);
  update();
}

QSGNode* SpectrumItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) {
  delete oldNode;
  spotHits_.clear();
  if (!window() || width() <= 0.0 || height() <= 0.0) return nullptr;

  const auto ratio = window()->effectiveDevicePixelRatio();
  const auto w = width();
  const auto h = height();
  QImage image(std::max(1, static_cast<int>(std::ceil(w * ratio))),
               std::max(1, static_cast<int>(std::ceil(h * ratio))),
               QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(ratio);
  image.fill(QColor(7, 16, 28));

  const auto traceHeight = std::round(h * traceFraction_);
  const auto falls = h - traceHeight;
  const auto span = viewHigh_ - viewLow_;
  const auto xOf = [&](double hz) { return (hz - viewLow_) / span * w; };
  const auto range = std::max(10.0F, ceiling_ - floor_);
  const auto normalized = [&](float level) {
    return std::clamp((level - floor_) / range, 0.0F, 1.0F);
  };

  if (!rows_.isEmpty() && span > 0) {
    // Waterfall below the trace, newest row on top.
    if (falls >= 4) {
      const auto pixelTop = static_cast<int>(std::round(traceHeight * ratio));
      const auto pixelRows = image.height() - pixelTop;
      for (int y = 0; y < pixelRows; ++y) {
        const auto rowIndex = y * historyDepth_ / std::max(1, pixelRows);
        if (rowIndex >= rows_.size()) break;
        const auto& row = rows_[rowIndex];
        auto* out = reinterpret_cast<QRgb*>(image.scanLine(pixelTop + y));
        for (int x = 0; x < image.width(); ++x) {
          const auto hz = viewLow_ + (x + 0.5) / image.width() * span;
          const auto level = levelAt(row.levels, row.lowHz, row.highHz, hz,
                                     span / image.width() / 2);
          out[x] = std::isnan(level) ? qRgb(7, 16, 28)
                                     : waterfallColor(std::pow(normalized(level), 0.9F));
        }
      }
    }

    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);

    // The RF covered by the audio display, and the grid.
    if (audioHighHz_ > audioLowHz_) {
      painter.fillRect(QRectF(xOf(audioLowHz_), 0, xOf(audioHighHz_) - xOf(audioLowHz_), h),
                       QColor(101, 199, 232, 34));
    }
    const auto step = gridStep(span);
    QFont font = painter.font();
    font.setPixelSize(9);
    painter.setFont(font);
    for (auto hz = std::ceil(viewLow_ / step) * step; hz <= viewHigh_; hz += step) {
      const auto x = xOf(hz);
      painter.setPen(QPen(QColor(255, 255, 255, 22), 1));
      painter.drawLine(QPointF(x, 0), QPointF(x, traceHeight));
      const auto decimals = step >= 1000 ? 3 : step >= 100 ? 4 : 5;
      painter.setPen(QColor(174, 185, 198));
      painter.drawText(QPointF(x + 2, traceHeight - 3),
                       QString::number(hz / 1e6, 'f', decimals));
    }

    // Trace with a soft fill.
    const auto& latest = rows_.front();
    QPainterPath line;
    const int points = std::max(2, static_cast<int>(w));
    for (int i = 0; i < points; ++i) {
      const auto x = i * w / (points - 1);
      const auto level = levelAt(smoothed_, latest.lowHz, latest.highHz,
                                 viewLow_ + x / w * span, span / points / 2);
      if (std::isnan(level)) continue;
      const auto y = 2 + (traceHeight - 14) * (1.0 - normalized(level));
      if (line.elementCount() == 0) line.moveTo(x, y);
      else line.lineTo(x, y);
    }
    if (line.elementCount() > 1) {
      QPainterPath fill = line;
      fill.lineTo(line.currentPosition().x(), traceHeight);
      fill.lineTo(line.elementAt(0).x, traceHeight);
      fill.closeSubpath();
      QLinearGradient gradient(0, 0, 0, traceHeight);
      gradient.setColorAt(0, QColor(95, 227, 255, 110));
      gradient.setColorAt(1, QColor(95, 227, 255, 8));
      painter.fillPath(fill, gradient);
      painter.setPen(QPen(QColor(127, 211, 255), 1.2));
      painter.drawPath(line);
    }

    // Dial (dashed) and where the decoder listens (gold).
    if (dialHz_ >= viewLow_ && dialHz_ <= viewHigh_) {
      painter.setPen(QPen(QColor(231, 237, 245, 140), 1, Qt::DashLine));
      painter.drawLine(QPointF(xOf(dialHz_), 0), QPointF(xOf(dialHz_), h));
    }
    if (listenHz_ >= viewLow_ && listenHz_ <= viewHigh_) {
      painter.setPen(QPen(QColor(255, 209, 102), 2));
      painter.drawLine(QPointF(xOf(listenHz_), 0), QPointF(xOf(listenHz_), h));
    }

    // Spot labels along the top, staggered so neighbours stay readable.
    QFont spotFont = font;
    spotFont.setBold(true);
    painter.setFont(spotFont);
    const QFontMetricsF metrics(spotFont);
    QVector<QRectF> placed;
    spotHits_.clear();
    for (int index = 0; index < spots_.size(); ++index) {
      const auto spot = spots_.at(index).toMap();
      const auto hz = spot.value(QStringLiteral("hz")).toDouble();
      if (hz < viewLow_ || hz > viewHigh_) continue;
      const auto text = spot.value(QStringLiteral("label")).toString();
      const QColor color(spot.value(QStringLiteral("color"), QStringLiteral("#ffd166")).toString());
      const auto x = xOf(hz);
      QRectF box(x - metrics.horizontalAdvance(text) / 2 - 2, 1,
                 metrics.horizontalAdvance(text) + 4, metrics.height());
      box.moveLeft(std::clamp(box.left(), 0.0, w - box.width()));
      for (int lane = 0; lane < 4; ++lane) {
        const bool clash = std::any_of(placed.begin(), placed.end(),
                                       [&box](const QRectF& r) { return r.intersects(box); });
        if (!clash) break;
        box.moveTop(box.top() + metrics.height());
      }
      placed.push_back(box);
      spotHits_.push_back({box, index});
      painter.setPen(QPen(color, 1));
      painter.drawLine(QPointF(x, box.bottom()), QPointF(x, traceHeight));
      painter.fillRect(box, QColor(7, 16, 28, 200));
      painter.drawText(box, Qt::AlignCenter, text);
    }
    painter.end();
  }

  auto* node = new QSGSimpleTextureNode;
  node->setOwnsTexture(true);
  node->setTexture(window()->createTextureFromImage(image));
  node->setRect(boundingRect());
  node->setFiltering(QSGTexture::Linear);
  return node;
}
