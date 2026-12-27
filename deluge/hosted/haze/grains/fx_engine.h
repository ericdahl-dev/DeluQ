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
// Base class for building reverb and other fx.
//
// Changed for DeluQ (../PIN.md): its memory is its own; what is too small to
// hear is written as nothing, so that silence costs what sound costs.

#ifndef HAZE_GRAINS_FX_ENGINE_H_
#define HAZE_GRAINS_FX_ENGINE_H_

#include "m24/models/stmlib/dsp/cosine_oscillator.h"
#include "m24/models/stmlib/dsp/dsp.h"
#include <cstddef>
#include <cstdint>

namespace hazelib {

// The last sample of a delay line, for Read().
constexpr int32_t kTail = -1;

enum Format {
  FORMAT_12_BIT,
  FORMAT_16_BIT,
  FORMAT_32_BIT
};

enum LFOIndex {
  LFO_1,
  LFO_2
};

template<Format format>
struct DataType { };

template<>
struct DataType<FORMAT_12_BIT> {
  typedef int16_t T;

  static inline float Decompress(T value) {
    return static_cast<float>(value) / 4096.0f;
  }

  static inline T Compress(float value) {
    return static_cast<T>(m24lib::Clip16(static_cast<int32_t>(value * 4096.0f)));
  }
};

template<>
struct DataType<FORMAT_16_BIT> {
  typedef int16_t T;

  static inline float Decompress(T value) {
    return static_cast<float>(value) / 32768.0f;
  }

  static inline T Compress(float value) {
    return static_cast<T>(m24lib::Clip16(static_cast<int32_t>(value * 32768.0f)));
  }
};

template<>
struct DataType<FORMAT_32_BIT> {
  typedef float T;

  static inline float Decompress(T value) {
    return value;
  }

  static inline T Compress(float value) {
    return (value + 1.0e-10f) - 1.0e-10f;
  }
};

template<int32_t size, Format format>
class FxEngine {
 public:
  typedef typename DataType<format>::T T;

  struct Empty { };

  template<int32_t l, typename Next = Empty>
  struct Reserve {
    typedef Next Tail;
    static constexpr int32_t length = l;
  };

  template<typename Memory, int32_t index>
  struct DelayLine {
    static constexpr int32_t length = DelayLine<typename Memory::Tail, index - 1>::length;
    static constexpr int32_t base =
        DelayLine<Memory, index - 1>::base + DelayLine<Memory, index - 1>::length + 1;
  };

  template<typename Memory>
  struct DelayLine<Memory, 0> {
    static constexpr int32_t length = Memory::length;
    static constexpr int32_t base = 0;
  };

  class Context {
   friend class FxEngine;
   public:
    inline void Load(float value) {
      accumulator_ = value;
    }

    inline void Read(float value, float scale) {
      accumulator_ += value * scale;
    }

    inline void Read(float value) {
      accumulator_ += value;
    }

    inline void Write(float& value) {
      value = accumulator_;
    }

    inline void Write(float& value, float scale) {
      value = accumulator_;
      accumulator_ *= scale;
    }

    template<typename D>
    inline void Write(D&, int32_t offset, float scale) {
      static_assert(D::base + D::length <= size, "delay memory full");
      buffer_[(write_ptr_ + D::base + offset) & MASK] =
          DataType<format>::Compress(accumulator_);
      accumulator_ *= scale;
    }

    template<typename D>
    inline void Write(D& d, float scale) {
      Write(d, 0, scale);
    }

    template<typename D>
    inline void WriteAllPass(D& d, float scale) {
      Write(d, 0, scale);
      accumulator_ += previous_read_;
    }

    template<typename D>
    inline void Read(D&, int32_t offset, float scale) {
      static_assert(D::base + D::length <= size, "delay memory full");
      if (offset == kTail) {
        offset = D::length - 1;
      }
      previous_read_ = DataType<format>::Decompress(
          buffer_[(write_ptr_ + D::base + offset) & MASK]);
      accumulator_ += previous_read_ * scale;
    }

    inline void Lp(float& state, float coefficient) {
      state += coefficient * (accumulator_ - state);
      accumulator_ = state;
    }

    template<typename D>
    inline void Interpolate(D&, float offset, float scale) {
      static_assert(D::base + D::length <= size, "delay memory full");
      MAKE_INTEGRAL_FRACTIONAL(offset);
      const float a = DataType<format>::Decompress(
          buffer_[(write_ptr_ + offset_integral + D::base) & MASK]);
      const float b = DataType<format>::Decompress(
          buffer_[(write_ptr_ + offset_integral + D::base + 1) & MASK]);
      const float x = a + (b - a) * offset_fractional;
      previous_read_ = x;
      accumulator_ += x * scale;
    }

    template<typename D>
    inline void Interpolate(
        D& d, float offset, LFOIndex index, float amplitude, float scale) {
      Interpolate(d, offset + amplitude * lfo_value_[index], scale);
    }

   private:
    float accumulator_ = 0.0f;
    float previous_read_ = 0.0f;
    float lfo_value_[2] = {};
    T* buffer_ = nullptr;
    int32_t write_ptr_ = 0;
  };

  inline void SetLFOFrequency(LFOIndex index, float frequency) {
    lfo_[index].template Init<m24lib::COSINE_OSCILLATOR_APPROXIMATE>(
        frequency * 32.0f);
  }

  inline void Start(Context* c) {
    --write_ptr_;
    if (write_ptr_ < 0) {
      write_ptr_ += size;
    }
    c->accumulator_ = 0.0f;
    c->previous_read_ = 0.0f;
    c->buffer_ = buffer_;
    c->write_ptr_ = write_ptr_;
    if ((write_ptr_ & 31) == 0) {
      c->lfo_value_[0] = lfo_[0].Next();
      c->lfo_value_[1] = lfo_[1].Next();
    } else {
      c->lfo_value_[0] = lfo_[0].value();
      c->lfo_value_[1] = lfo_[1].value();
    }
  }

 private:
  static constexpr int32_t MASK = size - 1;
  static_assert((size & MASK) == 0);

  int32_t write_ptr_ = 0;
  m24lib::CosineOscillator lfo_[2];
  T buffer_[size] = {};
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_FX_ENGINE_H_
