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
// Reverb.
//
// Changed for DeluQ (../PIN.md): the delays' lengths and their movement, times
// 44.1 / 32, in twice the memory; a new amount is reached without a step.

#ifndef HAZE_GRAINS_REVERB_H_
#define HAZE_GRAINS_REVERB_H_

#include "haze/grains/audio_buffer.h"
#include "haze/grains/fx_engine.h"

namespace hazelib {

class Reverb {
 public:
  Reverb() {
    engine_.SetLFOFrequency(LFO_1, 0.5f / 44100.0f);
    engine_.SetLFOFrequency(LFO_2, 0.3f / 44100.0f);
  }

  void Process(FloatFrame* in_out, size_t size) {
    // This is the Griesinger topology described in the Dattorro paper
    // (4 AP diffusers on the input, then a loop of 2x 2AP+1Delay).
    // Modulation is applied in the loop of the first diffuser AP for additional
    // smearing; and to the two long delays for a slow shimmer/chorus effect.
    typedef E::Reserve<156,
      E::Reserve<223,
      E::Reserve<332,
      E::Reserve<550,
      E::Reserve<2278,
      E::Reserve<2809,
      E::Reserve<4701,
      E::Reserve<2636,
      E::Reserve<2292,
      E::Reserve<6590> > > > > > > > > > Memory;
    E::DelayLine<Memory, 0> ap1;
    E::DelayLine<Memory, 1> ap2;
    E::DelayLine<Memory, 2> ap3;
    E::DelayLine<Memory, 3> ap4;
    E::DelayLine<Memory, 4> dap1a;
    E::DelayLine<Memory, 5> dap1b;
    E::DelayLine<Memory, 6> del1;
    E::DelayLine<Memory, 7> dap2a;
    E::DelayLine<Memory, 8> dap2b;
    E::DelayLine<Memory, 9> del2;
    E::Context c;

    const float kap = diffusion_;
    const float klp = lp_;
    const float krt = reverb_time_;
    float amount = amount_;
    const float gain = input_gain_;

    float lp_1 = lp_decay_1_;
    float lp_2 = lp_decay_2_;

    while (size--) {
      float wet;
      float apout = 0.0f;
      engine_.Start(&c);
      amount += amount_step_;

      // Smear AP1 inside the loop.
      c.Interpolate(ap1, 13.78f, LFO_1, 82.69f, 1.0f);
      c.Write(ap1, 138, 0.0f);

      c.Read(in_out->l + in_out->r, gain);

      // Diffuse through 4 allpasses.
      c.Read(ap1, kTail, kap);
      c.WriteAllPass(ap1, -kap);
      c.Read(ap2, kTail, kap);
      c.WriteAllPass(ap2, -kap);
      c.Read(ap3, kTail, kap);
      c.WriteAllPass(ap3, -kap);
      c.Read(ap4, kTail, kap);
      c.WriteAllPass(ap4, -kap);
      c.Write(apout);

      // Main reverb loop.
      c.Load(apout);
      c.Interpolate(del2, 6449.6f, LFO_2, 137.8f, krt);
      c.Lp(lp_1, klp);
      c.Read(dap1a, kTail, -kap);
      c.WriteAllPass(dap1a, kap);
      c.Read(dap1b, kTail, kap);
      c.WriteAllPass(dap1b, -kap);
      c.Write(del1, 2.0f);
      c.Write(wet, 0.0f);

      in_out->l += (wet - in_out->l) * amount;

      c.Load(apout);
      c.Read(del1, kTail, krt);
      c.Lp(lp_2, klp);
      c.Read(dap2a, kTail, kap);
      c.WriteAllPass(dap2a, -kap);
      c.Read(dap2b, kTail, -kap);
      c.WriteAllPass(dap2b, kap);
      c.Write(del2, 2.0f);
      c.Write(wet, 0.0f);

      in_out->r += (wet - in_out->r) * amount;

      ++in_out;
    }

    amount_ = amount;
    lp_decay_1_ = (lp_1 + 1.0e-10f) - 1.0e-10f;
    lp_decay_2_ = (lp_2 + 1.0e-10f) - 1.0e-10f;
  }

  // Reached in so many samples, after which it is to be set again.
  inline void set_amount(float amount, int32_t samples) {
    amount_ = amount_target_;  // What rounding leaves would never be nothing
    amount_target_ = amount;
    amount_step_ = (amount - amount_) / static_cast<float>(samples);
  }

  inline void set_input_gain(float input_gain) {
    input_gain_ = input_gain;
  }

  inline void set_time(float reverb_time) {
    reverb_time_ = reverb_time;
  }

  inline void set_diffusion(float diffusion) {
    diffusion_ = diffusion;
  }

  inline void set_lp(float lp) {
    lp_ = lp;
  }

 private:
  typedef FxEngine<32768, FORMAT_12_BIT> E;
  E engine_;

  float amount_ = 0.0f;
  float amount_step_ = 0.0f;
  float amount_target_ = 0.0f;
  float input_gain_ = 0.0f;
  float reverb_time_ = 0.0f;
  float diffusion_ = 0.625f;
  float lp_ = 0.7f;

  float lp_decay_1_ = 0.0f;
  float lp_decay_2_ = 0.0f;
};

}  // namespace hazelib

#endif  // HAZE_GRAINS_REVERB_H_
