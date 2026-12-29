// What loading another song would lose (../firmware/song_changes.h): the song's work, and apart from it its performance. What
// changes neither, only one or the other, on a song in the running engine; and how long the answer takes.
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "gui/ui/root_ui.h"
#include "gui/views/session_view.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/clip/clip_instance.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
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
#include <regex>
#include <string>
#include <vector>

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

/// A parameter's nodes, as a song file has them after its value: up, and a slide down again.
std::string const kNodes = "7FFFFFFF80000000" "C0000000800000C0";
/// The song's text with `more` put in behind the first `after` there, looked for from the first `from` on.
void putIn(std::string& song, std::string const& from, std::string const& after, std::string const& more) {
	size_t const start = song.find(from);
	CHECK(start != std::string::npos);
	size_t const at = song.find(after, start);
	CHECK(at != std::string::npos);
	song.insert(at + after.size(), more);
}
/// A kit of three drums, LOW, SPARE and HIGH, whose one clip has rows for HIGH and LOW, in that order.
std::string kitSong() {
	std::string drums;
	for (char const* const name : {"LOW", "SPARE", "HIGH"}) {
		drums += std::string("<sound name=\"") + name
		         + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" "
		           "modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n"
		           "<defaultParams volume=\"0x4CCCCCA8\" />\n</sound>\n"; // which a drum with no row needs
	}
	std::string rows;
	for (int const drum : {2, 0}) {
		rows += "<noteRow drumIndex=\"" + std::to_string(drum)
		        + "\" noteData=\"0x00000000000000606414\">\n<soundParams oscAVolume=\"0x7FFFFFFF\" "
		          "oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\">\n"
		          "<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" "
		          "release=\"0x80000000\" />\n</soundParams>\n</noteRow>\n";
	}
	std::string text = SongFile().text();
	text.insert(text.find("</instruments>"), "<kit presetName=\"THREE\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                                             + "</soundSources>\n<selectedDrumIndex>1</selectedDrumIndex>\n</kit>\n");
	text.insert(text.find("</sessionClips>"),
	            "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"THREE\" "
	            "instrumentPresetFolder=\"KITS\" isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" "
	            "affectEntire=\"0\">\n<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	                + rows + "</noteRows>\n</instrumentClip>\n");
	return text;
}
void loadText(std::string const& text) {
	sampled_song::mountTheCard();
	writeCardFile("SONGS/DELUQTST.XML", text.data(), text.size());
	loadSong(std::string("SONGS/DELUQTST.XML"));
	host_main::run(0.1);
}
/// The kit's drums by name, in the order it holds them.
std::string drumsOf(Kit const& kit) {
	std::string names;
	for (Drum const* drum = kit.firstDrum; drum != nullptr; drum = drum->next) {
		names += std::string(drum->drumName.c_str()) + " ";
	}
	return names;
}
/// Saves the song now loaded, as the save-song UI writes it: the file's text.
std::string save() {
	char const* const path = "SONGS/DELUQTS2.XML";
	f_unlink(path);
	CHECK(StorageManager::createXMLFile(path, smSerializer, true, false) == Error::NONE);
	currentSong->writeToFile();
	CHECK(GetSerializer().closeFileAfterWriting(path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<song\n", "\n</song>\n")
	      == Error::NONE);
	return readCardFile(path);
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

// Where a clip is in the arrangement, how long it plays there and which clip it is, for each of a track's, however many it has.
TEST(SongChanges, AClipMovedInTheArrangementIsWork) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	for (int const count : {1, 2, 3, 4, 5}) {
		loadTwoTracks();
		auto& instances = clip(0).output->clipInstances;
		for (int n = 0; n < count; n++) {
			ClipInstance* const instance = instances.getElement(instances.insertAtKey(n * 768));
			instance->length = 384;
			instance->clip = &clip(0);
		}
		for (int n = 0; n < count; n++) {
			std::string const which = " of clip " + std::to_string(n + 1) + " of " + std::to_string(count);
			ClipInstance& instance = *instances.getElement(n);
			Moment const before;
			instance.pos += 96;
			before.changes(true, false, ("the place" + which).c_str());
			instance.pos -= 96;
			before.changes(false, false, ("the place, put back," + which).c_str());
			instance.length = 192;
			before.changes(true, false, ("the length" + which).c_str());
			instance.length = 384;
			instance.clip = nullptr;
			before.changes(true, false, ("the clip played" + which).c_str());
			instance.clip = &clip(0);
			before.changes(false, false, ("all put back," + which).c_str());
		}
	}
}

// The value of an automated parameter moves as the song plays, whichever kind it is, and that is no change; one of its nodes is.
TEST(SongChanges, AutomationOfEveryKindThatOnlyPlaysIsNoChange) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	std::string song = readCardFile("SONGS/DELUQTST.XML");
	std::string const kits = kitSong();
	size_t const kitAt = kits.find("<kit "), clipAt = kits.find("<instrumentClip ");
	song.insert(song.find("</instruments>"), kits.substr(kitAt, kits.find("</instruments>") - kitAt) + "<midi channel=\"3\" />\n");
	song.insert(song.find("</sessionClips>"),
	            kits.substr(clipAt, kits.find("</sessionClips>") - clipAt)
	                + "<instrumentClip inKeyMode=\"1\" yScroll=\"35\" midiChannel=\"3\" isPlaying=\"1\" isSoloing=\"0\" "
	                  "length=\"384\" section=\"0\">\n<midiParams>\n<param>\n<cc>20</cc>\n<value>0x00000000"
	                + kNodes + "</value>\n</param>\n</midiParams>\n<noteRows>\n" + SongFile::row(60, {{0, 96}})
	                + "</noteRows>\n</instrumentClip>\n");
	putIn(song, "<songParams", " volume=\"0x00000000", kNodes);
	putIn(song, "<kitParams", " volume=\"0x00000000", kNodes);
	putIn(song, "<noteRow drumIndex", " volume=\"0x4CCCCCA8", kNodes);
	putIn(song, "<noteRow drumIndex", "</soundParams>\n", "<expressionData pitchBend=\"0x00000000" + kNodes + "\" />\n");
	putIn(song, "<soundParams", "</soundParams>\n", "<expressionData pitchBend=\"0x00000000" + kNodes + "\" />\n");
	song.insert(song.find("<envelope1", song.find("<soundParams")),
	            "<patchCables>\n<patchCable source=\"lfo1\" destination=\"pan\" amount=\"0x10000000" + kNodes
	                + "\" />\n</patchCables>\n");
	loadText(song);
	int automated = 0;
	std::string which;
	song_changes::now([&](Kind, std::string const& where, std::string const& value) {
		if (value.size() > 10 && value.starts_with("1:")) {
			automated++;
			which += where + "\n";
		}
	});
	CHECK_TEXT(automated == 8, which.c_str()); // the seven above and loadTwoTracks()'s filter
	sampled_song::MainLoop loop;
	loop.run(0.1);
	AutoParam& filter = clip(0).paramManager.getPatchedParamSet()->params[params::LOCAL_LPF_FREQ];
	int32_t const atFirst = filter.getCurrentValue();
	Moment const loaded;
	playbackHandler.playButtonPressed(0);
	bool moved = false;
	for (int i = 0; i < 6; i++) {
		loop.run(0.23);
		moved = moved || filter.getCurrentValue() != atFirst;
		loaded.changes(false, false, "playing");
	}
	CHECK(moved);
	playbackHandler.endPlayback();
	loop.run(0.2);
	loaded.changes(false, false, "stopped");
}

// A look tells what a save would write, and leaves the song alone: a kit keeps the drums that no clip has a row for, which a
// save drops, and the order of its drums, which a save changes; and the undo history stays. All its drums are there at any
// moment of the look too, for a note that comes in meanwhile.
TEST(SongChanges, ALookLeavesAKitsDrumsAndTheUndoHistoryAlone) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadText(kitSong());
	auto& kit = static_cast<Kit&>(*clip(0).output);
	STRCMP_EQUAL("LOW SPARE HIGH ", drumsOf(kit).c_str());
	Drum* const spare = kit.getDrumFromName("SPARE");
	kit.selectedDrum = spare;
	actionLogger.deleteAllLogs();
	Action* const step = actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	CHECK(step != nullptr);
	std::string during;
	song_changes::now([&](Kind, std::string const& where, std::string const&) {
		if (during.empty() && drumsOf(kit) != "LOW SPARE HIGH ") {
			during = where + ": " + drumsOf(kit);
		}
	});
	STRCMP_EQUAL("", during.c_str());
	STRCMP_EQUAL("LOW SPARE HIGH ", drumsOf(kit).c_str());
	POINTERS_EQUAL(spare, kit.selectedDrum);
	POINTERS_EQUAL(step, actionLogger.firstAction[BEFORE]);
	actionLogger.deleteAllLogs();
}

// And what it tells is what the save then writes, though that reorders the drums and drops one: the same right before and after.
// The file is the same whether there was a look before it or not.
TEST(SongChanges, ALookSeesAKitAsASaveWritesIt) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadText(kitSong());
	loadText(kitSong()); // what the engine keeps from the song before is this song's too
	std::string const withoutALook = save();
	loadText(kitSong());
	auto& kit = static_cast<Kit&>(*clip(0).output);
	Moment const before;
	std::string const file = save();
	STRCMP_EQUAL("HIGH LOW ", drumsOf(kit).c_str());
	before.changes(false, false, "saved");
	// What the song's file doesn't say here and each load draws at random: the arpeggiators' patterns, the rows' colors
	auto const butForItsDice = [](std::string const& text) {
		return std::regex_replace(text, std::regex("(notePattern|colourOffset)=\"[^\"]*\""), "");
	};
	STRCMP_EQUAL(butForItsDice(withoutALook).c_str(), butForItsDice(file).c_str());
	CHECK(file.find("SPARE") == std::string::npos);
	CHECK(file.find("HIGH") < file.find("LOW"));

	// A kit that only has an empty place in the arrangement, and no clip, is saved with all its drums, as it holds them
	std::string const kits = kitSong();
	size_t const kitAt = kits.find("<kit ");
	std::string noClip = SongFile().synth("type=\"sine\"", "", SongFile::row(60, {{0, 96}})).text();
	noClip.insert(noClip.find("</instruments>"), kits.substr(kitAt, kits.find("</instruments>") - kitAt));
	putIn(noClip, "<kit", "<kit", " clipInstances=\"0x0000000000000180FFFFFFFF\"");
	putIn(noClip, "<kit", ">\n", "<defaultParams volume=\"0x00000000\" pan=\"0x00000000\" />\n");
	loadText(noClip);
	Moment const clipless;
	std::string const saved = save();
	clipless.changes(false, false, "a kit with no clip saved");
	CHECK(saved.find("LOW") < saved.find("SPARE"));
	CHECK(saved.find("SPARE") < saved.find("HIGH"));
	CHECK(saved.find("HIGH") != std::string::npos);
}

// What a save keeps comes back as it was, so that what differs after a load is what was done since.
TEST(SongChanges, ASongSavedAndLoadedAgainIsTheSame) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	loadTwoTracks();
	host_main::run(0.1);
	AudioEngine::reverbSidechainVolume = 1 << 29; // by hand, so that the sync is the song's
	auto const before = values(Kind::work);
	auto const performance = values(Kind::performance);
	saveAndLoadAgain();
	host_main::run(0.1);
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
