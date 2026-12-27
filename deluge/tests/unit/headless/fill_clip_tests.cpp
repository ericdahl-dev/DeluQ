// FILL clips (and ONCE clips) launched, soloed and un-muted where nothing else plays (engine patch 0084). A FILL clip plays
// up to a launch and ends with it. Session::userWantsToArmClipsToStartOrSolo() took the length of the clip to wait for,
// also where there is none, and crashed. Needs a card of 32 KiB clusters (HEADLESS_CARD).
#include "sampled_song.h"
#include "launch_styles.h"
#include "simulated_main_loop.h"
#include "command_path_engine.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/clip/clip.h"
#include "playback/mode/session.h"
#include <optional>

using namespace sampled_song;
using launch_styles::Styled;

namespace {
enum class Clock {
	own,       ///< Its own, sent out as MIDI clock: the default
	metronome, ///< Its own, not sent out, with the metronome on
	midiIn,    ///< Follows MIDI clock
	unheard    ///< Its own, which nobody hears: no bar to keep to
};
enum class By { pad, shiftPad, soloPad, shiftSoloPad, sectionPad, pushMute, pushSolo };
} // namespace

TEST_GROUP(FillClip) {
	std::optional<MainLoop> loop;
	bool const midiOut = playbackHandler.midiOutClockEnabled;
	bool const midiIn = playbackHandler.midiInClockEnabled;
	bool following = false;

	void teardown() override {
		stop();
		playbackHandler.midiOutClockEnabled = midiOut;
		playbackHandler.midiInClockEnabled = midiIn;
		currentUIMode = UI_MODE_NONE;
	}
	void stop() {
		if (playbackHandler.playbackState) {
			playbackHandler.endPlayback();
		}
		playbackHandler.metronomeOn = false;
		loop.reset();
	}
	/// Loads a song of these clips and plays it for half a second, in the song view.
	void play(std::vector<Styled> const& clips, Clock clock = Clock::own) {
		stop();
		mountTheCard();
		std::string const text = launch_styles::songText(clips);
		writeCardFile("SONGS/DELUQTST.XML", text.data(), text.size());
		loadSong("SONGS/DELUQTST.XML");
		loop.emplace();
		changeRootUI(&sessionView);
		loop->run(0.1);
		following = clock == Clock::midiIn;
		playbackHandler.metronomeOn = clock == Clock::metronome;
		playbackHandler.midiOutClockEnabled = clock == Clock::own;
		playbackHandler.midiInClockEnabled = following;
		if (following) {
			playbackHandler.startMessageReceived();
		}
		else {
			playbackHandler.playButtonPressed(0);
		}
		run(0.5);
		CHECK_EQUAL(following, playbackHandler.isExternalClockActive());
		CHECK(playbackHandler.isEitherClockActive());
	}
	void run(double seconds) {
		if (!following) {
			loop->run(seconds);
			return;
		}
		for (int i = 0; i < int(std::lround(seconds * 48)); i++) { // 24 clocks a quarter note
			loop->run(1. / 48);
			playbackHandler.clockMessageReceived(AudioEngine::audioSampleTimer);
		}
	}
	static Clip* clip(int which) { return currentSong->sessionClips.getClipAtIndex(which); }
	static bool on(int which) { return currentSong->isClipActive(clip(which)); }
	/// The clips that play, one character each.
	static std::string playing() {
		std::string all;
		for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
			all += on(i) ? '1' : '0';
		}
		return all;
	}
	/// What plays now and after each further half second: "00 01 01 00".
	std::string next(int halves) {
		std::string all;
		for (int i = 0; i < halves; i++) {
			run(0.5);
			all += (i ? " " : "") + playing();
		}
		return all;
	}
	static void ask(int which, By by) {
		using namespace deluge::hid::button;
		using command_path::SwitchTrack;
		if (by == By::pushMute || by == By::pushSolo) {
			currentSong->setCurrentClip(clip(which));
			CHECK(command_path::act(
			    SwitchTrack{.window = 0,
			                .strip = SwitchTrack::kSelected,
			                .what = by == By::pushMute ? SwitchTrack::What::mute : SwitchTrack::What::solo}));
			return;
		}
		int const row = which - currentSong->songViewYScroll;
		int const column = by == By::sectionPad ? kDisplayWidth + 1 : kDisplayWidth;
		bool const solo = by == By::soloPad || by == By::shiftSoloPad;
		bool const shift = by == By::shiftPad || by == By::shiftSoloPad;
		Buttons::buttonAction(X_ENC, solo, false);
		Buttons::buttonAction(SHIFT, shift, false);
		sessionView.padAction(column, row, 127);
		sessionView.padAction(column, row, 0);
		Buttons::buttonAction(SHIFT, false, false);
		Buttons::buttonAction(X_ENC, false, false);
	}
	static std::string named(By by, Clock clock) {
		return "by " + std::to_string(int(by)) + ", clock " + std::to_string(int(clock));
	}
};

namespace {
constexpr Styled kOff{.on = false};
constexpr Styled kFill{.style = "fill", .on = false, .section = 1, .ticks = 192}; ///< Half a bar
} // namespace

// Half a second into a bar of 2 s in which nothing plays, a FILL clip of half a bar is launched by its pad, soloed, or its
// section launched. It plays the bar's second half and is off at the next bar, as it is next to a clip that plays.
TEST(FillClip, WithNothingElsePlayingItEndsAtTheNextBar) {
	if (noRealCard()) {
		return;
	}
	for (Clock const clock : {Clock::own, Clock::metronome, Clock::midiIn}) {
		for (By const by : {By::pad, By::soloPad, By::sectionPad}) {
			play({kOff, kFill}, clock);
			ask(1, by);
			CHECK_FALSE(on(1));
			run(0.1); // off the beats
			STRCMP_EQUAL_TEXT("01 01 00 00 00", next(5).c_str(), named(by, clock).c_str());
			CHECK(playbackHandler.isEitherClockActive());
		}
	}
	play({{}, kFill});
	ask(1, By::pad);
	run(0.1);
	STRCMP_EQUAL("11 11 10 10", next(4).c_str());
}

// Shift and the pad, and the Push's Mute and Solo, start a clip at once; but a FILL or a ONCE clip the firmware leaves off
// then, next to one that plays or not.
TEST(FillClip, AtOnceItStaysOffWithOrWithoutAnother) {
	if (noRealCard()) {
		return;
	}
	for (Styled const other : {kOff, Styled{}}) {
		for (char const* style : {"fill", "once"}) {
			for (Clock const clock : {Clock::own, Clock::midiIn}) {
				for (By const by : {By::shiftPad, By::shiftSoloPad, By::pushMute, By::pushSolo}) {
					play({other, {.style = style, .on = false}}, clock);
					ask(1, by);
					std::string const expected = other.on ? "10 10 10 10" : "00 00 00 00";
					STRCMP_EQUAL_TEXT(expected.c_str(), next(4).c_str(), named(by, clock).c_str());
				}
			}
		}
	}
}

// With no clock anyone hears there is no bar to wait for: the song starts again with the clip, as with any other clip.
TEST(FillClip, WithNoClockToKeepToItStartsAtOnce) {
	if (noRealCard()) {
		return;
	}
	for (char const* style : {"default", "once", "fill"}) {
		for (By const by : {By::pad, By::shiftPad, By::soloPad, By::shiftSoloPad, By::pushMute, By::pushSolo}) {
			play({kOff, {.style = style, .on = false}}, Clock::unheard);
			ask(1, by);
			STRCMP_EQUAL_TEXT("01", playing().c_str(), named(by, Clock::unheard).c_str());
			CHECK_COMPARE(playbackHandler.getActualSwungTickCount(), <, 5);
			run(0.5);
			CHECK_COMPARE(std::abs(int(clip(1)->getLivePos()) - 96), <=, 2);
		}
	}
	play({kOff, kFill}, Clock::unheard);
	ask(1, By::sectionPad); // a section's FILL clips only play up to a launch, and there is none
	STRCMP_EQUAL("00 00", next(2).c_str());
	CHECK(playbackHandler.isEitherClockActive());
}

// Another clip is to start at the next bar: the FILL clip plays up to that, whichever of the two was asked for first.
TEST(FillClip, ItPlaysUpToTheLaunchOfAnother) {
	if (noRealCard()) {
		return;
	}
	for (By const by : {By::pad, By::soloPad, By::sectionPad}) {
		for (bool const fillFirst : {false, true}) {
			play({{.on = false}, kFill, {.on = false, .section = 2}});
			ask(fillFirst ? 1 : 0, fillFirst ? by : By::pad);
			ask(fillFirst ? 0 : 1, fillFirst ? By::pad : by);
			run(0.1);
			// A section launched calls off what was to start before it
			std::string const expected = by == By::sectionPad && !fillFirst ? "010 010 000 000" : "010 010 100 100";
			STRCMP_EQUAL_TEXT(expected.c_str(), next(4).c_str(), named(by, Clock::own).c_str());
		}
	}
}

// The FILL clip is the only one that plays, and is soloed: by its pad it ends at the bar, at once it plays on.
TEST(FillClip, SoloedAsTheOnlyOneThatPlays) {
	if (noRealCard()) {
		return;
	}
	for (Clock const clock : {Clock::own, Clock::midiIn}) {
		play({kOff, {.style = "fill", .ticks = 192}}, clock);
		ask(1, By::soloPad);
		run(0.1);
		STRCMP_EQUAL("01 01 00 00", next(4).c_str());
		for (By const by : {By::shiftSoloPad, By::pushSolo}) {
			play({kOff, {.style = "fill", .ticks = 192}}, clock);
			ask(1, by);
			STRCMP_EQUAL("01 01 01 01", next(4).c_str());
		}
	}
}

// Sections that follow each other, one of them of FILL clips only: after it nothing plays, and the next section's launch has
// no clip to wait for. In the grid layout the next may have no clips at all.
TEST(FillClip, ASectionOfFillsOnlyIsFollowedByTheNext) {
	if (noRealCard()) {
		return;
	}
	for (Clock const clock : {Clock::own, Clock::midiIn}) {
		for (bool const grid : {false, true}) {
			play({kOff, kFill, {.on = false, .section = 3}}, clock);
			currentSong->sessionLayout =
			    grid ? SessionLayoutType::SessionLayoutTypeGrid : SessionLayoutType::SessionLayoutTypeRows;
			for (int s = 0; s < 4; s++) {
				currentSong->sections[s].num_repetitions = 1;
			}
			session.armSection(1, 0);
			run(0.1);
			STRCMP_EQUAL(grid ? "010 010 000 000 000 000 000 000 000 000 001 001" // section 2, empty, and then 3
			                  : "010 010 000 000 000 000 100 100 100 100",
			             next(grid ? 12 : 10).c_str());
		}
	}
}

// Another clip is soloed at once while a FILL clip waits to start. That calls the FILL clip off, but at its time the solo
// ended, by itself: the rest of the song was let back in.
TEST(FillClip, ASoloStaysWhenAFillIsDue) {
	if (noRealCard()) {
		return;
	}
	for (By const by : {By::shiftSoloPad, By::pushSolo}) {
		play({{}, kFill, {}});
		ask(1, By::pad);
		ask(0, by);
		STRCMP_EQUAL("100", playing().c_str());
		run(0.1);
		STRCMP_EQUAL("100 100 100 100 100 100", next(6).c_str());
		CHECK(clip(0)->soloingInSessionMode);
		ask(0, by); // and it ends as ever
		run(2);
		STRCMP_EQUAL("101", playing().c_str());
	}
}
