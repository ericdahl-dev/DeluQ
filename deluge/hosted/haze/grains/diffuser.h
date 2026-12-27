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
// AP diffusion network.
//
// Changed for DeluQ (../PIN.md): the delays' lengths, times 44.1 / 32; a
// new amount is reached without a step.

#ifndef HAZE_GRAINS_DIFFUSER_H_
#define HAZE_GRAINS_DIFFUSER_H_

#include "haze/grains/audio_buffer.h"
#include "haze/grains/fx_engine.h"

namespace hazelib {

class Diffuser {
 public:
  void Process(FloatFrame* in_out, size_t size) {
    typedef E::Reserve<174,
      E::Reserve<248,
      E::Reserve<371,
      E::Reserve<612,
      E::Reserve<208,
      E::Reserve<283,
      E::Reserve<338,
      E::Reserve<558> > > > > > > > Memory;
    E::DelayLine<Memory, 0> apl1;
    E::DelayLine<Memory, 1> apl2;
    E::DelayLine<Memory, 2> apl3;
    E::DelayLine<Memory, 3> apl4;
    E::DelayLine<Memory, 4> apr1;
    E::DelayLine<Memory, 5> apr2;
    E::DelayLine<Memory, 6> apr3;
    E::DelayLine<Memory, 7> apr4;
    E::Context c;
    const float kap = 0.625f;
    while (size--) {
      engine_.Start(&c);
      amount_ += amount_step_;

      float wet = 0.0f;
      c.Read(in_out->l);
      c.Read(apl1, kTail, kap);
      c.WriteAllPass(apl1, -kap);
      c.Read(apl2, kTail, kap);
      c.WriteAllPass(apl2, -kap);
      c.Read(apl3, kTail, kap);
      c.WriteAllPass(apl3, -kap);
      c.Read(apl4, kTail, kap);
      c.WriteAllPass(apl4, -kap);
      c.Write(wet, 0.0f);
      in_out->l += amount_ * (wet - in_out->l);

      c.Read(in_out->r);
      c.Read(apr1, kTail, kap);
      c.WriteAllPass(apr1, -kap);
      c.Read(apr2, kTail, kap);
      c.WriteAllPass(apr2, -kap);
      c.Read(apr3, kTail, kap);
      c.WriteAllPass(apr3, -kap);
      c.Read(apr4, kTail, kap);
      c.WriteAllPass(apr4, -kap);
      c.Write(wet, 0.0f);
      in_out->r += amount_ * (wet - in_out->r);

      ++in_out;
    }
  }

  // Reached in so many samples, after which it is to be set again.
  void set_amount(float amount, int32_t samples) {
    amount_ = amount_target_;  // What rounding leaves would never be nothing
    amount_target_ = amount;
    amount_step_ = (amount - amount_) / static_cast<float>(samples);
  }

 private:
  typedef FxEngine<4096, FORMAT_32_BIT> E;
  E engine_;

  float amount_ = 0.0f;
  float amount_step_ = 0.0f;
  float amount_target_ = 0.0f;
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_DIFFUSER_H_
