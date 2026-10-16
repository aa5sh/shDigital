// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/decoder/NativeDecoder.hpp"

#include <QAbstractListModel>
#include <QSortFilterProxyModel>

#include <optional>
#include <functional>
#include <vector>

class DecodeListModel final : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(QAbstractItemModel* viewModel READ viewModel CONSTANT)
  Q_PROPERTY(bool unworkedOnly READ unworkedOnly WRITE setUnworkedOnly NOTIFY filterChanged)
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
    WorkedTodayRole,
    NewCallRole,
    NewDxccRole,
    AvailableRole,
    SourceRowRole,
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
  struct WorkedStatus { bool today{}, newCall{}, newDxcc{}; };
  void setWorkedLookup(std::function<WorkedStatus(const QString&, const QString&, shdigi::DigitalMode, qint64)> lookup);
  void refreshWorked();
  QAbstractItemModel* viewModel() { return &viewModel_; }
  bool unworkedOnly() const { return unworkedOnly_; }
  void setUnworkedOnly(bool enabled);
  void append(const shdigi::DecodeBatch& batch, const QString& band = {});
  [[nodiscard]] std::optional<Selection> selectionAt(int row) const;
  void setSelectedRow(int row);
  Q_INVOKABLE void clear();

 signals:
  void countChanged();
  void filterChanged();

 private:
  struct Row {
    qint64 slotMilliseconds{};
    shdigi::DecodedMessage message;
    QString band;
    shdigi::DigitalMode mode;
    WorkedStatus worked;
  };
  static constexpr int maximumRows{250};
  std::vector<Row> rows_;
  int selectedRow_{-1};
  int periodCount_{0};
  QSortFilterProxyModel viewModel_;
  bool unworkedOnly_{};
  std::function<WorkedStatus(const QString&, const QString&, shdigi::DigitalMode, qint64)> workedLookup_;
  std::function<QString(const QString&, qint64)> countryLookup_;
};
