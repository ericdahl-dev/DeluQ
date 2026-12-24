// The voices' lanes: voice_lanes.h says what they promise, docs/studies/multicore.md why they are made so.
#include "voice_lanes.h"
#include "dsp/dx/engine.h"
#include "host_realtime.h"
#include "lane_crew.h"
#include "model/model_stack.h"
#include "model/voice/voice.h"
#include "processing/sound/sound.h"
#include "util/waves.h"
#include "voice_lanes_check.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <ios>
#include <sched.h>
#include <sstream>
#include <type_traits>

// Upstream changing the function this stands in front of stops the build here, rather than leaving the wrap unused.
static_assert(std::is_same_v<decltype(&Voice::render), bool (Voice::*)(ModelStackWithSoundFlags*, int32_t*, int32_t, bool, bool,
                                                                       uint32_t, bool, bool, int32_t)>);
extern "C" {
bool __real__ZN5Voice6renderEP24ModelStackWithSoundFlagsPiibbjbbi(Voice*, ModelStackWithSoundFlags*, int32_t*, int32_t, bool,
                                                                 bool, uint32_t, bool, bool, int32_t);
void __real__ZN8DxEngine17dxVoiceUnassignedEP7DxVoice(DxVoice*);
}

namespace voice_lanes {
namespace {
constexpr int kMostFrames = SSI_TX_BUFFER_NUM_SAMPLES;
constexpr int kMostVoices = 64; ///< Of one sound, shared out at once; a sound with more is rendered as upstream does
constexpr int kMostReleases = kMaxNumVoicesUnison * kNumSources;

enum class Outcome : uint8_t { Going, Ended, Refused };

/// Voice::render()'s arguments: a sound's voices have the same.
struct Arguments {
	ModelStackWithSoundFlags* stack;
	int32_t* buffer;
	int32_t frames;
	bool stereo;
	bool pan;
	uint32_t sourcesChanged;
	bool lpf;
	bool hpf;
	int32_t pitchAdjust;
	bool operator==(Arguments const&) const = default;
};

struct Job {
	Voice* voice;
	uint32_t seed; ///< Its random numbers start here, whichever lane takes it
	Outcome outcome;
	uint8_t releases;
	std::array<DxVoice*, kMostReleases> released; ///< DX7 voices it let go of, for the pool at its own call
};

/// A sound's voices, shared out.
struct Batch {
	Arguments arguments;
	std::array<Job, kMostVoices> jobs;
	int count = 0;
	int handedBack = 0; ///< Calls answered; the batch is open until it is `count`
	uint32_t number = 0; ///< From 1
	uint32_t floatSettings = 0;
};

struct alignas(64) Lane {
	alignas(64) std::array<int32_t, kMostFrames * 2> sum; ///< Its voices, added up
	uint32_t batch = 0;                                   ///< The batch `sum` is of
	std::atomic<uint32_t> voices{0};
};

// NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
Batch batch;
std::array<Lane, kMostLanes> lanes; ///< [0] is the firmware's thread, which adds to the sound's own buffer
std::atomic<int> realtimeHelpers{0};
bool alone = false; ///< solo()
bool started = false;
Stats counts;
thread_local Job* rendering = nullptr;
// NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

/// The rounding and flush-to-zero settings are each thread's own: the helpers render with the firmware thread's.
uint32_t floatSettings() {
#if defined(__arm__)
	uint32_t v;
	__asm__ volatile("vmrs %0, fpscr" : "=r"(v));
	return v & 0x07C00000; // AHP, DN, FZ, RMode; not the flags
#else
	uint16_t v; // -m32's floating point is the x87's
	__asm__ volatile("fnstcw %0" : "=m"(v));
	return v;
#endif
}
void setFloatSettings(uint32_t settings) {
	if (floatSettings() == settings) {
		return;
	}
#if defined(__arm__)
	__asm__ volatile("vmsr fpscr, %0" : : "r"(settings));
#else
	auto const v = static_cast<uint16_t>(settings);
	__asm__ volatile("fldcw %0" : : "m"(v));
#endif
}

/// A sequence of its own for each voice, from the sound's one draw: neighbors' first numbers have nothing in common.
uint32_t seedFor(uint32_t draw, uint32_t voice) {
	uint32_t x = draw + voice * 0x9E3779B9u;
	x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
	x = (x ^ (x >> 13)) * 0xC2B2AE35u;
	return x ^ (x >> 16);
}

/// Renders the job's voice into `sum`. Only the voice, `sum` and what is the thread's own are written.
void render(Job& job, int32_t* sum) {
	Voice& voice = *job.voice;
	// A note-off it still has to act on changes more than the voice.
	if (voice.previouslyIgnoredNoteOff) [[unlikely]] {
		job.outcome = Outcome::Refused;
		return;
	}
	// The stack has flags that each voice's render looks up and notes: a copy each, so nothing is shared.
	alignas(ModelStackWithSoundFlags) std::array<std::byte, sizeof(ModelStackWithSoundFlags)> copy;
	std::memcpy(copy.data(), static_cast<void const*>(batch.arguments.stack), copy.size());
	Arguments const& a = batch.arguments;
	jcong = job.seed;
	rendering = &job;
	bool const going = __real__ZN5Voice6renderEP24ModelStackWithSoundFlagsPiibbjbbi(
	    &voice, reinterpret_cast<ModelStackWithSoundFlags*>(copy.data()), sum, a.frames, a.stereo, a.pan, a.sourcesChanged, a.lpf,
	    a.hpf, a.pitchAdjust);
	rendering = nullptr;
	job.outcome = going ? Outcome::Going : Outcome::Ended;
}

/// The crew's piece: the batch's voice `index`.
void renderPiece(void* /*context*/, int laneNumber, int index) {
	Lane& lane = lanes[laneNumber];
	int32_t* sum = batch.arguments.buffer;
	if (laneNumber != 0) {
		sum = lane.sum.data();
		if (lane.batch != batch.number) {
			lane.batch = batch.number;
			std::memset(sum, 0, batch.arguments.frames * (batch.arguments.stereo ? 2 : 1) * sizeof(int32_t));
			setFloatSettings(batch.floatSettings);
		}
	}
	check::segment(check::Kind::Voice, index, sum, batch.arguments.frames * (batch.arguments.stereo ? 8 : 4));
	render(batch.jobs[index], sum);
	check::segment(check::Kind::None, 0, nullptr, 0);
	lane.voices.fetch_add(1, std::memory_order_relaxed);
}

/// Each helper, as it starts and as it wakes. The firmware thread's own priority, so what may hold a helper up is what may
/// hold the firmware up, and no more: the card player, the interrupts' threads and the card reader all come before it.
/// Ordinary while that is.
void followTheFirmwaresThread() {
	thread_local bool realtime = false;
	bool const want = host_realtime::stats().realtime;
	if (want == realtime) {
		return;
	}
	sched_param const param{.sched_priority = want ? host_realtime::kFirmwarePriority : 0};
	if (pthread_setschedparam(pthread_self(), want ? SCHED_FIFO : SCHED_OTHER, &param) == 0) {
		realtimeHelpers.fetch_add(want ? 1 : -1, std::memory_order_relaxed);
	}
	realtime = want; // asked for once: refused, it stays as it is
}
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
LaneCrew crew{&followTheFirmwaresThread};

/// Whether a voice of this sound, rendered beside its others, touches nothing they share: only what is named here.
bool mayShareOut(Sound const& sound) {
	if (sound.voicesMayHaveNoteLocks) { // They also give the voices different arguments
		return false;
	}
	switch (sound.getSynthMode()) {
	case SynthMode::FM:
	case SynthMode::VIRTUAL_ANALOG:
		return true;
	case SynthMode::SUBTRACTIVE:
	case SynthMode::RINGMOD:
		return std::ranges::all_of(sound.sources, [](Source const& source) {
			switch (source.oscType) {
			case OscType::SINE:
			case OscType::TRIANGLE:
			case OscType::SQUARE:
			case OscType::ANALOG_SQUARE:
			case OscType::SAW:
			case OscType::ANALOG_SAW_2:
			case OscType::SUPERSAW:
			case OscType::WAVETABLE:
				return true;
			case OscType::DX7:
				return source.dxPatch != nullptr; // else the first voice makes it
			default: // samples and the inputs: the allocator, the card, readers and stretchers from pools
				return false;
			}
		});
	default: // physical models: a string's memory comes from a pool as it's first needed
		return false;
	}
}

void turnOff(char const* why) {
	std::fprintf(stderr, "voice lanes: %s: off, one core from here on (%s)\n", why, describe().c_str());
	set(1);
}

void shareOut(Sound& sound, Arguments const& arguments) {
	batch.arguments = arguments;
	batch.count = static_cast<int>(sound.numActiveVoices());
	batch.handedBack = 0;
	batch.floatSettings = floatSettings();
	uint32_t const draw = CONG;
	uint32_t const mine = jcong;
	for (int i = 0; i < batch.count; i++) {
		Job& job = batch.jobs[i];
		job.voice = sound.voices()[i].get();
		job.seed = seedFor(draw, i);
		job.releases = 0;
	}
	batch.number++;
	check::beginBatch();
	double const waited = static_cast<double>(crew.run(batch.count, &renderPiece, nullptr)) * 1e-3;
	counts.worstWaitUs = std::max(counts.worstWaitUs, waited);
	counts.longWaits += waited > kLongWaitUs ? 1 : 0;
	jcong = mine;
	size_t const samples = arguments.frames * (arguments.stereo ? 2 : 1);
	for (int l = 1; l < crew.lanes(); l++) {
		if (lanes[l].batch == batch.number) {
			int32_t const* __restrict__ from = lanes[l].sum.data();
			int32_t* __restrict__ to = arguments.buffer;
			for (size_t i = 0; i < samples; i++) { // wrapping, as the voices' own adds: the order doesn't matter
				to[i] = static_cast<int32_t>(static_cast<uint32_t>(to[i]) + static_cast<uint32_t>(from[i]));
			}
		}
	}
	counts.sounds++;
	counts.voices += batch.count;
}

bool renderVoice(Voice* voice, Arguments const& arguments) {
	auto const asUpstream = [&] {
		return __real__ZN5Voice6renderEP24ModelStackWithSoundFlagsPiibbjbbi(
		    voice, arguments.stack, arguments.buffer, arguments.frames, arguments.stereo, arguments.pan, arguments.sourcesChanged,
		    arguments.lpf, arguments.hpf, arguments.pitchAdjust);
	};
	if (batch.handedBack == batch.count) { // none open
		Sound& sound = voice->sound;
		if (sound.voices().size() < 2 || sound.voices().size() > kMostVoices || arguments.frames > kMostFrames
		    || sound.voices().front().get() != voice || !mayShareOut(sound)) {
			counts.aloneVoices++;
			return asUpstream();
		}
		shareOut(sound, arguments);
	}
	Job const& job = batch.jobs[batch.handedBack];
	if (job.voice != voice || !(batch.arguments == arguments)) [[unlikely]] {
		// Sound::render()'s loop isn't the one this was written for. The voices are rendered: this one's own call gives
		// its answer if it can be found; the lanes stop.
		counts.misfits++;
		Job const* const end = batch.jobs.data() + batch.count;
		Job const* const first = batch.jobs.data();
		Job const* const found = std::find_if(first, end, [&](Job const& j) { return j.voice == voice; });
		batch.count = batch.handedBack = 0;
		turnOff("Voice::render() was called as it wasn't foreseen");
		return found == end || found->outcome != Outcome::Ended;
	}
	batch.handedBack++;
	check::segment(check::Kind::Between, batch.handedBack - 1, arguments.buffer, arguments.frames * (arguments.stereo ? 8 : 4));
	for (int i = 0; i < job.releases; i++) {
		__real__ZN8DxEngine17dxVoiceUnassignedEP7DxVoice(job.released[i]);
	}
	bool const going = job.outcome == Outcome::Refused ? asUpstream() : job.outcome == Outcome::Going;
	if (batch.handedBack == batch.count) {
		check::endBatch();
		if (counts.longWaits >= kLongWaitsAllowed) [[unlikely]] {
			turnOff("helpers were late too often");
		}
	}
	return going;
}

void startOnce() {
	started = true;
	char const* const lanesWanted = std::getenv("DELUQ_LANES");
	if (lanesWanted == nullptr) {
		return;
	}
	if (std::strcmp(lanesWanted, "solo") == 0) {
		solo();
		return;
	}
	set(std::atoi(lanesWanted));
}
} // namespace

void set(int lanesWanted) {
	started = true;
	alone = false;
	realtimeHelpers = 0;
	crew.set(lanesWanted);
}

void solo() {
	set(1);
	alone = true;
}

Stats stats() {
	Stats s = counts;
	s.lanes = crew.lanes();
	for (int l = 1; l < kMostLanes; l++) {
		s.helped += lanes[l].voices;
	}
	s.realtime = s.lanes > 1 && realtimeHelpers == s.lanes - 1;
	return s;
}
void resetStats() {
	counts = {};
	for (Lane& lane : lanes) {
		lane.voices = 0; // a helper may be adding to it only during a render
	}
}
std::string describe() {
	Stats const s = stats();
	std::ostringstream text;
	text.precision(1);
	text << std::fixed << s.lanes << " lanes" << (alone ? " (solo)" : "") << (s.realtime ? ", real-time" : "") << ": " << s.sounds
	     << " sounds' " << s.voices << " voices shared out, helpers rendered " << s.helped << ", " << s.aloneVoices
	     << " alone; worst wait " << s.worstWaitUs << " us, " << s.longWaits << " long; " << s.misfits << " misfits";
	return text.str();
}
} // namespace voice_lanes

// The engine's calls (--wrap).
extern "C" bool __wrap__ZN5Voice6renderEP24ModelStackWithSoundFlagsPiibbjbbi(Voice* voice, ModelStackWithSoundFlags* stack,
                                                                            int32_t* buffer, int32_t frames, bool stereo,
                                                                            bool pan, uint32_t sourcesChanged, bool lpf,
                                                                            bool hpf, int32_t pitchAdjust) {
	if (!voice_lanes::started) [[unlikely]] {
		voice_lanes::startOnce();
	}
	if (voice_lanes::crew.lanes() == 1 && !voice_lanes::alone) {
		return __real__ZN5Voice6renderEP24ModelStackWithSoundFlagsPiibbjbbi(voice, stack, buffer, frames, stereo, pan,
		                                                                   sourcesChanged, lpf, hpf, pitchAdjust);
	}
	return voice_lanes::renderVoice(voice, {stack, buffer, frames, stereo, pan, sourcesChanged, lpf, hpf, pitchAdjust});
}
extern "C" void __wrap__ZN8DxEngine17dxVoiceUnassignedEP7DxVoice(DxVoice* dxVoice) {
	voice_lanes::Job* const job = voice_lanes::rendering;
	if (job != nullptr && job->releases < voice_lanes::kMostReleases) {
		job->released[job->releases++] = dxVoice;
		return;
	}
	__real__ZN8DxEngine17dxVoiceUnassignedEP7DxVoice(dxVoice);
}
