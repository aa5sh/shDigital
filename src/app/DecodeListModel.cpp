// SPDX-License-Identifier: GPL-3.0-or-later
#include "DecodeListModel.hpp"
#include "OperatingAids.hpp"

#include <QDateTime>
#include <QTimeZone>
#include <QRegularExpression>

#include <algorithm>

DecodeListModel::DecodeListModel(QObject* parent) : QAbstractListModel(parent) {
  viewModel_.setSourceModel(this);
  viewModel_.setFilterRole(ListedWhenFilteredRole);
}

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
    case WorkedTodayRole: return row.worked.today;
    case NewCallRole: return row.worked.newCall;
    case NewDxccRole: return row.worked.newDxcc;
    case SourceRowRole: return index.row();
    case TransmittedRole: return row.transmitted;
    case ApDecodedRole: return message.apDecoded();
    case AvailableRole: {
      if (row.transmitted) return false;
      static const QRegularExpression endings(QStringLiteral("(?:^|\\s)(?:RR73|73)$"));
      const auto text = QString::fromStdString(message.text).trimmed();
      return !message.call2.empty() && message.call2.find("...") == std::string::npos && !row.band.isEmpty() && !row.worked.today &&
          (text.startsWith(QStringLiteral("CQ ")) || endings.match(text).hasMatch());
    }
    case ListedWhenFilteredRole:
      return row.transmitted || (!stationCall_.empty() && message.call1 == stationCall_) ||
          data(index, AvailableRole).toBool();
    case NewGridRole: return row.worked.newGrid;
    case BandRole: return row.band;
    case ResolvedGridRole: return row.grid;
    case DistanceKmRole:
    case BearingRole: {
      const auto path = aids::path(homeGrid_, row.grid);
      if (!path) return -1;
      return role == DistanceKmRole ? qRound(path->kilometres) : qRound(path->bearingDegrees) % 360;
    }
    case LotwRole:
      return !row.transmitted && lotwLookup_ && !message.call2.empty() && lotwLookup_(QString::fromStdString(message.call2));
    case HeardRole:
    case HeardTextRole: {
      const auto heard = !row.transmitted && heardLookup_ && !message.call2.empty()
          ? heardLookup_(QString::fromStdString(message.call2), row.band) : std::nullopt;
      if (role == HeardRole)
        return !heard ? QString{} : !heard->snrDb ? QStringLiteral("unknown")
            : *heard->snrDb >= 0 ? QStringLiteral("strong") : *heard->snrDb >= -10 ? QStringLiteral("medium") : QStringLiteral("weak");
      if (!heard) return QString{};
      return QStringLiteral("Heard you%1, %2").arg(
          heard->snrDb ? QStringLiteral(" at %1 dB").arg(*heard->snrDb) : QString{},
          heard->minutesAgo < 1 ? QStringLiteral("just now") : QStringLiteral("%1 min ago").arg(heard->minutesAgo));
    }
    case CountryRole:
      return countryLookup_ && !row.transmitted ? countryLookup_(QString::fromStdString(message.call2), row.slotMilliseconds) : QString{};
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
          {WorkedTodayRole, "workedToday"},
          {NewCallRole, "newCall"},
          {NewDxccRole, "newDxcc"},
          {AvailableRole, "available"},
          {SourceRowRole, "sourceRow"},
          {CountryRole, "countryName"},
          {NewGridRole, "newGrid"},
          {ResolvedGridRole, "resolvedGrid"},
          {DistanceKmRole, "distanceKm"},
          {BearingRole, "bearing"},
          {LotwRole, "lotwUser"},
          {BandRole, "band"},
          {TransmittedRole, "transmitted"},
          {ApDecodedRole, "apDecoded"},
          {HeardRole, "heardMe"},
          {HeardTextRole, "heardMeText"}};
}

DecodeListModel::WorkedStatus DecodeListModel::workedFor(const Row& row) const {
  if (row.transmitted) return {};
  auto worked = workedLookup_ ? workedLookup_(QString::fromStdString(row.message.call2), row.band, row.mode, row.slotMilliseconds) : WorkedStatus{};
  worked.newGrid = newGridLookup_ && row.grid.size() >= 4 && !row.band.isEmpty() &&
                   newGridLookup_(row.grid.left(4), row.band, row.mode);
  return worked;
}

void DecodeListModel::makeRoom(const int count) {
  const auto overflow = rowCount() + count - maximumRows;
  if (overflow <= 0) return;
  const auto removeCount = std::min(overflow, rowCount());
  beginRemoveRows({}, 0, removeCount - 1);
  rows_.erase(rows_.begin(), rows_.begin() + removeCount);
  endRemoveRows();
  selectedRow_ = selectedRow_ >= removeCount ? selectedRow_ - removeCount : -1;
}

int DecodeListModel::insertPosition(const qint64 slotMilliseconds) const {
  auto position = rowCount();
  while (position > 0) {
    const auto& previous = rows_[static_cast<std::size_t>(position - 1)];
    if (!previous.transmitted || previous.slotMilliseconds <= slotMilliseconds) break;
    --position;
  }
  return position;
}

std::vector<DecodeListModel::WorkedStatus> DecodeListModel::append(const shdigi::DecodeBatch& batch, const QString& band) {
  periodCount_ = static_cast<int>(batch.messages.size());
  emit countChanged();
  std::vector<WorkedStatus> statuses;
  if (batch.messages.empty()) return statuses;
  makeRoom(static_cast<int>(batch.messages.size()));
  const qint64 slotMilliseconds = batch.slotStartEpochNanoseconds / 1'000'000;
  const auto first = insertPosition(slotMilliseconds);
  const auto count = static_cast<int>(batch.messages.size());
  std::vector<Row> added;
  added.reserve(batch.messages.size());
  for (const auto& message : batch.messages) {
    Row row{slotMilliseconds, message, band, batch.mode, {}, {}};
    const auto decodedGrid = QString::fromStdString(message.grid).toUpper();
    row.grid = gridResolver_ ? gridResolver_(QString::fromStdString(message.call2), decodedGrid) : decodedGrid;
    row.worked = workedFor(row);
    statuses.push_back(row.worked);
    added.push_back(std::move(row));
  }
  beginInsertRows({}, first, first + count - 1);
  rows_.insert(rows_.begin() + first, std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
  if (selectedRow_ >= first) selectedRow_ += count;
  endInsertRows();
  if (rowCount() > count)
    emit dataChanged(index(0), index(rowCount() - 1), {SourceRowRole, PeriodStartRole});
  emit countChanged();
  return statuses;
}

void DecodeListModel::appendTransmitted(const qint64 slotMilliseconds, const QString& text,
                                        const double audioFrequencyHz, const shdigi::DigitalMode mode,
                                        const QString& band) {
  if (text.trimmed().isEmpty()) return;
  makeRoom(1);
  Row row{slotMilliseconds, {}, band, mode, {}, {}, true};
  row.message.text = text.trimmed().toStdString();
  row.message.frequencyHz = static_cast<float>(audioFrequencyHz);
  const auto position = insertPosition(slotMilliseconds);
  beginInsertRows({}, position, position);
  rows_.insert(rows_.begin() + position, std::move(row));
  if (selectedRow_ >= position) ++selectedRow_;
  endInsertRows();
  if (rowCount() > 1) emit dataChanged(index(0), index(rowCount() - 1), {SourceRowRole, PeriodStartRole});
  emit countChanged();
}

std::optional<DecodeListModel::Selection> DecodeListModel::selectionAt(
    const int row) const {
  if (row < 0 || row >= rowCount()) return std::nullopt;
  const auto& value = rows_[static_cast<std::size_t>(row)];
  if (value.transmitted) return std::nullopt;
  return Selection{value.slotMilliseconds, value.message, value.mode};
}

void DecodeListModel::setSelectedRow(const int row) {
  const int next = row >= 0 && row < rowCount() && !rows_[static_cast<std::size_t>(row)].transmitted ? row : -1;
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

void DecodeListModel::setWorkedLookup(std::function<WorkedStatus(const QString&, const QString&, shdigi::DigitalMode, qint64)> lookup) {
  workedLookup_ = std::move(lookup);
  refreshWorked();
}

void DecodeListModel::refreshWorked() {
  for (auto& row : rows_) row.worked = workedFor(row);
  if (rowCount()) emit dataChanged(index(0), index(rowCount() - 1), {WorkedTodayRole, NewCallRole, NewDxccRole, NewGridRole, AvailableRole, ListedWhenFilteredRole, SourceRowRole});
}

void DecodeListModel::setGridResolver(std::function<QString(const QString&, const QString&)> resolver) {
  gridResolver_ = std::move(resolver);
}

void DecodeListModel::setNewGridLookup(std::function<bool(const QString&, const QString&, shdigi::DigitalMode)> lookup) {
  newGridLookup_ = std::move(lookup);
  refreshWorked();
}

void DecodeListModel::setLotwLookup(std::function<bool(const QString&)> lookup) {
  lotwLookup_ = std::move(lookup);
  refreshLotw();
}

void DecodeListModel::refreshLotw() {
  if (rowCount()) emit dataChanged(index(0), index(rowCount() - 1), {LotwRole});
}

void DecodeListModel::setHeardLookup(std::function<std::optional<Heard>(const QString&, const QString&)> lookup) {
  heardLookup_ = std::move(lookup);
  refreshHeard();
}

void DecodeListModel::refreshHeard() {
  if (rowCount()) emit dataChanged(index(0), index(rowCount() - 1), {HeardRole, HeardTextRole});
}

void DecodeListModel::setHomeGrid(const QString& grid) {
  if (grid == homeGrid_) return;
  homeGrid_ = grid;
  if (rowCount()) emit dataChanged(index(0), index(rowCount() - 1), {DistanceKmRole, BearingRole});
}

void DecodeListModel::setStationCall(const QString& call) {
  const auto normalized = call.trimmed().toUpper().toStdString();
  if (stationCall_ == normalized) return;
  stationCall_ = normalized;
  if (rowCount()) emit dataChanged(index(0), index(rowCount() - 1), {ListedWhenFilteredRole});
}

void DecodeListModel::setUnworkedOnly(bool enabled) {
  if (unworkedOnly_ == enabled) return;
  unworkedOnly_ = enabled;
  viewModel_.setFilterFixedString(enabled ? QStringLiteral("true") : QString{});
  emit filterChanged();
}
