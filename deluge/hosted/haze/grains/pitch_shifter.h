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
// Pitch shifter.
//
// Changed for DeluQ (../PIN.md): one window's length, the source's at the
// setting of the listening clip, times 44.1 / 32; with no shift the two taps go
// back to where only one is heard, so that an echo is in time and doesn't comb;
// after Clear() it is silent for as long as it has nothing new.

#ifndef HAZE_GRAINS_PITCH_SHIFTER_H_
#define HAZE_GRAINS_PITCH_SHIFTER_H_

#include "haze/grains/audio_buffer.h"
#include "haze/grains/fx_engine.h"
#include <algorithm>

namespace hazelib {

class PitchShifter {
 public:
  // The window, and what the shifter delays by with no shift: 15.9 ms.
  static constexpr int32_t kWindowSize = 1398;
  static constexpr int32_t kDelay = kWindowSize / 2;

  void Clear() {
    known_ = 0;
    phase_ = 0.0f;
  }

  void Process(FloatFrame* input_output, size_t size) {
    while (size--) {
      Process(input_output);
      ++input_output;
    }
  }

  inline void set_ratio(float ratio) {
    ratio_ = ratio;
  }

 private:
  inline void Process(FloatFrame* input_output) {
    typedef E::Reserve<kWindowSize + 1, E::Reserve<kWindowSize + 1> > Memory;
    E::DelayLine<Memory, 0> left;
    E::DelayLine<Memory, 1> right;
    E::Context c;
    engine_.Start(&c);

    constexpr float size = static_cast<float>(kWindowSize);
    if (ratio_ == 1.0f) {
      const float step = 0.06f / size;
      phase_ += phase_ >= 0.5f ? std::min(step, 1.0f - phase_) : -std::min(step, phase_);
    } else {
      phase_ += (1.0f - ratio_) / size;
    }
    if (phase_ >= 1.0f) {
      phase_ -= 1.0f;
    }
    if (phase_ < 0.0f) {
      phase_ += 1.0f;
    }
    const float tri = 2.0f * (phase_ >= 0.5f ? 1.0f - phase_ : phase_);
    const float phase = phase_ * size;
    float half = phase + size * 0.5f;
    if (half >= size) {
      half -= size;
    }
    known_ = std::min(known_ + 1, kWindowSize + 2);
    const float known = static_cast<float>(known_ - 2);
    const float gain = phase <= known ? tri : 0.0f;
    const float half_gain = half <= known ? 1.0f - tri : 0.0f;

    c.Read(input_output->l, 1.0f);
    c.Write(left, 0.0f);
    c.Interpolate(left, phase, gain);
    c.Interpolate(left, half, half_gain);
    c.Write(input_output->l, 0.0f);

    c.Read(input_output->r, 1.0f);
    c.Write(right, 0.0f);
    c.Interpolate(right, phase, gain);
    c.Interpolate(right, half, half_gain);
    c.Write(input_output->r, 0.0f);
  }

  typedef FxEngine<4096, FORMAT_16_BIT> E;
  E engine_;
  float phase_ = 0.0f;
  float ratio_ = 1.0f;
  int32_t known_ = 0;
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_PITCH_SHIFTER_H_
