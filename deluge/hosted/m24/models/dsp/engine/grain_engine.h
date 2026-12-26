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
// Windowed sine segments.

#ifndef M24_MODELS_DSP_ENGINE_GRAIN_ENGINE_H_
#define M24_MODELS_DSP_ENGINE_GRAIN_ENGINE_H_

#include "m24/models/stmlib/dsp/filter.h"

#include "m24/models/dsp/engine/engine.h"
#include "m24/models/dsp/oscillator/grainlet_oscillator.h"
#include "m24/models/dsp/oscillator/vosim_oscillator.h"
#include "m24/models/dsp/oscillator/z_oscillator.h"

namespace m24 {
  
class GrainEngine : public Engine {
 public:
  GrainEngine() { }
  ~GrainEngine() { }
  
  virtual void Init(m24lib::BufferAllocator* allocator);
  virtual void Reset();
  virtual void LoadUserData(const uint8_t* user_data) { }
  virtual void Render(const EngineParameters& parameters,
      float* out,
      float* aux,
      size_t size,
      bool* already_enveloped);
    
 private:
  GrainletOscillator grainlet_[2];
  // VOSIMOscillator vosim_oscillator_;
  ZOscillator z_oscillator_;
  m24lib::OnePole dc_blocker_[2];
  
  float grain_balance_;
  
  DISALLOW_COPY_AND_ASSIGN(GrainEngine);
};

}  // namespace m24

#endif  // M24_MODELS_DSP_ENGINE_GRAIN_ENGINE_H_