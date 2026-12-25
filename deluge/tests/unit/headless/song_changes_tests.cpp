// What loading another song would lose (../firmware/song_changes.h): the song's work, and apart from it its performance. What
// changes neither, only one or the other, on a song in the running engine; and how long the answer takes.
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/ui/root_ui.h"
#include "gui/views/session_view.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "modulation/params/param.h"
#include "modulation/params/param_set.h"
#include "playback/mode/session.h"
#include "preset_from_the_card.h"
#include "processing/engines/audio_engine.h"
#include "processing/sound/sound_instrument.h"
#include "song_changes.h"
#include <chrono>
#include <map>
#include <string>

using namespace sampled_song;
using song_changes::Kind;

namespace {
namespace params = deluge::modulation::params;

/// Every value a save would keep, by where it is; the same place twice (two notes' rows) numbered.
std::map<std::string, std::string> values(Kind wanted) {
	std::map<std::string, std::string> all;
	std::map<std::string, int> times;
	song_changes::now([&](Kind kind, std::string const& where, std::string const& value) {
		if (kind == wanted) {
			all[where + "#" + std::to_string(times[where]++)] = value;
		}
	});
	return all;
}
/// What differs between now and then, for a failing test's message.
std::string differences(std::map<std::string, std::string> const& then, Kind kind) {
	std::string text;
	auto const now = values(kind);
	for (auto const& [where, value] : now) {
		auto const was = then.find(where);
		if (was == then.end() || was->second != value) {
			text += where + ": " + (was == then.end() ? "(none)" : was->second.substr(0, 60)) + " -> " + value.substr(0, 60) + "\n";
		}
	}
	for (auto const& [where, value] : then) {
		if (!now.contains(where)) {
			text += where + ": gone\n";
		}
	}
	return text.substr(0, 1500);
}
/// The song at a moment, and what has changed since.
class Moment {
public:
	Moment() : work_(values(Kind::work)), performance_(values(Kind::performance)), song_(song_changes::now()) {}
	void changes(bool work, bool performance, char const* what) const {
		auto const song = song_changes::now();
		CHECK_TEXT(work == (song.work != song_.work),
		           (std::string(what) + ": work " + (work ? "unchanged" : "changed:\n" + differences(work_, Kind::work))).c_str());
		CHECK_TEXT(performance == (song.performance != song_.performance),
		           (std::string(what) + ": performance "
		            + (performance ? "unchanged" : "changed:\n" + differences(performance_, Kind::performance)))
		               .c_str());
	}

	[[nodiscard]] song_changes::Song const& song() const { return song_; }

private:
	std::map<std::string, std::string> work_, performance_;
	song_changes::Song song_;
};

void loadTwoTracks() {
	auto const path = putWav("CHANGES", 1, sine(441));
	std::string const osc = "type=\"sample\" loopMode=\"2\" fileName=\"" + path + "\"";
	std::string const zone = "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n";
	std::string song = SongFile(120)
	                       .synth(osc, zone, SongFile::row(60, {{0, 96}, {192, 96}}))
	                       .synth(osc, zone, SongFile::row(64, {{96, 96}}))
	                       .text();
	// The first's filter is automated, down and up again, so its value moves as the song plays.
	std::string const filter = "lpfFrequency=\"0x7FFFFFFF";
	song.insert(song.find(filter) + filter.size(), "7FFFFFFF80000000" "C0000000800000C0");
	sampled_song::mountTheCard();
	writeCardFile("SONGS/DELUQTST.XML", song.data(), song.size());
	loadSong(std::string("SONGS/DELUQTST.XML"));
}
InstrumentClip& clip(int n) {
	return static_cast<InstrumentClip&>(*currentSong->sessionClips.getClipAtIndex(n));
}
} // namespace

TEST_GROUP(SongChanges) {
	void teardown() override {
		playbackHandler.recording = RecordingMode::OFF;
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
};

TEST(SongChanges, PlayingIsNoChange) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	sampled_song::MainLoop loop;
	loop.run(0.1);
	CHECK(clip(0).paramManager.getPatchedParamSet()->params[params::LOCAL_LPF_FREQ].isAutomated());
	Moment const loaded;
	loaded.changes(false, false, "nothing done");
	playbackHandler.playButtonPressed(0);
	loop.run(1.3);
	loaded.changes(false, false, "playing");
	playbackHandler.endPlayback();
	loop.run(0.2);
	loaded.changes(false, false, "stopped");
}

TEST(SongChanges, LaunchesMutesTheSongsVolumeAndTempoArePerformance) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	sampled_song::MainLoop loop;
	loop.run(0.1);
	{
		Moment const before;
		session.toggleClipStatus(&clip(1), nullptr, true, 0);
		loop.run(0.1);
		before.changes(false, true, "a clip off");
		session.toggleClipStatus(&clip(1), nullptr, true, 0);
		loop.run(0.1);
		before.changes(false, false, "and on again");
	}
	{
		Moment const before;
		clip(0).noteRows.getElement(0)->muted = true;
		before.changes(false, true, "a row muted");
	}
	{
		Moment const before;
		currentSong->paramManager.getUnpatchedParamSet()->params[params::UNPATCHED_VOLUME].setCurrentValueBasicForSetup(12345678);
		before.changes(false, true, "the song's volume");
	}
	{
		Moment const before;
		currentSong->setBPM(93, false);
		before.changes(false, true, "the tempo");
	}
	{
		Moment const before;
		currentSong->xScroll[NAVIGATION_CLIP] += 96;
		currentSong->affectEntire = !currentSong->affectEntire;
		before.changes(false, false, "looking elsewhere");
	}
}

TEST(SongChanges, NotesSoundsClipsAndTheSongsOwnSettingsAreWork) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	host_main::run(0.1);
	NoteRow& row = *clip(0).noteRows.getElement(0);
	{
		Moment const before;
		row.notes.getElement(1)->setLength(48);
		before.changes(true, false, "a note's length");
		row.notes.getElement(1)->setLength(96);
		before.changes(false, false, "and back, as an undo leaves it");
	}
	{
		Moment const before;
		row.notes.getElement(0)->setVelocity(33);
		before.changes(true, false, "a note's velocity");
	}
	{
		Moment const before;
		clip(0).paramManager.getPatchedParamSet()->params[params::LOCAL_LPF_RESONANCE].setCurrentValueBasicForSetup(1234567);
		before.changes(true, false, "a knob");
	}
	{
		Moment const before;
		clip(1).paramManager.getPatchedParamSet()->params[params::GLOBAL_VOLUME_POST_FX].setCurrentValueBasicForSetup(1234567);
		before.changes(true, false, "a track's volume");
	}
	{
		Moment const before;
		static_cast<SoundInstrument*>(clip(1).output)->sources[1].oscType = OscType::SQUARE;
		before.changes(true, false, "a sound's oscillator, which a menu or another preset changes");
	}
	{
		Moment const before;
		clip(1).output->name.set("OTHER");
		before.changes(true, false, "another preset's name");
	}
	{
		Moment const before;
		currentSong->swingAmount += 5;
		before.changes(true, false, "swing");
		currentSong->swingAmount -= 5;
	}
	{
		Moment const before;
		clip(0).loopLength *= 2;
		before.changes(true, false, "a clip's length");
	}
}

// What a save keeps comes back as it was, so that what differs after a load is what was done since. But for the reverb's
// sidechain sync, which the firmware writes as it is and reads as if converted (Song::writeToFile(), readFromFile()): it
// moves with each load. So the moment to compare with is the one after the load.
TEST(SongChanges, ASongSavedAndLoadedAgainIsTheSame) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	host_main::run(0.1);
	AudioEngine::reverbSidechainVolume = 1 << 29; // by hand, so that the sync is the song's
	auto before = values(Kind::work);
	auto const performance = values(Kind::performance);
	saveAndLoadAgain();
	host_main::run(0.1);
	std::string const sync = "song/reverb/compressor/syncLevel#0";
	before[sync] = values(Kind::work)[sync];
	STRCMP_EQUAL("", differences(before, Kind::work).c_str());
	STRCMP_EQUAL("", differences(performance, Kind::performance).c_str());
	AudioEngine::reverbSidechainVolume = -1;
}

// As the preset browser puts one in the place of a track's sound.
TEST(SongChanges, APresetLoadedIsWork) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	host_main::run(0.1);
	Moment const before;
	std::string const xml = presetXml("type=\"square\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\"", "0x00000000");
	std::string const path = std::string(kFolder) + "/CHANGED.XML";
	writeCardFile(path, xml.data(), xml.size());
	FilePointer file{};
	CHECK(StorageManager::fileExists(path.c_str(), &file));
	String name;
	String folder;
	CHECK(name.set("CHANGED") == Error::NONE);
	CHECK(folder.set(kFolder) == Error::NONE);
	Instrument* loaded = nullptr;
	CHECK(StorageManager::loadInstrumentFromFile(currentSong, nullptr, OutputType::SYNTH, false, &loaded, &file, &name, &folder)
	      == Error::NONE);
	before.changes(false, false, "a preset read, not yet in the song");
	currentSong->replaceInstrument(static_cast<Instrument*>(clip(1).output), loaded);
	host_main::run(0.1);
	before.changes(true, false, "a preset loaded");
}

TEST(SongChanges, SoloIsPerformance) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	host_main::run(0.1);
	Moment const before;
	session.soloClipAction(&clip(0), true, 0);
	CHECK(clip(0).soloingInSessionMode);
	before.changes(false, true, "a clip soloed");
	session.soloClipAction(&clip(0), true, 0);
	CHECK_FALSE(clip(0).soloingInSessionMode);
	before.changes(false, false, "and let go");
}

// A pad pressed in the first empty row of song view makes a clip, on a track of its own.
TEST(SongChanges, AClipMadeOrDeletedIsWork) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	changeRootUI(&sessionView);
	host_main::run(0.1);
	int const clips = currentSong->sessionClips.getNumElements();
	{
		Moment const before;
		int const row = clips - currentSong->songViewYScroll;
		sessionView.padAction(3, row, 127);
		AudioEngine::audioSampleTimer += kSampleRate; // held for a second: no tap, which would open the clip
		sessionView.padAction(3, row, 0);
		host_main::run(0.1);
		LONGS_EQUAL(clips + 1, currentSong->sessionClips.getNumElements());
		CHECK(song_changes::now().work != before.song().work);
	}
	{
		Moment const before;
		sessionView.removeClip(currentSong->sessionClips.getClipAtIndex(clips));
		host_main::run(0.1);
		LONGS_EQUAL(clips, currentSong->sessionClips.getNumElements());
		CHECK(song_changes::now().work != before.song().work);
	}
}

// As Record, Play and the clip's pad do: an audio clip of another track, and notes played into a clip's row.
TEST(SongChanges, ARecordingIsWork) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	sampled_song::mountTheCard();
	MainLoop loop;
	loadSong(SongFile(120)
	             .synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	                    "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, {{0, 384}}))
	             .audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
	                        "mode=\"Sampler\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\""));
	loop.run(0.1);
	Moment const before;
	Clip* const audio = currentSong->sessionClips.getClipAtIndex(1);
	playbackHandler.recordButtonPressed();
	playbackHandler.playButtonPressed(0);
	loop.run(0.5);
	CHECK(audio->getCurrentlyRecordingLinearly());
	session.toggleClipStatus(audio, nullptr, false, 0); // its pad: the recording ends with the bar
	loop.run(2);
	playbackHandler.endPlayback();
	playbackHandler.recording = RecordingMode::OFF;
	loop.run(0.5);
	CHECK_FALSE(audio->isEmpty());
	CHECK(song_changes::now().work != before.song().work);
}

// With the reverb's ducking on automatic, the engine itself copies its attack, release and sync from the track with the
// most reverb, which a launch can change. Set by hand, they are the player's.
TEST(SongChanges, WhatTheEngineSetsOfTheReverbIsNoChange) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	host_main::run(0.1);
	CHECK(AudioEngine::reverbSidechainVolume < 0);
	{
		Moment const before;
		AudioEngine::reverbSidechain.syncLevel = SYNC_LEVEL_16TH;
		AudioEngine::reverbSidechain.attack += 1000;
		AudioEngine::reverbSidechain.release += 1000;
		before.changes(false, false, "another track has the most reverb");
	}
	AudioEngine::reverbSidechainVolume = 1 << 29;
	{
		Moment const before;
		AudioEngine::reverbSidechain.syncLevel = SYNC_LEVEL_4TH;
		before.changes(true, false, "the reverb's sync, set by hand");
	}
	AudioEngine::reverbSidechainVolume = -1;
}

// How long it takes, beside a save's own writing, on the card's song.
TEST(SongChanges, HowLongItTakes) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	sampled_song::mountTheCard();
	loadSong("SONGS/HEADLESS.XML");
	host_main::run(0.1);
	size_t values = 0, bytes = 0;
	song_changes::now([&](Kind, std::string const& where, std::string const& value) {
		values++;
		bytes += where.size() + value.size();
	});
	double best = 1;
	for (int i = 0; i < 20; i++) {
		auto const start = std::chrono::steady_clock::now();
		song_changes::now();
		best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
	}
	printf("\nsong changes: the card's song, %zu values, %zu bytes: %.2f ms\n", values, bytes, best * 1000);
	CHECK(values > 500);
}
