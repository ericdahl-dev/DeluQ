// Copyright 2014 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
// 
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// Granular playback of audio stored in a buffer.
//
// Changed for DeluQ (../PIN.md): the steps the source takes once in a block of
// 32 samples at 32 kHz are Prepare(), called every millisecond, and Play()
// takes any number of samples between; the steady seeding is left out; random
// numbers of its own; a plain square root; fewer grains when told to.

#ifndef HAZE_GRAINS_GRANULAR_SAMPLE_PLAYER_H_
#define HAZE_GRAINS_GRANULAR_SAMPLE_PLAYER_H_

#include "haze/grains/audio_buffer.h"
#include "haze/grains/grain.h"
#include "m24/models/stmlib/dsp/units.h"
#include <algorithm>
#include <cmath>

namespace hazelib {

struct GranularParameters {
  float position = 0.0f;  // 0 to 1: of what the memory has room for
  float grain_size = 0.0f;  // samples
  float pitch = 0.0f;  // semitones
  float overlap = 0.0f;  // 0 to 1
  float window_shape = 0.0f;  // 0 to 1
  float stereo_spread = 0.0f;  // 0 to 1
};

class GranularSamplePlayer {
 public:
  static constexpr int32_t kMaxNumGrains = 32;
  static constexpr int32_t kNumMidfiGrains = 3 * kMaxNumGrains / 4;

  // The most samples a grain may last at this pitch: one that reads faster than
  // is recorded must not use up the memory.
  static inline float LargestGrain(float pitch) {
    const float ratio = m24lib::SemitonesToRatio(pitch);
    return ratio > 1.0f
        ? static_cast<float>(AudioBuffer::kSize) * 0.25f * m24lib::SemitonesToRatio(-pitch)
        : static_cast<float>(AudioBuffer::kSize);
  }

  // Once a millisecond. most_grains: 1 to kMaxNumGrains.
  void Prepare(const GranularParameters& parameters, int32_t most_grains) {
    // As it was at the end of the last millisecond.
    const float active = static_cast<float>(kMaxNumGrains - num_available_grains_);
    SLOPE(num_grains_, active, 0.9f, 0.2f);
    float normalization = num_grains_ > 2.0f
        ? 1.0f / std::sqrt(num_grains_ - 1.0f)
        : 1.0f;
    float window_gain = 1.0f + 2.0f * parameters.window_shape;
    CONSTRAIN(window_gain, 1.0f, 2.0f);
    normalization *= m24lib::Crossfade(1.0f, window_gain, parameters.overlap);
    gain_normalization_target_ = normalization;

    num_available_grains_ = 0;
    int32_t held = 0;  // those that play and have not been let go of
    for (int32_t i = 0; i < kMaxNumGrains; ++i) {
      if (!grains_[i].active()) {
        available_grains_[num_available_grains_++] = i;
      } else if (!grains_[i].releasing()) {
        ++held;
      }
    }
    // Too many now: the ones nearest to their end go first.
    while (held > most_grains) {
      Grain* oldest = nullptr;
      for (Grain& grain : grains_) {
        if (grain.active() && !grain.releasing()
            && (oldest == nullptr || grain.age() > oldest->age())) {
          oldest = &grain;
        }
      }
      oldest->Release();
      --held;
    }

    const float overlap = parameters.overlap * parameters.overlap * parameters.overlap;
    wanted_grains_ = static_cast<float>(kMaxNumGrains) * overlap;
    target_num_grains_ = std::min(wanted_grains_, static_cast<float>(most_grains));
    probability_ = wanted_grains_ / grain_size_hint_;
    may_start_ = kMaxNumGrains - num_available_grains_ < most_grains
        ? most_grains - (kMaxNumGrains - num_available_grains_)
        : 0;
    limited_ = false;
  }

  // buffer: has these samples already, or is frozen and none of them.
  void Play(
      const AudioBuffer& buffer,
      const GranularParameters& parameters,
      bool freeze,
      FloatFrame* out, float* envelope, size_t size) {
    // Try to schedule new grains.
    for (size_t t = 0; t < size; ++t) {
      if (!(RandomFloat() < probability_) || !num_available_grains_) {
        continue;
      }
      if (!(target_num_grains_ > num_grains_) || !may_start_) {
        limited_ = limited_ || wanted_grains_ > num_grains_;
        continue;
      }
      --num_available_grains_;
      --may_start_;
      const GrainQuality quality = num_available_grains_ < kNumMidfiGrains
          ? GRAIN_QUALITY_MEDIUM
          : GRAIN_QUALITY_HIGH;
      ScheduleGrain(
          &grains_[available_grains_[num_available_grains_]],
          parameters,
          static_cast<int32_t>(t),
          freeze ? buffer.head()
                 : buffer.head() - static_cast<int32_t>(size) + static_cast<int32_t>(t),
          quality);
    }

    // Overlap grains.
    std::fill(&out[0], &out[size], FloatFrame{0.0f, 0.0f});
    for (Grain& grain : grains_) {
      if (!grain.active()) {
        continue;
      }
      if (grain.recommended_quality() == GRAIN_QUALITY_HIGH) {
        grain.OverlapAdd<GRAIN_QUALITY_HIGH>(buffer, out, envelope, size);
      } else {
        grain.OverlapAdd<GRAIN_QUALITY_MEDIUM>(buffer, out, envelope, size);
      }
    }

    // Apply gain normalization.
    for (size_t t = 0; t < size; ++t) {
      ONE_POLE(gain_normalization_, gain_normalization_target_, 0.00726657f)
      out[t].l *= gain_normalization_;
      out[t].r *= gain_normalization_;
    }
  }

  // Whether a grain was held back since the last Prepare(), for the limit alone.
  inline bool limited() const { return limited_; }
  inline int32_t active_grains() const {
    int32_t n = 0;
    for (const Grain& grain : grains_) {
      n += grain.active();
    }
    return n;
  }

  // No grain plays any more, at once.
  void Clear() {
    for (Grain& grain : grains_) {
      grain = Grain();
    }
    num_available_grains_ = kMaxNumGrains;
    num_grains_ = 0.0f;
    gain_normalization_ = 1.0f;
  }

 private:
  inline float RandomFloat() {
    random_ = random_ * 1664525u + 1013904223u;
    return static_cast<float>(random_) / 4294967296.0f;
  }

  void ScheduleGrain(
      Grain* grain,
      const GranularParameters& parameters,
      int32_t pre_delay,
      int32_t buffer_head,
      GrainQuality quality) {
    const float pitch_ratio = m24lib::SemitonesToRatio(parameters.pitch);
    const float pan = 0.5f + parameters.stereo_spread * (RandomFloat() - 0.5f);
    float gain_l = 1.0f;
    float gain_r = 1.0f;
    if (pan < 0.5f) {
      gain_r = 2.0f * pan;
    } else {
      gain_l = 2.0f * (1.0f - pan);
    }

    // The grain's play-head can move faster than the buffer record-head: it
    // must not consume too much data.
    const float grain_size =
        std::min(parameters.grain_size, LargestGrain(parameters.pitch));
    const float eaten_by_play_head = grain_size * pitch_ratio;
    const float eaten_by_recording_head = grain_size;
    const float available = static_cast<float>(AudioBuffer::kSize)
        - eaten_by_play_head - eaten_by_recording_head;

    const int32_t size = static_cast<int32_t>(grain_size) & ~1;
    // 4 more, which the interpolation reads ahead.
    const int32_t start = buffer_head - 4 - static_cast<int32_t>(
        parameters.position * available + eaten_by_play_head);
    grain->Start(
        pre_delay,
        start,
        size,
        static_cast<int32_t>(pitch_ratio * 65536.0f),
        parameters.window_shape,
        gain_l,
        gain_r,
        quality);
    ONE_POLE(grain_size_hint_, grain_size, 0.1f);
  }

  float num_grains_ = 0.0f;
  float gain_normalization_ = 1.0f;
  float gain_normalization_target_ = 1.0f;
  float grain_size_hint_ = 1411.0f;
  float probability_ = 0.0f;
  float wanted_grains_ = 0.0f;
  float target_num_grains_ = 0.0f;
  int32_t may_start_ = 0;
  bool limited_ = false;
  uint32_t random_ = 0x21;

  Grain grains_[kMaxNumGrains];
  int32_t available_grains_[kMaxNumGrains] = {};
  int32_t num_available_grains_ = kMaxNumGrains;
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_GRANULAR_SAMPLE_PLAYER_H_
