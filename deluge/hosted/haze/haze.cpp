/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "haze/haze.h"
#include "haze/haze_texture.h"
#include "hosted_slot.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <utility>

namespace hosted::haze {
namespace {
using hazelib::FloatFrame;

constexpr size_t kMostFrames = 128; ///< The engine's longest render (SSI_TX_BUFFER_NUM_SAMPLES)
/// The tracks' mix comes to its full scale at 2^26.8 (readout::kMixFullScale); HAZE's own, 16 bits, is just over it.
constexpr float kFullScale = 134217728.0f;

/// In and out: 5 ms. The HAZE of a song that has gone: 40 ms.
constexpr float kFadeStep = 1.0f / 220;
constexpr float kGoneStep = 1.0f / 1764;
/// Once nothing is sent any more it is run until it is this quiet for a little more than its memory lasts, 96 dB under full
/// scale, or for 12 s, as the reverb is. Then it fades.
constexpr float kQuiet = 1.6e-5f;
constexpr int32_t kQuietFor = kMemory + 4410;
constexpr int32_t kLongestTail = 12 * 44100;

/// Everything the audio routine keeps. The firmware's thread alone.
struct {
	uint32_t render = 1;  ///< Counts the renders, from starts() on, for Share::renderedIn
	bool renders = false; ///< Between starts() and returns(), with a sound to send to
	Texture* running = nullptr; ///< The last one rendered, its Part's still
	float runningFade = 0;      ///< How much of it was heard, 0 to 1
	Texture* gone = nullptr;    ///< Of a song that is no longer the one that plays, on its way out
	bool goneIsOurs = false;    ///< Its Part is deleted: it is for us to free
	float goneFade = 0;
	float goneGain = 1;
	int32_t* goneMix = nullptr; ///< From returns() until songGain(), in the same render
	size_t goneFrames = 0;
	Texture* toFree = nullptr;
	float songGain = 1;
	bool drums = false;      ///< The kit that is rendered sends by its drums
	bool drumsTaken = false; ///< and has put its volume on them
	alignas(16) FloatFrame sent[kMostFrames];
	alignas(16) FloatFrame heard[kMostFrames];
	alignas(16) int32_t before[2 * kMostFrames];
	alignas(16) int32_t drumBefore[2 * kMostFrames];
	alignas(16) int32_t drumBus[2 * kMostFrames];
} now;

int32_t difference(int32_t after, int32_t before) {
	return static_cast<int32_t>(static_cast<uint32_t>(after) - static_cast<uint32_t>(before)); // As the mix itself wraps
}

/// Adds what is in from (less before, if there is any) to what is sent, its gain going from one to the other.
void send(int32_t const* from, int32_t const* before, size_t frames, float gain, float to) {
	float const step = (to - gain) / static_cast<float>(frames);
	constexpr float kUnit = 1.0f / kFullScale;
	for (size_t i = 0; i < frames; i++) {
		gain += step;
		int32_t const l = before != nullptr ? difference(from[2 * i], before[2 * i]) : from[2 * i];
		int32_t const r = before != nullptr ? difference(from[2 * i + 1], before[2 * i + 1]) : from[2 * i + 1];
		now.sent[i].l += static_cast<float>(l) * kUnit * gain;
		now.sent[i].r += static_cast<float>(r) * kUnit * gain;
	}
}

void add(int32_t* mix, FloatFrame const* heard, size_t frames, float gain, float step, float scale) {
	constexpr float kMost = 2147483520.0f;
	for (size_t i = 0; i < frames; i++) {
		gain = std::clamp(gain + step, 0.0f, 1.0f);
		auto const toMix = [&](int32_t& at, float x) {
			int32_t const whole = static_cast<int32_t>(std::clamp(x * gain * scale, -kMost, kMost));
			at = static_cast<int32_t>(static_cast<uint32_t>(at) + static_cast<uint32_t>(whole));
		};
		toMix(mix[2 * i], heard[i].l);
		toMix(mix[2 * i + 1], heard[i].r);
	}
}

/// The most grains with this little time left. The engine drops voices from 30 samples under where its direness begins, a
/// step each 1/8 s at the most on its way back.
int32_t mostGrains(int32_t direness) {
	return direness <= 0 ? Texture::kMostGrains : std::max(24 - 4 * direness, 4);
}

/// For the next prepare() to free: this may be the audio routine.
void leave(Texture* texture) {
	texture->nextToFree = now.toFree;
	now.toFree = texture;
}

void freeWhatIsLeft() {
	while (now.toFree != nullptr) {
		delete std::exchange(now.toFree, now.toFree->nextToFree);
	}
}

void goneIsDone() {
	if (now.gone != nullptr && now.goneIsOurs) {
		leave(now.gone);
	}
	now.gone = nullptr;
	now.goneIsOurs = false;
}

void renderGone(int32_t* mix, size_t frames) {
	std::memset(now.heard, 0, sizeof(FloatFrame) * frames);
	now.gone->render(now.heard, now.heard, frames); // Reads each frame before it writes it
	add(mix, now.heard, frames, now.goneFade, -kGoneStep, kFullScale * now.goneGain);
	now.goneFade -= kGoneStep * static_cast<float>(frames);
	if (now.goneFade <= 0) {
		goneIsDone();
	}
}

/// The one that is heard belongs to another song now, or to none. One that was still on its way out is cut.
void letGoOfRunning(bool ours) {
	goneIsDone();
	if (now.runningFade > 0) {
		now.gone = now.running;
		now.goneIsOurs = ours;
		now.goneFade = now.runningFade;
		now.goneGain = now.songGain;
	}
	else if (ours) {
		leave(now.running);
	}
	now.running = nullptr;
}
} // namespace

Part::~Part() {
	if (texture_ == nullptr) {
		return;
	}
	if (now.gone == texture_) {
		now.goneIsOurs = true;
	}
	else if (now.running == texture_) {
		letGoOfRunning(true);
	}
	else {
		delete texture_;
	}
}

void Part::prepare(bool sends) {
	if (InAudioRoutine::now()) {
		return;
	}
	freeWhatIsLeft();
	sends_ = sends;
	bool const wanted = sends && !settings.off();
	if (texture_ != nullptr && finished_ && now.gone != texture_) {
		if (now.running == texture_) {
			now.running = nullptr;
		}
		delete texture_;
		texture_ = nullptr;
	}
	if (texture_ == nullptr && wanted) {
		Texture* const made = new (std::nothrow) Texture;
		finished_ = false;
		quietFor_ = tail_ = 0;
		limitedFor_ = 0;
		fade_ = 0;
		stepsBack = 0;
		texture_ = made;
	}
}

bool Part::freeze(bool on) {
	if (texture_ == nullptr || finished_) {
		return !on;
	}
	if (on && !texture_->frozen()) {
		stepsBack = 0;
	}
	texture_->freeze(on);
	quietFor_ = tail_ = 0;
	finished_ = !on && settings.off() && fade_ <= 0; // What it held with the return off isn't heard any more
	return true;
}

bool Part::frozen() const {
	return texture_ != nullptr && !finished_ && texture_->frozen();
}

bool starts(Part& part, size_t frames) {
	now.render++;
	Texture* const texture = part.texture_;
	if (now.running != nullptr && now.running != texture) { // Another song's turn
		letGoOfRunning(false);
	}
	// Frozen with the return off, what it holds is kept, and it isn't run
	bool const silent = part.settings.off() && part.fade_ <= 0;
	bool const runs = texture != nullptr && !part.finished_ && !silent && now.gone != texture;
	if ((!runs && now.gone == nullptr) || frames == 0 || frames > kMostFrames) {
		return false;
	}
	now.running = runs ? texture : now.running;
	now.renders = runs;
	if (runs) {
		std::memset(now.sent, 0, sizeof(FloatFrame) * frames);
	}
	return true;
}

bool listening() {
	return now.renders;
}

TrackTap::TrackTap(Send& send, int32_t const* mix, size_t frames) : send_(send), mix_(mix), frames_(frames) {
	std::memcpy(now.before, mix, sizeof(int32_t) * 2 * frames);
	now.drums = send.byDrum || send.byShare != 0;
	now.drumsTaken = false;
	if (now.drums) {
		std::memset(now.drumBus, 0, sizeof(int32_t) * 2 * frames);
	}
}

TrackTap::~TrackTap() {
	float const gain = sendGain(send_.amount);
	float const whole = send_.byDrum ? 0 : gain;
	float const byShare = send_.byDrum ? gain : 0;
	if (whole != 0 || send_.whole != 0) {
		haze::send(mix_, now.before, frames_, send_.whole, whole);
	}
	if (now.drums && now.drumsTaken) {
		haze::send(now.drumBus, nullptr, frames_, send_.byShare, byShare);
	}
	send_.whole = whole;
	send_.byShare = byShare;
	now.drums = false;
}

DrumTap::DrumTap(Share& share, int32_t const* kit, size_t frames)
    : share_(now.drums ? &share : nullptr), kit_(kit), frames_(frames) {
	if (share_ != nullptr) {
		std::memcpy(now.drumBefore, kit, sizeof(int32_t) * 2 * frames);
	}
}

DrumTap::~DrumTap() {
	if (share_ == nullptr) {
		return;
	}
	float const to = share_->gain();
	float gain = share_->renderedIn != 0 && share_->renderedIn == now.render - 1 ? share_->now : to;
	float const step = (to - gain) / static_cast<float>(frames_);
	for (size_t i = 0; i < frames_; i++) {
		gain += step;
		for (size_t side = 2 * i; side < 2 * i + 2; side++) {
			int32_t const part =
			    static_cast<int32_t>(static_cast<float>(difference(kit_[side], now.drumBefore[side])) * gain);
			now.drumBus[side] = static_cast<int32_t>(static_cast<uint32_t>(now.drumBus[side]) + static_cast<uint32_t>(part));
		}
	}
	share_->now = to;
	share_->renderedIn = now.render;
}

int32_t* drumsRendered() {
	if (!now.drums) {
		return nullptr;
	}
	now.drumsTaken = true;
	return now.drumBus;
}

void returns(Part& part, int32_t* mix, size_t frames, Moment const& moment) {
	if (now.gone != nullptr) {
		// The new song still has to put its effects and volume on this buffer.
		now.goneMix = mix;
		now.goneFrames = frames;
	}
	if (!std::exchange(now.renders, false)) {
		return;
	}
	Texture* const texture = now.running;
	texture->set(soundOf(part.settings, moment.sixteenth, part.stepsBack));
	int32_t const most = mostGrains(moment.direness);
	texture->limitGrains(most);
	texture->render(now.sent, now.heard, frames);

	int32_t const length = static_cast<int32_t>(frames);
	part.limitedFor_ = texture->limited() ? 3 * 44100 / 2 : std::max(part.limitedFor_ - length, 0);

	// Nothing is sent any more: what is left dies away. Frozen it stays
	float const peak = texture->takePeak();
	bool ends = false;
	if (part.sends_ || texture->frozen()) {
		part.quietFor_ = 0;
		part.tail_ = 0;
	}
	else {
		part.quietFor_ = peak > kQuiet ? 0 : part.quietFor_ + length;
		part.tail_ += length;
		ends = part.quietFor_ > kQuietFor || part.tail_ > kLongestTail;
	}
	bool const silent = part.settings.off();
	bool const out = ends || silent;
	add(mix, now.heard, frames, part.fade_, out ? -kFadeStep : kFadeStep, kFullScale);
	part.fade_ = std::clamp(part.fade_ + (out ? -kFadeStep : kFadeStep) * static_cast<float>(length), 0.0f, 1.0f);
	now.runningFade = part.fade_;
	// Off and frozen, the second is kept for when the return is turned up again
	part.finished_ = out && part.fade_ <= 0 && !texture->frozen();
}

void songGain(float gain) {
	now.songGain = gain;
	if (now.goneMix != nullptr) {
		renderGone(std::exchange(now.goneMix, nullptr), now.goneFrames);
	}
}

void goesOn(int32_t* mix, size_t frames) {
	if (now.gone != nullptr && frames <= kMostFrames) {
		renderGone(mix, frames);
	}
}

} // namespace hosted::haze
