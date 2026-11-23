// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QMutex>
#include <QQuickItem>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class WaterfallItem : public QQuickItem {
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY(int historyDepth READ historyDepth WRITE setHistoryDepth NOTIFY historyDepthChanged)
  Q_PROPERTY(int rowCount READ rowCount NOTIFY rowCountChanged)
  Q_PROPERTY(int binCount READ binCount NOTIFY binCountChanged)
  Q_PROPERTY(qreal gain READ gain WRITE setGain NOTIFY gainChanged)
  Q_PROPERTY(qreal contrast READ contrast WRITE setContrast NOTIFY contrastChanged)

 public:
  explicit WaterfallItem(QQuickItem* parent = nullptr);

  [[nodiscard]] int historyDepth() const { return historyDepth_; }
  void setHistoryDepth(int depth);
  [[nodiscard]] int rowCount() const;
  [[nodiscard]] int binCount() const;
  [[nodiscard]] qreal gain() const;
  void setGain(qreal gain);
  [[nodiscard]] qreal contrast() const;
  void setContrast(qreal contrast);

  Q_INVOKABLE void appendSpectrum(const QVariantList& bins);
  Q_INVOKABLE void clear();

 signals:
  void historyDepthChanged();
  void rowCountChanged();
  void binCountChanged();
  void gainChanged();
  void contrastChanged();

 protected:
  QSGNode* updatePaintNode(QSGNode* oldNode,
                           UpdatePaintNodeData* data) override;

 private:
  mutable QMutex mutex_;
  QVector<QVector<float>> rows_;
  int historyDepth_{44};
  float displayFloor_{0.0F};
  float displayCeiling_{1.0F};
  bool rangeInitialized_{};
  qreal gain_{};
  qreal contrast_{1.0};
};
