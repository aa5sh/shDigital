// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/cw/RationalResampler.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace shdigi::cw {
namespace {

double besselI0(double x) {
  double sum = 1.0;
  double term = 1.0;
  for (int k = 1; k < 50; ++k) {
    term *= (x / (2.0 * k)) * (x / (2.0 * k));
    sum += term;
    if (term < sum * 1e-12) break;
  }
  return sum;
}

}  // namespace

RationalResampler::RationalResampler(const int up, const int down,
                                     const double inputRateHz,
                                     const double cutoffHz,
                                     const double transitionHz,
                                     const double stopbandDb)
    : up_(up), down_(down) {
  if (up < 1 || down < 1 || inputRateHz <= 0 || cutoffHz <= 0 ||
      transitionHz <= 0)
    throw std::invalid_argument("RationalResampler: invalid parameters");
  // The prototype filter runs at the upsampled rate.
  const double rate = inputRateHz * up;
  const double deltaOmega = 2.0 * std::numbers::pi * transitionHz / rate;
  int length = static_cast<int>(std::ceil((stopbandDb - 8.0) / (2.285 * deltaOmega))) + 1;
  // Round up to a whole number of taps per phase.
  tapsPerPhase_ = (length + up - 1) / up;
  length = tapsPerPhase_ * up;
  const double beta = stopbandDb > 50.0 ? 0.1102 * (stopbandDb - 8.7)
                     : stopbandDb >= 21.0 ? 0.5842 * std::pow(stopbandDb - 21.0, 0.4) +
                                                0.07886 * (stopbandDb - 21.0)
                                          : 0.0;
  const double fc = cutoffHz / rate;  // cycles per upsampled sample
  const double center = (length - 1) / 2.0;
  const double i0Beta = besselI0(beta);
  std::vector<double> prototype(static_cast<std::size_t>(length));
  for (int n = 0; n < length; ++n) {
    const double t = n - center;
    const double sinc = t == 0.0 ? 2.0 * fc
                                 : std::sin(2.0 * std::numbers::pi * fc * t) /
                                       (std::numbers::pi * t);
    const double ratio = t / center;
    const double window = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - ratio * ratio))) / i0Beta;
    // Gain of `up` restores the level lost to zero-stuffing.
    prototype[static_cast<std::size_t>(n)] = sinc * window * up;
  }
  taps_.resize(static_cast<std::size_t>(length));
  for (int phase = 0; phase < up; ++phase)
    for (int k = 0; k < tapsPerPhase_; ++k)
      taps_[static_cast<std::size_t>(phase * tapsPerPhase_ + k)] =
          static_cast<float>(prototype[static_cast<std::size_t>(phase + k * up)]);
}

void RationalResampler::reset() {
  history_.clear();
  historyStart_ = 0;
  nextOutput_ = 0;
}

void RationalResampler::process(const std::span<const float> input,
                                std::vector<float>& output) {
  history_.insert(history_.end(), input.begin(), input.end());
  const std::uint64_t available = historyStart_ + history_.size();
  for (;;) {
    const std::uint64_t t = nextOutput_ * static_cast<std::uint64_t>(down_);
    const std::uint64_t base = t / static_cast<std::uint64_t>(up_);
    if (base >= available) break;
    const int phase = static_cast<int>(t % static_cast<std::uint64_t>(up_));
    const float* h = taps_.data() + static_cast<std::size_t>(phase * tapsPerPhase_);
    double acc = 0.0;
    for (int k = 0; k < tapsPerPhase_; ++k) {
      if (base < static_cast<std::uint64_t>(k)) break;
      const std::uint64_t index = base - static_cast<std::uint64_t>(k);
      if (index < historyStart_) break;
      acc += static_cast<double>(h[k]) * history_[static_cast<std::size_t>(index - historyStart_)];
    }
    output.push_back(static_cast<float>(acc));
    ++nextOutput_;
  }
  // Keep only the samples the next output still needs.
  const std::uint64_t nextBase =
      nextOutput_ * static_cast<std::uint64_t>(down_) / static_cast<std::uint64_t>(up_);
  const std::uint64_t keepFrom =
      nextBase >= static_cast<std::uint64_t>(tapsPerPhase_) ? nextBase - tapsPerPhase_ + 1 : 0;
  if (keepFrom > historyStart_) {
    const auto drop = std::min<std::uint64_t>(keepFrom - historyStart_, history_.size());
    history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(drop));
    historyStart_ += drop;
  }
}

}  // namespace shdigi::cw
