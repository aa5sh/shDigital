/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ShDigiDecoderCore.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t read_u16_le(const uint8_t *bytes) {
  return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8u));
}

static uint32_t read_u32_le(const uint8_t *bytes) {
  return (uint32_t)bytes[0] |
         ((uint32_t)bytes[1] << 8u) |
         ((uint32_t)bytes[2] << 16u) |
         ((uint32_t)bytes[3] << 24u);
}

static int read_file(
    const char *path,
    uint8_t **bytes,
    size_t *byte_count) {
  FILE *file;
  long length;
  uint8_t *buffer;

  if (path == NULL || bytes == NULL || byte_count == NULL) {
    return 0;
  }
  file = fopen(path, "rb");
  if (file == NULL) {
    fprintf(stderr, "Could not open %s: %s\n", path, strerror(errno));
    return 0;
  }
  if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) < 0 ||
      fseek(file, 0, SEEK_SET) != 0) {
    fprintf(stderr, "Could not measure %s\n", path);
    fclose(file);
    return 0;
  }
  if ((unsigned long)length > (unsigned long)SIZE_MAX) {
    fprintf(stderr, "%s is too large\n", path);
    fclose(file);
    return 0;
  }
  buffer = (uint8_t *)malloc((size_t)length);
  if (buffer == NULL || fread(buffer, 1u, (size_t)length, file) !=
                            (size_t)length) {
    fprintf(stderr, "Could not read %s\n", path);
    free(buffer);
    fclose(file);
    return 0;
  }
  fclose(file);
  *bytes = buffer;
  *byte_count = (size_t)length;
  return 1;
}

static int decode_pcm16_wav(
    const uint8_t *bytes,
    size_t byte_count,
    float **samples,
    size_t *sample_count) {
  const uint8_t *format = NULL;
  const uint8_t *data = NULL;
  uint32_t format_size = 0u;
  uint32_t data_size = 0u;
  size_t offset = 12u;
  float *converted;
  size_t index;

  if (bytes == NULL || samples == NULL || sample_count == NULL ||
      byte_count < 12u || memcmp(bytes, "RIFF", 4u) != 0 ||
      memcmp(bytes + 8u, "WAVE", 4u) != 0) {
    return 0;
  }
  while (offset <= byte_count - 8u) {
    const uint32_t chunk_size = read_u32_le(bytes + offset + 4u);
    const size_t chunk_data = offset + 8u;
    if ((size_t)chunk_size > byte_count - chunk_data) {
      return 0;
    }
    if (memcmp(bytes + offset, "fmt ", 4u) == 0) {
      format = bytes + chunk_data;
      format_size = chunk_size;
    } else if (memcmp(bytes + offset, "data", 4u) == 0) {
      data = bytes + chunk_data;
      data_size = chunk_size;
    }
    offset = chunk_data + (size_t)chunk_size + (chunk_size & 1u);
    if (offset > byte_count) {
      return 0;
    }
  }
  if (format == NULL || data == NULL || format_size < 16u ||
      read_u16_le(format) != 1u || read_u16_le(format + 2u) != 1u ||
      read_u32_le(format + 4u) != 12000u ||
      read_u16_le(format + 14u) != 16u || (data_size & 1u) != 0u) {
    return 0;
  }
  *sample_count = data_size / 2u;
  converted = (float *)malloc(*sample_count * sizeof(*converted));
  if (converted == NULL) {
    return 0;
  }
  for (index = 0u; index < *sample_count; ++index) {
    const uint16_t encoded = read_u16_le(data + index * 2u);
    const int16_t value = (int16_t)encoded;
    converted[index] = (float)value / 32768.0f;
  }
  *samples = converted;
  return 1;
}

static const char *mode_name(int32_t mode) {
  return mode == SHDIGI_DECODER_MODE_FT4   ? "FT4"
         : mode == SHDIGI_DECODER_MODE_FT2 ? "FT2"
                                           : "FT8";
}

static const char *hypothesis_name(uint32_t hypothesis) {
  static const char *const names[] = {
      "direct",
      "zero-drift-midpoint",
      "time-minus-small",
      "time-plus-small",
      "frequency-minus-small",
      "frequency-plus-small",
      "time-minus-large",
      "time-plus-large",
      "frequency-minus-large",
      "frequency-plus-large",
      "half-drift-midpoint",
      "time-minus-small-frequency-minus-small",
      "time-minus-small-frequency-plus-small",
      "time-plus-small-frequency-minus-small",
      "time-plus-small-frequency-plus-small"};
  return hypothesis < sizeof(names) / sizeof(names[0])
      ? names[hypothesis]
      : "unknown";
}

static void apply_refinement_hypothesis(
    int32_t mode,
    uint32_t hypothesis,
    uint32_t *frame_start,
    float *base_frequency,
    float *drift_hz_per_second) {
  const uint32_t symbol_samples =
      mode == SHDIGI_DECODER_MODE_FT4 ? 576u : 1920u;
  const uint32_t frame_symbol_count =
      mode == SHDIGI_DECODER_MODE_FT4 ? 105u : 79u;
  const float tone_spacing_hz =
      mode == SHDIGI_DECODER_MODE_FT4 ? 12000.0f / 576.0f : 6.25f;
  const uint32_t small_time_offset = symbol_samples / 32u;
  const uint32_t large_time_offset = symbol_samples / 16u;
  const float small_frequency_offset = tone_spacing_hz / 16.0f;
  const float large_frequency_offset = tone_spacing_hz / 8.0f;
  const float frame_midpoint_seconds =
      0.5f * frame_symbol_count * symbol_samples / 12000.0f;
  if (hypothesis == 1u) {
    *base_frequency += *drift_hz_per_second * frame_midpoint_seconds;
    *drift_hz_per_second = 0.0f;
  } else if (hypothesis == 2u && *frame_start >= small_time_offset) {
    *frame_start -= small_time_offset;
  } else if (hypothesis == 3u) {
    *frame_start += small_time_offset;
  } else if (hypothesis == 4u) {
    *base_frequency -= small_frequency_offset;
  } else if (hypothesis == 5u) {
    *base_frequency += small_frequency_offset;
  } else if (hypothesis == 6u && *frame_start >= large_time_offset) {
    *frame_start -= large_time_offset;
  } else if (hypothesis == 7u) {
    *frame_start += large_time_offset;
  } else if (hypothesis == 8u) {
    *base_frequency -= large_frequency_offset;
  } else if (hypothesis == 9u) {
    *base_frequency += large_frequency_offset;
  } else if (hypothesis == 10u) {
    *base_frequency +=
        0.5f * *drift_hz_per_second * frame_midpoint_seconds;
    *drift_hz_per_second *= 0.5f;
  } else if (hypothesis >= 11u && hypothesis <= 14u) {
    if (hypothesis <= 12u && *frame_start >= small_time_offset) {
      *frame_start -= small_time_offset;
    } else if (hypothesis >= 13u) {
      *frame_start += small_time_offset;
    }
    *base_frequency += (hypothesis == 11u || hypothesis == 13u)
        ? -small_frequency_offset
        : small_frequency_offset;
  }
}

static void diagnose_candidates(
    const float *samples,
    size_t sample_count,
    int32_t mode,
    const ShDigiSignalCandidate *candidates,
    uint32_t candidate_count) {
  uint32_t candidate_index;
  for (candidate_index = 0u;
       candidate_index < candidate_count;
       ++candidate_index) {
    const uint32_t hypothesis_count = 15u;
    uint32_t hypothesis;
    for (hypothesis = 0u; hypothesis < hypothesis_count; ++hypothesis) {
      ShDigiDecoderConfig demodulator;
      ShDigiLDPCResult ldpc;
      ShDigiDecodedMessage message;
      float likelihoods[87u * 8u];
      float bit_llrs[174u];
      uint8_t message_bits[91u];
      uint32_t data_symbols = 0u;
      uint32_t tone_count = 0u;
      uint32_t bit_count = 0u;
      uint32_t frame_start = candidates[candidate_index].frame_start_sample;
      float base_frequency = candidates[candidate_index].base_frequency_hz;
      float drift = candidates[candidate_index].drift_hz_per_second;
      int32_t decode_status;
      int32_t unpack_status = SHDIGI_DECODER_INVALID_ARGUMENT;

      apply_refinement_hypothesis(
          mode, hypothesis, &frame_start, &base_frequency, &drift);
      decode_status = shdigi_decoder_default_config(mode, &demodulator);
      if (decode_status == SHDIGI_DECODER_OK) {
        demodulator.frame_start_sample = frame_start;
        decode_status = shdigi_decoder_extract_likelihoods_f32(
            samples,
            sample_count,
            &demodulator,
            base_frequency,
            drift,
            likelihoods,
            sizeof(likelihoods) / sizeof(likelihoods[0]),
            &data_symbols,
            &tone_count);
      }
      if (decode_status == SHDIGI_DECODER_OK) {
        decode_status = shdigi_decoder_likelihoods_to_llr_f32(
            mode,
            likelihoods,
            (size_t)data_symbols * tone_count,
            bit_llrs,
            sizeof(bit_llrs) / sizeof(bit_llrs[0]),
            &bit_count);
      }
      memset(&ldpc, 0, sizeof(ldpc));
      ldpc.struct_size = (uint32_t)sizeof(ldpc);
      if (decode_status == SHDIGI_DECODER_OK) {
        decode_status = shdigi_decoder_decode_ldpc_174_91_f32(
            bit_llrs,
            bit_count,
            50u,
            message_bits,
            sizeof(message_bits),
            &ldpc);
      }
      memset(&message, 0, sizeof(message));
      message.struct_size = (uint32_t)sizeof(message);
      if (decode_status == SHDIGI_DECODER_OK) {
        unpack_status = shdigi_decoder_unpack_message(
            mode, message_bits, sizeof(message_bits), &message);
      }
      fprintf(
          stderr,
          "diagnostic candidate=%u hypothesis=%u name=%s "
          "score=%.4f frame=%u base=%.4f drift=%.4f "
          "decode=%s iterations=%u failed_checks=%u corrected=%u "
          "crc=%u method=%s mean_llr=%.5f min_llr=%.5f "
          "distance=%.5f distance_ratio=%.5f "
          "unpack=%s text=\"%s\"\n",
          candidate_index + 1u,
          hypothesis,
          hypothesis_name(hypothesis),
          (double)candidates[candidate_index].sync_score,
          frame_start,
          (double)base_frequency,
          (double)drift,
          shdigi_decoder_status_string(decode_status),
          ldpc.iterations,
          ldpc.parity_checks_failed,
          ldpc.corrected_bits,
          ldpc.crc_valid,
          ldpc.decode_method == SHDIGI_LDPC_DECODE_ORDERED_STATISTICS
              ? "osd"
              : ldpc.decode_method == SHDIGI_LDPC_DECODE_RELIABILITY_SEARCH
                  ? "deep"
                  : "bp",
          (double)ldpc.mean_absolute_llr,
          (double)ldpc.minimum_absolute_llr,
          (double)ldpc.reliability_distance,
          (double)ldpc.reliability_distance_ratio,
          decode_status == SHDIGI_DECODER_OK
              ? shdigi_decoder_status_string(unpack_status)
              : "not-run",
          unpack_status == SHDIGI_DECODER_OK ? message.text : "");
      if (data_symbols > 0u && tone_count > 0u) {
        uint32_t data_symbol;
        fprintf(
            stderr,
            "diagnostic_tones candidate=%u hypothesis=%u tones=",
            candidate_index + 1u,
            hypothesis);
        for (data_symbol = 0u;
             data_symbol < data_symbols;
             ++data_symbol) {
          uint32_t tone;
          uint32_t strongest_tone = 0u;
          float strongest_likelihood = -1.0f;
          for (tone = 0u; tone < tone_count; ++tone) {
            const float likelihood =
                likelihoods[(size_t)data_symbol * tone_count + tone];
            if (likelihood > strongest_likelihood) {
              strongest_likelihood = likelihood;
              strongest_tone = tone;
            }
          }
          fprintf(stderr, "%u", strongest_tone);
        }
        fprintf(stderr, "\n");
      }
    }
  }
}

int main(int argc, char **argv) {
  const char *path = NULL;
  int32_t mode = SHDIGI_DECODER_MODE_FT8;
  float minimum_frequency_hz = 100.0f;
  float maximum_frequency_hz = 3000.0f;
  float minimum_sync_score = -1.0f;
  uint32_t maximum_candidates = 64u;
  int wsjt_ft8_pipeline = -1;
  int list_candidates = 0;
  int list_soft_tones = 0;
  int diagnose_candidate_attempts = 0;
  int sync8_fallback = 0;
  int bp_candidate_fallback = 0;
  int disable_bp_candidate_fallback = 0;
  int wsjt_ft8_subtraction = 0;
  int wsjt_ft8_residual_passes = 0;
  int disable_wsjt_ft8_residual_passes = 0;
  int legacy_ft8_subtraction = 0;
  uint8_t *wav_bytes = NULL;
  size_t wav_byte_count = 0u;
  float *samples = NULL;
  size_t sample_count = 0u;
  ShDigiWindowDecodeConfig config;
  ShDigiWindowDecodeResult results[64];
  uint32_t results_written = 0u;
  uint32_t candidates_examined = 0u;
  uint32_t index;
  int32_t status;

  for (index = 1u; index < (uint32_t)argc; ++index) {
    if (strcmp(argv[index], "--ft4") == 0) {
      mode = SHDIGI_DECODER_MODE_FT4;
    } else if (strcmp(argv[index], "--ft2") == 0) {
      mode = SHDIGI_DECODER_MODE_FT2;
    } else if (strcmp(argv[index], "--ft8") == 0) {
      mode = SHDIGI_DECODER_MODE_FT8;
    } else if (strcmp(argv[index], "--minimum-frequency") == 0 &&
               index + 1u < (uint32_t)argc) {
      char *end = NULL;
      minimum_frequency_hz = strtof(argv[++index], &end);
      if (end == argv[index] || *end != '\0') {
        path = NULL;
        break;
      }
    } else if (strcmp(argv[index], "--maximum-frequency") == 0 &&
               index + 1u < (uint32_t)argc) {
      char *end = NULL;
      maximum_frequency_hz = strtof(argv[++index], &end);
      if (end == argv[index] || *end != '\0') {
        path = NULL;
        break;
      }
    } else if (strcmp(argv[index], "--minimum-sync-score") == 0 &&
               index + 1u < (uint32_t)argc) {
      char *end = NULL;
      minimum_sync_score = strtof(argv[++index], &end);
      if (end == argv[index] || *end != '\0') {
        path = NULL;
        break;
      }
    } else if (strcmp(argv[index], "--maximum-candidates") == 0 &&
               index + 1u < (uint32_t)argc) {
      char *end = NULL;
      const unsigned long parsed = strtoul(argv[++index], &end, 10);
      if (end == argv[index] || *end != '\0' || parsed == 0ul ||
          parsed > 64ul) {
        path = NULL;
        break;
      }
      maximum_candidates = (uint32_t)parsed;
    } else if (strcmp(argv[index], "--list-candidates") == 0) {
      list_candidates = 1;
    } else if (strcmp(argv[index], "--list-soft-tones") == 0) {
      list_candidates = 1;
      list_soft_tones = 1;
    } else if (strcmp(argv[index], "--diagnose-candidates") == 0) {
      list_candidates = 1;
      diagnose_candidate_attempts = 1;
    } else if (strcmp(argv[index], "--sync8-fallback") == 0) {
      sync8_fallback = 1;
    } else if (strcmp(argv[index], "--bp-candidate-fallback") == 0) {
      bp_candidate_fallback = 1;
    } else if (strcmp(argv[index], "--no-bp-candidate-fallback") == 0) {
      disable_bp_candidate_fallback = 1;
    } else if (strcmp(argv[index], "--wsjtx-ft8-subtraction") == 0) {
      wsjt_ft8_subtraction = 1;
    } else if (strcmp(argv[index], "--wsjtx-ft8-residual-passes") == 0) {
      wsjt_ft8_subtraction = 1;
      wsjt_ft8_residual_passes = 1;
    } else if (strcmp(argv[index],
                      "--no-wsjtx-ft8-residual-passes") == 0) {
      disable_wsjt_ft8_residual_passes = 1;
    } else if (strcmp(argv[index], "--legacy-ft8-subtraction") == 0) {
      legacy_ft8_subtraction = 1;
    } else if (strcmp(argv[index], "--wsjtx-ft8-pipeline") == 0) {
      wsjt_ft8_pipeline = 1;
    } else if (strcmp(argv[index], "--legacy-ft8-pipeline") == 0) {
      wsjt_ft8_pipeline = 0;
    } else if (path == NULL) {
      path = argv[index];
    } else {
      path = NULL;
      break;
    }
  }
  if (path == NULL || minimum_frequency_hz < 0.0f ||
      maximum_frequency_hz <= minimum_frequency_hz ||
      minimum_sync_score > 1.0f ||
      (bp_candidate_fallback && disable_bp_candidate_fallback) ||
      (wsjt_ft8_residual_passes && disable_wsjt_ft8_residual_passes)) {
    fprintf(
        stderr,
        "Usage: %s [--ft4|--ft2|--ft8] [--minimum-frequency Hz] "
        "[--maximum-frequency Hz] [--minimum-sync-score 0..1] "
        "[--maximum-candidates 1..64] [--list-candidates] "
        "[--list-soft-tones] [--diagnose-candidates] "
        "[--sync8-fallback] [--bp-candidate-fallback] "
        "[--no-bp-candidate-fallback] "
        "[--wsjtx-ft8-subtraction] "
        "[--wsjtx-ft8-residual-passes] "
        "[--no-wsjtx-ft8-residual-passes] "
        "[--legacy-ft8-subtraction] "
        "[--wsjtx-ft8-pipeline | --legacy-ft8-pipeline] file.wav\n",
        argv[0]);
    return 2;
  }
  if (!read_file(path, &wav_bytes, &wav_byte_count) ||
      !decode_pcm16_wav(
          wav_bytes, wav_byte_count, &samples, &sample_count)) {
    fprintf(stderr, "%s must be mono 12 kHz 16-bit PCM WAV audio\n", path);
    free(wav_bytes);
    free(samples);
    return 2;
  }
  free(wav_bytes);
  if (list_candidates) {
    ShDigiSearchConfig search;
    ShDigiSignalCandidate candidates[64];
    uint32_t candidates_written = 0u;
    status = shdigi_decoder_default_search_config(mode, &search);
    if (status == SHDIGI_DECODER_OK) {
      search.minimum_frequency_hz = minimum_frequency_hz;
      search.maximum_frequency_hz = maximum_frequency_hz;
      if (minimum_sync_score >= 0.0f) {
        search.minimum_sync_score = minimum_sync_score;
      }
      search.maximum_candidates = maximum_candidates;
      status = shdigi_decoder_search_f32(
          samples,
          sample_count,
          &search,
          candidates,
          64u,
          sizeof(candidates[0]),
          &candidates_written);
    }
    if (status == SHDIGI_DECODER_OK) {
      for (index = 0u; index < candidates_written; ++index) {
        fprintf(
            stderr,
            "candidate %u: score=%.4f dt=%.4f base=%.2f drift=%.3f\n",
            index + 1u,
            (double)candidates[index].sync_score,
            (double)candidates[index].time_offset_seconds,
            (double)candidates[index].base_frequency_hz,
            (double)candidates[index].drift_hz_per_second);
      }
      if (list_soft_tones && candidates_written > 0u) {
        ShDigiDecoderConfig demodulator;
        float likelihoods[58u * 8u];
        uint32_t data_symbols = 0u;
        uint32_t tone_count = 0u;
        status = shdigi_decoder_default_config(mode, &demodulator);
        if (status == SHDIGI_DECODER_OK) {
          demodulator.frame_start_sample = candidates[0].frame_start_sample;
          status = shdigi_decoder_extract_likelihoods_f32(
              samples,
              sample_count,
              &demodulator,
              candidates[0].base_frequency_hz,
              candidates[0].drift_hz_per_second,
              likelihoods,
              sizeof(likelihoods) / sizeof(likelihoods[0]),
              &data_symbols,
              &tone_count);
        }
        if (status == SHDIGI_DECODER_OK) {
          fprintf(stderr, "soft tones: ");
          for (index = 0u; index < data_symbols; ++index) {
            uint32_t tone;
            uint32_t best_tone = 0u;
            float best = -1.0f;
            for (tone = 0u; tone < tone_count; ++tone) {
              const float value = likelihoods[(size_t)index * tone_count + tone];
              if (value > best) {
                best = value;
                best_tone = tone;
              }
            }
            fprintf(stderr, "%u", best_tone);
          }
          fprintf(stderr, "\n");
        }
      }
      if (diagnose_candidate_attempts) {
        diagnose_candidates(
            samples, sample_count, mode, candidates, candidates_written);
      }
    } else if (status != SHDIGI_DECODER_NO_SYNC) {
      fprintf(stderr, "Native candidate search failed with status %d\n", status);
      free(samples);
      return 1;
    }
  }
  memset(results, 0, sizeof(results));
  status = shdigi_decoder_default_window_decode_config(mode, &config);
  if (status == SHDIGI_DECODER_OK) {
    config.minimum_frequency_hz = minimum_frequency_hz;
    config.maximum_frequency_hz = maximum_frequency_hz;
    if (minimum_sync_score >= 0.0f) {
      config.minimum_sync_score = minimum_sync_score;
    }
    config.maximum_candidates = maximum_candidates;
    if (sync8_fallback) {
      config.options |= SHDIGI_WINDOW_OPTION_SYNC8_FALLBACK;
    }
    if (bp_candidate_fallback) {
      config.options |= SHDIGI_WINDOW_OPTION_BP_CANDIDATE_FALLBACK;
    }
    if (disable_bp_candidate_fallback) {
      config.options &= ~SHDIGI_WINDOW_OPTION_BP_CANDIDATE_FALLBACK;
    }
    if (wsjt_ft8_subtraction) {
      config.options |= SHDIGI_WINDOW_OPTION_WSJT_FT8_SUBTRACTION;
    }
    if (wsjt_ft8_residual_passes) {
      config.options |= SHDIGI_WINDOW_OPTION_WSJT_FT8_RESIDUAL_PASSES;
    }
    if (wsjt_ft8_pipeline == 1) {
      config.options |= SHDIGI_WINDOW_OPTION_WSJT_FT8_PIPELINE;
    } else if (wsjt_ft8_pipeline == 0) {
      config.options &= ~(SHDIGI_WINDOW_OPTION_WSJT_FT8_PIPELINE |
                          SHDIGI_WINDOW_OPTION_WSJT_FT4_PIPELINE);
    }
    if (disable_wsjt_ft8_residual_passes) {
      config.options &= ~SHDIGI_WINDOW_OPTION_WSJT_FT8_RESIDUAL_PASSES;
    }
    if (legacy_ft8_subtraction) {
      config.options &= ~(
          SHDIGI_WINDOW_OPTION_WSJT_FT8_SUBTRACTION |
          SHDIGI_WINDOW_OPTION_WSJT_FT8_RESIDUAL_PASSES);
    }
    status = shdigi_decoder_decode_window_f32(
        samples,
        sample_count,
        &config,
        results,
        64u,
        sizeof(results[0]),
        &results_written,
        &candidates_examined);
  }
  free(samples);
  if (status != SHDIGI_DECODER_OK) {
    fprintf(stderr, "Native decode failed with status %d\n", (int)status);
    return 1;
  }
  for (index = 0u; index < results_written; ++index) {
    printf(
        "%s\t%.0f\t%.3f\t%.1f\t%s\t%s\t%s\n",
        mode_name(mode),
        (double)results[index].estimated_snr_db,
        (double)results[index].delta_time_seconds,
        (double)results[index].base_frequency_hz,
        results[index].text,
          (results[index].flags & SHDIGI_MESSAGE_OSD_DECODED) != 0u
              ? "osd"
              : (results[index].flags & SHDIGI_MESSAGE_DEEP_DECODED) != 0u
                  ? "deep"
                  : "bp",
        (results[index].flags & SHDIGI_MESSAGE_WSJT_FT8_RESIDUAL) != 0u
            ? "wsjtx-residual"
        : (results[index].flags & SHDIGI_MESSAGE_WSJT_FT8_SUBTRACTION) != 0u
            ? "wsjtx-sic"
            : (results[index].flags & SHDIGI_MESSAGE_INTERFERENCE_CANCELLED) != 0u
                ? "sic"
        : (results[index].flags & SHDIGI_MESSAGE_SYNC8_FALLBACK) != 0u
                ? "sync8"
            : (results[index].flags &
               SHDIGI_MESSAGE_BP_CANDIDATE_FALLBACK) != 0u
                ? "bp-fallback"
            : (results[index].flags & SHDIGI_MESSAGE_REFINED_DECODED) != 0u
                ? "refined"
                : "direct");
  }
  fprintf(
      stderr,
      "%s native: %u decode(s), %u candidate(s)\n",
      mode_name(mode),
      results_written,
      candidates_examined);
  return 0;
}
