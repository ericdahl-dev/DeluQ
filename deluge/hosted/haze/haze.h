/* SPDX-License-Identifier: GPL-3.0-or-later */
// HAZE in a song: what the engine's own classes hold of it (engine patches 0082 and 0083), and what the audio routine calls.
// One texture effect that every track sends to, as they send to the reverb. Plain C++, no firmware.
//
// - A track (Output) has a Send, a drum (SoundDrum) a Share, the song a Part: values of their own, no params of the Deluge.
// - Rendering a song: starts(), a TrackTap around each track that sends (and a DrumTap around each drum of a kit whose
//   drums don't all send the whole), then returns(), which adds what comes back to the tracks' mix. So everything the song
//   does to its mix is done to HAZE too: its volume, its effects, its compressor, a recording of it.
// - With nothing sent there is no memory for it, and a render asks once for the song and once for each track.
//
// All of it runs on the firmware's thread. Part::prepare() makes and frees the sound's 0.3 MB, so it is never called from the
// audio routine; the rest neither allocates nor waits.
#pragma once
#include "haze/haze_values.h"
#include <cstddef>
#include <cstdint>

namespace hosted::haze {

class Texture;

/// What a track sends.
struct Send {
	uint8_t amount = 0; ///< 0 to kMostSend; 0 is OFF
	/// A kit whose drums don't all send the whole: what is sent is then each drum's part, at the kit's volume and pan but
	/// ahead of the kit's own effects, as a drum's reverb send is. With every share at 100 % it is the kit as it is heard.
	bool byDrum = false;
	float whole = 0;   ///< The gains reached so far: a turn is heard without a step
	float byShare = 0; ///< The same for the drums' parts
	[[nodiscard]] bool wants() const { return amount != 0 || whole != 0 || byShare != 0; }
	/// Another instrument in the same track. The drums' shares stay with their kit, and so does byDrum.
	void takeOver(Send& before) {
		amount = before.amount;
		before.amount = 0;
	}
};
/// How much of its kit's send a drum gets.
struct Share {
	uint8_t percent = kFullShare;
	uint8_t loaded = kFullShare; ///< As the song's file has it, for putting it back
	/// The render its drum was last tapped in, by haze.cpp's count; 0: none. A turn glides only if that was the one just before:
	/// a drum that was silent has nothing to glide from
	uint32_t renderedIn = 0;
	float now = 1;
	[[nodiscard]] float gain() const { return static_cast<float>(percent) * (1.0f / kFullShare); }
};

/// What the render has to know of the song and the engine.
struct Moment {
	double sixteenth = 5512.5; ///< Samples
	int32_t direness = 0;      ///< AudioEngine::cpuDireness: 0, or up to 14 as the time gets short
};

/// The song's HAZE: its settings, and its sound while there is one.
class Part {
public:
	Part() = default;
	~Part();
	Part(Part const&) = delete;
	Part& operator=(Part const&) = delete;

	Settings settings;

	/// Makes the sound if there is to be one and has to be none yet, and frees what is no longer heard. sends: whether any
	/// track does. After every change of the settings or a send, and now and then; never in the audio routine (it then does
	/// nothing). Without the memory HAZE stays silent.
	void prepare(bool sends);

	/// Holds the last second, or lets it go, from the next sample rendered on. True if it now is as asked: with no sound
	/// there is nothing to hold.
	bool freeze(bool on);
	[[nodiscard]] bool frozen() const;
	/// A frozen DELAY's POSITION, in sixteenths back. Performance: not in the settings. 0 at every freeze.
	int32_t stepsBack = 0;

	/// Whether there is a sound, so its memory. For tests and for the state shown.
	[[nodiscard]] bool made() const { return texture_ != nullptr; }
	/// Whether grains were held back in the last 1.5 s to leave the engine its time.
	[[nodiscard]] bool limited() const { return limitedFor_ > 0; }

private:
	friend bool starts(Part& part, size_t frames);
	friend void returns(Part& part, int32_t* mix, size_t frames, Moment const& moment);
	Texture* texture_ = nullptr;
	bool sends_ = false;
	bool finished_ = false;   ///< It has died away and is no longer run
	int32_t quietFor_ = 0;    ///< Samples since anything was heard, nothing being sent
	int32_t tail_ = 0;        ///< Samples since nothing was sent any more
	int32_t limitedFor_ = 0;  ///< Samples still to be shown as limited
	float fade_ = 0;          ///< In at the start, out at the end
};

/// The audio routine, ahead of the song's tracks. False: nothing of HAZE this time, and none of the rest is called.
bool starts(Part& part, size_t frames);
/// Whether a TrackTap is worth making: between starts() that said yes and returns().
bool listening();

/// Around the render of a track that sends, into mix: what it adds is sent.
class TrackTap {
public:
	TrackTap(Send& send, int32_t const* mix, size_t frames);
	~TrackTap();
	TrackTap(TrackTap const&) = delete;
	TrackTap& operator=(TrackTap const&) = delete;

private:
	Send& send_;
	int32_t const* mix_;
	size_t frames_;
};

/// Around the render of a drum into its kit's buffer. Does nothing unless the kit sends by its drums.
class DrumTap {
public:
	DrumTap(Share& share, int32_t const* kit, size_t frames);
	~DrumTap();
	DrumTap(DrumTap const&) = delete;
	DrumTap& operator=(DrumTap const&) = delete;

private:
	Share* share_;
	int32_t const* kit_;
	size_t frames_;
};
/// The drums' parts of the kit that is rendered, for the kit to put its volume and pan on; null if it doesn't send by its
/// drums. Unless this is asked for they aren't sent.
int32_t* drumsRendered();

/// The audio routine, after the song's tracks: HAZE's sound of what was sent, added to their mix.
void returns(Part& part, int32_t* mix, size_t frames, Moment const& moment);

/// After each returns(), with its mix still in place: add the previous song's fade and keep this song's gain for its own.
void songGain(float gain);
/// The audio routine, with no song there: the last of the HAZE of the song that has gone.
void goesOn(int32_t* mix, size_t frames);

} // namespace hosted::haze
