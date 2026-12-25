/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ShDigiDecoderCore.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(M_PI)
#define M_PI 3.14159265358979323846
#endif

#define TEST_SAMPLE_RATE 12000u

static int expect(int condition, const char *message) {
  if (!condition) {
    fprintf(stderr, "FAIL: %s\n", message);
    return 0;
  }
  return 1;
}

static int bits_from_text(
    const char *text,
    uint8_t *bits,
    size_t expected_count) {
  size_t index;
  if (strlen(text) != expected_count) {
    return 0;
  }
  for (index = 0u; index < expected_count; ++index) {
    if (text[index] != '0' && text[index] != '1') {
      return 0;
    }
    bits[index] = (uint8_t)(text[index] - '0');
  }
  return 1;
}

static void add_symbol(
    float *samples,
    size_t start,
    uint32_t sample_count,
    double frequency_hz,
    double amplitude,
    double *phase) {
  const double phase_step = 2.0 * M_PI * frequency_hz / TEST_SAMPLE_RATE;
  uint32_t index;
  for (index = 0u; index < sample_count; ++index) {
    samples[start + index] += (float)(amplitude * sin(*phase));
    *phase += phase_step;
    if (*phase >= 2.0 * M_PI) {
      *phase -= 2.0 * M_PI;
    }
  }
}

static void add_drifting_symbol(
    float *samples,
    size_t start,
    uint32_t sample_count,
    double frequency_hz,
    double amplitude,
    double drift_hz_per_second,
    size_t frame_sample_offset,
    double *phase) {
  uint32_t index;
  for (index = 0u; index < sample_count; ++index) {
    const double elapsed =
        (double)(frame_sample_offset + index) / TEST_SAMPLE_RATE;
    const double instantaneous_frequency =
        frequency_hz + drift_hz_per_second * elapsed;
    samples[start + index] += (float)(amplitude * sin(*phase));
    *phase += 2.0 * M_PI * instantaneous_frequency / TEST_SAMPLE_RATE;
    if (*phase >= 2.0 * M_PI) {
      *phase -= 2.0 * M_PI;
    } else if (*phase < 0.0) {
      *phase += 2.0 * M_PI;
    }
  }
}

static void add_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const uint8_t costas[7] = {3, 1, 4, 0, 6, 5, 2};
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    uint8_t tone;
    if (symbol <= 6u) {
      tone = costas[symbol];
    } else if (symbol >= 36u && symbol <= 42u) {
      tone = costas[symbol - 36u];
    } else if (symbol >= 72u) {
      tone = costas[symbol - 72u];
    } else {
      tone = (uint8_t)((symbol * 5u + 1u) % 8u);
    }
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_official_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652000000001061111312405074033123140652413557007061626354075614100343140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_nonstandard_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652754000030375710674277520216353140652662747223160364622724625320303140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_dxpedition_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652032247523515133264021134317153140652027407072730041362310127254663140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_free_text_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652000053462320047165360055002453140652172472073462346600704266462703140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_field_day_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652032247523515133264035320405303140652101020166700026554505077720623140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_eu_vhf_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652136651720677300261625143226423140652155033112235664730144677451753140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_rtty_roundup_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652511672416304061147047725374103140652302041622373067735767070645153140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_telemetry_ft8_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const char tones[80] =
      "3140652110453657532367167240056304313140652620633153646703256576437647343140652";
  const uint32_t symbol_samples = 1920u;
  double phase = 0.0;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (uint32_t)(tones[symbol] - '0');
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_ft4_signal(
    float *samples,
    size_t frame_start,
    double base_frequency_hz,
    double amplitude,
    double drift_hz_per_second) {
  static const uint8_t sync_positions[16] = {
      1, 2, 3, 4, 34, 35, 36, 37, 67, 68, 69, 70, 100, 101, 102, 103};
  static const uint8_t sync_tones[16] = {
      0, 1, 3, 2, 1, 0, 2, 3, 2, 3, 1, 0, 3, 2, 0, 1};
  const uint32_t symbol_samples = 576u;
  double phase = 0.0;
  uint32_t sync_index = 0u;
  uint32_t symbol;
  for (symbol = 0u; symbol < 105u; ++symbol) {
    uint8_t tone = (uint8_t)((symbol * 3u + 1u) % 4u);
    if (sync_index < 16u && symbol == sync_positions[sync_index]) {
      tone = sync_tones[sync_index++];
    }
    add_drifting_symbol(
        samples,
        frame_start + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + (12000.0 / 576.0) * tone,
        amplitude,
        drift_hz_per_second,
        (size_t)symbol * symbol_samples,
        &phase);
  }
}

static void add_seeded_deterministic_noise(
    float *samples,
    size_t sample_count,
    double amplitude,
    uint32_t state) {
  size_t index;
  for (index = 0u; index < sample_count; ++index) {
    state = state * 1664525u + 1013904223u;
    samples[index] += (float)(
        amplitude * (2.0 * ((state >> 8u) / 16777215.0) - 1.0));
  }
}

static void add_deterministic_noise(
    float *samples,
    size_t sample_count,
    double amplitude) {
  add_seeded_deterministic_noise(
      samples, sample_count, amplitude, 0x6d2b79f5u);
}

static float *make_ft8_fixture(
    size_t leading_samples,
    double base_frequency_hz,
    size_t *sample_count,
    uint8_t *expected_tones) {
  static const uint8_t costas[7] = {3, 1, 4, 0, 6, 5, 2};
  const uint32_t symbol_samples = 1920u;
  const uint32_t symbol_count = 79u;
  float *samples;
  double phase = 0.0;
  uint32_t symbol;

  *sample_count = leading_samples + (size_t)symbol_samples * symbol_count;
  samples = (float *)calloc(*sample_count, sizeof(float));
  if (samples == NULL) {
    return NULL;
  }
  for (symbol = 0u; symbol < symbol_count; ++symbol) {
    uint8_t tone = 0u;
    if (symbol <= 6u) {
      tone = costas[symbol];
    } else if (symbol >= 36u && symbol <= 42u) {
      tone = costas[symbol - 36u];
    } else if (symbol >= 72u) {
      tone = costas[symbol - 72u];
    } else {
      tone = (uint8_t)((symbol * 5u + 1u) % 8u);
    }
    expected_tones[symbol] = tone;
    add_symbol(
        samples,
        leading_samples + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + 6.25 * tone,
        0.65,
        &phase);
  }
  return samples;
}

static float *make_ft4_fixture(
    size_t leading_samples,
    double base_frequency_hz,
    size_t *sample_count,
    uint8_t *expected_tones) {
  static const uint8_t sync_positions[16] = {
      1, 2, 3, 4, 34, 35, 36, 37, 67, 68, 69, 70, 100, 101, 102, 103};
  static const uint8_t sync_tones[16] = {
      0, 1, 3, 2, 1, 0, 2, 3, 2, 3, 1, 0, 3, 2, 0, 1};
  const uint32_t symbol_samples = 576u;
  const uint32_t symbol_count = 105u;
  float *samples;
  double phase = 0.0;
  uint32_t symbol;
  uint32_t sync_index = 0u;

  *sample_count = leading_samples + (size_t)symbol_samples * symbol_count;
  samples = (float *)calloc(*sample_count, sizeof(float));
  if (samples == NULL) {
    return NULL;
  }
  for (symbol = 0u; symbol < symbol_count; ++symbol) {
    uint8_t tone = (uint8_t)((symbol * 3u + 1u) % 4u);
    if (sync_index < 16u && symbol == sync_positions[sync_index]) {
      tone = sync_tones[sync_index];
      ++sync_index;
    }
    expected_tones[symbol] = tone;
    add_symbol(
        samples,
        leading_samples + (size_t)symbol * symbol_samples,
        symbol_samples,
        base_frequency_hz + (12000.0 / 576.0) * tone,
        0.55,
        &phase);
  }
  return samples;
}

static int test_ft8_sync(void) {
  const size_t leading_samples = 240u;
  size_t sample_count = 0u;
  uint8_t expected_tones[79];
  uint8_t tones[79];
  float confidence[79];
  uint32_t tones_written = 0u;
  float *samples = make_ft8_fixture(
      leading_samples, 1501.3, &sample_count, expected_tones);
  ShDigiDecoderConfig config;
  ShDigiSignalAnalysis analysis;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate FT8 fixture")) {
    return 0;
  }
  status = shdigi_decoder_default_config(SHDIGI_DECODER_MODE_FT8, &config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create FT8 defaults");
  config.minimum_frequency_hz = 1400.0f;
  config.maximum_frequency_hz = 1600.0f;
  config.frame_start_sample = (uint32_t)leading_samples;
  memset(&analysis, 0, sizeof(analysis));
  analysis.struct_size = (uint32_t)sizeof(analysis);
  status = shdigi_decoder_analyze_f32(
      samples, sample_count, &config, &analysis);
  passed &= expect(status == SHDIGI_DECODER_OK, "detect FT8 synchronization");
  passed &= expect(
      fabs(analysis.estimated_base_frequency_hz - 1501.3f) < 0.79f,
      "estimate FT8 base frequency");
  passed &= expect(analysis.sync_score > 0.90f, "strong FT8 sync score");
  passed &= expect(analysis.sync_symbols_tested == 21u, "test 21 FT8 sync symbols");
  status = shdigi_decoder_extract_tones_f32(
      samples,
      sample_count,
      &config,
      analysis.estimated_base_frequency_hz,
      tones,
      confidence,
      sizeof(tones),
      &tones_written);
  passed &= expect(status == SHDIGI_DECODER_OK, "extract FT8 tones");
  passed &= expect(tones_written == 79u, "extract 79 FT8 tones");
  passed &= expect(
      memcmp(tones, expected_tones, sizeof(tones)) == 0,
      "recover every FT8 hard tone");
  passed &= expect(confidence[0] > 0.25f, "report FT8 tone confidence");
  free(samples);
  return passed;
}

static int test_ft4_sync(void) {
  size_t sample_count = 0u;
  uint8_t expected_tones[105];
  uint8_t tones[105];
  float confidence[105];
  uint32_t tones_written = 0u;
  float *samples = make_ft4_fixture(
      0u, 1007.2, &sample_count, expected_tones);
  ShDigiDecoderConfig config;
  ShDigiSignalAnalysis analysis;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate FT4 fixture")) {
    return 0;
  }
  status = shdigi_decoder_default_config(SHDIGI_DECODER_MODE_FT4, &config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create FT4 defaults");
  config.minimum_frequency_hz = 875.0f;
  config.maximum_frequency_hz = 1125.0f;
  memset(&analysis, 0, sizeof(analysis));
  analysis.struct_size = (uint32_t)sizeof(analysis);
  status = shdigi_decoder_analyze_f32(
      samples, sample_count, &config, &analysis);
  passed &= expect(status == SHDIGI_DECODER_OK, "detect FT4 synchronization");
  passed &= expect(
      fabs(analysis.estimated_base_frequency_hz - 1007.2f) < 2.61f,
      "estimate FT4 base frequency");
  passed &= expect(analysis.sync_score > 0.90f, "strong FT4 sync score");
  passed &= expect(analysis.sync_symbols_tested == 16u, "test 16 FT4 sync symbols");
  status = shdigi_decoder_extract_tones_f32(
      samples,
      sample_count,
      &config,
      analysis.estimated_base_frequency_hz,
      tones,
      confidence,
      sizeof(tones),
      &tones_written);
  passed &= expect(status == SHDIGI_DECODER_OK, "extract FT4 tones");
  passed &= expect(tones_written == 105u, "extract 105 FT4 tones");
  passed &= expect(
      memcmp(tones, expected_tones, sizeof(tones)) == 0,
      "recover every FT4 hard tone");
  passed &= expect(confidence[1] > 0.25f, "report FT4 tone confidence");
  free(samples);
  return passed;
}

static int test_rejections(void) {
  float silence[60480];
  ShDigiDecoderConfig config;
  ShDigiSearchConfig search_config;
  ShDigiSignalAnalysis analysis;
  ShDigiSignalCandidate candidate;
  float likelihoods[4];
  uint32_t candidates_written = 0u;
  int32_t status;
  int passed = 1;

  memset(silence, 0, sizeof(silence));
  passed &= expect(
      shdigi_decoder_abi_version() == SHDIGI_DECODER_ABI_VERSION,
      "report decoder ABI version");
  passed &= expect(
      sizeof(ShDigiSearchConfig) == 64u,
      "keep the Xojo search configuration ABI at 64 bytes");
  passed &= expect(
      sizeof(ShDigiSignalCandidate) == 64u,
      "keep the Xojo candidate ABI at 64 bytes");
  passed &= expect(
      shdigi_decoder_data_symbol_count(SHDIGI_DECODER_MODE_FT8) == 58u,
      "report 58 FT8 data symbols");
  passed &= expect(
      shdigi_decoder_data_symbol_count(SHDIGI_DECODER_MODE_FT4) == 87u,
      "report 87 FT4 data symbols");
  status = shdigi_decoder_default_config(SHDIGI_DECODER_MODE_FT4, &config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create rejection-test defaults");
  memset(&analysis, 0, sizeof(analysis));
  analysis.struct_size = (uint32_t)sizeof(analysis);
  status = shdigi_decoder_analyze_f32(
      silence, sizeof(silence) / sizeof(silence[0]), &config, &analysis);
  passed &= expect(status == SHDIGI_DECODER_NO_SIGNAL, "reject silence");

  silence[0] = NAN;
  memset(&analysis, 0, sizeof(analysis));
  analysis.struct_size = (uint32_t)sizeof(analysis);
  status = shdigi_decoder_analyze_f32(
      silence, sizeof(silence) / sizeof(silence[0]), &config, &analysis);
  passed &= expect(status == SHDIGI_DECODER_NONFINITE_SAMPLE, "reject NaN sample");

  memset(&analysis, 0, sizeof(analysis));
  analysis.struct_size = (uint32_t)sizeof(analysis);
  status = shdigi_decoder_analyze_f32(
      silence, 100u, &config, &analysis);
  passed &= expect(status == SHDIGI_DECODER_BUFFER_TOO_SHORT, "reject short buffer");

  memset(silence, 0, sizeof(silence));
  status = shdigi_decoder_default_search_config(
      SHDIGI_DECODER_MODE_FT4, &search_config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create search rejection defaults");
  status = shdigi_decoder_search_f32(
      silence,
      sizeof(silence) / sizeof(silence[0]),
      &search_config,
      &candidate,
      1u,
      sizeof(candidate),
      &candidates_written);
  passed &= expect(status == SHDIGI_DECODER_NO_SIGNAL, "search rejects silence");
  status = shdigi_decoder_search_f32(
      silence,
      sizeof(silence) / sizeof(silence[0]),
      &search_config,
      &candidate,
      1u,
      sizeof(candidate) - 1u,
      &candidates_written);
  passed &= expect(status == SHDIGI_DECODER_INVALID_ARGUMENT, "reject short candidate stride");
  {
    uint32_t data_symbols_written = 0u;
    uint32_t tone_count_written = 0u;
    status = shdigi_decoder_extract_likelihoods_f32(
        silence,
        sizeof(silence) / sizeof(silence[0]),
        &config,
        1000.0f,
        0.0f,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        &data_symbols_written,
        &tone_count_written);
    passed &= expect(
        status == SHDIGI_DECODER_INVALID_ARGUMENT,
        "reject a short likelihood output buffer");
    status = shdigi_decoder_extract_likelihoods_f32(
        silence,
        sizeof(silence) / sizeof(silence[0]),
        &config,
        1000.0f,
        NAN,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        &data_symbols_written,
        &tone_count_written);
    passed &= expect(
        status == SHDIGI_DECODER_INVALID_ARGUMENT,
        "reject non-finite frequency drift");
  }
  return passed;
}

static const ShDigiSignalCandidate *find_candidate(
    const ShDigiSignalCandidate *candidates,
    uint32_t count,
    uint32_t start_sample,
    float base_frequency_hz) {
  const ShDigiSignalCandidate *best = NULL;
  double best_distance = 1.0e30;
  uint32_t index;
  for (index = 0u; index < count; ++index) {
    const double time_distance = fabs(
        (double)candidates[index].frame_start_sample - start_sample) / 240.0;
    const double frequency_distance = fabs(
        candidates[index].base_frequency_hz - base_frequency_hz);
    const double distance = time_distance + frequency_distance;
    if (distance < best_distance) {
      best_distance = distance;
      best = &candidates[index];
    }
  }
  return best;
}

static int is_ft8_sync_symbol(uint32_t symbol) {
  return symbol <= 6u ||
         (symbol >= 36u && symbol <= 42u) ||
         (symbol >= 72u && symbol <= 78u);
}

static int is_ft4_sync_symbol(uint32_t symbol) {
  static const uint8_t positions[16] = {
      1, 2, 3, 4, 34, 35, 36, 37, 67, 68, 69, 70, 100, 101, 102, 103};
  uint32_t index;
  for (index = 0u; index < 16u; ++index) {
    if (positions[index] == symbol) {
      return 1;
    }
  }
  return 0;
}

static uint32_t count_correct_ft8_likelihoods(
    const float *likelihoods,
    double *average_winner) {
  uint32_t data_index = 0u;
  uint32_t correct = 0u;
  uint32_t symbol;
  double winner_sum = 0.0;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    uint32_t tone;
    uint32_t best_tone = 0u;
    float best = -1.0f;
    double row_sum = 0.0;
    const uint32_t expected_tone = (symbol * 5u + 1u) % 8u;
    if (is_ft8_sync_symbol(symbol)) {
      continue;
    }
    for (tone = 0u; tone < 8u; ++tone) {
      const float value = likelihoods[(size_t)data_index * 8u + tone];
      row_sum += value;
      if (value > best) {
        best = value;
        best_tone = tone;
      }
    }
    if (fabs(row_sum - 1.0) > 0.001) {
      return 0u;
    }
    if (best_tone == expected_tone) {
      ++correct;
    }
    winner_sum += best;
    ++data_index;
  }
  *average_winner = winner_sum / data_index;
  return correct;
}

static uint32_t count_correct_ft4_likelihoods(
    const float *likelihoods,
    double *average_winner) {
  uint32_t data_index = 0u;
  uint32_t correct = 0u;
  uint32_t symbol;
  double winner_sum = 0.0;
  for (symbol = 0u; symbol < 105u; ++symbol) {
    uint32_t tone;
    uint32_t best_tone = 0u;
    float best = -1.0f;
    double row_sum = 0.0;
    const uint32_t expected_tone = (symbol * 3u + 1u) % 4u;
    if (symbol == 0u || symbol == 104u || is_ft4_sync_symbol(symbol)) {
      continue;
    }
    for (tone = 0u; tone < 4u; ++tone) {
      const float value = likelihoods[(size_t)data_index * 4u + tone];
      row_sum += value;
      if (value > best) {
        best = value;
        best_tone = tone;
      }
    }
    if (fabs(row_sum - 1.0) > 0.001) {
      return 0u;
    }
    if (best_tone == expected_tone) {
      ++correct;
    }
    winner_sum += best;
    ++data_index;
  }
  *average_winner = winner_sum / data_index;
  return correct;
}

static uint32_t count_correct_ft8_llrs(const float *llrs) {
  static const uint8_t gray_labels[8] = {0u, 1u, 3u, 2u, 6u, 4u, 5u, 7u};
  uint32_t data_index = 0u;
  uint32_t correct = 0u;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    const uint32_t tone = (symbol * 5u + 1u) % 8u;
    uint32_t bit_index;
    if (is_ft8_sync_symbol(symbol)) {
      continue;
    }
    for (bit_index = 0u; bit_index < 3u; ++bit_index) {
      const uint32_t expected =
          (gray_labels[tone] >> (2u - bit_index)) & 1u;
      const uint32_t received =
          llrs[(size_t)data_index * 3u + bit_index] > 0.0f ? 1u : 0u;
      if (received == expected) {
        ++correct;
      }
    }
    ++data_index;
  }
  return correct;
}

static uint32_t count_correct_ft4_llrs(const float *llrs) {
  static const uint8_t gray_labels[4] = {0u, 1u, 3u, 2u};
  uint32_t data_index = 0u;
  uint32_t correct = 0u;
  uint32_t symbol;
  for (symbol = 0u; symbol < 105u; ++symbol) {
    const uint32_t tone = (symbol * 3u + 1u) % 4u;
    uint32_t bit_index;
    if (symbol == 0u || symbol == 104u || is_ft4_sync_symbol(symbol)) {
      continue;
    }
    for (bit_index = 0u; bit_index < 2u; ++bit_index) {
      const uint32_t expected =
          (gray_labels[tone] >> (1u - bit_index)) & 1u;
      const uint32_t received =
          llrs[(size_t)data_index * 2u + bit_index] > 0.0f ? 1u : 0u;
      if (received == expected) {
        ++correct;
      }
    }
    ++data_index;
  }
  return correct;
}

static int test_ft8_overlapping_acquisition(void) {
  const size_t sample_count = 170000u;
  const uint32_t first_start = 3617u;
  const uint32_t second_start = 8953u;
  float *samples = (float *)calloc(sample_count, sizeof(float));
  ShDigiSearchConfig config;
  ShDigiSignalCandidate candidates[8];
  const ShDigiSignalCandidate *first;
  const ShDigiSignalCandidate *second;
  ShDigiDecoderConfig demodulator_config;
  float likelihoods[58u * 8u];
  float bit_llrs[174u];
  uint32_t data_symbols_written = 0u;
  uint32_t tone_count_written = 0u;
  uint32_t bits_written = 0u;
  double average_winner = 0.0;
  uint32_t written = 0u;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate overlapping FT8 fixture")) {
    return 0;
  }
  add_ft8_signal(samples, first_start, 851.4, 0.48, 0.22);
  add_ft8_signal(samples, second_start, 1674.2, 0.29, -0.13);
  add_deterministic_noise(samples, sample_count, 0.08);
  status = shdigi_decoder_default_search_config(
      SHDIGI_DECODER_MODE_FT8, &config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create FT8 search defaults");
  config.minimum_frequency_hz = 700.0f;
  config.maximum_frequency_hz = 1850.0f;
  config.maximum_start_sample = 12000u;
  config.maximum_candidates = 8u;
  status = shdigi_decoder_search_f32(
      samples,
      sample_count,
      &config,
      candidates,
      8u,
      sizeof(candidates[0]),
      &written);
  passed &= expect(status == SHDIGI_DECODER_OK, "acquire overlapping FT8 signals");
  passed &= expect(written >= 2u, "return at least two FT8 candidates");
  first = find_candidate(candidates, written, first_start, 851.4f);
  second = find_candidate(candidates, written, second_start, 1674.2f);
  passed &= expect(
      first != NULL && abs((int)first->frame_start_sample - (int)first_start) <= 120,
      "refine first FT8 start time");
  passed &= expect(
      second != NULL && abs((int)second->frame_start_sample - (int)second_start) <= 120,
      "refine second FT8 start time");
  passed &= expect(
      first != NULL && fabs(first->base_frequency_hz - 851.4f) < 1.5f,
      "refine first FT8 base frequency");
  passed &= expect(
      second != NULL && fabs(second->base_frequency_hz - 1674.2f) < 1.5f,
      "refine second FT8 base frequency");
  passed &= expect(
      first != NULL && fabs(first->drift_hz_per_second - 0.22f) < 0.18f,
      "estimate first FT8 frequency drift");
  passed &= expect(
      second != NULL && fabs(second->drift_hz_per_second + 0.13f) < 0.18f,
      "estimate second FT8 frequency drift");
  status = shdigi_decoder_default_config(
      SHDIGI_DECODER_MODE_FT8, &demodulator_config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create FT8 soft demodulator defaults");
  if (second != NULL) {
    demodulator_config.frame_start_sample = second->frame_start_sample;
    status = shdigi_decoder_extract_likelihoods_f32(
        samples,
        sample_count,
        &demodulator_config,
        second->base_frequency_hz,
        second->drift_hz_per_second,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        &data_symbols_written,
        &tone_count_written);
    passed &= expect(status == SHDIGI_DECODER_OK, "soft-demodulate weaker FT8 signal");
    passed &= expect(data_symbols_written == 58u, "emit 58 FT8 data symbols");
    passed &= expect(tone_count_written == 8u, "emit 8 FT8 likelihoods per symbol");
    passed &= expect(
        count_correct_ft8_likelihoods(likelihoods, &average_winner) >= 56u,
        "rank the correct tone for noisy overlapping FT8 data");
    passed &= expect(
        average_winner > 0.80,
        "retain strong FT8 soft-symbol confidence");
    status = shdigi_decoder_likelihoods_to_llr_f32(
        SHDIGI_DECODER_MODE_FT8,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        bit_llrs,
        sizeof(bit_llrs) / sizeof(bit_llrs[0]),
        &bits_written);
    passed &= expect(status == SHDIGI_DECODER_OK, "demap FT8 likelihoods to bit LLRs");
    passed &= expect(bits_written == 174u, "emit 174 FT8 coded-bit LLRs");
    passed &= expect(
        count_correct_ft8_llrs(bit_llrs) >= 168u,
        "recover noisy overlapping FT8 coded-bit signs");
  }
  free(samples);
  return passed;
}

static int test_ft4_overlapping_acquisition(void) {
  const size_t sample_count = 75000u;
  const uint32_t first_start = 2525u;
  const uint32_t second_start = 8729u;
  float *samples = (float *)calloc(sample_count, sizeof(float));
  ShDigiSearchConfig config;
  ShDigiSignalCandidate candidates[8];
  const ShDigiSignalCandidate *first;
  const ShDigiSignalCandidate *second;
  ShDigiDecoderConfig demodulator_config;
  float likelihoods[87u * 4u];
  float bit_llrs[174u];
  uint32_t data_symbols_written = 0u;
  uint32_t tone_count_written = 0u;
  uint32_t bits_written = 0u;
  double average_winner = 0.0;
  uint32_t written = 0u;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate overlapping FT4 fixture")) {
    return 0;
  }
  add_ft4_signal(samples, first_start, 735.0, 0.50, 0.31);
  add_ft4_signal(samples, second_start, 1888.0, 0.27, -0.24);
  add_deterministic_noise(samples, sample_count, 0.08);
  status = shdigi_decoder_default_search_config(
      SHDIGI_DECODER_MODE_FT4, &config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create FT4 search defaults");
  config.minimum_frequency_hz = 600.0f;
  config.maximum_frequency_hz = 2050.0f;
  config.maximum_start_sample = 12000u;
  config.maximum_candidates = 8u;
  status = shdigi_decoder_search_f32(
      samples,
      sample_count,
      &config,
      candidates,
      8u,
      sizeof(candidates[0]),
      &written);
  passed &= expect(status == SHDIGI_DECODER_OK, "acquire overlapping FT4 signals");
  passed &= expect(written >= 2u, "return at least two FT4 candidates");
  first = find_candidate(candidates, written, first_start, 735.0f);
  second = find_candidate(candidates, written, second_start, 1888.0f);
  passed &= expect(
      first != NULL && abs((int)first->frame_start_sample - (int)first_start) <= 40,
      "refine first FT4 start time");
  passed &= expect(
      second != NULL && abs((int)second->frame_start_sample - (int)second_start) <= 40,
      "refine second FT4 start time");
  passed &= expect(
      first != NULL && fabs(first->base_frequency_hz - 735.0f) < 4.0f,
      "refine first FT4 base frequency");
  passed &= expect(
      second != NULL && fabs(second->base_frequency_hz - 1888.0f) < 4.0f,
      "refine second FT4 base frequency");
  status = shdigi_decoder_default_config(
      SHDIGI_DECODER_MODE_FT4, &demodulator_config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create FT4 soft demodulator defaults");
  if (second != NULL) {
    demodulator_config.frame_start_sample = second->frame_start_sample;
    status = shdigi_decoder_extract_likelihoods_f32(
        samples,
        sample_count,
        &demodulator_config,
        second->base_frequency_hz,
        second->drift_hz_per_second,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        &data_symbols_written,
        &tone_count_written);
    passed &= expect(status == SHDIGI_DECODER_OK, "soft-demodulate weaker FT4 signal");
    passed &= expect(data_symbols_written == 87u, "emit 87 FT4 data symbols");
    passed &= expect(tone_count_written == 4u, "emit 4 FT4 likelihoods per symbol");
    passed &= expect(
        count_correct_ft4_likelihoods(likelihoods, &average_winner) >= 84u,
        "rank the correct tone for noisy overlapping FT4 data");
    passed &= expect(
        average_winner > 0.80,
        "retain strong FT4 soft-symbol confidence");
    status = shdigi_decoder_likelihoods_to_llr_f32(
        SHDIGI_DECODER_MODE_FT4,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        bit_llrs,
        sizeof(bit_llrs) / sizeof(bit_llrs[0]),
        &bits_written);
    passed &= expect(status == SHDIGI_DECODER_OK, "demap FT4 likelihoods to bit LLRs");
    passed &= expect(bits_written == 174u, "emit 174 FT4 coded-bit LLRs");
    passed &= expect(
        count_correct_ft4_llrs(bit_llrs) >= 168u,
        "recover noisy overlapping FT4 coded-bit signs");
  }
  free(samples);
  return passed;
}

static int test_acquisition_rejects_noise(void) {
  const size_t sample_count = 170000u;
  float *samples = (float *)calloc(sample_count, sizeof(float));
  ShDigiSearchConfig config;
  ShDigiSignalCandidate candidates[4];
  uint32_t written = 0u;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate noise-only fixture")) {
    return 0;
  }
  add_deterministic_noise(samples, sample_count, 0.10);
  status = shdigi_decoder_default_search_config(
      SHDIGI_DECODER_MODE_FT8, &config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create noise search defaults");
  passed &= expect(fabs(config.minimum_sync_score - 0.15f) < 0.001f,
                   "use validated weak-signal FT8 sync threshold");
  config.minimum_frequency_hz = 700.0f;
  config.maximum_frequency_hz = 1850.0f;
  config.maximum_start_sample = 12000u;
  config.maximum_candidates = 4u;
  status = shdigi_decoder_search_f32(
      samples,
      sample_count,
      &config,
      candidates,
      4u,
      sizeof(candidates[0]),
      &written);
  passed &= expect(status == SHDIGI_DECODER_NO_SYNC, "reject broadband noise");
  passed &= expect(written == 0u, "return no noise-only candidates");
  status = shdigi_decoder_default_search_config(
      SHDIGI_DECODER_MODE_FT4, &config);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       fabs(config.minimum_sync_score - 0.30f) < 0.001f,
                   "retain independent FT4 sync threshold");
  free(samples);
  return passed;
}

static int test_gray_demap(void) {
  static const uint8_t ft8_gray_labels[8] = {0u, 1u, 3u, 2u, 6u, 4u, 5u, 7u};
  static const uint8_t ft4_gray_labels[4] = {0u, 1u, 3u, 2u};
  float ft8_likelihoods[58u * 8u];
  float ft4_likelihoods[87u * 4u];
  float llrs[174u];
  uint32_t bits_written = 0u;
  uint32_t symbol;
  int32_t status;
  int passed = 1;

  memset(ft8_likelihoods, 0, sizeof(ft8_likelihoods));
  for (symbol = 0u; symbol < 58u; ++symbol) {
    ft8_likelihoods[(size_t)symbol * 8u + symbol % 8u] = 1.0f;
  }
  status = shdigi_decoder_likelihoods_to_llr_f32(
      SHDIGI_DECODER_MODE_FT8,
      ft8_likelihoods,
      sizeof(ft8_likelihoods) / sizeof(ft8_likelihoods[0]),
      llrs,
      sizeof(llrs) / sizeof(llrs[0]),
      &bits_written);
  passed &= expect(status == SHDIGI_DECODER_OK, "convert all FT8 Gray labels");
  passed &= expect(bits_written == 174u, "write every FT8 Gray-label bit");
  for (symbol = 0u; symbol < 58u; ++symbol) {
    uint32_t bit_index;
    const uint8_t label = ft8_gray_labels[symbol % 8u];
    for (bit_index = 0u; bit_index < 3u; ++bit_index) {
      const int expected_one = ((label >> (2u - bit_index)) & 1u) != 0u;
      passed &= expect(
          (llrs[(size_t)symbol * 3u + bit_index] > 0.0f) == expected_one,
          "preserve FT8 Gray-label bit order and polarity");
    }
  }

  memset(ft4_likelihoods, 0, sizeof(ft4_likelihoods));
  for (symbol = 0u; symbol < 87u; ++symbol) {
    ft4_likelihoods[(size_t)symbol * 4u + symbol % 4u] = 1.0f;
  }
  status = shdigi_decoder_likelihoods_to_llr_f32(
      SHDIGI_DECODER_MODE_FT4,
      ft4_likelihoods,
      sizeof(ft4_likelihoods) / sizeof(ft4_likelihoods[0]),
      llrs,
      sizeof(llrs) / sizeof(llrs[0]),
      &bits_written);
  passed &= expect(status == SHDIGI_DECODER_OK, "convert all FT4 Gray labels");
  passed &= expect(bits_written == 174u, "write every FT4 Gray-label bit");
  for (symbol = 0u; symbol < 87u; ++symbol) {
    uint32_t bit_index;
    const uint8_t label = ft4_gray_labels[symbol % 4u];
    for (bit_index = 0u; bit_index < 2u; ++bit_index) {
      const int expected_one = ((label >> (1u - bit_index)) & 1u) != 0u;
      passed &= expect(
          (llrs[(size_t)symbol * 2u + bit_index] > 0.0f) == expected_one,
          "preserve FT4 Gray-label bit order and polarity");
    }
  }

  ft4_likelihoods[0] = NAN;
  status = shdigi_decoder_likelihoods_to_llr_f32(
      SHDIGI_DECODER_MODE_FT4,
      ft4_likelihoods,
      sizeof(ft4_likelihoods) / sizeof(ft4_likelihoods[0]),
      llrs,
      sizeof(llrs) / sizeof(llrs[0]),
      &bits_written);
  passed &= expect(status == SHDIGI_DECODER_INVALID_ARGUMENT, "reject NaN likelihoods");
  return passed;
}

static void official_ft8_codeword(uint8_t *codeword) {
  static const char tones[80] =
      "3140652000000001061111312405074033123140652413557007061626354075614100343140652";
  static const uint8_t gray_labels[8] = {0u, 1u, 3u, 2u, 6u, 4u, 5u, 7u};
  uint32_t output = 0u;
  uint32_t symbol;
  for (symbol = 0u; symbol < 79u; ++symbol) {
    uint8_t label;
    if (is_ft8_sync_symbol(symbol)) {
      continue;
    }
    label = gray_labels[(uint32_t)(tones[symbol] - '0')];
    codeword[output++] = (uint8_t)((label >> 2u) & 1u);
    codeword[output++] = (uint8_t)((label >> 1u) & 1u);
    codeword[output++] = (uint8_t)(label & 1u);
  }
}

static int test_ldpc_and_crc(void) {
  static const uint32_t error_positions[6] = {5u, 23u, 41u, 77u, 110u, 150u};
  static const uint32_t deep_error_positions[20] = {
      1u, 7u, 14u, 22u, 31u, 39u, 48u, 57u, 66u, 75u,
      84u, 93u, 102u, 111u, 120u, 129u, 138u, 147u, 156u, 165u};
  uint8_t codeword[174];
  uint8_t message[91];
  float llrs[174];
  ShDigiLDPCResult result;
  uint32_t noise_state = 0x42c0ffeeu;
  uint32_t index;
  int32_t status;
  int passed = 1;

  passed &= expect(
      sizeof(ShDigiLDPCResult) == 48u,
      "keep the Xojo LDPC result ABI at 48 bytes");
  official_ft8_codeword(codeword);
  status = shdigi_decoder_validate_crc14(codeword, 91u);
  passed &= expect(status == SHDIGI_DECODER_OK, "validate official FT8 CRC-14");
  codeword[0] ^= 1u;
  status = shdigi_decoder_validate_crc14(codeword, 91u);
  passed &= expect(status == SHDIGI_DECODER_CRC_FAILED, "reject a corrupted FT8 CRC payload");
  codeword[0] ^= 1u;

  for (index = 0u; index < 174u; ++index) {
    llrs[index] = codeword[index] != 0u ? 6.0f : -6.0f;
  }
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_decode_ldpc_174_91_f32(
      llrs, 174u, 50u, message, sizeof(message), &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "decode a clean official FT8 codeword");
  passed &= expect(result.parity_checks_failed == 0u, "satisfy all 83 LDPC checks");
  passed &= expect(result.crc_valid == 1u, "retain valid CRC after LDPC decode");
  passed &= expect(result.corrected_bits == 0u, "leave a clean LDPC codeword unchanged");
  passed &= expect(result.iterations == 0u,
                   "accept a clean LDPC codeword before the first BP update");
  passed &= expect(memcmp(message, codeword, 91u) == 0, "recover the 91 systematic bits");

  for (index = 0u; index < 6u; ++index) {
    const uint32_t position = error_positions[index];
    llrs[position] = codeword[position] != 0u ? -0.75f : 0.75f;
  }
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_decode_ldpc_174_91_f32(
      llrs, 174u, 50u, message, sizeof(message), &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "correct six unreliable coded-bit errors");
  passed &= expect(result.corrected_bits >= 6u, "report corrected LDPC hard decisions");
  passed &= expect(result.iterations > 0u, "iterate belief propagation for corrupt input");
  passed &= expect(
      result.decode_method == SHDIGI_LDPC_DECODE_BELIEF_PROPAGATION,
      "identify iterative LDPC recovery as belief propagation");
  passed &= expect(memcmp(message, codeword, 91u) == 0, "recover message after LDPC correction");

  for (index = 0u; index < 174u; ++index) {
    llrs[index] = codeword[index] != 0u ? 6.0f : -6.0f;
  }
  for (index = 0u; index < 20u; ++index) {
    const uint32_t position = deep_error_positions[index];
    llrs[position] = codeword[position] != 0u ? -1.5f : 1.5f;
  }
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_decode_ldpc_174_91_f32(
      llrs, 174u, 1u, message, sizeof(message), &result);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "recover a BP-resistant codeword with reliability search");
  passed &= expect(
      result.decode_method == SHDIGI_LDPC_DECODE_RELIABILITY_SEARCH,
      "identify reliability-search recovery in the LDPC result");
  passed &= expect(
      result.reliability_distance > 0.0f &&
          result.reliability_distance_ratio > 0.0f &&
          result.reliability_distance_ratio <= 0.34f,
      "report the accepted reliability-search channel distance");
  passed &= expect(memcmp(message, codeword, 91u) == 0,
                   "return the original systematic bits after deep decoding");

  for (index = 0u; index < 174u; ++index) {
    const float magnitude = 0.10f +
        (float)((noise_state >> 8u) & 0xffu) / 255.0f;
    noise_state = noise_state * 1664525u + 1013904223u;
    llrs[index] = (noise_state & 1u) != 0u ? magnitude : -magnitude;
  }
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_decode_ldpc_174_91_f32(
      llrs, 174u, 1u, message, sizeof(message), &result);
  passed &= expect(status == SHDIGI_DECODER_LDPC_FAILED,
                   "reject a deterministic noise vector after bounded search");
  return passed;
}

static int test_standard_message_unpacking(void) {
  static const char cq_pota[92] =
      "0000000001001111111011101111000001001101111011110001101010001000010101100100101111110010101";
  static const char acknowledged_report[92] =
      "0000100110111101111000110101000001100001010010011101110000111111101010100100101000110001110";
  static const char rrr[92] =
      "0000100110111101111000110101000001100001010010011101110000011111101001001000101011111000000";
  static const char rr73[92] =
      "0000100110111101111000110101000001100001010010011101110000011111100111010100100111010010001";
  static const char seventy_three[92] =
      "0000100110111101111000110101000001100001010010011101110000011111101001010000110101111000011";
  static const char suffix_r[92] =
      "0000100110111101111000110101100001100001010010011101110001001000010101100100100000110000010";
  static const char suffix_p[92] =
      "0000100110111101111000110101100001100001010010011101110001001000010101100101010111001001001";
  static const char dxpedition_negative[92] =
      "00001001101111011110001101010000110000101001001110111000001100100101011001000"
      "11110011000000";
  static const char dxpedition_positive[92] =
      "00001010011011101111100011010000110000001001000000000111100100111110101001000"
      "00101101001100";
  static const char free_text[92] =
      "00000000000010001011010101101001100000011011100110110001010100000010010000000"
      "00111101000011";
  static const char free_text_symbols[92] =
      "01100011111011011100111011100010101001001010111000000111111101010000000000000"
      "11111110001011";
  static const char free_text_punctuation[92] =
      "00000010010111001100011010011100001101010101011000000100010011111011100000000"
      "10111001000101";
  static const char telemetry_short[92] =
      "00000000000000000000000000000000000000000000000000000000000000000000001101000"
      "10011011111010";
  static const char telemetry_letters[92] =
      "00000000000000000000000000000000000000000000000101010111100110111101111101000"
      "10001000100000";
  static const char telemetry_example[92] =
      "00100100011010001010110011110001001101010111100110111101111000000010010101000"
      "01100100011010";
  static const char telemetry_maximum[92] =
      "11111111111111111111111111111111111111111111111111111111111111111111111101000"
      "01001100000101";
  static const char field_day_low[92] =
      "00001001101111011110001101010000110000101001001110111000001010001001100011000"
      "01000100000010";
  static const char field_day_high[92] =
      "00001100001010010011101110000000100110111101111000110101100000010001011100000"
      "10100000100100";
  static const char field_day_low_boundary[92] =
      "00001001101111011110001101010000110000101001001110111000111111011010011011000"
      "00000110100110";
  static const char field_day_high_boundary[92] =
      "00001100001010010011101110000000100110111101111000110101011111011010100100000"
      "10000000000010";
  static const char eu_vhf[92] =
      "00101010110110000111101100010111111101000000001110100110101110000111001001101"
      "11011100110011";
  static const char eu_vhf_minimum[92] =
      "00101010110110000111101100010111110000000000000010000000000000000000000000101"
      "00110001011100";
  static const char eu_vhf_maximum[92] =
      "00101010110110000111101100010111111111111111111111000111001100001111111111101"
      "01111000010111";
  static const char rtty_roundup[92] =
      "10000100110111101111000110101000011000010100100111011100011011111101110001011"
      "11100010000100";
  static const char rtty_serial_minimum[92] =
      "00000100110111101111000110101000011000010100100111011100000000000000000001011"
      "01010011100011";
  static const char rtty_serial_maximum[92] =
      "00000100110111101111000110101000011000010100100111011100001111111100111111011"
      "11000111110010";
  static const char rtty_state_first[92] =
      "00000100110111101111000110101000011000010100100111011100000001111101000001011"
      "00001100101010";
  static const char rtty_state_last[92] =
      "00000100110111101111000110101000011000010100100111011100001111111110000001011"
      "00100001101110";
  static const char rtty_province[92] =
      "00000100110111101111000110101000011000010100100111011100001011111110000000011"
      "11001010010111";
  static const char nonstandard_cq[92] =
      "11110011000000000000001000001011110011100100010111111001111111110001100001100"
      "11010101001011";
  static const char nonstandard_rrr[92] =
      "10010011111000000000001000001011110011100100010111111001111111110001100010100"
      "01101000011110";
  static const char nonstandard_rr73[92] =
      "10010011111000000000001000001011110011100100010111111001111111110001100100100"
      "10011000011101";
  static const char nonstandard_hashed_second[92] =
      "10010011111000000000001000001011110011100100010111111001111111110001101100100"
      "01000101001110";
  static const char nonstandard_73[92] =
      "10010011111000000000001000001011110011100100010111111001111111110001100110100"
      "11001000011100";
  static const char ft4_standard[92] =
      "0100001111100011011010101110010011010001110000111010010101011101111010000110000000000110111";
  uint8_t bits[91];
  ShDigiDecodedMessage result;
  int32_t status;
  int passed = 1;

  passed &= expect(
      sizeof(ShDigiDecodedMessage) == 160u,
      "keep the Xojo decoded-message ABI at 160 bytes");

  passed &= expect(bits_from_text(free_text, bits, 91u),
                   "load official free-text vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "unpack type-0.0 free-text message");
  passed &= expect(strcmp(result.text, "HELLO WORLD") == 0,
                   "decode padded base-42 free text");
  passed &= expect(result.message_type == 0u && result.subtype == 0u,
                   "return free-text wire type and subtype");

  passed &= expect(bits_from_text(free_text_symbols, bits, 91u),
                   "load free-text spaces and digits vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "TNX BOB 73 GL") == 0,
                   "decode all thirteen free-text positions");

  passed &= expect(bits_from_text(free_text_punctuation, bits, 91u),
                   "load free-text punctuation vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "TEST+-./? 73") == 0,
                   "decode the complete free-text punctuation alphabet");

  passed &= expect(bits_from_text(telemetry_short, bits, 91u),
                   "load short telemetry vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "1") == 0 &&
                       result.message_type == 0u && result.subtype == 5u,
                   "decode short type-0.5 telemetry without leading zeros");

  passed &= expect(bits_from_text(telemetry_letters, bits, 91u),
                   "load hexadecimal telemetry vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "ABCDEF") == 0,
                   "decode uppercase hexadecimal telemetry digits");

  passed &= expect(bits_from_text(telemetry_example, bits, 91u),
                   "load published telemetry example vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "123456789ABCDEF012") == 0,
                   "decode all eighteen telemetry positions");

  passed &= expect(bits_from_text(telemetry_maximum, bits, 91u),
                   "load maximum telemetry vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "7FFFFFFFFFFFFFFFFF") == 0,
                   "decode the complete 71-bit telemetry range");

  passed &= expect(bits_from_text(field_day_low, bits, 91u),
                   "load subtype-0.3 Field Day vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "K1ABC W9XYZ 6A WI") == 0,
                   "unpack low-transmitter Field Day exchange");
  passed &= expect(result.subtype == 3u &&
                       strcmp(result.exchange, "6A WI") == 0,
                   "return subtype-0.3 exchange fields");

  passed &= expect(bits_from_text(field_day_high, bits, 91u),
                   "load subtype-0.4 Field Day vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "W9XYZ K1ABC R 17B EMA") == 0,
                   "unpack acknowledged high-transmitter Field Day exchange");
  passed &= expect(result.subtype == 4u &&
                       (result.flags & SHDIGI_MESSAGE_ACKNOWLEDGED) != 0u,
                   "return subtype-0.4 acknowledgment");

  passed &= expect(bits_from_text(field_day_low_boundary, bits, 91u),
                   "load subtype-0.3 boundary vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "K1ABC W9XYZ R 16F WY") == 0,
                   "decode subtype-0.3 count, class, and section boundaries");

  passed &= expect(bits_from_text(field_day_high_boundary, bits, 91u),
                   "load subtype-0.4 boundary vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "W9XYZ K1ABC 32F DX") == 0,
                   "decode subtype-0.4 maximum count and DX section");

  passed &= expect(bits_from_text(eu_vhf, bits, 91u),
                   "load type-5 EU VHF vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text,
                              "<...> <...> R 570007 JO22DB") == 0,
                   "unpack acknowledged type-5 EU VHF exchange");
  passed &= expect(result.message_type == 5u &&
                       result.hash1 == 685u && result.hash2 == 2223199u,
                   "return mixed-width EU VHF callsign hashes");
  passed &= expect(strcmp(result.exchange, "570007") == 0 &&
                       strcmp(result.grid, "JO22DB") == 0 &&
                       (result.flags & (SHDIGI_MESSAGE_CALL1_HASHED |
                                        SHDIGI_MESSAGE_CALL2_HASHED |
                                        SHDIGI_MESSAGE_ACKNOWLEDGED |
                                        SHDIGI_MESSAGE_HAS_GRID)) ==
                           (SHDIGI_MESSAGE_CALL1_HASHED |
                            SHDIGI_MESSAGE_CALL2_HASHED |
                            SHDIGI_MESSAGE_ACKNOWLEDGED |
                            SHDIGI_MESSAGE_HAS_GRID),
                   "return structured EU VHF fields");

  passed &= expect(bits_from_text(eu_vhf_minimum, bits, 91u),
                   "load minimum EU VHF vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text,
                              "<...> <...> 520001 AA00AA") == 0,
                   "decode minimum report, serial, and six-character grid");

  passed &= expect(bits_from_text(eu_vhf_maximum, bits, 91u),
                   "load maximum EU VHF vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text,
                              "<...> <...> R 592047 RR99XX") == 0,
                   "decode maximum report, serial, and six-character grid");

  passed &= expect(bits_from_text(rtty_roundup, bits, 91u),
                   "load type-3 RTTY Roundup vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text,
                              "TU; K1ABC W9XYZ R 579 WI") == 0,
                   "unpack complete RTTY Roundup exchange");
  passed &= expect(result.message_type == 3u &&
                       strcmp(result.exchange, "579 WI") == 0 &&
                       (result.flags & (SHDIGI_MESSAGE_THANK_YOU |
                                        SHDIGI_MESSAGE_ACKNOWLEDGED)) ==
                           (SHDIGI_MESSAGE_THANK_YOU |
                            SHDIGI_MESSAGE_ACKNOWLEDGED),
                   "return structured RTTY control fields");

  passed &= expect(bits_from_text(rtty_serial_minimum, bits, 91u),
                   "load minimum RTTY serial vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "K1ABC W9XYZ 529 0001") == 0,
                   "decode minimum RTTY report and serial");

  passed &= expect(bits_from_text(rtty_serial_maximum, bits, 91u),
                   "load maximum RTTY serial vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "K1ABC W9XYZ 599 7999") == 0,
                   "decode maximum RTTY report and serial");

  passed &= expect(bits_from_text(rtty_state_first, bits, 91u),
                   "load first RTTY state vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "K1ABC W9XYZ 529 AL") == 0,
                   "decode first RTTY state code");

  passed &= expect(bits_from_text(rtty_state_last, bits, 91u),
                   "load final RTTY state vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "K1ABC W9XYZ 599 DC") == 0,
                   "decode final RTTY state code");

  passed &= expect(bits_from_text(rtty_province, bits, 91u),
                   "load RTTY province vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.text, "K1ABC W9XYZ 579 PEI") == 0,
                   "decode multi-character Canadian province code");

  passed &= expect(bits_from_text(cq_pota, bits, 91u), "load official CQ POTA vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack official CQ modifier vector");
  passed &= expect(strcmp(result.text, "CQ POTA K1ABC EN37") == 0, "format CQ POTA message");
  passed &= expect(strcmp(result.call1, "CQ POTA") == 0, "return CQ modifier field");
  passed &= expect(strcmp(result.call2, "K1ABC") == 0, "decode standard callsign");
  passed &= expect(strcmp(result.grid, "EN37") == 0, "decode Maidenhead grid");
  passed &= expect((result.flags & SHDIGI_MESSAGE_HAS_GRID) != 0u, "flag decoded grid");

  passed &= expect(
      bits_from_text(acknowledged_report, bits, 91u),
      "load official acknowledged-report vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack acknowledged report");
  passed &= expect(strcmp(result.text, "K1ABC W9XYZ R-10") == 0, "format R-prefixed report");
  passed &= expect(result.report_db == -10, "return numeric report value");
  passed &= expect(
      (result.flags & (SHDIGI_MESSAGE_ACKNOWLEDGED | SHDIGI_MESSAGE_HAS_REPORT)) ==
          (SHDIGI_MESSAGE_ACKNOWLEDGED | SHDIGI_MESSAGE_HAS_REPORT),
      "flag acknowledged numeric report");

  passed &= expect(bits_from_text(rrr, bits, 91u), "load official RRR vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK && strcmp(result.exchange, "RRR") == 0,
                   "unpack RRR acknowledgment");

  passed &= expect(bits_from_text(rr73, bits, 91u), "load official RR73 vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK && strcmp(result.exchange, "RR73") == 0,
                   "treat reserved 32373 value as RR73, not a grid");

  passed &= expect(bits_from_text(seventy_three, bits, 91u), "load official 73 vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK && strcmp(result.exchange, "73") == 0,
                   "unpack 73 signoff");

  passed &= expect(bits_from_text(suffix_r, bits, 91u), "load official /R vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack type-1 suffixes");
  passed &= expect(strcmp(result.text, "K1ABC/R W9XYZ/R EN37") == 0, "format /R callsigns");
  passed &= expect(result.message_type == 1u, "return type-1 wire identifier");

  passed &= expect(bits_from_text(suffix_p, bits, 91u), "load official /P vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack type-2 suffixes");
  passed &= expect(strcmp(result.text, "K1ABC/P W9XYZ/P EN37") == 0, "format /P callsigns");
  passed &= expect(result.message_type == 2u, "return type-2 wire identifier");

  passed &= expect(bits_from_text(dxpedition_negative, bits, 91u),
                   "load official DXpedition vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack type-0.1 DXpedition message");
  passed &= expect(strcmp(result.text, "K1ABC RR73; W9XYZ <...> -08") == 0,
                   "format unresolved DXpedition compound message");
  passed &= expect(result.message_type == 0u && result.subtype == 1u,
                   "return DXpedition wire type and subtype");
  passed &= expect(result.hash2 == 201u &&
                       (result.flags & SHDIGI_MESSAGE_THIRD_CALL_HASHED) != 0u,
                   "return 10-bit fox callsign hash");
  passed &= expect(result.report_db == -8 &&
                       (result.flags & SHDIGI_MESSAGE_HAS_REPORT) != 0u,
                   "return DXpedition negative report");

  passed &= expect(bits_from_text(dxpedition_positive, bits, 91u),
                   "load official positive DXpedition vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack positive DXpedition report");
  passed &= expect(strcmp(result.text, "N7XAK RR73; W3EWL <...> +12") == 0,
                   "format positive DXpedition compound message");
  passed &= expect(result.hash2 == 591u && result.report_db == 12,
                   "return positive report and fox hash");

  passed &= expect(bits_from_text(nonstandard_cq, bits, 91u),
                   "load official nonstandard CQ vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack type-4 nonstandard CQ");
  passed &= expect(strcmp(result.text, "CQ W3EWL/QRP") == 0,
                   "format nonstandard CQ callsign");
  passed &= expect(strcmp(result.call2, "W3EWL/QRP") == 0,
                   "return full slash callsign");
  passed &= expect((result.flags & (SHDIGI_MESSAGE_CALL1_HASHED |
                                    SHDIGI_MESSAGE_CALL2_HASHED)) == 0u,
                   "ignore type-4 hash field for CQ");

  passed &= expect(bits_from_text(nonstandard_rrr, bits, 91u),
                   "load official nonstandard RRR vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack type-4 RRR");
  passed &= expect(strcmp(result.text, "<...> W3EWL/QRP RRR") == 0,
                   "retain unresolved first callsign");
  passed &= expect(result.hash1 == 2366u &&
                       (result.flags & SHDIGI_MESSAGE_CALL1_HASHED) != 0u,
                   "return first 12-bit callsign hash");

  passed &= expect(bits_from_text(nonstandard_rr73, bits, 91u),
                   "load official nonstandard RR73 vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.exchange, "RR73") == 0,
                   "unpack type-4 RR73");

  passed &= expect(bits_from_text(nonstandard_hashed_second, bits, 91u),
                   "load official reversed nonstandard vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "unpack reversed type-4 callsigns");
  passed &= expect(strcmp(result.text, "W3EWL/QRP <...> RR73") == 0,
                   "place type-4 hash in the second callsign");
  passed &= expect(result.hash2 == 2366u &&
                       (result.flags & SHDIGI_MESSAGE_CALL2_HASHED) != 0u,
                   "return second 12-bit callsign hash");

  passed &= expect(bits_from_text(nonstandard_73, bits, 91u),
                   "load official nonstandard 73 vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT8, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK &&
                       strcmp(result.exchange, "73") == 0,
                   "unpack type-4 73 signoff");

  passed &= expect(bits_from_text(ft4_standard, bits, 91u), "load FT4-whitened standard vector");
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT4, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_OK, "reverse FT4 payload whitening");
  passed &= expect(strcmp(result.text, "K1ABC W9XYZ EN37") == 0, "unpack FT4 standard message");
  passed &= expect((result.flags & SHDIGI_MESSAGE_FT4_DESCRAMBLED) != 0u,
                   "flag FT4 payload descrambling");

  bits[0] ^= 1u;
  memset(&result, 0, sizeof(result));
  result.struct_size = (uint32_t)sizeof(result);
  status = shdigi_decoder_unpack_message(
      SHDIGI_DECODER_MODE_FT4, bits, 91u, &result);
  passed &= expect(status == SHDIGI_DECODER_CRC_FAILED, "reject corrupt payload before unpacking");
  return passed;
}

static int test_nonstandard_waveform_through_live_window(void) {
  const size_t sample_count = 170000u;
  const uint32_t frame_start = 4937u;
  float *samples = (float *)calloc(sample_count, sizeof(float));
  ShDigiWindowDecodeConfig config;
  ShDigiWindowDecodeResult results[4];
  uint32_t results_written = 0u;
  uint32_t candidates_examined = 0u;
  uint32_t index;
  int found = 0;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate nonstandard FT8 waveform fixture")) {
    return 0;
  }
  add_nonstandard_ft8_signal(samples, frame_start, 1323.4, 0.38, 0.07);
  add_dxpedition_ft8_signal(samples, frame_start, 1573.4, 0.36, -0.05);
  add_free_text_ft8_signal(samples, frame_start, 1817.2, 0.34, 0.03);
  add_field_day_ft8_signal(samples, frame_start, 2071.3, 0.32, -0.02);
  add_eu_vhf_ft8_signal(samples, frame_start, 2324.6, 0.31, 0.01);
  add_rtty_roundup_ft8_signal(samples, frame_start, 2577.9, 0.30, -0.01);
  add_telemetry_ft8_signal(samples, frame_start, 2831.2, 0.29, 0.02);
  add_deterministic_noise(samples, sample_count, 0.05);
  status = shdigi_decoder_default_window_decode_config(
      SHDIGI_DECODER_MODE_FT8, &config);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "create nonstandard live-window defaults");
  config.minimum_frequency_hz = 1250.0f;
  config.maximum_frequency_hz = 1400.0f;
  config.maximum_start_sample = 12000u;
  config.maximum_candidates = 4u;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      4u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode nonstandard noisy live window");
  passed &= expect(candidates_examined >= 1u,
                   "examine nonstandard live-window candidate");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text, "CQ W3EWL/QRP") == 0) {
      found = 1;
      passed &= expect(results[index].message_type == 4u,
                       "retain nonstandard wire message type");
      passed &= expect(strcmp(results[index].call2, "W3EWL/QRP") == 0,
                       "retain slash callsign through live-window API");
      break;
    }
  }
  passed &= expect(found, "unpack nonstandard message through live-window API");

  memset(results, 0, sizeof(results));
  results_written = 0u;
  candidates_examined = 0u;
  found = 0;
  config.minimum_frequency_hz = 1500.0f;
  config.maximum_frequency_hz = 1650.0f;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      4u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode DXpedition noisy live window");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text,
               "K1ABC RR73; W9XYZ <...> -08") == 0) {
      found = 1;
      passed &= expect(results[index].message_type == 0u,
                       "retain DXpedition wire message type");
      passed &= expect(results[index].hash2 == 201u,
                       "retain fox hash through live-window API");
      break;
    }
  }
  passed &= expect(found, "unpack DXpedition message through live-window API");

  memset(results, 0, sizeof(results));
  results_written = 0u;
  candidates_examined = 0u;
  found = 0;
  config.minimum_frequency_hz = 1750.0f;
  config.maximum_frequency_hz = 1900.0f;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      4u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode free-text noisy live window");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text, "HELLO WORLD") == 0) {
      found = 1;
      passed &= expect(results[index].message_type == 0u &&
                           results[index].subtype == 0u,
                       "retain free-text wire type through live-window API");
      break;
    }
  }
  passed &= expect(found, "unpack free text through live-window API");

  memset(results, 0, sizeof(results));
  results_written = 0u;
  candidates_examined = 0u;
  found = 0;
  config.minimum_frequency_hz = 2000.0f;
  config.maximum_frequency_hz = 2150.0f;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      4u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode Field Day noisy live window");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text, "K1ABC W9XYZ 6A WI") == 0) {
      found = 1;
      passed &= expect(results[index].message_type == 0u &&
                           results[index].subtype == 3u,
                       "retain Field Day subtype through live-window API");
      break;
    }
  }
  passed &= expect(found, "unpack Field Day message through live-window API");

  memset(results, 0, sizeof(results));
  results_written = 0u;
  candidates_examined = 0u;
  found = 0;
  config.minimum_frequency_hz = 2250.0f;
  config.maximum_frequency_hz = 2400.0f;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      4u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode EU VHF noisy live window");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text,
               "<...> <...> R 570007 JO22DB") == 0) {
      found = 1;
      passed &= expect(results[index].message_type == 5u,
                       "retain EU VHF message type through live-window API");
      passed &= expect(results[index].hash1 == 685u &&
                           results[index].hash2 == 2223199u,
                       "retain mixed-width hashes through live-window API");
      break;
    }
  }
  passed &= expect(found, "unpack EU VHF message through live-window API");

  memset(results, 0, sizeof(results));
  results_written = 0u;
  candidates_examined = 0u;
  found = 0;
  config.minimum_frequency_hz = 2500.0f;
  config.maximum_frequency_hz = 2650.0f;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      4u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode RTTY Roundup noisy live window");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text,
               "TU; K1ABC W9XYZ R 579 WI") == 0) {
      found = 1;
      passed &= expect(results[index].message_type == 3u,
                       "retain RTTY message type through live-window API");
      passed &= expect((results[index].flags & SHDIGI_MESSAGE_THANK_YOU) != 0u,
                       "retain RTTY thank-you flag through live-window API");
      break;
    }
  }
  passed &= expect(found, "unpack RTTY Roundup through live-window API");

  memset(results, 0, sizeof(results));
  results_written = 0u;
  candidates_examined = 0u;
  found = 0;
  config.minimum_frequency_hz = 2750.0f;
  config.maximum_frequency_hz = 2900.0f;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      4u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode telemetry noisy live window");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text, "123456789ABCDEF012") == 0) {
      found = 1;
      passed &= expect(results[index].message_type == 0u &&
                           results[index].subtype == 5u,
                       "retain telemetry wire type through live-window API");
      break;
    }
  }
  passed &= expect(found, "unpack telemetry through live-window API");
  free(samples);
  return passed;
}

static int test_noisy_waveform_through_crc(void) {
  const size_t sample_count = 170000u;
  const uint32_t frame_start = 4937u;
  float *samples = (float *)calloc(sample_count, sizeof(float));
  ShDigiSearchConfig search_config;
  ShDigiSignalCandidate candidates[4];
  const ShDigiSignalCandidate *candidate;
  ShDigiDecoderConfig demodulator_config;
  float likelihoods[58u * 8u];
  float bit_llrs[174u];
  uint8_t message[91];
  uint8_t expected_codeword[174];
  ShDigiLDPCResult ldpc_result;
  ShDigiWindowDecodeConfig window_config;
  ShDigiWindowDecodeResult window_results[4];
  uint32_t candidates_written = 0u;
  uint32_t data_symbols_written = 0u;
  uint32_t tone_count_written = 0u;
  uint32_t bits_written = 0u;
  uint32_t window_results_written = 0u;
  uint32_t window_candidates_examined = 0u;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate end-to-end FT8 waveform fixture")) {
    return 0;
  }
  add_official_ft8_signal(samples, frame_start, 1123.4, 0.32, 0.12);
  add_ft8_signal(samples, 8351u, 1775.0, 0.38, -0.09);
  add_deterministic_noise(samples, sample_count, 0.08);
  status = shdigi_decoder_default_search_config(
      SHDIGI_DECODER_MODE_FT8, &search_config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create end-to-end search defaults");
  search_config.minimum_frequency_hz = 1000.0f;
  search_config.maximum_frequency_hz = 1250.0f;
  search_config.maximum_start_sample = 12000u;
  search_config.maximum_candidates = 4u;
  status = shdigi_decoder_search_f32(
      samples,
      sample_count,
      &search_config,
      candidates,
      4u,
      sizeof(candidates[0]),
      &candidates_written);
  passed &= expect(status == SHDIGI_DECODER_OK, "acquire end-to-end FT8 waveform");
  candidate = find_candidate(candidates, candidates_written, frame_start, 1123.4f);
  passed &= expect(candidate != NULL, "select end-to-end FT8 candidate");
  status = shdigi_decoder_default_config(
      SHDIGI_DECODER_MODE_FT8, &demodulator_config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create end-to-end demodulator defaults");
  if (candidate != NULL) {
    demodulator_config.frame_start_sample = candidate->frame_start_sample;
    status = shdigi_decoder_extract_likelihoods_f32(
        samples,
        sample_count,
        &demodulator_config,
        candidate->base_frequency_hz,
        candidate->drift_hz_per_second,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        &data_symbols_written,
        &tone_count_written);
    passed &= expect(status == SHDIGI_DECODER_OK, "soft-demodulate end-to-end FT8 waveform");
    status = shdigi_decoder_likelihoods_to_llr_f32(
        SHDIGI_DECODER_MODE_FT8,
        likelihoods,
        sizeof(likelihoods) / sizeof(likelihoods[0]),
        bit_llrs,
        sizeof(bit_llrs) / sizeof(bit_llrs[0]),
        &bits_written);
    passed &= expect(status == SHDIGI_DECODER_OK, "produce end-to-end FT8 bit LLRs");
    memset(&ldpc_result, 0, sizeof(ldpc_result));
    ldpc_result.struct_size = (uint32_t)sizeof(ldpc_result);
    status = shdigi_decoder_decode_ldpc_174_91_f32(
        bit_llrs,
        bits_written,
        50u,
        message,
        sizeof(message),
        &ldpc_result);
    passed &= expect(status == SHDIGI_DECODER_OK, "LDPC/CRC-decode noisy FT8 waveform");
    passed &= expect(ldpc_result.crc_valid == 1u, "validate noisy waveform CRC-14");
    official_ft8_codeword(expected_codeword);
    passed &= expect(
        memcmp(message, expected_codeword, 91u) == 0,
        "recover official message bits from noisy waveform");
  }
  passed &= expect(
      sizeof(ShDigiWindowDecodeConfig) == 64u,
      "keep the Xojo window-decode config ABI at 64 bytes");
  passed &= expect(
      sizeof(ShDigiWindowDecodeResult) == 256u,
      "keep the Xojo window-decode result ABI at 256 bytes");
  status = shdigi_decoder_default_window_decode_config(
      SHDIGI_DECODER_MODE_FT8, &window_config);
  passed &= expect(status == SHDIGI_DECODER_OK, "create live-window decoder defaults");
  passed &= expect(
      window_config.options ==
          (SHDIGI_WINDOW_OPTION_WSJT_FT8_PIPELINE |
           SHDIGI_WINDOW_OPTION_WSJT_FT8_SUBTRACTION |
           SHDIGI_WINDOW_OPTION_WSJT_FT8_RESIDUAL_PASSES |
           SHDIGI_WINDOW_OPTION_BP_CANDIDATE_FALLBACK),
      "enable the WSJT-X style FT8 pipeline by default");
  window_config.minimum_frequency_hz = 1000.0f;
  window_config.maximum_frequency_hz = 1250.0f;
  window_config.maximum_start_sample = 12000u;
  window_config.maximum_candidates = 4u;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &window_config,
      window_results,
      4u,
      sizeof(window_results[0]),
      &window_results_written,
      &window_candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK, "decode complete noisy live window");
  passed &= expect(window_candidates_examined >= 1u, "examine live-window candidates");
  passed &= expect(window_results_written == 1u, "emit one CRC-valid live-window message");
  if (window_results_written > 0u) {
    passed &= expect(
        strcmp(window_results[0].text, "CQ AA5SH EM40") == 0,
        "unpack official message through live-window API");
    passed &= expect(
        fabs(window_results[0].base_frequency_hz - 1123.4f) < 2.0f,
        "retain live-window audio frequency");
    passed &= expect(
        fabs(window_results[0].delta_time_seconds + 0.09f) < 0.08f,
        "report live-window timing relative to nominal start");
    passed &= expect(
        (window_results[0].flags & SHDIGI_MESSAGE_REFINED_DECODED) != 0u,
        "use refined FT8 complex soft metrics in the live-window decoder");
  }
  free(samples);
  return passed;
}

static int test_ordered_statistics_waveform(void) {
  const size_t sample_count = 180000u;
  float *samples = (float *)calloc(sample_count, sizeof(float));
  ShDigiWindowDecodeConfig config;
  ShDigiWindowDecodeResult results[8];
  uint32_t results_written = 0u;
  uint32_t candidates_examined = 0u;
  uint32_t index;
  int found = 0;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate FT8 OSD waveform fixture")) {
    return 0;
  }
  add_official_ft8_signal(samples, 6000u, 1500.0, 0.04, 0.0);
  add_seeded_deterministic_noise(
      samples,
      sample_count,
      1.0,
      0x6d2b79f5u + 24u * 7919u);
  status = shdigi_decoder_default_window_decode_config(
      SHDIGI_DECODER_MODE_FT8, &config);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "create FT8 OSD window defaults");
  config.minimum_frequency_hz = 1450.0f;
  config.maximum_frequency_hz = 1550.0f;
  config.maximum_start_sample = 12000u;
  config.maximum_candidates = 4u;
  memset(results, 0, sizeof(results));
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      8u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode FT8 OSD waveform fixture");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text, "CQ AA5SH EM40") == 0) {
      found = 1;
      passed &= expect(
          (results[index].flags & SHDIGI_MESSAGE_OSD_DECODED) != 0u,
          "identify ordered-statistics FT8 recovery");
      passed &= expect(
          (results[index].flags & SHDIGI_MESSAGE_DEEP_DECODED) != 0u,
          "retain generic deep-decode flag for OSD recovery");
      break;
    }
  }
  passed &= expect(found, "recover deterministic FT8 waveform through OSD");
  free(samples);
  return passed;
}

static int test_successive_interference_cancellation(void) {
  const size_t sample_count = 175000u;
  float *samples = (float *)calloc(sample_count, sizeof(float));
  ShDigiWindowDecodeConfig config;
  ShDigiWindowDecodeResult results[8];
  uint32_t results_written = 0u;
  uint32_t candidates_examined = 0u;
  uint32_t index;
  int found_strong = 0;
  int found_weaker = 0;
  int32_t status;
  int passed = 1;

  if (!expect(samples != NULL, "allocate FT8 cancellation fixture")) {
    return 0;
  }
  add_official_ft8_signal(samples, 4937u, 1123.4, 0.58, 0.05);
  add_nonstandard_ft8_signal(samples, 5357u, 1160.0, 0.13, -0.03);
  add_deterministic_noise(samples, sample_count, 0.05);
  status = shdigi_decoder_default_window_decode_config(
      SHDIGI_DECODER_MODE_FT8, &config);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "create FT8 cancellation defaults");
  config.minimum_frequency_hz = 1050.0f;
  config.maximum_frequency_hz = 1250.0f;
  config.maximum_start_sample = 9000u;
  config.maximum_candidates = 8u;
  config.options &= ~SHDIGI_WINDOW_OPTION_WSJT_FT8_SUBTRACTION;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      8u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode FT8 cancellation fixture");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text, "CQ AA5SH EM40") == 0) {
      found_strong = 1;
    } else if (strcmp(results[index].text, "CQ W3EWL/QRP") == 0) {
      found_weaker = 1;
    }
  }
  passed &= expect(found_strong,
                   "retain the stronger overlapping FT8 message");
  passed &= expect(found_weaker,
                   "recover the weaker FT8 message after cancellation");

  found_strong = 0;
  found_weaker = 0;
  results_written = 0u;
  candidates_examined = 0u;
  memset(results, 0, sizeof(results));
  config.options |= SHDIGI_WINDOW_OPTION_WSJT_FT8_SUBTRACTION;
  status = shdigi_decoder_decode_window_f32(
      samples,
      sample_count,
      &config,
      results,
      8u,
      sizeof(results[0]),
      &results_written,
      &candidates_examined);
  passed &= expect(status == SHDIGI_DECODER_OK,
                   "decode FT8 overlap with WSJT-X subtraction");
  for (index = 0u; index < results_written; ++index) {
    if (strcmp(results[index].text, "CQ AA5SH EM40") == 0) {
      found_strong = 1;
    } else if (strcmp(results[index].text, "CQ W3EWL/QRP") == 0) {
      found_weaker = 1;
    }
  }
  passed &= expect(found_strong,
                   "retain stronger FT8 message with WSJT-X subtraction");
  passed &= expect(found_weaker,
                   "recover weaker FT8 message with WSJT-X subtraction");
  free(samples);
  return passed;
}

int main(void) {
  int passed = 1;
  passed &= test_ft8_sync();
  passed &= test_ft4_sync();
  passed &= test_ft8_overlapping_acquisition();
  passed &= test_ft4_overlapping_acquisition();
  passed &= test_acquisition_rejects_noise();
  passed &= test_gray_demap();
  passed &= test_ldpc_and_crc();
  passed &= test_standard_message_unpacking();
  passed &= test_nonstandard_waveform_through_live_window();
  passed &= test_noisy_waveform_through_crc();
  passed &= test_ordered_statistics_waveform();
  passed &= test_successive_interference_cancellation();
  passed &= test_rejections();
  if (!passed) {
    return 1;
  }
  printf("ShDigiDecoderCore tests passed\n");
  return 0;
}
