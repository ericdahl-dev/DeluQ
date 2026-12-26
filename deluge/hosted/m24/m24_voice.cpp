/* SPDX-License-Identifier: GPL-3.0-or-later */
// The voice around the models follows the original's own (plaits/dsp/voice.cc and envelope.h, Copyright 2016 Emilie
// Gillet, MIT, models/stmlib/LICENSE): the same order, gains, gate filter and fall of a note, so that a struck note is the
// one that was listened to. New here: an attack, a sustain and a release, one model's memory for all, floats out, and
// the second output mixed in by whoever plays it.
#include "m24_voice.h"

#include "m24/models/dsp/engine/additive_engine.h"
#include "m24/models/dsp/engine/bass_drum_engine.h"
#include "m24/models/dsp/engine/chord_engine.h"
#include "m24/models/dsp/engine/fm_engine.h"
#include "m24/models/dsp/engine/grain_engine.h"
#include "m24/models/dsp/engine/hi_hat_engine.h"
#include "m24/models/dsp/engine/modal_engine.h"
#include "m24/models/dsp/engine/noise_engine.h"
#include "m24/models/dsp/engine/particle_engine.h"
#include "m24/models/dsp/engine/snare_drum_engine.h"
#include "m24/models/dsp/engine/speech_engine.h"
#include "m24/models/dsp/engine/string_engine.h"
#include "m24/models/dsp/engine/swarm_engine.h"
#include "m24/models/dsp/engine/virtual_analog_engine.h"
#include "m24/models/dsp/engine/waveshaping_engine.h"
#include "m24/models/dsp/engine/wavetable_engine.h"
#include "m24/models/dsp/engine2/chiptune_engine.h"
#include "m24/models/dsp/engine2/phase_distortion_engine.h"
#include "m24/models/dsp/engine2/string_machine_engine.h"
#include "m24/models/dsp/engine2/virtual_analog_vcf_engine.h"
#include "m24/models/dsp/engine2/wave_terrain_engine.h"
#include "m24/models/dsp/fx/low_pass_gate.h"
#include "m24/models/stmlib/dsp/limiter.h"
#include "m24/models/stmlib/utils/random.h"

#include <cstring>
#include <new>

#if defined(__i386__) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

namespace hosted::m24 {

FlushDenormals::FlushDenormals() {
#if defined(__i386__) || defined(__x86_64__)
	before_ = _mm_getcsr();
	_mm_setcsr(before_ | 0x8040u); // results to zero, and operands
#elif defined(__arm__)
	__asm__ volatile("vmrs %0, fpscr" : "=r"(before_));
	__asm__ volatile("vmsr fpscr, %0" : : "r"(before_ | (1u << 24)));
#else
	before_ = 0;
#endif
}
FlushDenormals::~FlushDenormals() {
#if defined(__i386__) || defined(__x86_64__)
	_mm_setcsr(before_);
#elif defined(__arm__)
	__asm__ volatile("vmsr fpscr, %0" : : "r"(before_));
#endif
}

Dice::Dice(uint32_t& state) : state_(state) {
	m24lib::Random::Seed(state);
}
Dice::~Dice() {
	state_ = m24lib::Random::state();
}

namespace {
namespace source = ::m24;

struct Post {
	m24lib::Limiter limiter[2];
	source::LowPassGate gate[2];
};
static_assert(sizeof(Post) <= Voice::kPostBytes);
static_assert(Voice::kBlock == static_cast<int32_t>(source::kBlockSize));

/// What the original's list of models says of each: its outputs' gains (under 0: through the limiter first), and
/// whether it makes its own envelope
struct Traits {
	float gain[2];
	bool own;
};
Traits traitsOf(int32_t number) {
	switch (number) {
	case 1:
		return {{1.0f, 1.0f}, false};
	case 2:
	case 6:
		return {{0.7f, 0.7f}, false};
	case 7:
	case 9:
	case 13:
	case 15:
		return {{0.8f, 0.8f}, false};
	case 8:
		return {{0.5f, 0.5f}, false};
	case 10:
	case 12:
		return {{0.7f, 0.6f}, false};
	case 11:
	case 14:
		return {{0.6f, 0.6f}, false};
	case 16:
		return {{-0.7f, 0.8f}, false};
	case 17:
		return {{-3.0f, 1.0f}, false};
	case 18:
		return {{-1.0f, -1.0f}, false};
	case 19:
		return {{-2.0f, 1.0f}, false};
	case 20:
	case 21:
		return {{-1.0f, 0.8f}, true};
	default: // the drums
		return {{0.8f, 0.8f}, true};
	}
}

template <typename Model>
source::Engine* made(uint8_t* object) {
	static_assert(sizeof(Model) <= Voice::kObjectBytes && alignof(Model) <= 16);
	return new (object) Model;
}
source::Engine* made(int32_t number, uint8_t* object) {
	switch (number) {
	case 1:
		return made<source::VirtualAnalogVCFEngine>(object);
	case 2:
		return made<source::PhaseDistortionEngine>(object);
	case 6:
		return made<source::WaveTerrainEngine>(object);
	case 7:
		return made<source::StringMachineEngine>(object);
	case 8:
		return made<source::ChiptuneEngine>(object);
	case 9:
		return made<source::VirtualAnalogEngine>(object);
	case 10:
		return made<source::WaveshapingEngine>(object);
	case 11:
		return made<source::FMEngine>(object);
	case 12:
		return made<source::GrainEngine>(object);
	case 13:
		return made<source::AdditiveEngine>(object);
	case 14:
		return made<source::WavetableEngine>(object);
	case 15:
		return made<source::ChordEngine>(object);
	case 16:
		return made<source::SpeechEngine>(object);
	case 17:
		return made<source::SwarmEngine>(object);
	case 18:
		return made<source::NoiseEngine>(object);
	case 19:
		return made<source::ParticleEngine>(object);
	case 20:
		return made<source::StringEngine>(object);
	case 21:
		return made<source::ModalEngine>(object);
	case 22:
		return made<source::BassDrumEngine>(object);
	case 23:
		return made<source::SnareDrumEngine>(object);
	default:
		return made<source::HiHatEngine>(object);
	}
}

constexpr float kBlockMs = 1000.0f * static_cast<float>(Voice::kBlock) / 44100.0f;
const float kShort = 200.0f * static_cast<float>(Voice::kBlock) / source::kSampleRate;
const float kTail = 20.0f * static_cast<float>(Voice::kBlock) / source::kSampleRate;
constexpr float kNothing = 1.0e-4f; // 80 dB down
constexpr int32_t kQuietBlocks = 400; // 110 ms: longer than a low note's cycle
} // namespace

bool Voice::ownEnvelope(int32_t number) {
	return traitsOf(number).own;
}

void Voice::become(int32_t number) {
	number_ = number;
	std::memset(object_, 0, sizeof object_);
	std::memset(memory_, 0, sizeof memory_);
	source::Engine* const model = made(number, object_);
	m24lib::BufferAllocator allocator(memory_, sizeof memory_);
	model->Init(&allocator);
	model->LoadUserData(nullptr);
	model->Reset();
	auto* const post = new (post_) Post;
	for (int32_t i = 0; i < 2; i++) {
		post->limiter[i].Init();
		post->gate[i].Init();
	}
	fall_ = 0.0f;
	gate_ = 0.0f;
	rising_ = false;
	starts_ = false;
	over_ = true;
	quiet_ = 0;
}

void Voice::trigger() {
	starts_ = true;
	over_ = false;
	quiet_ = 0;
}

void Voice::render(const Playing& playing, float* first, float* second, uint8_t* arpeggio) {
	auto* const model = reinterpret_cast<source::Engine*>(object_);
	auto* const post = reinterpret_cast<Post*>(post_);
	const Traits traits = traitsOf(number_);
	const bool starts = starts_;
	starts_ = false;
	if (starts) {
		fall_ = 1.0f;
		rising_ = true;
	}
	const float quick = kShort * m24lib::SemitonesToRatio(-96.0f * playing.decay);
	fall_ *= 1.0f - quick * 2.0f;

	// The amount as the original's knob has it: finer near its middle
	const float size = playing.env < 0.0f ? -playing.env : playing.env;
	const float amount = playing.env * (size - 0.05f > 0.05f ? size - 0.05f : 0.05f) * 1.05f;
	const auto within = [](float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); };
	source::EngineParameters p;
	// Clouds of grains run on by themselves: a note only opens the gate
	const bool clouds = number_ == 17 || number_ == 19;
	p.trigger = clouds ? source::TRIGGER_UNPATCHED
	                   : ((starts ? source::TRIGGER_RISING_EDGE : 0) | (playing.held ? source::TRIGGER_HIGH : 0));
	p.note = playing.note < -119.0f ? -119.0f : (playing.note > 120.0f ? 120.0f : playing.note);
	p.harmonics = within(playing.knobs[0]);
	p.timbre = within(playing.knobs[1] + amount * fall_);
	p.morph = within(playing.knobs[2]);
	p.accent = 0.8f;
	bool ignored = false;
	auto* const chip = number_ == 8 ? static_cast<source::ChiptuneEngine*>(model) : nullptr;
	if (chip != nullptr && starts) {
		chip->arpeggiator()->Restore(arpeggio);
	}
	model->Render(p, first, second, static_cast<size_t>(kBlock), &ignored);
	if (chip != nullptr && starts) {
		chip->arpeggiator()->Keep(arpeggio);
	}

	float level = 1.0f, frequency = 0.0f, bleed = 0.0f;
	if (!traits.own) {
		if (rising_) {
			gate_ += playing.attackMs > 0.0f ? kBlockMs / playing.attackMs
			                                 : source::NoteToFrequency(p.note) * static_cast<float>(kBlock) * 2.0f;
			if (gate_ >= 1.0f) {
				gate_ = 1.0f;
				rising_ = false;
			}
			if (!playing.held && playing.attackMs > 0.0f) {
				rising_ = false; // let go while it swells: it fades from where it is
			}
		}
		const float bright = 1.0f - playing.darken;
		const float state2 = gate_ * gate_;
		const float state4 = state2 * state2;
		const float tail = (1.0f - gate_) * (1.0f - gate_);
		if (!rising_) {
			const float target = playing.held ? playing.sustain : 0.0f;
			float step;
			if (target > gate_) {
				step = 0.05f; // SUSTAIN turned up under a held note, or a tied one: in some 5 ms
			}
			else if (!playing.held && playing.releaseMs >= 0.0f) { // 30 dB down after that time
				step = playing.releaseMs > 0.0f ? 3.45f * kBlockMs / playing.releaseMs : 1.0f;
				step = step > 0.3f ? 0.3f : step;
			}
			else {
				step = quick
				       + (1.0f - state4)
				             * (kTail * m24lib::SemitonesToRatio(-72.0f * playing.decay + 12.0f * bright) - quick);
			}
			gate_ += step * (target - gate_);
		}
		level = gate_;
		frequency = 0.003256622f + 0.3256622f * state4 + bright * 0.04342162f;
		bleed = (tail + (1.0f - tail) * bright) * bright * bright;
	}
	float loudest = 0.0f;
	for (int32_t output = 0; output < 2; output++) {
		float* const x = output == 0 ? first : second;
		const float gain = traits.gain[output];
		if (gain < 0.0f) {
			post->limiter[output].Process(-gain, x, static_cast<size_t>(kBlock));
		}
		const float after = gain < 0.0f ? 1.0f : gain;
		if (traits.own) {
			for (int32_t i = 0; i < kBlock; i++) {
				const float v = x[i] * after;
				x[i] = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v); // as the original's 16 bits end
				const float a = v < 0.0f ? -v : v;
				loudest = a > loudest ? a : loudest;
			}
		}
		else {
			post->gate[output].Process(after * level, frequency, bleed, x, static_cast<size_t>(kBlock));
		}
	}
	if (traits.own) {
		quiet_ = loudest > kNothing ? 0 : quiet_ + 1;
		over_ = quiet_ > kQuietBlocks;
	}
	else {
		over_ = !rising_ && gate_ < kNothing && (!playing.held || playing.sustain < kNothing);
	}
}

} // namespace hosted::m24
