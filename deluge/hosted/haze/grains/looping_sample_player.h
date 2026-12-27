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
// Naive delay / looper.
//
// Changed for DeluQ (../PIN.md): the delay's time is given in samples and is
// reached exactly; a loop is as long as it is asked to be, to the sample, over
// any number of rounds; a loop starts and ends over what played before it. The
// tap tempo is left out.

#ifndef HAZE_GRAINS_LOOPING_SAMPLE_PLAYER_H_
#define HAZE_GRAINS_LOOPING_SAMPLE_PLAYER_H_

#include "haze/grains/audio_buffer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace hazelib {

struct LoopingParameters {
  double delay = 0;  // samples, of the echo
  double loop_duration = 1000;  // samples, may end between two
  double loop_point = 0;  // samples further back than the newest loop
};

class LoopingSamplePlayer {
 public:
  // 2 ms.
  static constexpr int32_t kCrossfadeDuration = 88;
  // The echo is this much later than its delay, the interpolation's.
  static constexpr int32_t kReadDelay = 2;

  // The next delay is there at once, without a glide.
  void Clear() {
    known_delay_ = false;
    was_frozen_ = false;
    tail_ = kCrossfadeDuration;
  }

  // buffer: has these samples already, unless it is frozen.
  void Play(
      const AudioBuffer& buffer,
      const LoopingParameters& parameters,
      bool freeze, bool new_freeze,
      FloatFrame* out, size_t size) {
    if (!known_delay_) {
      current_delay_ = parameters.delay;
      known_delay_ = true;
    }
    if (freeze != was_frozen_ || new_freeze) {
      tail_ = 0;
      // Keep what was heard underneath, even if release and freeze came together.
      if (was_frozen_) {
        tail_start_ = Wrap(loop_start_ + loop_position_);
      } else {
        tail_start_ = Wrap(buffer.head() + AudioBuffer::kSize - kReadDelay
            - static_cast<int32_t>(current_delay_));
      }
      was_frozen_ = freeze;
      if (freeze) {
        loop_position_ = 0;
        loop_fraction_ = 0;
        StartRound(buffer, parameters);
      }
    }
    for (size_t i = 0; i < size; ++i) {
      FloatFrame x;
      if (freeze) {
        if (loop_position_ >= loop_length_) {
          tail_start_ = Wrap(loop_start_ + loop_length_);
          tail_ = 0;
          loop_position_ = 0;
          StartRound(buffer, parameters);
        }
        x = buffer.Read<INTERPOLATION_ZOH>(Wrap(loop_start_ + loop_position_), 0);
        ++loop_position_;
      } else {
        x = ReadEcho(buffer, parameters.delay, static_cast<int32_t>(size - 1 - i));
      }
      if (tail_ < kCrossfadeDuration) {
        const float gain = static_cast<float>(kCrossfadeDuration - tail_)
            * (1.0f / static_cast<float>(kCrossfadeDuration));
        const FloatFrame before = buffer.Read<INTERPOLATION_ZOH>(Wrap(tail_start_ + tail_), 0);
        x.l += (before.l - x.l) * gain;
        x.r += (before.r - x.r) * gain;
        ++tail_;
      }
      out[i] = x;
    }
  }

  // Where the echo is now, on its way to parameters.delay.
  inline double delay() const { return current_delay_; }

 private:
  static inline int32_t Wrap(int32_t index) {
    while (index >= AudioBuffer::kSize) {
      index -= AudioBuffer::kSize;
    }
    return index;
  }

  void StartRound(const AudioBuffer& buffer, const LoopingParameters& parameters) {
    // Whole samples, and what is over is for the next round.
    const double length = parameters.loop_duration + loop_fraction_;
    loop_length_ = static_cast<int32_t>(length + 0.5);
    loop_fraction_ = length - loop_length_;
    // After its end there is as much more as the crossfade takes.
    const int32_t back = std::min(
        loop_length_ + static_cast<int32_t>(parameters.loop_point) + kCrossfadeDuration,
        AudioBuffer::kSize);
    loop_start_ = Wrap(buffer.head() + AudioBuffer::kSize - back);
  }

  inline FloatFrame ReadEcho(const AudioBuffer& buffer, double target, int32_t samples_left) {
    // The source's glide, and its last part at 1/250 of a sample a sample, so
    // that it gets there.
    const double error = target - current_delay_;
    double step = error * (0.00005 * 32000 / 44100);
    constexpr double kLeast = 0.004;
    if (step > -kLeast && step < kLeast) {
      step = error > 0 ? std::min(error, kLeast) : std::max(error, -kLeast);
    }
    current_delay_ += step;
    const int64_t position =
        (static_cast<int64_t>(buffer.head() - 1 - kReadDelay - samples_left + AudioBuffer::kSize) << 16)
        - static_cast<int64_t>(current_delay_ * 65536.0);
    // ReadHermite() reads from the sample before.
    return buffer.Read<INTERPOLATION_HERMITE>(
        static_cast<int32_t>(position >> 16) - 1 < 0
            ? static_cast<int32_t>(position >> 16) - 1 + AudioBuffer::kSize
            : static_cast<int32_t>(position >> 16) - 1,
        static_cast<uint16_t>(position & 65535));
  }

  double current_delay_ = 0;
  double loop_fraction_ = 0;
  int32_t loop_start_ = 0;
  int32_t loop_length_ = 1;
  int32_t loop_position_ = 0;
  int32_t tail_start_ = 0;
  int32_t tail_ = kCrossfadeDuration;
  bool known_delay_ = false;
  bool was_frozen_ = false;
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_LOOPING_SAMPLE_PLAYER_H_
