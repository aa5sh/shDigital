// SPDX-License-Identifier: Apache-2.0
#include "DecodeListModel.hpp"

#include <QDateTime>
#include <QTimeZone>

#include <algorithm>

DecodeListModel::DecodeListModel(QObject* parent) : QAbstractListModel(parent) {}

int DecodeListModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant DecodeListModel::data(const QModelIndex& index, const int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) return {};
  const auto& row = rows_[static_cast<std::size_t>(index.row())];
  const auto& message = row.message;
  switch (role) {
    case UtcRole: {
      auto utc = QDateTime::fromMSecsSinceEpoch(row.slotMilliseconds, QTimeZone::UTC)
                     .toString(QStringLiteral("HH:mm:ss"));
      if (row.slotMilliseconds % 1000 != 0)
        utc += QStringLiteral(".%1").arg((row.slotMilliseconds % 1000) / 100);
      return utc;
    }
    case SnrRole: return message.estimatedSnrDb;
    case DeltaTimeRole: return message.deltaTimeSeconds;
    case FrequencyRole: return message.frequencyHz;
    case TextRole: return QString::fromStdString(message.text);
    case Call1Role: return QString::fromStdString(message.call1);
    case Call2Role: return QString::fromStdString(message.call2);
    case GridRole: return QString::fromStdString(message.grid);
    case CountryRole:
      return countryLookup_ ? countryLookup_(QString::fromStdString(message.call2), row.slotMilliseconds) : QString{};
    case SelectedRole: return index.row() == selectedRow_;
    case PeriodStartRole:
      return index.row() == 0 ||
          rows_[static_cast<std::size_t>(index.row() - 1)].slotMilliseconds !=
              row.slotMilliseconds;
    default: return {};
  }
}

QHash<int, QByteArray> DecodeListModel::roleNames() const {
  return {{UtcRole, "utc"},
          {SnrRole, "snr"},
          {DeltaTimeRole, "deltaTime"},
          {FrequencyRole, "frequency"},
          {TextRole, "messageText"},
          {Call1Role, "call1"},
          {Call2Role, "call2"},
          {GridRole, "grid"},
          {SelectedRole, "isSelected"},
          {PeriodStartRole, "periodStart"},
          {CountryRole, "countryName"}};
}

void DecodeListModel::append(const shdigi::DecodeBatch& batch) {
  periodCount_ = static_cast<int>(batch.messages.size());
  emit countChanged();
  if (batch.messages.empty()) return;
  const auto overflow = static_cast<int>(rows_.size() + batch.messages.size()) -
                        maximumRows;
  if (overflow > 0) {
    const auto removeCount = std::min(overflow, rowCount());
    beginRemoveRows({}, 0, removeCount - 1);
    rows_.erase(rows_.begin(), rows_.begin() + removeCount);
    endRemoveRows();
    selectedRow_ = selectedRow_ >= removeCount
        ? selectedRow_ - removeCount : -1;
  }
  const auto first = rowCount();
  const auto last = first + static_cast<int>(batch.messages.size()) - 1;
  beginInsertRows({}, first, last);
  const qint64 slotMilliseconds = batch.slotStartEpochNanoseconds / 1'000'000;
  for (const auto& message : batch.messages)
    rows_.push_back({slotMilliseconds, message});
  endInsertRows();
  emit countChanged();
}

std::optional<DecodeListModel::Selection> DecodeListModel::selectionAt(
    const int row) const {
  if (row < 0 || row >= rowCount()) return std::nullopt;
  const auto& value = rows_[static_cast<std::size_t>(row)];
  return Selection{value.slotMilliseconds, value.message};
}

void DecodeListModel::setSelectedRow(const int row) {
  const int next = row >= 0 && row < rowCount() ? row : -1;
  if (next == selectedRow_) return;
  const int previous = selectedRow_;
  selectedRow_ = next;
  if (previous >= 0)
    emit dataChanged(index(previous), index(previous), {SelectedRole});
  if (selectedRow_ >= 0)
    emit dataChanged(index(selectedRow_), index(selectedRow_), {SelectedRole});
}

void DecodeListModel::clear() {
  periodCount_ = 0;
  emit countChanged();
  if (rows_.empty()) return;
  beginResetModel();
  rows_.clear();
  selectedRow_ = -1;
  endResetModel();
  emit countChanged();
}

void DecodeListModel::setCountryLookup(std::function<QString(const QString&, qint64)> lookup) {
  countryLookup_ = std::move(lookup);
  refreshCountries();
}
void DecodeListModel::refreshCountries() {
  if (rowCount()) emit dataChanged(index(0), index(rowCount() - 1), {CountryRole});
}
