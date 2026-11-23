// SPDX-License-Identifier: GPL-3.0-or-later
#include "WaterfallItem.hpp"

#include <QImage>
#include <QMutexLocker>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace {
struct ColorStop {
  float position;
  int red;
  int green;
  int blue;
};

QRgb spectrumColor(const float rawValue) {
  const auto value = std::clamp(rawValue, 0.0F, 1.0F);
  static constexpr ColorStop palette[] = {
      {0.00F, 3, 8, 24},       {0.12F, 32, 15, 82},
      {0.27F, 38, 52, 170},    {0.42F, 0, 151, 220},
      {0.57F, 0, 218, 190},    {0.70F, 74, 222, 75},
      {0.82F, 244, 221, 46},   {0.92F, 255, 116, 28},
      {1.00F, 255, 250, 224},
  };
  for (std::size_t index = 1; index < std::size(palette); ++index) {
    if (value > palette[index].position) continue;
    const auto& low = palette[index - 1];
    const auto& high = palette[index];
    const auto mix = (value - low.position) / (high.position - low.position);
    const auto channel = [mix](const int from, const int to) {
      return static_cast<int>(std::lround(from + (to - from) * mix));
    };
    return qRgb(channel(low.red, high.red), channel(low.green, high.green),
                channel(low.blue, high.blue));
  }
  return qRgb(palette[std::size(palette) - 1].red,
              palette[std::size(palette) - 1].green,
              palette[std::size(palette) - 1].blue);
}
}  // namespace

WaterfallItem::WaterfallItem(QQuickItem* parent) : QQuickItem(parent) {
  setFlag(ItemHasContents, true);
}

void WaterfallItem::setHistoryDepth(const int depth) {
  const auto bounded = std::clamp(depth, 1, 512);
  bool rowsChanged = false;
  {
    QMutexLocker lock(&mutex_);
    if (historyDepth_ == bounded) return;
    historyDepth_ = bounded;
    if (rows_.size() > historyDepth_) {
      rows_.resize(historyDepth_);
      rowsChanged = true;
    }
  }
  emit historyDepthChanged();
  if (rowsChanged) emit rowCountChanged();
  update();
}

int WaterfallItem::rowCount() const {
  QMutexLocker lock(&mutex_);
  return rows_.size();
}

int WaterfallItem::binCount() const {
  QMutexLocker lock(&mutex_);
  return rows_.isEmpty() ? 0 : rows_.front().size();
}

qreal WaterfallItem::gain() const {
  QMutexLocker lock(&mutex_);
  return gain_;
}

void WaterfallItem::setGain(const qreal gain) {
  const auto bounded = std::clamp(gain, -0.5, 0.5);
  {
    QMutexLocker lock(&mutex_);
    if (qFuzzyCompare(gain_ + 1.0, bounded + 1.0)) return;
    gain_ = bounded;
  }
  emit gainChanged();
  update();
}

qreal WaterfallItem::contrast() const {
  QMutexLocker lock(&mutex_);
  return contrast_;
}

void WaterfallItem::setContrast(const qreal contrast) {
  const auto bounded = std::clamp(contrast, 0.5, 2.0);
  {
    QMutexLocker lock(&mutex_);
    if (qFuzzyCompare(contrast_, bounded)) return;
    contrast_ = bounded;
  }
  emit contrastChanged();
  update();
}

void WaterfallItem::appendSpectrum(const QVariantList& bins) {
  if (bins.isEmpty()) return;

  QVector<float> row;
  row.reserve(bins.size());
  for (const auto& bin : bins) {
    bool valid = false;
    const auto value = bin.toFloat(&valid);
    row.push_back(valid && std::isfinite(value)
                      ? std::clamp(value, 0.0F, 1.0F)
                      : 0.0F);
  }

  auto sorted = row;
  std::sort(sorted.begin(), sorted.end());
  const auto percentile = [&sorted](const float fraction) {
    const auto index = std::clamp(
        static_cast<qsizetype>(fraction * (sorted.size() - 1)),
        qsizetype{0}, sorted.size() - 1);
    return sorted[index];
  };
  const auto targetFloor = std::max(0.0F, percentile(0.20F) - 0.03F);
  auto targetCeiling = std::min(1.0F, percentile(0.98F) + 0.05F);
  targetCeiling = std::max(targetCeiling, targetFloor + 0.18F);

  bool binsChanged = false;
  {
    QMutexLocker lock(&mutex_);
    if (!rangeInitialized_) {
      displayFloor_ = targetFloor;
      displayCeiling_ = targetCeiling;
      rangeInitialized_ = true;
    } else {
      constexpr auto smoothing = 0.15F;
      displayFloor_ += (targetFloor - displayFloor_) * smoothing;
      displayCeiling_ += (targetCeiling - displayCeiling_) * smoothing;
    }
    const auto span = std::max(0.18F, displayCeiling_ - displayFloor_);
    for (auto& value : row) {
      value = std::clamp((value - displayFloor_) / span, 0.0F, 1.0F);
      value = std::pow(value, 0.82F);
    }
    binsChanged = rows_.isEmpty() || rows_.front().size() != row.size();
    rows_.prepend(std::move(row));
    if (rows_.size() > historyDepth_) rows_.resize(historyDepth_);
  }
  emit rowCountChanged();
  if (binsChanged) emit binCountChanged();
  update();
}

void WaterfallItem::clear() {
  bool hadRows = false;
  {
    QMutexLocker lock(&mutex_);
    hadRows = !rows_.isEmpty();
    rows_.clear();
    displayFloor_ = 0.0F;
    displayCeiling_ = 1.0F;
    rangeInitialized_ = false;
  }
  if (!hadRows) return;
  emit rowCountChanged();
  emit binCountChanged();
  update();
}

QSGNode* WaterfallItem::updatePaintNode(QSGNode* oldNode,
                                        UpdatePaintNodeData*) {
  delete oldNode;
  if (!window() || width() <= 0.0 || height() <= 0.0) return nullptr;

  QVector<QVector<float>> rows;
  int historyDepth = 1;
  qreal gain = 0.0;
  qreal contrast = 1.0;
  {
    QMutexLocker lock(&mutex_);
    rows = rows_;
    historyDepth = historyDepth_;
    gain = gain_;
    contrast = contrast_;
  }

  const auto pixelWidth = std::max(1, static_cast<int>(std::ceil(width())));
  const auto pixelHeight = std::max(1, static_cast<int>(std::ceil(height())));
  QImage image(pixelWidth, pixelHeight, QImage::Format_RGB32);
  image.fill(qRgb(7, 16, 28));

  for (int y = 0; y < pixelHeight; ++y) {
    const auto rowIndex = y * historyDepth / pixelHeight;
    if (rowIndex >= rows.size() || rows[rowIndex].isEmpty()) continue;
    auto* output = reinterpret_cast<QRgb*>(image.scanLine(y));
    const auto& bins = rows[rowIndex];
    for (int x = 0; x < pixelWidth; ++x) {
      const auto binIndex = std::min(
          bins.size() - 1, x * bins.size() / pixelWidth);
      const auto adjusted = std::clamp(
          static_cast<float>((bins[binIndex] + gain) * contrast), 0.0F, 1.0F);
      output[x] = spectrumColor(adjusted);
    }
  }

  auto* node = new QSGSimpleTextureNode;
  node->setOwnsTexture(true);
  node->setTexture(window()->createTextureFromImage(image));
  node->setRect(boundingRect());
  node->setFiltering(QSGTexture::Linear);
  return node;
}
