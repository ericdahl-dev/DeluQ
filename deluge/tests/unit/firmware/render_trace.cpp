// The render's cost by level, for the multi-core study (docs/studies/multicore.md): a line for each Voice::render() and
// Sound::render() with its nanoseconds, in the order they ran. Linked only into a DELUQ_RENDER_TRACE build, by the
// linker's --wrap: no engine source changes. HEADLESS_RENDER_TRACE names the file.
//   V <sound> <synth mode> <first osc type> <unison> <frames> <ns>     a voice
//   S <sound> <voices before> <frames> <ns>                            a sound, its voices included
#include "model/model_stack.h"
#include "model/voice/voice.h"
#include "processing/sound/sound.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <span>

namespace {
std::FILE* trace() {
	static std::FILE* const file = [] {
		char const* const path = std::getenv("HEADLESS_RENDER_TRACE");
		return path != nullptr ? std::fopen(path, "w") : nullptr;
	}();
	return file;
}
long now() {
	timespec t{};
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec % 1000 * 1000000000 + t.tv_nsec;
}
} // namespace

#define VOICE_RENDER _ZN5Voice6renderEP24ModelStackWithSoundFlagsPiibbjbbi
#define SOUND_RENDER _ZN5Sound6renderEP29ModelStackWithThreeMainThingsSt4spanI12StereoSampleLj4294967295EEPiiibiP14SampleRecorder
#define JOIN_(a, b) a##b
#define JOIN(a, b) JOIN_(a, b)

extern "C" {
bool JOIN(__real_, VOICE_RENDER)(Voice*, ModelStackWithSoundFlags*, int32_t*, int32_t, bool, bool, uint32_t, bool, bool, int32_t);
bool JOIN(__wrap_, VOICE_RENDER)(Voice* voice, ModelStackWithSoundFlags* stack, int32_t* buffer, int32_t frames, bool stereo,
                                 bool pan, uint32_t changed, bool lpf, bool hpf, int32_t pitch) {
	long const start = now();
	bool const going = JOIN(__real_, VOICE_RENDER)(voice, stack, buffer, frames, stereo, pan, changed, lpf, hpf, pitch);
	long const took = now() - start;
	if (trace() != nullptr) {
		Sound& sound = *static_cast<Sound*>(stack->modControllable);
		std::fprintf(trace(), "V %p %d %d %d %d %ld\n", (void*)&sound, (int)sound.getSynthMode(), (int)sound.sources[0].oscType,
		             (int)sound.numUnison, (int)frames, took);
	}
	return going;
}
void JOIN(__real_, SOUND_RENDER)(Sound*, ModelStackWithThreeMainThings*, std::span<StereoSample>, int32_t*, int32_t, int32_t,
                                 bool, int32_t, SampleRecorder*);
void JOIN(__wrap_, SOUND_RENDER)(Sound* sound, ModelStackWithThreeMainThings* stack, std::span<StereoSample> out, int32_t* reverb,
                                 int32_t hit, int32_t adjust, bool limit, int32_t pitch, SampleRecorder* recorder) {
	auto const voices = (int)sound->numActiveVoices();
	long const start = now();
	JOIN(__real_, SOUND_RENDER)(sound, stack, out, reverb, hit, adjust, limit, pitch, recorder);
	long const took = now() - start;
	if (trace() != nullptr) {
		std::fprintf(trace(), "S %p %d %d %ld\n", (void*)sound, voices, (int)out.size(), took);
	}
}
/// A window's end, from the harness: its whole render.
void renderTraceWindow(int frames, long ns) {
	if (trace() != nullptr) {
		std::fprintf(trace(), "W %d %ld\n", frames, ns);
	}
}
}
