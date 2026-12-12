// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/NativeDecoder.hpp"

#include "ShDigiDecoderCore.h"

#include <algorithm>
#include <stdexcept>

namespace shdigi {
namespace {

int nativeMode(const DigitalMode mode) {
  return mode == DigitalMode::ft4 ? SHDIGI_DECODER_MODE_FT4
       : mode == DigitalMode::ft2 ? SHDIGI_DECODER_MODE_FT2
                                  : SHDIGI_DECODER_MODE_FT8;
}

template <std::size_t Size>
std::string fixedString(const char (&value)[Size]) {
  const auto end = std::find(value, value + Size, '\0');
  return {value, end};
}

}  // namespace

NativeDecoder::NativeDecoder() {
  if (shdigi_decoder_abi_version() != SHDIGI_DECODER_ABI_VERSION) {
    throw std::runtime_error("ShDigiDecoderCore ABI mismatch");
  }
}

DecodeBatch NativeDecoder::decode(const DecodeRequest& request) const {
  DecodeBatch batch{.receiver = request.receiver,
                    .windowSequence = request.windowSequence,
                    .slotStartEpochNanoseconds =
                        request.slotStartEpochNanoseconds,
                    .mode = request.mode,
                    .status = 0,
                    .candidatesExamined = 0,
                    .messages = {},
                    .error = {}};
  if (request.receiver.empty() || request.maximumResults == 0 ||
      request.minimumFrequencyHz >= request.maximumFrequencyHz) {
    batch.status = SHDIGI_DECODER_INVALID_ARGUMENT;
    batch.error = "invalid decode request";
    return batch;
  }

  ShDigiWindowDecodeConfig config{};
  batch.status = shdigi_decoder_default_window_decode_config(
      nativeMode(request.mode), &config);
  if (batch.status != SHDIGI_DECODER_OK) {
    batch.error = shdigi_decoder_status_string(batch.status);
    return batch;
  }
  config.minimum_frequency_hz = request.minimumFrequencyHz;
  config.maximum_frequency_hz = request.maximumFrequencyHz;

  std::vector<ShDigiApHypothesis> hypotheses;
  hypotheses.reserve(request.apHypotheses.size());
  for (const auto& source : request.apHypotheses) {
    ShDigiApHypothesis hypothesis{};
    hypothesis.struct_size = sizeof(hypothesis);
    hypothesis.abi_version = SHDIGI_DECODER_ABI_VERSION;
    std::copy(source.payload.begin(), source.payload.end(), hypothesis.payload);
    std::copy(source.known.begin(), source.known.end(), hypothesis.known);
    hypothesis.minimum_frequency_hz = source.minimumFrequencyHz;
    hypothesis.maximum_frequency_hz = source.maximumFrequencyHz;
    hypothesis.maximum_hard_errors = source.maximumHardErrors;
    hypotheses.push_back(hypothesis);
  }
  std::vector<ShDigiA7Entry> a7Entries;
  a7Entries.reserve(request.previousPeriod.size());
  for (const auto& station : request.previousPeriod) {
    if (station.payloads.size() < 2 || station.reportable.size() != station.payloads.size())
      continue;
    ShDigiA7Entry entry{};
    entry.struct_size = sizeof(entry);
    entry.abi_version = SHDIGI_DECODER_ABI_VERSION;
    entry.base_frequency_hz = station.baseFrequencyHz;
    entry.delta_time_seconds = station.deltaTimeSeconds;
    entry.payloads = station.payloads.front().data();  // array<77> is contiguous
    entry.reportable = station.reportable.data();
    entry.payload_count = static_cast<std::uint32_t>(station.payloads.size());
    a7Entries.push_back(entry);
  }
  static_assert(sizeof(std::array<std::uint8_t, 77>) == 77);
  std::vector<ShDigiWindowDecodeResult> nativeResults(request.maximumResults);
  std::uint32_t written = 0;
  batch.status = shdigi_decoder_decode_window_a7_f32(
      request.samples.data(), request.samples.size(), &config,
      hypotheses.empty() ? nullptr : hypotheses.data(), hypotheses.size(),
      sizeof(ShDigiApHypothesis),
      a7Entries.empty() ? nullptr : a7Entries.data(), a7Entries.size(),
      sizeof(ShDigiA7Entry),
      nativeResults.data(), nativeResults.size(),
      sizeof(ShDigiWindowDecodeResult), &written, &batch.candidatesExamined);
  if (batch.status < 0) {
    batch.error = shdigi_decoder_status_string(batch.status);
    return batch;
  }

  batch.messages.reserve(written);
  for (std::uint32_t index = 0; index < written; ++index) {
    const auto& result = nativeResults[index];
    batch.messages.push_back({.text = fixedString(result.text),
                              .call1 = fixedString(result.call1),
                              .call2 = fixedString(result.call2),
                              .grid = fixedString(result.grid),
                              .exchange = fixedString(result.exchange),
                              .frequencyHz = result.center_frequency_hz,
                              .deltaTimeSeconds = result.delta_time_seconds,
                              .estimatedSnrDb = result.estimated_snr_db,
                              .syncScore = result.sync_score,
                              .flags = result.flags,
                              .correctedBits = result.corrected_bits,
                              .reportDb = result.report_db,
                              .messageType = result.message_type, .subtype = result.subtype,
                              .hash1 = result.hash1, .hash2 = result.hash2,
                              .baseFrequencyHz = result.base_frequency_hz});
  }
  return batch;
}

}  // namespace shdigi
