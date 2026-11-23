// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/TxRoute.hpp"

namespace shdigi {

std::optional<TxRouteError> TxRoutePolicy::validate(
    const RadioId& connectedRadio,
    const RadioCapabilities& capabilities,
    const TxRouteIntent& intent,
    const bool transmitting) {
  if (intent.radio != connectedRadio) return TxRouteError::unknownRadio;
  if (!capabilities.hasReceiver(intent.receiver)) {
    return TxRouteError::unknownReceiver;
  }
  if (transmitting) return TxRouteError::routeChangeWhileTransmitting;
  if (intent.dialFrequencyHz == 0) return TxRouteError::invalidDialFrequency;
  if (intent.audioFrequencyHz < 200 || intent.audioFrequencyHz > 2950) {
    return TxRouteError::invalidAudioFrequency;
  }
  return std::nullopt;
}

}  // namespace shdigi
