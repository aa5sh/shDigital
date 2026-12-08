// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QQuickItem>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <QtQml/qqmlregistration.h>

// The radio's own panadapter (RF): a trace over a short waterfall, with the
// dial, the listening frequency, the span the audio display covers, and
// optional spot labels ({hz, label, color}). Zoom crops around the dial.
class SpectrumItem : public QQuickItem {
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY(bool hasData READ hasData NOTIFY hasDataChanged)
  Q_PROPERTY(qreal zoom READ zoom WRITE setZoom NOTIFY zoomChanged)
  Q_PROPERTY(qreal maxZoom READ maxZoom NOTIFY viewChanged)
  Q_PROPERTY(double viewLowHz READ viewLowHz NOTIFY viewChanged)
  Q_PROPERTY(double viewHighHz READ viewHighHz NOTIFY viewChanged)
  Q_PROPERTY(QVariantList spots READ spots WRITE setSpots NOTIFY spotsChanged)
  Q_PROPERTY(qreal traceFraction READ traceFraction WRITE setTraceFraction NOTIFY traceFractionChanged)

 public:
  explicit SpectrumItem(QQuickItem* parent = nullptr);

  [[nodiscard]] bool hasData() const { return !rows_.isEmpty(); }
  [[nodiscard]] qreal zoom() const { return zoom_; }
  void setZoom(qreal zoom);
  [[nodiscard]] qreal maxZoom() const;
  [[nodiscard]] double viewLowHz() const { return viewLow_; }
  [[nodiscard]] double viewHighHz() const { return viewHigh_; }
  [[nodiscard]] QVariantList spots() const { return spots_; }
  void setSpots(const QVariantList& spots);
  [[nodiscard]] qreal traceFraction() const { return traceFraction_; }
  void setTraceFraction(qreal fraction);

  Q_INVOKABLE void setFrame(const QVariantMap& info, const QVariantList& levels);
  Q_INVOKABLE void clear();
  Q_INVOKABLE double frequencyAt(qreal x) const;
  // The spot whose label or tick is under (x, y), or an empty map.
  Q_INVOKABLE QVariantMap spotAt(qreal x, qreal y) const;

 signals:
  void hasDataChanged();
  void zoomChanged();
  void viewChanged();
  void spotsChanged();
  void traceFractionChanged();

 protected:
  QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data) override;
  void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

 private:
  struct Row {
    double lowHz{};
    double highHz{};
    QVector<float> levels;
  };
  void updateView();

  QVector<Row> rows_;
  QVector<float> smoothed_;
  int historyDepth_{48};
  double dialHz_{}, audioLowHz_{}, audioHighHz_{}, listenHz_{};
  double viewLow_{}, viewHigh_{};
  float floor_{-130.0F}, ceiling_{-60.0F};
  bool rangeInitialized_{};
  qreal zoom_{1.0};
  qreal traceFraction_{0.62};
  QVariantList spots_;
  // Label boxes from the last paint (spot index), for spotAt. Written in
  // updatePaintNode while the GUI thread is blocked for the sync.
  QVector<QPair<QRectF, int>> spotHits_;
};
