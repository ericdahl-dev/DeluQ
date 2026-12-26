// Copyright 2016 Emilie Gillet.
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
// Clocked noise processed by a multimode filter.

#ifndef M24_MODELS_DSP_ENGINE_NOISE_ENGINE_H_
#define M24_MODELS_DSP_ENGINE_NOISE_ENGINE_H_

#include "m24/models/stmlib/dsp/filter.h"

#include "m24/models/dsp/engine/engine.h"
#include "m24/models/dsp/noise/clocked_noise.h"

namespace m24 {

class NoiseEngine : public Engine {
 public:
  NoiseEngine() { }
  ~NoiseEngine() { }
  
  virtual void Init(m24lib::BufferAllocator* allocator);
  virtual void Reset();
  virtual void LoadUserData(const uint8_t* user_data) { }
  virtual void Render(const EngineParameters& parameters,
      float* out,
      float* aux,
      size_t size,
      bool* already_enveloped);
  
 private:
  ClockedNoise clocked_noise_[2];
  m24lib::Svf lp_hp_filter_;
  m24lib::Svf bp_filter_[2];
  
  float previous_f0_;
  float previous_f1_;
  float previous_q_;
  float previous_mode_;
  
  float* temp_buffer_;
  
  DISALLOW_COPY_AND_ASSIGN(NoiseEngine);
};

}  // namespace m24

#endif  // M24_MODELS_DSP_ENGINE_NOISE_ENGINE_H_