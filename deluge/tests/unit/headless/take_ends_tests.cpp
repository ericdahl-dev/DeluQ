// What an audio clip's take was as it ended is what a song saved in the middle of it has, whatever that depended on: swing, a
// tempo changed on the way, another machine's clock, the arranger's zoom and what stands behind it, overdubs of several rounds, a
// stop just before the end (engine patch 0121, deluge/hosted/take_end.h). One performance is compared three ways: the clip as it
// was when the take was over, the song saved amid the take loaded afresh, and that one saved once more and loaded again. And a
// take that broke off, or can't be read, isn't lost to a later save. Needs a card like a real one's (HEADLESS_CARD, 32 KiB
// clusters).
#include "nearly_full.h"
#include "host_card.h"
#include "saved_midway.h"
#include "model/action/action_logger.h"
#include "model/instrument/instrument.h"
#include "popup_text.h"
#include <cmath>
#include <functional>
#include <optional>
#include <string>

using namespace saved_midway;

namespace {
/// The tests' song with a tune to record, of a note each eighth at 120 BPM, so that the wrong length or place is heard.
/// It never rests, not even at another tempo: a track that is silent isn't recorded meanwhile, and its take is so much shorter.
SongFile aTune(std::string const& path = "", int end = 0, int clipTicks = kBar, char const* mode = "Player",
               std::string const& attributes = "") {
	auto const tune = [](double t, int) {
		int const note = std::min((int)(t * 4), 7);
		double const at = t - note / 4.;
		return 0.5 * std::sin(2 * M_PI * (300 + 60 * note) * at) * std::min(1., (0.25 - at) * 100);
	};
	SongFile song(120);
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("TUNE", 2, tune) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"88200\" />\n", SongFile::row(60, {{0, kBar}}));
	song.audioClip(path, 0, end, clipTicks, "isArmedForRecording=\"1\" " + attributes,
	               std::string("mode=\"") + mode + "\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"");
	return song;
}
/// The clip as it sounds by itself for so long, at this tempo.
Heard alone(MainLoop& loop, double seconds, uint64_t tempo) {
	currentSong->restoreClockTempo(tempo);
	currentSong->swingAmount = 0;
	jcong = 380116160;
	return playedAlone(loop, seconds);
}
/// Fails unless both sound the same: as loud, and at the same pitch, in all but a few of their 50 ms.
void soundTheSame(Heard const& one, Heard const& other, std::string const& when) {
	int differ = 0, all = 0, loud = 0;
	for (double t = 0.05; t + 0.05 <= std::min(one.left.size(), other.left.size()) / kRate; t += 0.05) {
		double const a = one.rms(t, t + 0.05), b = other.rms(t, t + 0.05);
		bool const same = std::abs(a - b) < 0.005 + 0.15 * a
		                  && (a < 0.01 || std::abs(one.hz(t, t + 0.05) - other.hz(t, t + 0.05)) < 0.03 * one.hz(t, t + 0.05));
		differ += same ? 0 : 1;
		loud += a > 0.01 ? 1 : 0;
		all++;
	}
	CHECK_TEXT(loud > all / 4, ("there is something to hear, " + when).c_str());
	CHECK_COMPARE_TEXT(differ * 4, <=, all, (std::to_string(differ) + " of " + std::to_string(all) + " differ, " + when).c_str());
}
bool automated(AudioClip& clip) {
	for (auto* summary = clip.paramManager.summaries; summary->paramCollection != nullptr; summary++) {
		if (summary->whichParamsAreAutomated[0] != 0 || summary->whichParamsAreAutomated[1] != 0) {
			return true;
		}
	}
	return false;
}
/// The song saved amid the take that is over now, by the name MIDWAY: loaded afresh it is what was heard, and so it is when
/// it has been saved again. The song's own tempo may have been changed after the save, which that can't have.
void hasWhatWasHeard(MainLoop& loop, std::string const& when, bool tempoToo = true) {
	Has const heard = has(audioClip());
	bool const wasAutomated = automated(audioClip());
	double const seconds = std::min(2.2 * heard.ticks * currentSong->getTimePerTimerTickFloat() / 44100., 6.);
	Heard const live = alone(loop, seconds, heard.tempo);
	std::string song = "MIDWAY";
	for (char const* const next : {"MIDWAY2", "MIDWAY3"}) {
		std::string const what = when + ", " + song;
		loadAfresh(loop, song.c_str());
		Has loaded = has(audioClip());
		if (!tempoToo) {
			loaded.tempo = heard.tempo;
		}
		isTheSame(heard, loaded, what.c_str());
		CHECK_EQUAL_TEXT(wasAutomated, automated(audioClip()), what.c_str());
		save(next); // before it is played
		soundTheSame(live, alone(loop, seconds, heard.tempo), what);
		song = next;
	}
}
/// As the tempo knob does.
void setTempo(double bpm) {
	currentSong->setClockTempoFromNumSamples(44100 * 60 / (bpm * 96));
}
void setSwing(int percent) {
	currentSong->swingAmount = percent - 50;
	currentSong->swingInterval = 5; // pairs of eighths, 96 ticks
}
/// The clip's length in ticks at a steady, straight tempo, by its samples.
double straightTicks(AudioClip& clip) {
	return clip.sampleHolder.getDurationInSamples(true) / (double)currentSong->getTimePerTimerTickFloat();
}
std::string told() {
	return popup_text::slot().read().text.data();
}
} // namespace

TEST_GROUP(TakeEnds) {
	void setup() override {
		if (!noRealCard()) { // which mounts it, and so starts the firmware
			changeRootUI(&sessionView);
		}
	}
	void teardown() override {
		playbackHandler.recording = RecordingMode::OFF;
		playbackHandler.midiInClockEnabled = clockIn;
		SampleRecorder::millisecondsBetweenSaves = betweenSaves;
		host_card::setBeforeOwnTransfer(nullptr);
		host_card::setFails(nullptr);
		display->cancelPopup();
	}
	uint32_t const betweenSaves = SampleRecorder::millisecondsBetweenSaves;
	bool const clockIn = playbackHandler.midiInClockEnabled;
};

// A clip of three eighths: under swing its rounds aren't as long as so many straight ticks.
TEST(TakeEnds, SwingDoesNotChangeATakesLength) {
	if (noRealCard()) {
		return;
	}
	for (int const swing : {60, 70}) {
		for (bool const overdub : {false, true}) {
			std::string const when = std::to_string(swing) + (overdub ? " %, an overdub" : " %");
			MainLoop loop;
			loadSong(overdub ? aTune(putWav("SINE300T", 0.75, sine(300)), 33075, 144, "Looper/FX") : aTune("", 0, 144));
			setSwing(swing);
			record();
			loop.run(0.3);
			CHECK(audioClip().getCurrentlyRecordingLinearly());
			save("MIDWAY");
			endWithTheLoop(audioClip());
			loop.run(1);
			CHECK_FALSE(audioClip().getCurrentlyRecordingLinearly());
			stop(loop);
			CHECK_EQUAL(144, audioClip().loopLength);
			CHECK_COMPARE_TEXT(straightTicks(audioClip()), >, 150, when.c_str()); // or this shows nothing
			hasWhatWasHeard(loop, when);
		}
	}
}

// The tempo changed after the save: the take's bars are as many, and longer.
TEST(TakeEnds, ATempoChangedOnTheWayDoesNotChangeATakesLength) {
	if (noRealCard()) {
		return;
	}
	for (bool const overdub : {false, true}) {
		std::string const when = overdub ? "an overdub" : "a first take";
		MainLoop loop;
		loadSong(overdub ? aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX") : aTune("", 0, kBar / 2));
		record();
		loop.run(0.4);
		save("MIDWAY");
		setTempo(60);
		loop.run(1);
		endWithTheLoop(audioClip());
		loop.run(2);
		CHECK_FALSE(audioClip().getCurrentlyRecordingLinearly());
		stop(loop);
		CHECK_EQUAL(kBar / 2, audioClip().loopLength);
		hasWhatWasHeard(loop, when, false);
	}
}

// Another machine's clock, at 100 beats a minute where the song's own tempo is 120.
TEST(TakeEnds, ATakeToAnotherMachinesClockHasItsLength) {
	if (noRealCard()) {
		return;
	}
	for (bool const overdub : {false, true}) {
		std::string const when = overdub ? "an overdub" : "a first take";
		MainLoop loop;
		loadSong(overdub ? aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX") : aTune("", 0, kBar / 2));
		auto const follow = [&loop](double seconds) {
			for (int i = 0; i < std::lround(seconds * 40); i++) { // 24 a quarter note
				loop.run(1. / 40);
				playbackHandler.clockMessageReceived(AudioEngine::audioSampleTimer);
			}
		};
		playbackHandler.midiInClockEnabled = true;
		playbackHandler.recordButtonPressed();
		playbackHandler.startMessageReceived();
		playbackHandler.clockMessageReceived(AudioEngine::audioSampleTimer);
		follow(1.5); // two quarter notes are 1.2 s
		CHECK(playbackHandler.isExternalClockActive());
		CHECK(audioClip().getCurrentlyRecordingLinearly());
		save("MIDWAY");
		follow(0.2);
		endWithTheLoop(audioClip());
		follow(1.5);
		CHECK_FALSE(audioClip().getCurrentlyRecordingLinearly());
		stop(loop);
		CHECK_EQUAL(kBar, audioClip().loopLength);
		hasWhatWasHeard(loop, when, false);
	}
}

// An overdub of three rounds, saved in each of them.
TEST(TakeEnds, AnOverdubHasAllItsRounds) {
	if (noRealCard()) {
		return;
	}
	for (double const at : {0.4, 1.4, 2.4}) {
		MainLoop loop;
		loadSong(aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX"));
		record();
		loop.run(at);
		save("MIDWAY");
		loop.run(2.6 - at);
		endWithTheLoop(audioClip());
		loop.run(1);
		stop(loop);
		CHECK_EQUAL(3 * kBar / 2, audioClip().loopLength);
		hasWhatWasHeard(loop, "saved at " + std::to_string(at) + " s");
	}
}

// Stopped 2 ms before the overdub's end: it never became the clip's.
TEST(TakeEnds, AnOverdubStoppedJustBeforeItsEndIsNotTheClips) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX"));
	Has const had = has(audioClip());
	record();
	loop.run(0.5);
	save("MIDWAY");
	SampleRecorder& recorder = *audioClip().recorder;
	while (recorder.numSamplesCaptured < 44100 - 150) {
		loop.run(0.0005);
	}
	CHECK_COMPARE(recorder.numSamplesCaptured, <, 44100);
	stop(loop);
	isTheSame(had, has(audioClip()), "stopped");
	hasWhatWasHeard(loop, "just before the end");
}

// What an overdub leaves of the clip's automation: none if it became the clip's, all if it didn't.
TEST(TakeEnds, AnOverdubTakesTheOldAutomationAway) {
	if (noRealCard()) {
		return;
	}
	for (bool const whole : {true, false}) {
		MainLoop loop;
		std::string text = aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX").text();
		std::string const plain = "<params volume=\"0x00000000\" pan=\"0x00000000\"";
		size_t const at = text.find(plain, text.find("<audioClip"));
		CHECK(at != std::string::npos);
		text.replace(at, plain.size(), "<params volume=\"0x00000000000000000000000080000000000000C0\" pan=\"0x00000000\"");
		writeCardFile("SONGS/AUTOMATE.XML", text.data(), text.size());
		loadSong("SONGS/AUTOMATE.XML");
		CHECK(automated(audioClip()));
		record();
		loop.run(0.5);
		save("MIDWAY");
		if (whole) {
			endWithTheLoop(audioClip());
			loop.run(1);
		}
		stop(loop);
		CHECK_EQUAL(!whole, automated(audioClip()));
		hasWhatWasHeard(loop, whole ? "whole" : "broken off");
	}
}

namespace {
/// Records the synth into the arranger from its start, saved after so long.
void recordInTheArranger(MainLoop& loop, double saved) {
	Output& synth = *currentSong->sessionClips.getClipAtIndex(0)->output;
	ClipInstance* const tone = synth.clipInstances.getElement(synth.clipInstances.insertAtKey(0));
	tone->clip = currentSong->sessionClips.getClipAtIndex(0);
	tone->length = 16 * kBar;
	audioClip().output->armedForRecording = true;
	currentSong->lastClipInstanceEnteredStartPos = 0;
	record();
	POINTERS_EQUAL(&arrangement, currentPlaybackMode);
	loop.run(saved);
	CHECK(audioClip().output->recordingInArrangement);
	save("MIDWAY");
}
struct Instance {
	int pos, length;
	Has clip;
};
std::vector<Instance> instances(Output& track) {
	std::vector<Instance> all;
	for (int i = 0; i < track.clipInstances.getNumElements(); i++) {
		ClipInstance const& one = *track.clipInstances.getElement(i);
		all.push_back({one.pos, one.length, has(static_cast<AudioClip&>(*one.clip))});
	}
	return all;
}
/// As hasWhatWasHeard(), of the audio track in the arranger.
void theArrangerHasWhatWasHeard(MainLoop& loop, std::string const& when) {
	auto const heard = instances(*audioClip().output);
	std::string song = "MIDWAY";
	for (char const* const next : {"MIDWAY2", "MIDWAY3"}) {
		std::string const what = when + ", " + song;
		currentSong->lastClipInstanceEnteredStartPos = -1;
		loadAfresh(loop, song.c_str());
		auto const loaded = instances(*audioClip().output);
		CHECK_EQUAL_TEXT(heard.size(), loaded.size(), what.c_str());
		for (size_t i = 0; i < heard.size(); i++) {
			std::string const which = what + ", instance " + std::to_string(i);
			CHECK_EQUAL_TEXT(heard[i].pos, loaded[i].pos, which.c_str());
			CHECK_EQUAL_TEXT(heard[i].length, loaded[i].length, which.c_str());
			Has clip = loaded[i].clip;
			clip.tempo = heard[i].clip.tempo; // a tempo changed after the save it can't have
			isTheSame(heard[i].clip, clip, which.c_str());
		}
		save(next);
		song = next;
	}
	currentSong->lastClipInstanceEnteredStartPos = -1;
}
} // namespace

namespace {
/// A clip of the arranger's own, which nothing else has, stands four bars from the start of the audio track.
void loadTwoClips() {
	loadSong(aTune(putWav("SINE300", 2, sine(300)), 88200));
	save("TWOCLIPS");
	std::string text = readCardFile("SONGS/TWOCLIPS.XML");
	size_t const from = text.find("<audioClip"), to = text.find("</audioClip>") + 12;
	std::string const only = text.substr(from, to - from);
	text.insert(text.find("</sessionClips>") + 15, "\n<arrangementOnlyTracks>\n" + only + "\n</arrangementOnlyTracks>\n");
	text.insert(text.find("<audioTrack") + 12, "clipInstances=\"0x000006000000018080000000\" ");
	writeCardFile("SONGS/TWOCLIPS.XML", text.data(), text.size());
	loadSong("SONGS/TWOCLIPS.XML");
	CHECK_EQUAL(1, audioClip().output->clipInstances.getNumElements());
	CHECK_EQUAL(1, currentSong->arrangementOnlyClips.getNumElements());
}
} // namespace

// The tempo slowed after the save, and another recording stands where the take ended by then: it was pushed out of the song.
TEST(TakeEnds, TheNextRecordingInTheArrangerStays) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadTwoClips();
	currentSong->xZoom[NAVIGATION_ARRANGEMENT] = 192;
	recordInTheArranger(loop, 0.8);
	setTempo(80);
	loop.run(12); // over the other's start, at four bars
	stop(loop);
	CHECK_EQUAL(2, audioClip().output->clipInstances.getNumElements());
	CHECK_EQUAL(1536, audioClip().output->clipInstances.getElement(0)->length);
	theArrangerHasWhatWasHeard(loop, "slower");
}

// Zoomed in after the save: the squares the take's end goes to are the ones of then.
TEST(TakeEnds, TheArrangersZoomIsTheOneAtTheTakesEnd) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aTune(putWav("SINE300", 2, sine(300)), 88200));
	currentSong->xZoom[NAVIGATION_ARRANGEMENT] = 192;
	recordInTheArranger(loop, 0.8);
	currentSong->xZoom[NAVIGATION_ARRANGEMENT] = 96;
	loop.run(0.7); // to tick 288
	stop(loop);
	CHECK_EQUAL(288, audioClip().output->clipInstances.getElement(0)->length);
	theArrangerHasWhatWasHeard(loop, "zoomed in");
}

// The take ends, as the player stops, while the song's file is written: its place in the arrangement is written already, its
// clip not yet. The file is written a cluster at a time, so a big clip stands between the two.
TEST(TakeEnds, ATakeThatEndsAsItsSongIsWrittenHasItsLength) {
	if (noRealCard()) {
		return;
	}
	std::string rows;
	for (int note = 0; note < 100; note++) {
		std::vector<std::pair<int, int>> notes;
		for (int i = 0; i < 64; i++) {
			notes.push_back({6 * i, 3});
		}
		rows += SongFile::row(note, notes);
	}
	SongFile song = aTune(putWav("SINE300", 2, sine(300)), 88200);
	song.synth("type=\"sine\"", "", rows); // it has no place in the arrangement, so it isn't heard
	int inTheMiddle = 0;
	int all = 0;
	for (int at = -1; at < all; at++) {
		std::string const when = "transfer " + std::to_string(at);
		MainLoop loop;
		loadSong(song);
		int transfers = 0;
		bool ended = false;
		host_card::setBeforeOwnTransfer([&] {
			if (Output::SongWrite::writing() && !AudioEngine::audioRoutineLocked && transfers++ == at) {
				playbackHandler.endPlayback();
				ended = true;
			}
		});
		recordInTheArranger(loop, 0.8);
		host_card::setBeforeOwnTransfer(nullptr);
		all = std::max(all, transfers);
		playbackHandler.recording = RecordingMode::OFF;
		if (!ended) {
			stop(loop);
			continue;
		}
		loop.run(0.5);
		std::string const text = readCardFile("SONGS/MIDWAY.XML");
		size_t const place = text.find("clipInstances=\"0x", text.find("<audioTrack"));
		CHECK_TEXT(place != std::string::npos, when.c_str());
		inTheMiddle += text.substr(place + 25, 8) == "00000001" && text.find("deluqAmidTake") != std::string::npos ? 1 : 0;
		theArrangerHasWhatWasHeard(loop, when);
	}
	CHECK_COMPARE(inTheMiddle, >, 0); // or this shows nothing
}

// Stopped before its end the take stays the clip's, as far as it goes, if a saved song has it: a second save took it out of the
// song.
TEST(TakeEnds, ATakeStoppedEarlyIsStillInTheSongWhenItIsSavedAgain) {
	if (noRealCard()) {
		return;
	}
	for (double const until : {1.2, 2.9}) { // in its first round, and in its second
		std::string const when = "stopped at " + std::to_string(until) + " s";
		MainLoop loop;
		loadSong(aTune());
		record();
		loop.run(0.5);
		save("MIDWAY");
		std::string const path = audioClip().recorder->sample->filePath.get();
		loop.run(until - 0.5);
		stop(loop);
		save("AGAIN");
		CHECK_TEXT(readCardFile("SONGS/AGAIN.XML").find(path) != std::string::npos, when.c_str());
		STRCMP_EQUAL(path.c_str(), audioClip().sampleHolder.filePath.get());
		CHECK_EQUAL_TEXT(until < 2 ? kBar : 2 * kBar, audioClip().loopLength, when.c_str());
		Heard const heard = playedAlone(loop, until + 0.6);
		CHECK_TEXT(heard.rms(0.1, until - 0.1) > 0.02, when.c_str());
		CHECK_TEXT(heard.rms(until + 0.1, until + 0.5) < 0.001, when.c_str());
		hasWhatWasHeard(loop, when);
	}
}

// That can be undone, as a whole take can: then the clip is empty, to record into again.
TEST(TakeEnds, ATakeStoppedEarlyCanBeUndone) {
	if (noRealCard()) {
		return;
	}
	for (double const until : {1.2, 2.9}) {
		MainLoop loop;
		loadSong(aTune());
		record();
		loop.run(0.5);
		save("MIDWAY");
		loop.run(until - 0.5);
		stop(loop);
		CHECK_FALSE(audioClip().isEmpty());
		CHECK(actionLogger.revert(BEFORE));
		CHECK(audioClip().isEmpty());
		CHECK_EQUAL(kBar, audioClip().loopLength);
		record();
		loop.run(0.5);
		CHECK(audioClip().getCurrentlyRecordingLinearly());
		stop(loop);
	}
}

// Not one that no song has: that is given up, as on the Deluge.
TEST(TakeEnds, ATakeStoppedEarlyThatNoSongHasIsGivenUp) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aTune());
	record();
	loop.run(1);
	stop(loop);
	CHECK(audioClip().isEmpty());
	CHECK_EQUAL(kBar, audioClip().loopLength);
}

// Undone, the take isn't the clip's; the song saved amid it still has it.
TEST(TakeEnds, ATakeUndoneOnItsWayIsNotTheClips) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aTune());
	record();
	loop.run(0.5);
	save("MIDWAY");
	loop.run(0.5);
	CHECK(audioClip().getCurrentlyRecordingLinearly());
	actionLogger.revert(BEFORE);
	CHECK_FALSE(audioClip().getCurrentlyRecordingLinearly());
	CHECK(audioClip().isEmpty());
	stop(loop);
	loadAfresh(loop, "MIDWAY");
	CHECK_FALSE(audioClip().isEmpty());
}

// Undone in its second round or its third. The song saved on the way has all of the take, as one that is stopped then does: undo
// takes the rounds that the clip grew by back first, and the take's file got the length of the first round.
TEST(TakeEnds, ATakeUndoneInALaterRoundHasAllItsRoundsInTheSongSaved) {
	if (noRealCard()) {
		return;
	}
	for (int const rounds : {2, 3}) {
		std::string const when = "undone in round " + std::to_string(rounds);
		MainLoop loop;
		loadSong(aTune());
		record();
		loop.run(2.0 * (rounds - 1) + 0.5);
		save("MIDWAY");
		loop.run(0.7);
		CHECK_EQUAL_TEXT(rounds * kBar, audioClip().loopLength, when.c_str());
		actionLogger.revert(BEFORE);
		CHECK_TEXT(audioClip().isEmpty(), when.c_str());
		CHECK_EQUAL_TEXT(kBar, audioClip().loopLength, when.c_str());
		stop(loop);
		std::string song = "MIDWAY";
		for (char const* const next : {"MIDWAY2", "MIDWAY3"}) {
			loadAfresh(loop, song.c_str());
			CHECK_EQUAL_TEXT(rounds * kBar, audioClip().loopLength, (when + ", " + song).c_str());
			DOUBLES_EQUAL_TEXT(rounds * 2 * 44100, audioClip().sampleHolder.getDurationInSamples(true), 100, (when + ", " + song).c_str());
			save(next);
			double const until = 2.0 * (rounds - 1) + 1.2;
			Heard const heard = playedAlone(loop, until + 0.6);
			CHECK_TEXT(heard.rms(until - 1, until - 0.1) > 0.02, (when + ", " + song).c_str());
			CHECK_TEXT(heard.rms(until + 0.1, until + 0.5) < 0.001, (when + ", " + song).c_str());
			song = next;
		}
	}
}

// An undo in a take that began before something else was done, here a change of the tempo: that is what is undone. The take goes on
// with all its rounds, for which the clip got too short: the take was squeezed into it. Undone once it has ended, it goes, and the
// clip is as long as it was; an overdub gives back what the clip had.
TEST(TakeEnds, AnUndoInATakeAfterATempoChangeLeavesTheTakeItsRounds) {
	if (noRealCard()) {
		return;
	}
	for (bool const overdub : {false, true}) {
		char const* const when = overdub ? "an overdub" : "a first take";
		MainLoop loop;
		loadSong(overdub ? aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX") : aTune("", 0, kBar / 2));
		std::string const had = audioClip().sampleHolder.filePath.get();
		record();
		loop.run(0.4);
		uint64_t const tempo = currentSong->timePerTimerTickBig;
		currentSong->setBPM(100, true);
		loop.run(1);
		CHECK_TEXT(audioClip().getCurrentlyRecordingLinearly(), when);
		CHECK_EQUAL_TEXT(kBar, audioClip().loopLength, when); // its second round

		actionLogger.revert(BEFORE);
		CHECK_TEXT(tempo == currentSong->timePerTimerTickBig, when);
		CHECK_TEXT(audioClip().getCurrentlyRecordingLinearly(), when);
		CHECK_EQUAL_TEXT(kBar, audioClip().loopLength, when);
		currentSong->setBPM(110, true); // so that the take's end is an action of its own too

		endWithTheLoop(audioClip());
		loop.run(1.5);
		CHECK_FALSE_TEXT(audioClip().getCurrentlyRecordingLinearly(), when);
		CHECK_EQUAL_TEXT(kBar, audioClip().loopLength, when);
		CHECK_COMPARE_TEXT(audioClip().sampleHolder.getDurationInSamples(true), >, 1.9 * 44100, when); // two rounds of 1 s or more

		actionLogger.revert(BEFORE);
		CHECK_EQUAL_TEXT(kBar / 2, audioClip().loopLength, when);
		STRCMP_EQUAL_TEXT(had.c_str(), audioClip().sampleHolder.filePath.get(), when);
		stop(loop);
	}
}

// An overdub of more than one round, stopped: the clip has what it had, and is as long as that. It was as long as the rounds, the
// old recording stretched over them.
TEST(TakeEnds, AnOverdubStoppedInItsSecondRoundLeavesTheClipAsItWas) {
	if (noRealCard()) {
		return;
	}
	for (bool const saved : {false, true}) {
		MainLoop loop;
		loadSong(aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX"));
		Has const had = has(audioClip());
		record();
		loop.run(1.3);
		if (saved) {
			save("MIDWAY");
		}
		loop.run(0.2);
		stop(loop);
		isTheSame(had, has(audioClip()), saved ? "saved" : "not saved");
		if (saved) {
			hasWhatWasHeard(loop, "stopped in its second round");
		}
	}
}

// The overdub's file can't be read as the song is loaded. The clip plays what it had, the screen says so, and the overdub stays
// the song's: found again, it is the clip's.
TEST(TakeEnds, AnOverdubThatIsNotThereIsMissedNotForgotten) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	std::string const before = putWav("SINE300H", 1, sine(300));
	loadSong(aTune(before, 44100, kBar / 2, "Looper/FX"));
	record();
	loop.run(0.5);
	save("MIDWAY");
	endWithTheLoop(audioClip());
	loop.run(1);
	stop(loop);
	Has const heard = has(audioClip());
	CHECK_EQUAL(FR_OK, f_rename(heard.file.c_str(), "AWAY.WAV"));
	display->cancelPopup();
	loadAfresh(loop, "MIDWAY");
	STRCMP_EQUAL(before.c_str(), audioClip().sampleHolder.filePath.get());
	std::string const name = heard.file.substr(heard.file.rfind('/') + 1);
	STRCMP_EQUAL(("MISSING: " + name).c_str(), told().c_str());
	save("MIDWAY2");
	CHECK_EQUAL(FR_OK, f_rename("AWAY.WAV", heard.file.c_str()));
	loadAfresh(loop, "MIDWAY2");
	isTheSame(heard, has(audioClip()), "found again");
}

// The card fails one read as the song is loaded. The clip has the overdub, from a later try, or the player is told that it hasn't.
TEST(TakeEnds, AnOverdubTheCardFailsOnceIsThereOrToldOf) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	std::string const before = putWav("SINE300H", 1, sine(300));
	loadSong(aTune(before, 44100, kBar / 2, "Looper/FX"));
	record();
	loop.run(0.5);
	save("MIDWAY");
	endWithTheLoop(audioClip());
	loop.run(1);
	stop(loop);
	std::string const overdub = has(audioClip()).file;
	int all = 0, there = 0;
	for (int at = -1; at < all; at++) {
		std::string const when = "access " + std::to_string(at) + " of " + std::to_string(all);
		loadSong(SongFile(120).audioClip(putWav("SHORT", 0.5, sine(300)), 0, 22050, 192));
		loop.run(0.2);
		forgetSamples();
		display->cancelPopup();
		int asked = 0;
		currentSong->setSongFullPath("SONGS/MIDWAY.XML");
		CHECK(openUI(&loadSongUI));
		host_card::setFails([&] { return asked++ == at; });
		loadSongUI.performLoad();
		host_card::setFails(nullptr);
		all = std::max(all, asked);
		if (currentSong->sessionClips.getNumElements() != 2) {
			continue; // the song itself couldn't be read
		}
		std::string const has = audioClip().sampleHolder.filePath.get();
		there += has == overdub ? 1 : 0;
		if (has != overdub) {
			CHECK_TEXT(told().starts_with("MISSING: "), (when + ": " + told()).c_str());
			save("MIDWAY2");
			loadAfresh(loop, "MIDWAY2");
			STRCMP_EQUAL_TEXT(overdub.c_str(), audioClip().sampleHolder.filePath.get(), when.c_str());
		}
	}
	CHECK_COMPARE(there, >, 0);
}

// Something else recorded into the clip since: the one that was missed isn't its any more.
TEST(TakeEnds, AnOverdubThatWasMissedGivesWayToTheNext) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	loadSong(aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX"));
	record();
	loop.run(0.5);
	save("MIDWAY");
	endWithTheLoop(audioClip());
	loop.run(1);
	stop(loop);
	std::string const first = has(audioClip()).file;
	CHECK_EQUAL(FR_OK, f_rename(first.c_str(), "AWAY.WAV"));
	loadAfresh(loop, "MIDWAY");
	audioClip().armedForRecording = true;
	record();
	loop.run(0.5);
	endWithTheLoop(audioClip());
	loop.run(1);
	stop(loop);
	Has const heard = has(audioClip());
	CHECK(heard.file != first);
	save("MIDWAY2");
	CHECK_EQUAL(FR_OK, f_rename("AWAY.WAV", first.c_str()));
	loadAfresh(loop, "MIDWAY2");
	isTheSame(heard, has(audioClip()), "the next");
}

// A clip whose recording isn't on the card is empty, and can be recorded into. A song saved on the way named the old one still.
TEST(TakeEnds, ATakeOverAMissingRecordingIsInTheSong) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	putWav("SINE441", 1, sine(441));
	loadSong(aTune("SAMPLES/DELUQTST/NOTHERE.WAV", 88200));
	CHECK(audioClip().isEmpty());
	record();
	loop.run(0.5);
	CHECK(audioClip().getCurrentlyRecordingLinearly());
	save("MIDWAY");
	CHECK(readCardFile("SONGS/MIDWAY.XML").find("NOTHERE") == std::string::npos);
	endWithTheLoop(audioClip());
	loop.run(2);
	stop(loop);
	hasWhatWasHeard(loop, "over a missing one");
}

// The card fills up after the save. What it took is as long, and where, it was: here in the arranger, slower at the end.
TEST(TakeEnds, ATakeAFullCardCutShortHasItsPlaceToo) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SampleRecorder::millisecondsBetweenSaves = 100;
	loadSong(aTune(putWav("SINE300", 2, sine(300)), 88200));
	recordInTheArranger(loop, 0.6);
	std::optional<NearlyFull> full(3);
	setTempo(60);
	loop.run(3);
	stop(loop);
	int const length = audioClip().output->clipInstances.getElement(0)->length;
	full.reset();
	currentSong->lastClipInstanceEnteredStartPos = -1;
	loadAfresh(loop, "MIDWAY");
	ClipInstance const& loaded = *audioClip().output->clipInstances.getElement(0);
	CHECK_EQUAL(length, loaded.length);
	auto& clip = static_cast<AudioClip&>(*loaded.clip);
	CHECK_EQUAL(length, clip.loopLength);
	CHECK_COMPARE((int)static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples, <, (int)clip.sampleHolder.endPos);
}

namespace {
/// The take's file as the card has it now, before its end.
struct AsItIs {
	std::string path, bytes;
	explicit AsItIs(SampleRecorder const& recorder) : path(recorder.filePathCreated.get()), bytes(readCardFile(path)) {
		CHECK(bytes.size() > 44100);
	}
	/// As after the power went then.
	void putBack() const { writeCardFile(path, bytes.data(), bytes.size()); }
};
} // namespace

// The power goes amid the take, whose file doesn't say how it ended then. An overdub is given up, and told of.
TEST(TakeEnds, AnOverdubThePowerCutOffIsToldOf) {
	if (noRealCard()) {
		return;
	}
	SampleRecorder::millisecondsBetweenSaves = 50;
	MainLoop loop;
	loadSong(aTune(putWav("SINE300H", 1, sine(300)), 44100, kBar / 2, "Looper/FX"));
	Has const had = has(audioClip());
	record();
	loop.run(0.5);
	save("MIDWAY");
	loop.run(0.7);
	AsItIs const cut(*audioClip().recorder);
	endWithTheLoop(audioClip());
	loop.run(1.5);
	stop(loop);
	cut.putBack();
	display->cancelPopup();
	loadAfresh(loop, "MIDWAY");
	isTheSame(had, has(audioClip()), "cut off");
	STRCMP_EQUAL(("NOT FINISHED: " + cut.path.substr(cut.path.rfind('/') + 1)).c_str(), told().c_str());
}

// A first take is there as far as it goes, by the tempo of the song: here one that says it is longer than it was. What stands
// behind it in the arranger stays all the same.
TEST(TakeEnds, ATakeThePowerCutOffPushesNothingOutOfTheArranger) {
	if (noRealCard()) {
		return;
	}
	SampleRecorder::millisecondsBetweenSaves = 50;
	MainLoop loop;
	loadTwoClips();
	recordInTheArranger(loop, 0.8);
	setTempo(60);
	loop.run(13); // 0.8 s of it at 120 BPM: tick 1402 of 1536, and as many samples as 2650 ticks at 120
	CHECK(audioClip().output->recordingInArrangement);
	AsItIs const cut(*static_cast<AudioClip&>(*audioClip().output->getActiveClip()).recorder);
	stop(loop);
	Has const next = instances(*audioClip().output).at(1).clip;
	cut.putBack();
	currentSong->lastClipInstanceEnteredStartPos = -1;
	std::string song = "MIDWAY";
	for (char const* const again : {"MIDWAY2", "MIDWAY3"}) {
		loadAfresh(loop, song.c_str());
		auto const loaded = instances(*audioClip().output);
		CHECK_EQUAL_TEXT(2, loaded.size(), song.c_str());
		CHECK_EQUAL_TEXT(1536, loaded[0].length, song.c_str());
		CHECK_EQUAL_TEXT(1536, loaded[1].pos, song.c_str());
		STRCMP_EQUAL_TEXT(next.file.c_str(), loaded[1].clip.file.c_str(), song.c_str());
		save(again);
		song = again;
	}
}

namespace {
/// Records past the first bar, saved in it, and ends with the second; the synth's track can be deleted before that. The card fails
/// at the given access from the end of the take on, or at each from there on.
struct EndsAsTheCardFails {
	Has heard;
	int asked = 0;
	std::string told;
	EndsAsTheCardFails(MainLoop& loop, bool sourceDeleted, int at, bool eachFromThere) {
		loadSong(aTune());
		record();
		loop.run(0.5);
		save("MIDWAY");
		setTempo(100); // so its samples alone don't say how long it became
		loop.run(2);
		if (sourceDeleted) { // the take's sound ends there, and is written, while the clip still waits for its bar
			currentUIMode = UI_MODE_NONE;
			changeRootUI(&sessionView);
			currentSong->setInputTickScaleClip(nullptr);
			Clip* const synth = currentSong->sessionClips.getClipAtIndex(0);
			static_cast<Instrument*>(synth->output)->editedByUser = false; // or it is kept, and the take goes on in silence
			sessionView.removeClip(synth);
			loop.run(0.5);
			CHECK(audioClip(0).recorder != nullptr);
			CHECK(audioClip(0).recorder->status == RecorderStatus::COMPLETE);
		}
		AudioClip& clip = audioClip(sourceDeleted ? 0 : 1);
		endWithTheLoop(clip);
		loop.run(sourceDeleted ? 1.5 : 2); // 0.2 s before the end of the second bar
		CHECK(clip.getCurrentlyRecordingLinearly());
		display->cancelPopup();
		host_card::setFails([&] {
			int const now = asked++;
			return at >= 0 && (now == at || (eachFromThere && now > at));
		});
		loop.run(1);
		host_card::setFails(nullptr);
		told = ::told();
		CHECK_FALSE(clip.getCurrentlyRecordingLinearly());
		stop(loop);
		POINTERS_EQUAL(nullptr, AudioEngine::firstRecorder);
		CHECK_FALSE(clip.isEmpty());
		heard = has(clip);
	}
};
} // namespace

// The card fails once as the end of a take is written, into the header that has its length then too, or into that of a file that
// was closed before. That went unnoticed, and the song saved amid the take had its length worked out from the samples.
TEST(TakeEnds, ATakesEndIsWrittenThoughTheCardFailsOnce) {
	if (noRealCard()) {
		return;
	}
	for (bool const sourceDeleted : {true, false}) {
		int all = 1;
		for (int at = -1; at < all; at++) {
			std::string const when =
			    std::string(sourceDeleted ? "source deleted, " : "") + "access " + std::to_string(at) + " of " + std::to_string(all);
			MainLoop loop;
			EndsAsTheCardFails const take(loop, sourceDeleted, at, false);
			if (at < 0) {
				all = take.asked;
				CHECK(all > 0);
			}
			loadAfresh(loop, "MIDWAY");
			Has loaded = has(audioClip());
			loaded.tempo = take.heard.tempo; // which the take didn't set
			isTheSame(take.heard, loaded, when.c_str());
		}
		CHECK_COMPARE(all, >, 3);
	}
}

// It fails for good: that is told, once, and the next save has the clip as it is.
TEST(TakeEnds, ATakesEndThatCannotBeWrittenIsToldOf) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	EndsAsTheCardFails const take(loop, true, 0, true);
	CHECK_FALSE(take.told.empty());
	display->cancelPopup();
	save("AGAIN");
	STRCMP_EQUAL("", told().c_str());
	loadAfresh(loop, "AGAIN");
	isTheSame(take.heard, has(audioClip(0)), "saved again");
}

namespace {
/// The start marker, and the name, that a clip has beside what Has has.
struct Before {
	Has clip;
	std::string name;
	bool automated;
};
Before before(AudioClip& clip) {
	return {has(clip), clip.name.get(), automated(clip)};
}
} // namespace

// An overdub undone: the clip is as it was, with its automation, its start marker and its name; and so is the song saved then. Done
// again it is the overdub.
TEST(TakeEnds, AnOverdubUndoneGivesBackAllThatTheClipHad) {
	if (noRealCard()) {
		return;
	}
	for (int const rounds : {1, 2}) {
		std::string const when = std::to_string(rounds) + " rounds";
		MainLoop loop;
		std::string const path = putWav("TWOTONES", 2, [](double t, int) { return 0.5 * std::sin(2 * M_PI * (t < 1 ? 700 : 300) * t); });
		std::string text = aTune(path, 88200, kBar / 2, "Looper/FX").text();
		std::string const plain = "<params volume=\"0x00000000\" pan=\"0x00000000\"";
		size_t const at = text.find(plain, text.find("<audioClip"));
		CHECK(at != std::string::npos);
		text.replace(at, plain.size(), "<params volume=\"0x00000000000000000000000080000000000000C0\" pan=\"0x00000000\"");
		size_t const start = text.find("startSamplePos=\"0\"", text.find("<audioClip"));
		text.replace(start, 18, "startSamplePos=\"44100\"");
		text.insert(text.find("filePath=", text.find("<audioClip")), "clipName=\"MY LOOP\" ");
		writeCardFile("SONGS/TRIMMED.XML", text.data(), text.size());
		loadSong("SONGS/TRIMMED.XML");
		Before const had = before(audioClip());
		CHECK_EQUAL(44100, had.clip.start);
		CHECK(had.automated);
		Heard const first = alone(loop, 1.5, had.clip.tempo);
		currentSong->sessionClips.getClipAtIndex(0)->activeIfNoSolo = true;
		record();
		loop.run(rounds - 0.5);
		endWithTheLoop(audioClip());
		loop.run(1);
		CHECK_FALSE(audioClip().getCurrentlyRecordingLinearly());
		stop(loop);
		Before const overdub = before(audioClip());
		CHECK(overdub.clip.file != path);
		CHECK_FALSE(overdub.automated);
		CHECK_EQUAL_TEXT(rounds * kBar / 2, overdub.clip.ticks, when.c_str());

		CHECK(actionLogger.revert(BEFORE));
		Before const undone = before(audioClip());
		isTheSame(had.clip, undone.clip, when.c_str());
		CHECK_TEXT(undone.automated, when.c_str());
		STRCMP_EQUAL_TEXT(had.name.c_str(), undone.name.c_str(), when.c_str());
		save("UNDONE");
		soundTheSame(first, alone(loop, 1.5, had.clip.tempo), when + ", undone");
		CHECK(actionLogger.revert(AFTER));
		Before const redone = before(audioClip());
		isTheSame(overdub.clip, redone.clip, (when + ", redone").c_str());
		CHECK_FALSE_TEXT(redone.automated, when.c_str());
		STRCMP_EQUAL_TEXT(overdub.name.c_str(), redone.name.c_str(), when.c_str());
		loadAfresh(loop, "UNDONE");
		isTheSame(had.clip, has(audioClip()), (when + ", saved").c_str());
		CHECK_TEXT(automated(audioClip()), when.c_str());
		soundTheSame(first, alone(loop, 1.5, had.clip.tempo), when + ", saved");
	}
}
