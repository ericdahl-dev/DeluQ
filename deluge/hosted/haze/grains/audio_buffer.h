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
// Circular buffer storing audio samples.
//
// Changed for DeluQ (../PIN.md): 16 bits only; left and right side by side in
// one buffer; one length, fixed; the crossfade as recording goes on again reads
// only what was kept for it.

#ifndef HAZE_GRAINS_AUDIO_BUFFER_H_
#define HAZE_GRAINS_AUDIO_BUFFER_H_

#include "m24/models/stmlib/dsp/dsp.h"
#include <algorithm>
#include <cstdint>

namespace hazelib {

using m24lib::Clip16;

struct FloatFrame {
  float l;
  float r;
};

enum InterpolationMethod {
  INTERPOLATION_ZOH,
  INTERPOLATION_LINEAR,
  INTERPOLATION_HERMITE
};

class AudioBuffer {
 public:
  // The source's 32696 frames at 32 kHz: 1.022 s.
  static constexpr int32_t kSize = 45059;
  static constexpr int32_t kInterpolationTail = 8;
  // 8 ms.
  static constexpr int32_t kCrossFadeSize = 352;

  // Nothing between the samples a grain reads and what is recorded meanwhile.
  void WriteFade(const FloatFrame* in, int32_t size, bool write) {
    if (!write) {
      // Continue recording samples to have something to crossfade with
      // when recording resumes.
      if (!frozen_) {
        frozen_ = true;
        tail_size_ = 0;
      }
      while (size-- && tail_size_ < kCrossFadeSize) {
        tail_[tail_size_][0] = Convert(in->l);
        tail_[tail_size_++][1] = Convert(in->r);
        ++in;
      }
      return;
    }
    if (frozen_) {
      frozen_ = false;
      fade_position_ = 0;
      fading_ = true;
    }
    while (size--) {
      float l = in->l;
      float r = in->r;
      ++in;
      if (fading_) {
        if (fade_position_ < tail_size_) {
          const float gain = 1.0f
              - static_cast<float>(fade_position_) / static_cast<float>(tail_size_);
          l += (static_cast<float>(tail_[fade_position_][0]) / 32767.0f - l) * gain;
          r += (static_cast<float>(tail_[fade_position_][1]) / 32767.0f - r) * gain;
          ++fade_position_;
        } else {
          fading_ = false;
        }
      }
      int16_t* s = samples_[write_head_];
      s[0] = Convert(l);
      s[1] = Convert(r);
      if (write_head_ < kInterpolationTail) {
        samples_[write_head_ + kSize][0] = s[0];
        samples_[write_head_ + kSize][1] = s[1];
      }
      if (++write_head_ >= kSize) {
        write_head_ = 0;
      }
    }
  }

  // integral: 0 to 2 * kSize - 1.
  template<InterpolationMethod method>
  inline FloatFrame Read(int32_t integral, uint16_t fractional) const {
    if (integral >= kSize) {
      integral -= kSize;
    }
    const int16_t* s = samples_[integral];
    constexpr float scale = 1.0f / 32768.0f;
    if constexpr (method == INTERPOLATION_ZOH) {
      return {s[0] * scale, s[1] * scale};
    } else if constexpr (method == INTERPOLATION_LINEAR) {
      const float t = static_cast<float>(fractional) / 65536.0f;
      const float l = s[0];
      const float r = s[1];
      return {(l + (s[2] - l) * t) * scale, (r + (s[3] - r) * t) * scale};
    } else {
      const float t = static_cast<float>(fractional) / 65536.0f;
      return {Hermite(s[0], s[2], s[4], s[6], t) * scale,
              Hermite(s[1], s[3], s[5], s[7], t) * scale};
    }
  }

  inline int32_t head() const { return write_head_; }

 private:
  static inline int16_t Convert(float x) {
    return static_cast<int16_t>(Clip16(static_cast<int32_t>(x * 32767.0f)));
  }

  // Laurent de Soras's Hermite interpolator.
  static inline float Hermite(float xm1, float x0, float x1, float x2, float t) {
    const float c = (x1 - xm1) * 0.5f;
    const float v = x0 - x1;
    const float w = c + v;
    const float a = w + v + (x2 - x0) * 0.5f;
    const float b_neg = w + a;
    return ((((a * t) - b_neg) * t + c) * t + x0);
  }

  int32_t write_head_ = 0;
  bool frozen_ = false;
  bool fading_ = false;
  int32_t tail_size_ = 0;
  int32_t fade_position_ = 0;
  int16_t tail_[kCrossFadeSize][2] = {};
  int16_t samples_[kSize + kInterpolationTail][2] = {};
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_AUDIO_BUFFER_H_
