// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace shdigi {

using RadioId = std::string;
using ReceiverId = std::string;

enum class ReceiverRole { main, sub, slice };
enum class TxCalibrationKind { noRfAlcWindow, liveRfMinimumAlc, unsupported };

struct ReceiverDescriptor {
  ReceiverId id;
  std::string label;
  ReceiverRole role{ReceiverRole::main};

  bool operator==(const ReceiverDescriptor&) const = default;
};

struct RadioCapabilities {
  std::vector<ReceiverDescriptor> receivers;
  bool independentReceiverTuning{false};
  bool networkRxAudio{false};
  bool networkTxAudio{false};
  bool serialCat{false};
  bool meters{false};
  bool split{false};
  bool fullDuplex{false};
  bool voxTx{false};
  TxCalibrationKind txCalibration{TxCalibrationKind::unsupported};

  bool localRxAudio{false};
  bool localTxAudio{false};
  int rawSignalMaximum{42};
  int alcReference{7};
  // Raw ALC the radio reports with no ALC action (its own meter reads zero).
  int alcIdle{0};

  [[nodiscard]] bool hasReceiver(const ReceiverId& id) const;
};

}  // namespace shdigi
