// SPDX-License-Identifier: GPL-3.0-or-later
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
    // What the "unworked only" filter keeps: available stations, our own
    // transmissions, and anything sent to us.
    ListedWhenFilteredRole,
    SourceRowRole,
    CountryRole,
    NewGridRole,
    ResolvedGridRole,
    DistanceKmRole,
    BearingRole,
    LotwRole,
    BandRole,
    TransmittedRole,
    ApDecodedRole,
    HeardRole,
    HeardTextRole
  };

  struct Selection {
    qint64 slotMilliseconds{};
    shdigi::DecodedMessage message;
    shdigi::DigitalMode mode{shdigi::DigitalMode::ft8};
  };

  explicit DecodeListModel(QObject* parent = nullptr);
  [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  int periodCount() const { return periodCount_; }
  void setCountryLookup(std::function<QString(const QString&, qint64)> lookup);
  void refreshCountries();
  struct WorkedStatus { bool today{}, newCall{}, newDxcc{}, newGrid{}; };
  void setWorkedLookup(std::function<WorkedStatus(const QString&, const QString&, shdigi::DigitalMode, qint64)> lookup);
  // Resolves a sender's grid: the decoded grid, else one learned earlier.
  void setGridResolver(std::function<QString(const QString& call, const QString& decodedGrid)> resolver);
  // True when the 4-character grid is not yet worked on this band and mode.
  void setNewGridLookup(std::function<bool(const QString& grid, const QString& band, shdigi::DigitalMode)> lookup);
  void setLotwLookup(std::function<bool(const QString& call)> lookup);
  void setHomeGrid(const QString& grid);
  void setStationCall(const QString& call);
  void refreshLotw();
  // How a station received this one, from PSK Reporter.
  struct Heard { std::optional<int> snrDb; int minutesAgo{}; };
  void setHeardLookup(std::function<std::optional<Heard>(const QString& call, const QString& band)> lookup);
  void refreshHeard();
  void refreshWorked();
  QAbstractItemModel* viewModel() { return &viewModel_; }
  bool unworkedOnly() const { return unworkedOnly_; }
  void setUnworkedOnly(bool enabled);
  // Returns the worked status of each appended message, in batch order.
  std::vector<WorkedStatus> append(const shdigi::DecodeBatch& batch, const QString& band = {});
  // Adds a message this station sent, shown among the decodes in time order.
  void appendTransmitted(qint64 slotMilliseconds, const QString& text, double audioFrequencyHz,
                         shdigi::DigitalMode mode, const QString& band = {});
  // Empty for rows this station transmitted.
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
    QString grid;
    bool transmitted{};
  };
  WorkedStatus workedFor(const Row& row) const;
  // Drops the oldest rows so that count more fit.
  void makeRoom(int count);
  // Rows from a slot arrive after a transmission that started later; they go
  // before such trailing transmitted rows.
  int insertPosition(qint64 slotMilliseconds) const;
  static constexpr int maximumRows{250};
  std::vector<Row> rows_;
  int selectedRow_{-1};
  int periodCount_{0};
  QSortFilterProxyModel viewModel_;
  bool unworkedOnly_{};
  std::function<WorkedStatus(const QString&, const QString&, shdigi::DigitalMode, qint64)> workedLookup_;
  std::function<QString(const QString&, qint64)> countryLookup_;
  std::function<QString(const QString&, const QString&)> gridResolver_;
  std::function<bool(const QString&, const QString&, shdigi::DigitalMode)> newGridLookup_;
  std::function<bool(const QString&)> lotwLookup_;
  std::function<std::optional<Heard>(const QString&, const QString&)> heardLookup_;
  QString homeGrid_;
  std::string stationCall_;
};
