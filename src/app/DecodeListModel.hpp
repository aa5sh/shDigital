// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/decoder/NativeDecoder.hpp"

#include <QAbstractListModel>

#include <optional>
#include <functional>
#include <vector>

class DecodeListModel final : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
  Q_PROPERTY(int periodCount READ periodCount NOTIFY countChanged)

 public:
  enum Role {
    UtcRole = Qt::UserRole + 1,
    SnrRole,
    DeltaTimeRole,
    FrequencyRole,
    TextRole,
    Call1Role,
    Call2Role,
    GridRole,
    SelectedRole,
    PeriodStartRole,
    CountryRole
  };

  struct Selection {
    qint64 slotMilliseconds{};
    shdigi::DecodedMessage message;
  };

  explicit DecodeListModel(QObject* parent = nullptr);
  [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  int periodCount() const { return periodCount_; }
  void setCountryLookup(std::function<QString(const QString&, qint64)> lookup);
  void refreshCountries();
  void append(const shdigi::DecodeBatch& batch);
  [[nodiscard]] std::optional<Selection> selectionAt(int row) const;
  void setSelectedRow(int row);
  Q_INVOKABLE void clear();

 signals:
  void countChanged();

 private:
  struct Row {
    qint64 slotMilliseconds{};
    shdigi::DecodedMessage message;
  };
  static constexpr int maximumRows{250};
  std::vector<Row> rows_;
  int selectedRow_{-1};
  int periodCount_{0};
  std::function<QString(const QString&, qint64)> countryLookup_;
};
