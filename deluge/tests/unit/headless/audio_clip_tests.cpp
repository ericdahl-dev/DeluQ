// Audio clips (audio tracks) in a song (sampled_song.h): in time with it, at the clip's pitch, whatever the tempo, in
// the session and in the arrangement.
#include "sampled_song.h"
#include "host_divide.h"
#include "model/clip/audio_clip.h"
#include "playback/mode/session.h"

using namespace sampled_song;

namespace {
constexpr char const* kSpeedIndependent = "pitchSpeedIndependent=\"1\"";
constexpr char const* kLinked = "pitchSpeedIndependent=\"0\"";
constexpr int kBar = 384;             // ticks
constexpr int kTwoSeconds = 2 * 44100; // STEPS's length: a bar at 120 BPM

/// Two seconds, a bar at 120 BPM: a beat (half a second) each of 300, 400, 500 and 600 Hz, each fading in and out over
/// 5 ms.
std::string steps() {
	return putWav("STEPS", 2, [](double t, int) {
		double const into = std::fmod(t, 0.5);
		return 0.5 * std::sin(2 * M_PI * (300 + 100 * int(t / 0.5)) * t) * std::min({1.0, into * 200, (0.5 - into) * 200});
	});
}
/// Fails unless the bar from this time, with beats this long, is STEPS's: each beat's pitch, times this, in the beat's
/// middle.
void isTheBar(Heard const& heard, double from, double beat, double times, char const* file, size_t line) {
	for (int i = 0; i < 4; i++) {
		soundsAs((300 + 100 * i) * times, heard, from + (i + 0.2) * beat, from + (i + 0.8) * beat, file, line);
	}
}
#define IS_THE_BAR(heard, from, beat, times) isTheBar(heard, from, beat, times, __FILE__, __LINE__)
} // namespace

TEST_GROUP(AudioClip){};

TEST(AudioClip, AtItsOwnTempoItPlaysAndLoopsInTime) {
	if (noRealCard()) {
		return;
	}
	loadSong(SongFile(120).audioClip(steps(), 0, kTwoSeconds, kBar, kSpeedIndependent));
	Playing song;
	song.render(4.5);
	IS_THE_BAR(song.heard, 0, 0.5, 1);
	IS_THE_BAR(song.heard, 2, 0.5, 1);
	song.stop();
	size_t const stopped = song.heard.left.size();
	song.render(0.5);
	IS_SILENT(song.heard, stopped / kRate + 0.1, stopped / kRate + 0.5);
}

// Time-stretch: at slower and faster tempos the bar takes its new time, at the same pitch, with no gap.
TEST(AudioClip, AtOtherTemposItKeepsItsPitchAndTheSongsTime) {
	if (noRealCard()) {
		return;
	}
	auto const path = steps();
	for (double const bpm : {60.0, 100.0, 150.0, 240.0}) {
		loadSong(SongFile(bpm).audioClip(path, 0, kTwoSeconds, kBar, kSpeedIndependent));
		Playing song;
		song.render(9 * 60 / bpm);
		IS_THE_BAR(song.heard, 0, 60 / bpm, 1);
		IS_THE_BAR(song.heard, 4 * 60 / bpm, 60 / bpm, 1);
	}
}

// Digital silence in a time-stretched clip: finding its transients divides by how much the signal moves, which is
// nothing. That is harmless on a Deluge, and must be here (../firmware/host_divide.h).
TEST(AudioClip, SilenceInAStretchedClipIsSilent) {
	if (noRealCard()) {
		return;
	}
	auto const path = putWav("PAUSE", 2, [](double t, int) { return t < 1 ? 0.5 * std::sin(2 * M_PI * 300 * t) : 0.0; });
	loadSong(SongFile(100).audioClip(path, 0, kTwoSeconds, kBar, kSpeedIndependent));
	uint32_t const before = host_divide::byZero().count;
	Playing song;
	song.render(4.8);
	for (double const bar : {0.0, 2.4}) {
		SOUNDS_AS(300, song.heard, bar + 0.1, bar + 1.1);
		IS_SILENT(song.heard, bar + 1.4, bar + 2.3);
	}
	CHECK(host_divide::byZero().count > before); // It did divide: else this tests nothing
}

// Speed linked to pitch, as tape: in time too, its pitch following the tempo.
TEST(AudioClip, LinkedItsPitchFollowsTheTempo) {
	if (noRealCard()) {
		return;
	}
	auto const path = steps();
	for (double const bpm : {100.0, 150.0}) {
		loadSong(SongFile(bpm).audioClip(path, 0, kTwoSeconds, kBar, kLinked));
		Playing song;
		song.render(8 * 60 / bpm);
		IS_THE_BAR(song.heard, 0, 60 / bpm, bpm / 120);
		IS_THE_BAR(song.heard, 4 * 60 / bpm, 60 / bpm, bpm / 120);
	}
}

TEST(AudioClip, ATempoChangeWhileItPlaysKeepsItInTime) {
	if (noRealCard()) {
		return;
	}
	loadSong(SongFile(120).audioClip(steps(), 0, kTwoSeconds, kBar, kSpeedIndependent));
	Playing song;
	song.render(2);
	currentSong->setBPM(90, false);
	song.render(5.5);
	IS_THE_BAR(song.heard, 0, 0.5, 1);
	// From within a render window of the change, bars of 4 * 60 / 90 s.
	IS_THE_BAR(song.heard, 2, 60 / 90.0, 1);
	IS_THE_BAR(song.heard, 2 + 4 * 60 / 90.0, 60 / 90.0, 1);
}

TEST(AudioClip, ReversedItPlaysFromItsEnd) {
	if (noRealCard()) {
		return;
	}
	auto const path = steps();
	for (double const bpm : {120.0, 100.0}) {
		loadSong(SongFile(bpm).audioClip(path, 0, kTwoSeconds, kBar, std::string(kSpeedIndependent) + " reversed=\"1\""));
		Playing song;
		double const beat = 60 / bpm;
		song.render(4 * beat);
		for (int i = 0; i < 4; i++) {
			SOUNDS_AS(600 - 100 * i, song.heard, (i + 0.2) * beat, (i + 0.8) * beat);
		}
	}
}

TEST(AudioClip, TransposedAnOctaveItStaysInTime) {
	if (noRealCard()) {
		return;
	}
	loadSong(SongFile(120).audioClip(steps(), 0, kTwoSeconds, kBar, std::string(kSpeedIndependent) + " transpose=\"12\""));
	Playing song;
	song.render(2);
	IS_THE_BAR(song.heard, 0, 0.5, 2);
}

// Its pad in the song view mutes it at the end of its loop, and starts it again at the next.
TEST(AudioClip, MutedItIsSilentAndLaunchedAgainItIsInTime) {
	if (noRealCard()) {
		return;
	}
	auto const path = steps();
	// A second track, playing nothing, keeps the song's bars going.
	loadSong(SongFile(120)
	             .audioClip(path, 0, kTwoSeconds, kBar, kSpeedIndependent)
	             .synth("type=\"sine\"", "", SongFile::row(60, {})));
	Clip* clip = nullptr;
	for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		if (currentSong->sessionClips.getClipAtIndex(i)->type == ClipType::AUDIO) {
			clip = currentSong->sessionClips.getClipAtIndex(i);
		}
	}
	CHECK(clip != nullptr);
	Playing song;
	song.render(1);
	session.toggleClipStatus(clip, nullptr, false, 0);
	song.render(2);
	session.toggleClipStatus(clip, nullptr, false, 0);
	song.render(3);
	IS_THE_BAR(song.heard, 0, 0.5, 1);
	IS_SILENT(song.heard, 2.1, 3.9);
	IS_THE_BAR(song.heard, 4, 0.5, 1);
}

// clipInstances: 8 hex digits each of position, length and clip: here the clip from the second bar, a bar long.
TEST(AudioClip, InTheArrangementItPlaysWhereItIsPutAndASavedSongKeepsIt) {
	if (noRealCard()) {
		return;
	}
	loadSong(SongFile(100).audioClip(steps(), 0, kTwoSeconds, kBar, std::string(kSpeedIndependent) + " transpose=\"-12\"",
	                                 "clipInstances=\"0x000001800000018000000000\""));
	saveAndLoadAgain();
	Playing song(true);
	song.render(7.6);
	IS_SILENT(song.heard, 0, 2.39);
	IS_THE_BAR(song.heard, 2.4, 0.6, 0.5);
	IS_SILENT(song.heard, 4.9, 7.6);
}

TEST(AudioClip, WithNoMemoryLeftTheEnginePlaysOnAndTheClipComesBack) {
	if (noRealCard()) {
		return;
	}
	loadSong(SongFile(100).audioClip(steps(), 0, kTwoSeconds, kBar, kSpeedIndependent));
	{
		Blocks blocks;
		takeAllMemory(blocks);
		Playing song;
		song.render(5);
	}
	Playing song;
	song.render(2.4);
	IS_THE_BAR(song.heard, 0, 0.6, 1);
}
