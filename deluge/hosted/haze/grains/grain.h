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
// Single grain synthesis.
//
// Changed for DeluQ (../PIN.md): stereo only; a grain can be let go of before
// its end; the window comes from the caller's table, which is long enough for
// its last value to be read between two.

#ifndef HAZE_GRAINS_GRAIN_H_
#define HAZE_GRAINS_GRAIN_H_

#include "haze/grains/audio_buffer.h"
#include "haze/grains/tables.h"

namespace hazelib {

enum GrainQuality {
  GRAIN_QUALITY_LOW,
  GRAIN_QUALITY_MEDIUM,
  GRAIN_QUALITY_HIGH
};

class Grain {
 public:
  void Start(
      int32_t pre_delay,
      int32_t start,
      int32_t width,
      int32_t phase_increment,
      float window_shape,
      float gain_l,
      float gain_r,
      GrainQuality recommended_quality) {
    pre_delay_ = pre_delay;
    first_sample_ = (start + AudioBuffer::kSize) % AudioBuffer::kSize;
    phase_increment_ = phase_increment;
    phase_ = 0;
    envelope_phase_ = 0.0f;
    envelope_phase_increment_ = 2.0f / static_cast<float>(width);
    if (window_shape >= 0.5f) {
      envelope_smoothness_ = (window_shape - 0.5f) * 2.0f;
      envelope_slope_ = 0.0f;
    } else {
      envelope_smoothness_ = 0.0f;
      envelope_slope_ = 0.5f / (window_shape + 0.01f);
    }
    active_ = true;
    release_ = 1.0f;
    releasing_ = false;
    gain_l_ = gain_l;
    gain_r_ = gain_r;
    recommended_quality_ = recommended_quality;
  }

  // Ends it in 5 ms, wherever it is.
  inline void Release() { releasing_ = true; }
  inline bool releasing() const { return releasing_; }

  template<bool use_lut_for_envelope, GrainQuality quality>
  inline void RenderEnvelope(float* destination, size_t size) {
    const float increment = envelope_phase_increment_;
    const float smoothness = envelope_smoothness_;
    const float slope = envelope_slope_;

    float phase = envelope_phase_;
    while (size--) {
      float gain = phase;
      gain = gain >= 1.0f ? 2.0f - gain : gain;
      if (use_lut_for_envelope) {
        if (quality == GRAIN_QUALITY_HIGH) {
          const float window = Window(gain);
          gain += smoothness * (window - gain);
        }
      } else {
        if (quality >= GRAIN_QUALITY_MEDIUM) {
          gain *= slope;
          if (gain >= 1.0f) gain = 1.0f;
        }
      }
      phase += increment;
      if (phase >= 2.0f) {
        *destination = -1.0f;
        break;
      }
      *destination++ = gain;
    }
    envelope_phase_ = phase;
  }

  template<GrainQuality quality>
  inline void OverlapAdd(
      const AudioBuffer& buffer,
      FloatFrame* destination,
      float* envelope,
      size_t size) {
    // The pre-delay allows grains to start at arbitrary samples within a
    // block, rather than at block boundaries.
    while (pre_delay_ && size) {
      ++destination;
      --size;
      --pre_delay_;
    }

    // Pre-render the envelope in one pass.
    if (envelope_smoothness_ == 0.0f) {
      RenderEnvelope<false, quality>(envelope, size);
    } else {
      RenderEnvelope<true, quality>(envelope, size);
    }
    if (releasing_) {
      for (size_t i = 0; i < size; ++i) {
        if (envelope[i] == -1.0f) {
          break;
        }
        release_ -= 1.0f / 220.0f;
        if (release_ <= 0.0f) {
          envelope[i] = -1.0f;
          break;
        }
        envelope[i] *= release_;
      }
    }

    const int32_t phase_increment = phase_increment_;
    const int32_t first_sample = first_sample_;
    const float l_to_l = gain_l_;
    const float r_to_l = 1.0f - gain_r_;
    const float r_to_r = gain_r_;
    const float l_to_r = 1.0f - gain_l_;
    int32_t phase = phase_;
    while (size--) {
      const float gain = *envelope++;
      if (gain == -1.0f) {
        active_ = false;
        break;
      }
      const FloatFrame x = buffer.Read<InterpolationMethod(quality)>(
          first_sample + (phase >> 16), static_cast<uint16_t>(phase & 65535));
      const float l = x.l * gain;
      const float r = x.r * gain;
      destination->l += l * l_to_l + r * r_to_l;
      destination->r += r * r_to_r + l * l_to_r;
      ++destination;
      phase += phase_increment;
    }
    phase_ = phase;
  }

  inline bool active() const { return active_; }
  // How far into its window it is, 0 to 2.
  inline float age() const { return envelope_phase_; }
  inline GrainQuality recommended_quality() const {
    return recommended_quality_;
  }

 private:
  int32_t first_sample_ = 0;
  int32_t phase_ = 0;
  int32_t phase_increment_ = 0;
  int32_t pre_delay_ = 0;

  float envelope_smoothness_ = 0.0f;
  float envelope_slope_ = 0.0f;
  float envelope_phase_ = 2.0f;
  float envelope_phase_increment_ = 0.0f;
  float release_ = 1.0f;

  float gain_l_ = 0.0f;
  float gain_r_ = 0.0f;

  bool active_ = false;
  bool releasing_ = false;

  GrainQuality recommended_quality_ = GRAIN_QUALITY_LOW;
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_GRAIN_H_
