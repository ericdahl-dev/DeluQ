// An audio clip that records another track has that track's rests too (engine patch 0130): a track that is silent isn't rendered,
// and its recorder got nothing meanwhile, so the take came out so much shorter and was stretched over its bars. Each kind of
// source here plays two short notes in a bar of 2 s, at 0.25 and at 1.25 s. The take is as long as the bar to the sample,
// and each note is at its place. A track that plays nothing because it is muted, or another is soloed, or its clip is off,
// gives silence, as it is heard. Needs a card like a real one's (HEADLESS_CARD, 32 KiB clusters).
#include "saved_midway.h"
#include "gui/views/view.h"
#include "model/clip/instrument_clip.h"
#include "model/instrument/instrument.h"
#include "model/model_stack.h"
#include "processing/sound/sound_instrument.h"
#include <cmath>
#include <functional>
#include <string>
#include <vector>

using namespace saved_midway;

namespace {
constexpr int kBarSamples = 2 * 44100;
/// The two notes, a sixteenth long.
std::vector<std::pair<int, int>> const kNotes{{48, 24}, {240, 24}};

std::string cardText(std::string const& path) {
	mountTheCard();
	return readCardFile(path);
}
/// What stands between two pieces of a text, the first of them included.
std::string from(std::string const& text, std::string const& start, std::string const& end) {
	size_t const at = text.find(start);
	CHECK_TEXT(at != std::string::npos, start.c_str());
	return text.substr(at, text.find(end, at) - at);
}
/// A sampled synth, which sounds only while it is held.
void addSynth(SongFile& song, std::vector<std::pair<int, int>> const& notes = kNotes) {
	song.synth("type=\"sample\" loopMode=\"2\" fileName=\"" + putWav("SINE441", 1, sine(441)) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"44100\" />\n", SongFile::row(60, notes));
}
/// A synth played by a hosted engine, as this preset on the card has it.
std::function<void(SongFile&)> hostedPreset(std::string const& path, int note) {
	return [=](SongFile& song) {
		std::string const text = cardText("SYNTHS/" + path + ".XML");
		song.hosted(from(text, "hostedEngine=", "\n") + " " + from(text, "hostedRecord=", "\n"), SongFile::row(note, kNotes));
	};
}
/// A kit of the card's, its first drum on the first note and its second on the other, or all that this asks for.
void addKit(SongFile& song, std::string const& preset, std::vector<std::vector<std::pair<int, int>>> const& drums) {
	std::string const text = cardText("KITS/" + preset + ".XML");
	std::string rows;
	for (size_t i = 0; i < drums.size(); i++) {
		std::string row = SongFile::row(0, drums[i]);
		row.replace(row.find("y=\"0\""), 5, "drumIndex=\"" + std::to_string(i) + "\"");
		rows += row;
	}
	song.track("<kit presetName=\"THEKIT\" presetFolder=\"KITS\"" + from(text, "\n	lpfMode", "</kit>") + "</kit>\n",
	           "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"THEKIT\" instrumentPresetFolder=\"KITS\" "
	           "isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n<kitParams "
	           "volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	               + rows + "</noteRows>\n</instrumentClip>\n");
}
/// The two notes in a recording of a bar, that an audio track plays.
std::string blips() {
	return putWav("BLIPS", 2, [](double t, int) {
		double const at = t < 1 ? t - 0.25 : t - 1.25;
		return at >= 0 && at < 0.12 ? 0.5 * std::sin(2 * M_PI * 441 * at) : 0;
	});
}
/// The audio track that records, after the others.
void addRecorder(SongFile& song, std::string const& input = "specificTrack", std::string const& mode = "Player", int ticks = kBar) {
	song.audioClip("", 0, 0, ticks, "isArmedForRecording=\"1\"",
	               "mode=\"" + mode + "\" inputChannel=\"" + input + "\" outputRecordingIndex=\"0\"");
}
/// A take's sound, by its file, full scale 1.
Heard soundOf(std::string const& path) {
	std::string const wav = readCardFile(path);
	Heard heard;
	for (size_t at = soundAt(wav); at + 6 <= wav.size(); at += 6) {
		auto const sample = [&](size_t i) {
			return (int32_t)((uint32_t)(uint8_t)wav[i] << 8 | (uint32_t)(uint8_t)wav[i + 1] << 16 | (uint32_t)(uint8_t)wav[i + 2] << 24)
			       / 2147483648.0;
		};
		heard.left.push_back(sample(at));
		heard.right.push_back(sample(at + 3));
	}
	return heard;
}
Heard takeOf(AudioClip& clip) {
	CHECK_FALSE(clip.isEmpty());
	auto& sample = static_cast<Sample&>(*clip.sampleHolder.audioFile);
	String& path = sample.tempFilePathForRecording.isEmpty() ? sample.filePath : sample.tempFilePathForRecording;
	return soundOf(path.get());
}
/// When the sound begins in this stretch: the first sample of a fiftieth of its loudest. -1: silence.
double beginsAt(Heard const& heard, double from, double to) {
	auto const part = heard.between(from, to);
	double loudest = 0;
	for (double const sample : part) {
		loudest = std::max(loudest, std::abs(sample));
	}
	if (loudest < 1e-4) {
		return -1;
	}
	for (size_t i = 0; i < part.size(); i++) {
		if (std::abs(part[i]) > loudest / 50) {
			return from + i / kRate;
		}
	}
	return -1;
}
/// Fails unless the take is a bar long to the sample, with the two notes at their places and nothing before the first.
void hasBothNotesInTheirPlaces(Heard const& take, std::string const& what) {
	LONGS_EQUAL_TEXT(kBarSamples, take.left.size(), what.c_str());
	double const first = beginsAt(take, 0, 0.9), second = beginsAt(take, 1.2, 2);
	DOUBLES_EQUAL_TEXT(0.25, first, 0.01, (what + ", the first").c_str());
	DOUBLES_EQUAL_TEXT(1, second - first, 0.004, (what + ", from the first to the second").c_str());
	DOUBLES_EQUAL_TEXT(0, take.rms(0, 0.24), 1e-6, (what + ", before the first").c_str());
}
void isSilent(Heard const& take, double from, double to, std::string const& what) {
	DOUBLES_EQUAL_TEXT(0, take.rms(from, to), 1e-6, what.c_str());
}
AudioClip& lastClip() {
	return audioClip(currentSong->sessionClips.getNumElements() - 1);
}
/// Record and Play, and the clip's pad before its bar ends. amid: half a second in.
Heard recordABar(MainLoop& loop, std::function<void()> const& amid = {}) {
	AudioClip& clip = lastClip();
	record();
	loop.run(0.5);
	CHECK(clip.getCurrentlyRecordingLinearly());
	if (amid) {
		amid();
	}
	loop.run(0.5);
	endWithTheLoop(clip);
	loop.run(1.5);
	CHECK_FALSE(clip.getCurrentlyRecordingLinearly());
	stop(loop);
	return takeOf(clip);
}
struct TrackKind {
	char const* name;
	std::function<void(SongFile&)> add;
};
std::vector<TrackKind> trackKinds() {
	return {
	    {"a synth", [](SongFile& song) { addSynth(song); }},
	    {"a synth's oscillator",
	     [](SongFile& song) { song.synth("type=\"triangle\" retrigPhase=\"0\"", "", SongFile::row(69, kNotes)); }},
	    {"303", hostedPreset("303/A01 SAW LINE", 45)},
	    {"FM1-8P", hostedPreset("FM1-8P/T01 PIANO 1", 60)},
	    {"M24", hostedPreset("M24/M01 RUBBER BASS", 48)},
	    {"MINI", hostedPreset("MINI/A01 FAT BASS", 48)},
	    {"DRUM", hostedPreset("DRUM/D01 KICK", 60)},
	    {"RXL", hostedPreset("RXL/R01 KICK", 60)},
	    {"a kit's drum", [](SongFile& song) { addKit(song, "DRUM KIT", {kNotes}); }},
	    {"a kit's drums in turn", [](SongFile& song) { addKit(song, "RXL KIT", {{{48, 24}}, {{240, 24}}}); }},
	    {"an audio track", [](SongFile& song) { song.audioClip(blips(), 0, kBarSamples, kBar); }},
	};
}
} // namespace

TEST_GROUP(RestingTrack) {
	void setup() override {
		if (!noRealCard()) { // which mounts it, and so starts the firmware
			changeRootUI(&sessionView);
		}
	}
	void teardown() override {
		playbackHandler.recording = RecordingMode::OFF;
		if (currentSong != nullptr) {
			currentSong->lastClipInstanceEnteredStartPos = -1;
		}
		display->cancelPopup();
	}
};

TEST(RestingTrack, EveryKindOfTrackIsRecordedWithItsRests) {
	if (noRealCard()) {
		return;
	}
	for (TrackKind const& source : trackKinds()) {
		MainLoop loop;
		SongFile song(120);
		source.add(song);
		addRecorder(song);
		loadSong(song);
		hasBothNotesInTheirPlaces(recordABar(loop), source.name);
	}
}

// A sampler or a looper lets the track it records through: that is rendered inside it then.
TEST(RestingTrack, SoIsOneThatIsHeardThroughTheTrackThatRecordsIt) {
	if (noRealCard()) {
		return;
	}
	for (char const* const mode : {"Sampler", "Looper/FX"}) {
		MainLoop loop;
		SongFile song(120);
		addSynth(song);
		addRecorder(song, "specificTrack", mode);
		loadSong(song);
		hasBothNotesInTheirPlaces(recordABar(loop), mode);
	}
}

TEST(RestingTrack, SoAreTheMixAndTheOutput) {
	if (noRealCard()) {
		return;
	}
	for (char const* const input : {"mix", "output"}) {
		MainLoop loop;
		SongFile song(120);
		addSynth(song);
		addRecorder(song, input);
		loadSong(song);
		hasBothNotesInTheirPlaces(recordABar(loop), input);
	}
}

// Two tracks that let the same one through: its recorder got each of its renders twice.
TEST(RestingTrack, ATrackThatTwoOthersLetThroughIsRecordedOnce) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song(120);
	addSynth(song);
	song.audioClip("", 0, 0, kBar, "", "mode=\"Sampler\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"");
	addRecorder(song, "specificTrack", "Sampler");
	loadSong(song);
	Heard const take = recordABar(loop);
	LONGS_EQUAL(kBarSamples, take.left.size());
}

// What rings out is recorded, and the rest after it is as long as it was.
TEST(RestingTrack, ADelaysEchoesAreRecordedWithWhatIsBetweenThem) {
	if (noRealCard()) {
		return;
	}
	std::string text;
	{
		SongFile song(120);
		addSynth(song, {{48, 12}});
		addRecorder(song);
		text = song.text();
	}
	size_t const at = text.find("delayFeedback=\"0x80000000\"");
	CHECK(at != std::string::npos);
	text.replace(at, 26, "delayRate=\"0x00000000\" delayFeedback=\"0xE0000000\"");
	writeCardFile("SONGS/ECHOES.XML", text.data(), text.size());
	MainLoop loop;
	loadSong("SONGS/ECHOES.XML");
	Heard const take = recordABar(loop);
	LONGS_EQUAL(kBarSamples, take.left.size());
	DOUBLES_EQUAL(0.25, beginsAt(take, 0, 0.32), 0.01);
	CHECK(take.rms(0.35, 1) > 1e-4); // an echo
}

// Muted: its clip is off, and what is heard of it, and recorded, is silence. So with another track soloed.
TEST(RestingTrack, AMutedTrackGivesSilence) {
	if (noRealCard()) {
		return;
	}
	enum class Off { fromTheStart, muted, another_soloed };
	for (Off const off : {Off::fromTheStart, Off::muted, Off::another_soloed}) {
		std::string const what = std::to_string((int)off);
		MainLoop loop;
		SongFile song(120);
		addSynth(song);
		addSynth(song, {{0, 384}});
		addRecorder(song);
		loadSong(song);
		auto& clips = currentSong->sessionClips;
		if (off == Off::fromTheStart) {
			clips.getClipAtIndex(0)->activeIfNoSolo = false;
		}
		Heard const take = recordABar(loop, [&] {
			if (off == Off::muted) {
				session.toggleClipStatus(clips.getClipAtIndex(0), nullptr, true, 0); // at once, not at the bar
			}
			else if (off == Off::another_soloed) {
				session.soloClipAction(clips.getClipAtIndex(2), true, 0); // the recorder's own: the others are off
			}
		});
		LONGS_EQUAL_TEXT(kBarSamples, take.left.size(), what.c_str());
		if (off != Off::fromTheStart) {
			DOUBLES_EQUAL_TEXT(0.25, beginsAt(take, 0, 0.45), 0.01, what.c_str());
		}
		isSilent(take, off == Off::fromTheStart ? 0 : 0.55, 2, what);
	}
}

// The track's clip changes on the way: to one that rests, or to one that plays.
TEST(RestingTrack, ATrackWhoseClipChangesIsRecordedAllAlong) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song(120);
	addSynth(song, {{48, 24}});
	addRecorder(song);
	std::string text = song.text();
	// A second clip of the synth's, off, that plays the later note
	std::string clip = from(text, "<instrumentClip", "</instrumentClip>") + "</instrumentClip>\n";
	clip.replace(clip.find("isPlaying=\"1\""), 13, "isPlaying=\"0\"");
	std::string const row = SongFile::row(60, {{48, 24}});
	CHECK(clip.find(row) != std::string::npos);
	clip.replace(clip.find(row), row.size(), SongFile::row(60, {{240, 24}}));
	text.insert(text.find("<audioClip"), clip);
	writeCardFile("SONGS/TWOCLIPS.XML", text.data(), text.size());
	loadSong("SONGS/TWOCLIPS.XML");
	CHECK_EQUAL(3, currentSong->sessionClips.getNumElements());
	Clip* const second = currentSong->sessionClips.getClipAtIndex(1);
	hasBothNotesInTheirPlaces(recordABar(loop,
	                                     [&] {
		                                     session.toggleClipStatus(second, nullptr, true, 0);
		                                     CHECK(currentSong->isClipActive(second));
	                                     }),
	                          "another clip");
}

// In the arranger: a track that has a clip in the take's first half and none after, and a muted one.
TEST(RestingTrack, SoItIsInTheArranger) {
	if (noRealCard()) {
		return;
	}
	for (bool const muted : {false, true}) {
		std::string const what = muted ? "muted" : "plays for a while";
		MainLoop loop;
		SongFile song(120);
		addSynth(song);
		addRecorder(song);
		loadSong(song);
		Clip* const tune = currentSong->sessionClips.getClipAtIndex(0);
		auto& places = tune->output->clipInstances;
		ClipInstance* const place = places.getElement(places.insertAtKey(kBar / 2)); // rests for half a bar first
		place->clip = tune;
		place->length = kBar;
		tune->output->mutedInArrangementMode = muted;
		Output& track = *lastClip().output;
		track.armedForRecording = true;
		currentSong->lastClipInstanceEnteredStartPos = 0;
		record();
		loop.run(4);
		CHECK_TEXT(track.recordingInArrangement, what.c_str());
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		loop.run(0.5);
		CHECK_EQUAL_TEXT(1, track.clipInstances.getNumElements(), what.c_str());
		Heard const take = takeOf(static_cast<AudioClip&>(*track.clipInstances.getElement(0)->clip));
		DOUBLES_EQUAL_TEXT(4 * 44100, take.left.size(), 128, what.c_str()); // stopped by hand, between two renders
		if (muted) {
			isSilent(take, 0, 3.9, what);
		}
		else {
			isSilent(take, 0, 1.24, what);
			DOUBLES_EQUAL_TEXT(1.25, beginsAt(take, 0, 1.4), 0.01, what.c_str());
			DOUBLES_EQUAL_TEXT(2.25, beginsAt(take, 1.6, 2.4), 0.01, what.c_str());
			isSilent(take, 2.6, 3.9, what);
		}
		currentSong->lastClipInstanceEnteredStartPos = -1;
	}
}

// With no clock yet the take's length sets the tempo: the rests count, before the first note too. As nothing sequenced plays then,
// the note is one played by hand.
TEST(RestingTrack, ATakeThatSetsTheTempoIsAsLongAsItTook) {
	if (noRealCard()) {
		return;
	}
	for (bool const played : {true, false}) {
		std::string const what = played ? "a note played" : "nothing played";
		MainLoop loop;
		SongFile song(120);
		addSynth(song);
		addRecorder(song);
		std::string text = song.text();
		size_t const on = text.find("isPlaying=\"1\"");
		text.replace(on, 13, "isPlaying=\"0\"");
		writeCardFile("SONGS/NOCLOCK.XML", text.data(), text.size());
		loadSong("SONGS/NOCLOCK.XML");
		loop.run(0.1);
		record();
		CHECK_FALSE(playbackHandler.isEitherClockActive());
		AudioClip& clip = lastClip();
		CHECK(clip.getCurrentlyRecordingLinearly());
		uint32_t const start = AudioEngine::audioSampleTimer;
		loop.run(0.5);
		auto& synth = static_cast<SoundInstrument&>(*currentSong->sessionClips.getClipAtIndex(0)->output);
		if (played) {
			char memory[MODEL_STACK_MAX_SIZE];
			int16_t const mpe[kNumExpressionDimensions] = {};
			ModelStack* const stack = setupModelStackWithSong(memory, currentSong);
			synth.beginAuditioningForNote(stack, 60, 100, mpe);
			loop.run(0.1);
			synth.endAuditioningForNote(stack, 60);
			loop.run(0.4);
		}
		else {
			loop.run(0.5);
		}
		uint32_t const took = AudioEngine::audioSampleTimer - start;
		playbackHandler.playButtonPressed(0);
		CHECK_FALSE(clip.getCurrentlyRecordingLinearly());
		playbackHandler.endPlayback();
		playbackHandler.recording = RecordingMode::OFF;
		loop.run(0.5);
		Heard const take = takeOf(clip);
		LONGS_EQUAL_TEXT(took, take.left.size(), what.c_str());
		if (played) {
			DOUBLES_EQUAL_TEXT(0.5, beginsAt(take, 0, 0.7), 0.01, what.c_str());
		}
		else {
			isSilent(take, 0, 0.9, what);
		}
		DOUBLES_EQUAL_TEXT(took / (double)clip.loopLength, currentSong->getTimePerTimerTickFloat(), 0.01, what.c_str());
	}
}

// An overdub in place, onto a looper's recording that is silent for a part, and a second take of a track that rests.
TEST(RestingTrack, AnOverdubHasTheRestsToo) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song(120);
	addSynth(song);
	song.audioClip(putWav("SILENCE2", 2, [](double, int) { return 0.; }), 0, kBarSamples, kBar, "isArmedForRecording=\"1\"",
	               "mode=\"Looper/FX\" inputChannel=\"specificTrack\" outputRecordingIndex=\"0\"");
	loadSong(song);
	std::string const before = lastClip().sampleHolder.filePath.get();
	Heard const take = recordABar(loop);
	CHECK(before != lastClip().sampleHolder.filePath.get());
	hasBothNotesInTheirPlaces(take, "an overdub");
}

// The resample recorder takes what is output, a silent song too.
TEST(RestingTrack, AResampleHasTheRests) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song(120);
	addSynth(song);
	loadSong(song);
	loop.run(0.1);
	CHECK(audioRecorder.beginOutputRecording());
	SampleRecorder& recorder = *audioRecorder.recorder;
	recorder.allowFileAlterationAfter = false;
	loop.run(0.5);
	uint32_t const start = AudioEngine::audioSampleTimer, had = recorder.numSamplesCaptured;
	playbackHandler.playButtonPressed(0);
	loop.run(2);
	DOUBLES_EQUAL(AudioEngine::audioSampleTimer - start, recorder.numSamplesCaptured - had, 128); // what waits for the codec
	std::string const path = recorder.filePathCreated.get();
	audioRecorder.endRecordingSoon(0);
	stop(loop);
	Heard const take = soundOf(path);
	double const played = had / kRate;
	DOUBLES_EQUAL(played + 0.25, beginsAt(take, 0, played + 0.6), 0.01);
	DOUBLES_EQUAL(played + 1.25, beginsAt(take, played + 0.8, played + 1.6), 0.01);
}

// A take of a track costs nothing while the track isn't recorded, and one that isn't stays out of the way of the others: two tracks
// recorded at once, one that rests while the other plays.
TEST(RestingTrack, TwoTracksRecordedAtOnceStayInStep) {
	if (noRealCard()) {
		return;
	}
	MainLoop loop;
	SongFile song(120);
	addSynth(song, {{48, 24}});
	addSynth(song, {{240, 24}});
	addRecorder(song);
	song.audioClip("", 0, 0, kBar, "isArmedForRecording=\"1\"",
	               "mode=\"Player\" inputChannel=\"specificTrack\" outputRecordingIndex=\"1\"");
	loadSong(song);
	record();
	loop.run(1);
	endWithTheLoop(audioClip(2));
	endWithTheLoop(audioClip(3));
	loop.run(1.5);
	stop(loop);
	Heard const one = takeOf(audioClip(2)), other = takeOf(audioClip(3));
	LONGS_EQUAL(kBarSamples, one.left.size());
	LONGS_EQUAL(kBarSamples, other.left.size());
	DOUBLES_EQUAL(0.25, beginsAt(one, 0, 2), 0.01);
	DOUBLES_EQUAL(1.25, beginsAt(other, 0, 2), 0.01);
}

namespace {
/// The synth's preset as the song has it, on the card by another name: a triangle.
void putPreset(std::string const& name) {
	SongFile song(120);
	song.synth("type=\"triangle\" retrigPhase=\"0\"", "", "");
	std::string const text = song.text();
	std::string sound = from(text, "<sound ", "</sound>");
	std::string const params = from(text, "<soundParams ", "</soundParams>");
	std::string const preset = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" + sound + "<defaultParams "
	                           + params.substr(std::string("<soundParams ").size()) + "</defaultParams>\n</sound>\n";
	writeCardFile("SYNTHS/" + name + ".XML", preset.data(), preset.size());
}
enum class Change { edited, not_edited, one_that_is_in_the_song, midi };
} // namespace

// The recorded track gets another preset, or another kind of instrument, while it is recorded: an instrument takes the other's place
// in the song. The recorder stayed with the one that went: gone with it, unless a saved song had the take, or silent for the rest.
TEST(RestingTrack, ATrackThatGetsAnotherPresetIsRecordedOn) {
	if (noRealCard()) {
		return;
	}
	mountTheCard();
	putPreset("0ZZNEXT");
	for (Change const change : {Change::edited, Change::not_edited, Change::one_that_is_in_the_song, Change::midi}) {
		for (bool const saved : {false, true}) {
			std::string const what = "change " + std::to_string((int)change) + (saved ? ", saved" : "");
			MainLoop loop;
			SongFile song(120);
			addSynth(song);
			if (change == Change::one_that_is_in_the_song) {
				song.synth("type=\"triangle\" retrigPhase=\"0\"", "", SongFile::row(69, kNotes));
			}
			addRecorder(song);
			loadSong(song);
			auto* const clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(0));
			Output* const was = clip->output;
			auto* const instrument = static_cast<Instrument*>(was);
			instrument->editedByUser = change == Change::edited;
			Output* other = nullptr;
			if (change == Change::one_that_is_in_the_song) { // a clip of its own that is off, or this one can't have it
				Clip& others = *currentSong->sessionClips.getClipAtIndex(1);
				others.activeIfNoSolo = false;
				other = others.output;
			}
			Heard const take = recordABar(loop, [&] {
				if (saved) {
					save("CHANGED");
				}
				char memory[MODEL_STACK_MAX_SIZE];
				auto* const stack = setupModelStackWithTimelineCounter(memory, currentSong, clip);
				if (change == Change::midi) {
					currentSong->setCurrentClip(clip);
					CHECK_TEXT(view.changeOutputType(OutputType::MIDI_OUT, stack), what.c_str());
				}
				else if (other != nullptr) { // as the preset browser does with one that the song has
					CHECK(clip->changeInstrument(stack, static_cast<Instrument*>(other), nullptr,
					                             InstrumentRemoval::DELETE_OR_HIBERNATE_IF_UNUSED, nullptr, true)
					      == Error::NONE);
				}
				else {
					view.navigateThroughPresetsForInstrumentClip(1, stack);
				}
				CHECK_TEXT(clip->output != was, what.c_str());
				CHECK_TEXT(lastClip().getCurrentlyRecordingLinearly(), what.c_str());
				POINTERS_EQUAL_TEXT(clip->output, lastClip().recorder->outputRecordingFrom, what.c_str());
			});
			LONGS_EQUAL_TEXT(kBarSamples, take.left.size(), what.c_str());
			DOUBLES_EQUAL_TEXT(0.25, beginsAt(take, 0, 0.45), 0.01, what.c_str());
			if (change == Change::midi) {
				isSilent(take, 1, 2, what);
			}
			else {
				DOUBLES_EQUAL_TEXT(1.25, beginsAt(take, 1, 2), 0.02, what.c_str());
			}
			if (saved) {
				loadAfresh(loop, "CHANGED");
				CHECK_FALSE_TEXT(lastClip().isEmpty(), what.c_str());
				LONGS_EQUAL_TEXT(kBarSamples, static_cast<Sample*>(lastClip().sampleHolder.audioFile)->lengthInSamples, what.c_str());
			}
		}
	}
	f_unlink("SYNTHS/0ZZNEXT.XML");
}
