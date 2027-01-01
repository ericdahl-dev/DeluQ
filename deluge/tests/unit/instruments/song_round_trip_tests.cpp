// A song saved and loaded back through the firmware's own writer and reader (Song::writeToFile(),
// Song::readFromFile()), with every parameter of every kind set: each clip's and the song's values, a synth's and a
// drum's routes, a MIDI clip's CCs, and automation. Everything loads back as it was saved.
#include "CppUTest/TestHarness.h"
<<<<<<< harness
#include "fm18p_hosted.h"
#include "gui/menu_item/synth_mode.h"
#include "firmware_host.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "instruments.h"
#include "mocks/memory.h"
#include "model/action/action_logger.h"
=======
#include "firmware_host.h"
#include "instruments.h"
#include "loaded_song.h"
>>>>>>> upstream 65351ac67461cd24e3d1851d2dde9fa07f88354d
#include "model/clip/clip.h"
#include "modulation/automation/auto_param.h"
#include "modulation/midi/midi_param.h"
#include "modulation/midi/midi_param_collection.h"
#include "modulation/params/param_node.h"
#include "modulation/patch/patch_cable.h"
#include "song_files.h"
#include <format>
#include <string>
#include <type_traits>
#include <vector>

namespace {
// A value for each parameter, unlike any other in the song and unlike any default. The count wraps, in unsigned
// arithmetic, and each value is its bits as a signed one.
int32_t distinct(uint32_t& next) {
	next += 0x00A5A5A5U;
	return static_cast<int32_t>(next);
}

// The parameters a set's owner has: a sound's unpatched set has room for an output's.
int32_t usedParams(ParamSet& set) {
	return set.getParamKind() == params::Kind::UNPATCHED_SOUND ? params::UNPATCHED_SOUND_MAX_NUM : set.getNumParams();
}

// A parameter whose own value nothing sets, so a file doesn't hold it: a sound's volumes which only routes reach,
// velocity's and the sidechain's, fixed at 0 (Sound::initParams()); and the song's tempo, which follows the song's
// (Song::setBPM()).
bool isFixed(ParamSet& set, int32_t p) {
	switch (set.getParamKind()) {
	case params::Kind::PATCHED:
		return p == params::LOCAL_VOLUME || p == params::GLOBAL_VOLUME_POST_REVERB_SEND;
	case params::Kind::UNPATCHED_GLOBAL:
		return p == params::UNPATCHED_TEMPO;
	default:
		return false;
	}
}

// A curve's current value isn't saved: a loaded one starts at what it plays at the loop start, the value of its node
// there or else of its last node, held across the loop to the first. A MIDI clip's CC instead starts at its clip value.
int32_t valueAtLoopStart(AutoParam& param) {
	const ParamNode* first = param.nodeAt(0);
	if (first->pos == 0) {
		return param.getNodeValue(first);
	}
	// Ramping into the first node, the value at the loop start would be part way between.
	CHECK_FALSE(first->interpolated);
	return param.getNodeValue(param.nodeAt(param.nodeCount() - 1));
}

// A parameter's value as saved, as a load gives it back, or as it was read.
int32_t current(AutoParam& param, bool saved) {
	return saved && param.isAutomated() ? valueAtLoopStart(param) : param.getCurrentValue();
}

std::string nodes(AutoParam& param) {
	std::string text;
	for (int32_t i = 0; i < param.nodeCount(); ++i) {
		const ParamNode* node = param.nodeAt(i);
		text += std::format(" {}:{}{}", node->pos, param.getNodeValue(node), node->interpolated ? "~" : "");
	}
	return text;
}

// Sets each parameter of each of a parameter manager's collections to a distinct value: its parameter sets, its
// routes' strengths and its MIDI CCs.
void setAll(ParamManager& manager, uint32_t& next) {
	for (int32_t i = 0; i < PARAM_COLLECTIONS_STORAGE_NUM && manager.summaries[i].paramCollection != nullptr; ++i) {
		ParamCollection* collection = manager.summaries[i].paramCollection;
		switch (collection->getParamKind()) {
		case params::Kind::PATCH_CABLE: {
			auto* cables = static_cast<PatchCableSet*>(collection);
			for (int32_t c = 0; c < cables->numPatchCables; ++c) {
				// A route's strength is within +-2^30.
				cables->patchCables[c].param.setCurrentValueBasicForSetup(distinct(next) >> 2);
			}
			break;
		}
		case params::Kind::MIDI: {
			auto* ccs = static_cast<MIDIParamCollection*>(collection);
			for (int32_t c = 0; c < ccs->params.getNumElements(); ++c) {
				ccs->params.getElement(c)->param.setCurrentValueBasicForSetup(distinct(next));
			}
			break;
		}
		default: {
			auto* set = static_cast<ParamSet*>(collection);
			for (int32_t p = 0; p < usedParams(*set); ++p) {
				if (!isFixed(*set, p)) {
					set->params[p].setCurrentValueBasicForSetup(distinct(next));
				}
			}
		}
		}
	}
}

// Everything a parameter manager holds, a line for each parameter: its value and its automation's nodes. Saved, an
// automated parameter's value is the one a load gives it.
std::vector<std::string> contents(std::string const& owner, ParamManager& manager, bool saved) {
	std::vector<std::string> lines;
	for (int32_t i = 0; i < PARAM_COLLECTIONS_STORAGE_NUM && manager.summaries[i].paramCollection != nullptr; ++i) {
		ParamCollection* collection = manager.summaries[i].paramCollection;
		const auto kind = static_cast<int32_t>(collection->getParamKind());
		switch (collection->getParamKind()) {
		case params::Kind::PATCH_CABLE: {
			auto* cables = static_cast<PatchCableSet*>(collection);
			for (int32_t c = 0; c < cables->numPatchCables; ++c) {
				PatchCable& cable = cables->patchCables[c];
				lines.push_back(std::format("{} route {}->{:x} {} {}{}", owner, static_cast<int32_t>(cable.from),
				                            cable.destinationParamDescriptor.data,
				                            static_cast<int32_t>(Polarity{cable.polarity}), current(cable.param, saved),
				                            nodes(cable.param)));
			}
			break;
		}
		case params::Kind::MIDI: {
			auto* ccs = static_cast<MIDIParamCollection*>(collection);
			for (int32_t c = 0; c < ccs->params.getNumElements(); ++c) {
				MIDIParam* cc = ccs->params.getElement(c);
				lines.push_back(
				    std::format("{} CC {} {}{}", owner, cc->cc, cc->param.getCurrentValue(), nodes(cc->param)));
			}
			break;
		}
		default: {
			auto* set = static_cast<ParamSet*>(collection);
			for (int32_t p = 0; p < usedParams(*set); ++p) {
				lines.push_back(std::format("{} kind {} param {} {}{}", owner, kind, p, current(set->params[p], saved),
				                            nodes(set->params[p])));
			}
		}
		}
	}
	return lines;
}

// Everything the song's parameter managers hold: the song's, each clip's in the order the song has them, and each of a
// kit clip's rows'.
std::vector<std::string> contents(Song& song, bool saved) {
	std::vector<std::string> lines = contents("song", song.paramManager, saved);
	for (int32_t c = 0; c < song.sessionClips.getNumElements(); ++c) {
		Clip* clip = song.sessionClips.getClipAtIndex(c);
		std::string owner = std::format("clip {}", c);
		std::ranges::copy(contents(owner, clip->paramManager, saved), std::back_inserter(lines));
		if (clip->type == ClipType::INSTRUMENT) {
			auto* instrument_clip = static_cast<InstrumentClip*>(clip);
			for (int32_t r = 0; r < instrument_clip->noteRows.getNumElements(); ++r) {
				std::ranges::copy(contents(std::format("{} row {}", owner, r),
				                           instrument_clip->noteRows.getElement(r)->paramManager, saved),
				                  std::back_inserter(lines));
			}
		}
	}
	// A sound's routes load in the order the file lists them, not the order they were made.
	std::ranges::sort(lines);
	return lines;
}

// Adds a route to a sound's patch cables.
void addRoute(ParamManager& manager, PatchSource source, int32_t param) {
	ParamDescriptor destination;
	destination.setToHaveParamOnly(param);
	CHECK(manager.getPatchCableSet()->getPatchCableIndex(source, destination, nullptr, true) != 255);
}

// Automates a parameter over a step of a clip, as the automation editor writes a pad's step.
void automate(ModelStackWithAutoParam* stack, int32_t value, int32_t pos) {
	CHECK(stack->autoParam != nullptr);
	stack->autoParam->setLiveValuePossiblyForRegion(value, stack, pos, 12);
}
} // namespace

TEST_GROUP(SongRoundTripTests){};

// A song with a synth, a kit with a sound drum, an audio output and a MIDI clip, every parameter of each set apart from
// the others, routes on the synth and the drum, CCs on the MIDI clip and automation in each clip, saves and loads back
// with each value, route and automation node as it was, but an automated parameter, which starts at what its curve
// plays at the loop start.
TEST(SongRoundTripTests, EveryParameterLoadsBackAsSaved) {
	Instruments world;
	InstrumentClip* midi_clip = world.addMidiClip();
	addRoute(world.synth_clip->paramManager, PatchSource::LFO_GLOBAL_1, params::LOCAL_PITCH_ADJUST);
	addRoute(world.synth_clip->paramManager, PatchSource::ENVELOPE_1, params::LOCAL_LPF_FREQ);
	addRoute(world.synth_clip->paramManager, PatchSource::VELOCITY, params::GLOBAL_VOLUME_POST_FX);
	addRoute(world.row->paramManager, PatchSource::RANDOM, params::LOCAL_PAN);
	// Expression: what MPE and a controller's bend, pressure and mod wheel set, which a load makes for each sound and
	// each MIDI clip. A kit clip has none: its rows do.
	CHECK(world.synth_clip->paramManager.getOrCreateExpressionParamSet() != nullptr);
	CHECK(world.row->paramManager.getOrCreateExpressionParamSet(true) != nullptr);
	CHECK(midi_clip->paramManager.getOrCreateExpressionParamSet() != nullptr);
	MIDIParamCollection* ccs = midi_clip->paramManager.getMIDIParamCollection();
	for (int32_t cc : {1, 7, 74, 119}) {
		CHECK(ccs->params.getOrCreateParamFromCC(cc) != nullptr);
	}
	uint32_t next = 0;
	const std::array<ParamManager*, 6> managers{&world.song->paramManager,       &world.synth_clip->paramManager,
	                                            &world.kit_clip->paramManager,   &world.row->paramManager,
	                                            &world.audio_clip->paramManager, &midi_clip->paramManager};
	for (ParamManager* manager : managers) {
		setAll(*manager, next);
	}

	// The song's tempo, as its tempo knob sets it.
	world.song->setBPM(137.25F, false);

	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto clip_stack = [&](Clip* clip, ModControllable* controls, ParamManager& manager) {
		return world.stack(memory)->addTimelineCounter(clip)->addOtherTwoThingsButNoNoteRow(controls, &manager);
	};
	automate(clip_stack(world.synth_clip, world.synth, world.synth_clip->paramManager)
	             ->getPatchedAutoParamFromId(params::LOCAL_LPF_FREQ),
	         distinct(next), 24);
	automate(clip_stack(world.synth_clip, world.synth, world.synth_clip->paramManager)
	             ->getUnpatchedAutoParamFromId(params::UNPATCHED_PORTAMENTO),
	         distinct(next), 36);
	automate(clip_stack(world.kit_clip, world.kit, world.kit_clip->paramManager)
	             ->getUnpatchedAutoParamFromId(params::UNPATCHED_MOD_FX_RATE),
	         distinct(next), 48);
	automate(world.stack(memory)
	             ->addTimelineCounter(world.kit_clip)
	             ->addNoteRow(0, world.row)
	             ->addOtherTwoThings(world.drum, &world.row->paramManager)
	             ->getPatchedAutoParamFromId(params::LOCAL_LPF_FREQ),
	         distinct(next), 12);
	automate(clip_stack(world.audio_clip, world.audio, world.audio_clip->paramManager)
	             ->getUnpatchedAutoParamFromId(params::UNPATCHED_PAN),
	         distinct(next), 60);

	const std::vector<std::string> saved = contents(*world.song, true);
	std::string text = save(*world.song);
	Song* loaded = load(text);
	const std::vector<std::string> read = contents(*loaded, false);
	loaded->~Song();
	delugeDealloc(loaded);

	std::vector<std::string> lost;
	std::ranges::set_difference(saved, read, std::back_inserter(lost));
	std::vector<std::string> gained;
	std::ranges::set_difference(read, saved, std::back_inserter(gained));
	std::string differences;
	for (std::string const& line : lost) {
		differences += "saved " + line + "\n";
	}
	for (std::string const& line : gained) {
		differences += " read " + line + "\n";
	}
	if (!differences.empty()) {
		FAIL(("loaded otherwise than saved:\n" + differences).c_str());
	}
}

namespace {

TimeSignature signatureOf(const char* text) {
	auto parsed = TimeSignature::parse(text);
	CHECK_TRUE(parsed.has_value());
	return *parsed;
}

// The session clip of a song with the given output type.
Clip* clipFor(Song& song, OutputType type) {
	for (int32_t i = 0; i < song.sessionClips.getNumElements(); ++i) {
		Clip* clip = song.sessionClips.getClipAtIndex(i);
		if (clip->output->type == type) {
			return clip;
		}
	}
	FAIL("no clip of that type");
	return nullptr;
}

} // namespace

// A section's time signature, with its grouping, and a clip's own override load back as saved; a clip without one
// still follows its section.
TEST(SongRoundTripTests, TimeSignaturesLoadBackAsSaved) {
	Instruments world;
	world.song->sections[1].timeSignature = signatureOf("7/8:2+2+3");
	world.kit_clip->section = 1;
	world.synth_clip->timeSignatureOverride = signatureOf("5/4");

	std::string text = save(*world.song);
	Song* loaded = load(text);
	Clip* synth = clipFor(*loaded, OutputType::SYNTH);
	Clip* kit = clipFor(*loaded, OutputType::KIT);
	const bool sectionsLoaded =
	    loaded->sections[1].timeSignature == signatureOf("7/8:2+2+3") && !loaded->sections[0].timeSignature.has_value();
	const bool synthLoaded = synth->timeSignatureOverride == signatureOf("5/4");
	const bool kitLoaded =
	    !kit->timeSignatureOverride.has_value() && kit->getEffectiveTimeSignature(*loaded) == signatureOf("7/8:2+2+3");
	loaded->~Song();
	delugeDealloc(loaded);

	CHECK_TRUE(sectionsLoaded);
	CHECK_TRUE(synthLoaded);
	CHECK_TRUE(kitLoaded);
}

// The song's time signature loads back, and a section set to 4/4 in a song that isn't stays 4/4, not following the
// song's.
TEST(SongRoundTripTests, TheSongsTimeSignatureLoadsBack) {
	Instruments world;
	world.song->timeSignature = signatureOf("3/4");
	world.song->sections[1].timeSignature = TimeSignature{};
	world.kit_clip->section = 1;

	std::string text = save(*world.song);
	Song* loaded = load(text);
	Clip* synth = clipFor(*loaded, OutputType::SYNTH);
	Clip* kit = clipFor(*loaded, OutputType::KIT);
	const bool songLoaded = loaded->timeSignature == signatureOf("3/4");
	const bool sectionsLoaded =
	    loaded->sections[1].timeSignature == TimeSignature{} && !loaded->sections[0].timeSignature.has_value();
	const bool clipsFollow = synth->getEffectiveTimeSignature(*loaded) == signatureOf("3/4")
	                         && kit->getEffectiveTimeSignature(*loaded).isDefault();
	loaded->~Song();
	delugeDealloc(loaded);

	CHECK_TRUE(songLoaded);
	CHECK_TRUE(sectionsLoaded);
	CHECK_TRUE(clipsFollow);
}

// A 4/4 song, with sections and clips that follow it, writes nothing, so a song that doesn't use time signatures saves
// as before.
TEST(SongRoundTripTests, DefaultsWriteNoTimeSignature) {
	Instruments world;
	CHECK_EQUAL(std::string::npos, save(*world.song).find("timeSignature"));
}

// A complex sound's modulators load back with the detune they were saved with
TEST(SongRoundTripTests, TheModulatorsDetunesLoadBack) {
	Instruments world;
	world.synth->synthMode = SynthMode::VIRTUAL_ANALOG;
	world.synth->analogWarpDetunes = {-50, 7};

	std::string text = save(*world.song);
	Song* loaded = load(text);
	const auto detunes = static_cast<SoundInstrument*>(clipFor(*loaded, OutputType::SYNTH)->output)->analogWarpDetunes;
	loaded->~Song();
	delugeDealloc(loaded);

	CHECK_EQUAL(-50, detunes[0]);
	CHECK_EQUAL(7, detunes[1]);
}

namespace {

// The synth clip's automation selection after a save and load of @p world's song, with @p edit applied to the saved
// text between them
template <class Edit>
std::pair<params::Kind, int32_t> selectionAfterLoad(Instruments& world, Edit edit) {
	std::string text = save(*world.song);
	edit(text);
	Song* loaded = load(text);
	auto* synth = static_cast<InstrumentClip*>(clipFor(*loaded, OutputType::SYNTH));
	const std::pair<params::Kind, int32_t> selection{synth->lastSelectedParamKind, synth->lastSelectedParamID};
	loaded->~Song();
	delugeDealloc(loaded);
	return selection;
}

// Replaces the one @p from in @p text with @p to
void replaceOnce(std::string& text, std::string const& from, std::string const& to) {
	const size_t at = text.find(from);
	CHECK_TRUE(at != std::string::npos);
	CHECK_EQUAL(std::string::npos, text.find(from, at + 1));
	text.replace(at, from.size(), to);
}

// A route's descriptor: @p source to param @p p
int32_t route(PatchSource source, int32_t p) {
	ParamDescriptor descriptor;
	descriptor.setToHaveParamAndSource(p, source);
	return static_cast<int32_t>(descriptor.data);
}

} // namespace

// A clip's automation selection loads back as saved: a patched param and a route's strength
TEST(SongRoundTripTests, AClipsAutomationSelectionLoadsBackAsSaved) {
	for (const auto& [kind, id] :
	     {std::pair{params::Kind::PATCHED, static_cast<int32_t>(params::LOCAL_PAN)},
	      std::pair{params::Kind::PATCH_CABLE, route(PatchSource::LFO_GLOBAL_1, params::LOCAL_LPF_FREQ)}}) {
		Instruments world;
		world.synth_clip->lastSelectedParamKind = kind;
		world.synth_clip->lastSelectedParamID = id;
		const auto [loadedKind, loadedId] = selectionAfterLoad(world, [](std::string&) {});
		CHECK_TRUE(loadedKind == kind);
		CHECK_EQUAL(id, loadedId);
	}
}

// A song saved before the modulators' pulse widths went in, just before LOCAL_PAN, numbers every patched param from
// there on 2 lower and saves no name with the selection: it loads as the param it was saved on
TEST(SongRoundTripTests, AnOldSongsAutomationSelectionIsRenumbered) {
	struct Case {
		params::Kind kind;
		int32_t now;      // the selection as numbered now
		int32_t old;      // as an old song saved it
		char const* name; // its param's file name
	};
	const int32_t pan = params::LOCAL_PAN;
	const int32_t lpf = params::LOCAL_LPF_FREQ;
	const int32_t osc = params::LOCAL_OSC_A_VOLUME;
	for (const Case c :
	     {Case{params::Kind::PATCHED, pan, pan - 2, "pan"}, Case{params::Kind::PATCHED, osc, osc, "oscAVolume"},
	      Case{params::Kind::PATCH_CABLE, route(PatchSource::LFO_GLOBAL_1, lpf),
	           route(PatchSource::LFO_GLOBAL_1, lpf - 2), "lpfFrequency"}}) {
		Instruments world;
		world.synth_clip->lastSelectedParamKind = c.kind;
		world.synth_clip->lastSelectedParamID = c.now;
		const auto [kind, id] = selectionAfterLoad(world, [&](std::string& text) {
			replaceOnce(text, std::format("lastSelectedParamName=\"{}\"", c.name), "");
			replaceOnce(text, std::format("lastSelectedParamID=\"{}\"", c.now),
			            std::format("lastSelectedParamID=\"{}\"", c.old));
		});
		CHECK_TRUE(kind == c.kind);
		CHECK_EQUAL(c.now, id);
	}
}

namespace {

// The synth's routing after a save and load of @p world's song, with @p edit applied to the saved text between them
template <class Edit>
PhysicalRouting routingAfterLoad(Instruments& world, Edit edit) {
	std::string text = save(*world.song);
	edit(text);
	Song* loaded = load(text);
	auto* synth = static_cast<SoundInstrument*>(clipFor(*loaded, OutputType::SYNTH)->output);
	const bool physical = synth->synthMode == SynthMode::PHYSICAL;
	const PhysicalRouting routing = synth->physicalRouting;
	loaded->~Song();
	delugeDealloc(loaded);
	CHECK_TRUE(physical);
	return routing;
}

} // namespace

// A physical synth's routing loads back as saved
TEST(SongRoundTripTests, APhysicalSynthsRoutingLoadsBackAsSaved) {
	for (const PhysicalRouting routing : {PhysicalRouting::CHAIN, PhysicalRouting::PARALLEL, PhysicalRouting::PAIRS}) {
		Instruments world;
		world.synth->setSynthMode(SynthMode::PHYSICAL, world.song);
		world.synth->physicalRouting = routing;
		CHECK_TRUE(routingAfterLoad(world, [](std::string&) {}) == routing);
	}
}

// A physical synth saved without a routing, from before there was one, or with one this firmware doesn't know, loads
// as Pairs
TEST(SongRoundTripTests, APhysicalSynthWithoutAKnownRoutingLoadsAsPairs) {
	for (char const* replacement : {"", "routing=\"spiral\""}) {
		Instruments world;
		world.synth->setSynthMode(SynthMode::PHYSICAL, world.song);
		world.synth->physicalRouting = PhysicalRouting::CHAIN;
		const PhysicalRouting routing =
		    routingAfterLoad(world, [&](std::string& text) { replaceOnce(text, "routing=\"chain\"", replacement); });
		CHECK_TRUE(routing == PhysicalRouting::PAIRS);
	}
}

// A sound in another mode writes no routing, whatever it holds
TEST(SongRoundTripTests, AVirtualAnalogSynthWritesNoRouting) {
	Instruments world;
	world.synth->setSynthMode(SynthMode::VIRTUAL_ANALOG, world.song);
	world.synth->physicalRouting = PhysicalRouting::PARALLEL;
	CHECK_EQUAL(std::string::npos, save(*world.song).find("routing=\""));
}

<<<<<<< harness
// The stereo widths of the song and of a synth load back as saved, and a song with none, as every song from before
// there was one, saves none and loads at 0: unchanged sound
TEST(SongRoundTripTests, TheStereoWidthsLoadBackAsSaved) {
	for (const int8_t width : {-25, 0, 7}) {
		Instruments world;
		world.song->globalEffectable.stereoWidth = width;
		world.synth->stereoWidth = -width;
		std::string text = save(*world.song);
		CHECK_EQUAL(width != 0, text.find("stereoWidth") != std::string::npos);
		Song* loaded = load(text);
		const int32_t song = loaded->globalEffectable.stereoWidth;
		const int32_t synth = static_cast<SoundInstrument*>(clipFor(*loaded, OutputType::SYNTH)->output)->stereoWidth;
		loaded->~Song();
		delugeDealloc(loaded);
		CHECK_EQUAL(width, song);
		CHECK_EQUAL(-width, synth);
	}
}

// FM1-8P (engine patch 0019): a synth in the hosted mode, saved in a song and loaded back.
namespace {

// What an FM1-8P engine plays for a fixed handful of notes: the sound, to the bit
std::vector<int32_t> played(hosted::Engine& engine) {
	std::vector<int32_t> out(2 * 22050, 0);
	engine.allSoundOff();
	for (int note : {48, 60, 67}) {
		engine.noteOn(note, 100);
	}
	for (size_t at = 0; at < 22050; at += 126) {
		engine.renderAdd(&out[2 * at], 126);
	}
	return out;
}

std::string recordOf(Sound& sound) {
	char text[hosted::Slot::kMaxRecordText];
	CHECK_TRUE(sound.hosted_.recordText(text) != 0);
	return text;
}

struct LoadedSynth {
	Song* song;
	SoundInstrument* synth;
	~LoadedSynth() {
		song->~Song();
		delugeDealloc(song);
	}
};

// The synth of @p world's song after a save and a load, with @p edit applied to the saved text between them
template <class Edit>
LoadedSynth fm18pAfterLoad(Instruments& world, Edit edit) {
	std::string text = save(*world.song);
	edit(text);
	Song* loaded = load(text);
	return {loaded, static_cast<SoundInstrument*>(clipFor(*loaded, OutputType::SYNTH)->output)};
}

// The saved text with its hostedRecord's value replaced
void replaceRecord(std::string& text, std::string const& value) {
	const size_t at = text.find("hostedRecord=\"");
	CHECK_TRUE(at != std::string::npos);
	const size_t from = at + 14;
	text.replace(from, text.find('"', from) - from, value);
}

} // namespace

namespace {
// As choosing FM1-8P in the synth mode menu does
void makeFm18p(Instruments& world) {
	world.synth->setSynthMode(SynthMode::FM, world.song);
	world.synth->hosted_.set(hosted::Kind::FM1_8P);
}
} // namespace

TEST(SongRoundTripTests, AnFm18pSynthLoadsBackWithTheSameRecordAndTheSameSoundToTheBit) {
	for (int tone : {0, 9, 31}) {
		Instruments world;
		makeFm18p(world);
		CHECK_TRUE(world.synth->hosted_);
		CHECK_TRUE(static_cast<hosted::Fm18p*>(world.synth->hosted_.get())->loadFactoryTone(tone));
		const std::string record = recordOf(*world.synth);
		const std::string text = save(*world.song);
		CHECK_TRUE(text.find("mode=\"fm\"") != std::string::npos);
		CHECK_TRUE(text.find("hostedEngine=\"fm1-8p\"") != std::string::npos);
		CHECK_TRUE(text.find("hostedRecord=\"" + record + "\"") != std::string::npos);
		CHECK_TRUE(text.find("hostedSoundRevision=\"6\"") != std::string::npos);
		CHECK_TRUE(text.find("hostedVoices=\"6\"") != std::string::npos);

		LoadedSynth loaded = fm18pAfterLoad(world, [](std::string&) {});
		CHECK_TRUE(loaded.synth->synthMode == SynthMode::FM);
		CHECK_TRUE(loaded.synth->hosted_.kind() == hosted::Kind::FM1_8P);
		CHECK_TRUE(loaded.synth->hosted_);
		STRCMP_EQUAL(record.c_str(), recordOf(*loaded.synth).c_str());
		CHECK_TRUE(played(*world.synth->hosted_.get()) == played(*loaded.synth->hosted_.get()));
	}
}

// A new FM1-8P sound, and one whose record is missing, damaged, cut short or not hex: it plays SOUNDTRACK, never a
// crash, and the text it could not read is saved again as it was, not SOUNDTRACK's in its place
TEST(SongRoundTripTests, AnFm18pSynthWithoutAReadableRecordLoadsAsSoundtrack) {
	Instruments fresh;
	makeFm18p(fresh);
	STRCMP_EQUAL("SOUNDTRACK", fresh.synth->hosted_->name());
	const std::string soundtrack = recordOf(*fresh.synth);

	for (char const* damage : {"", "zz", "c0", "c001", "ffffffffffffffff", "c0015049414e4f2031000000", "0"}) {
		Instruments world;
		makeFm18p(world);
		CHECK_TRUE(static_cast<hosted::Fm18p*>(world.synth->hosted_.get())->loadFactoryTone(9));
		LoadedSynth loaded = fm18pAfterLoad(world, [&](std::string& text) { replaceRecord(text, damage); });
		CHECK_TRUE(loaded.synth->synthMode == SynthMode::FM);
		CHECK_TRUE(loaded.synth->hosted_.kind() == hosted::Kind::FM1_8P);
		CHECK_TRUE(loaded.synth->hosted_);
		STRCMP_EQUAL_TEXT("SOUNDTRACK", loaded.synth->hosted_->name(), damage);
		CHECK_TRUE_TEXT(save(*loaded.song).find(std::string("hostedRecord=\"") + damage + "\"") != std::string::npos,
		                damage);
	}
	// far longer than any record
	Instruments world;
	makeFm18p(world);
	LoadedSynth loaded =
	    fm18pAfterLoad(world, [&](std::string& text) { replaceRecord(text, std::string(4000, 'a')); });
	STRCMP_EQUAL("SOUNDTRACK", loaded.synth->hosted_->name());
	CHECK_TRUE(save(*loaded.song).find(std::string(4000, 'a')) != std::string::npos);
}

// Songs always play with the newest sound: a record saved by a later sound revision, or with another voice count, or
// beside an attribute this firmware doesn't know, still loads, and the rest of the song with it
TEST(SongRoundTripTests, AnFm18pSynthFromALaterRevisionStillLoadsItsRecord) {
	Instruments world;
	makeFm18p(world);
	CHECK_TRUE(static_cast<hosted::Fm18p*>(world.synth->hosted_.get())->loadFactoryTone(9));
	const std::string record = recordOf(*world.synth);
	LoadedSynth loaded = fm18pAfterLoad(world, [&](std::string& text) {
		replaceOnce(text, "hostedSoundRevision=\"6\"", "hostedSoundRevision=\"99\"\n\t\t\thostedFuture=\"1\"");
		replaceOnce(text, "hostedVoices=\"6\"", "hostedVoices=\"8\"");
	});
	STRCMP_EQUAL(record.c_str(), recordOf(*loaded.synth).c_str());
	LONGS_EQUAL(6, loaded.synth->hosted_->voiceLimit());
}

// The engine goes when the sound leaves the FM mode, and a sound without one saves nothing of it
TEST(SongRoundTripTests, TheHostedEngineGoesWhenTheSoundLeavesTheFmMode) {
	Instruments world;
	CHECK_FALSE(world.synth->hosted_);
	CHECK_EQUAL(std::string::npos, save(*world.song).find("hosted"));
	makeFm18p(world);
	CHECK_TRUE(world.synth->hosted_);
	world.synth->setSynthMode(SynthMode::FM, world.song); // the same mode: it stays
	CHECK_TRUE(world.synth->hosted_);
	world.synth->setSynthMode(SynthMode::SUBTRACTIVE, world.song);
	CHECK_FALSE(world.synth->hosted_);
	CHECK_FALSE(world.synth->isSounding());
	CHECK_EQUAL(std::string::npos, save(*world.song).find("hosted"));
}

// A plain FM synth is none of this: no engine, nothing "hosted" in its file, the same file after a load and a save,
// and a note is a Voice
TEST(SongRoundTripTests, APlainFmSynthIsUntouched) {
	Instruments world;
	world.synth->setSynthMode(SynthMode::FM, world.song);
	CHECK_FALSE(world.synth->hosted_);
	CHECK_TRUE(world.synth->hosted_.kind() == hosted::Kind::NONE);
	const std::string text = save(*world.song);
	CHECK_TRUE(text.find("mode=\"fm\"") != std::string::npos);
	CHECK_EQUAL(std::string::npos, text.find("hosted"));
	LoadedSynth loaded = fm18pAfterLoad(world, [](std::string&) {});
	CHECK_TRUE(loaded.synth->synthMode == SynthMode::FM);
	CHECK_FALSE(loaded.synth->hosted_);
}

// A file that names an engine this build doesn't have (a later DeluQ's): a plain FM synth here, which makes Voices,
// and the engine's name, record, revision and voice count are saved again as they were, so nothing of the sound is
// lost by opening and saving the song on this build. Choosing a mode here drops them.
TEST(SongRoundTripTests, AnUnknownHostedEngineLoadsAsAPlainFmSynthAndIsSavedAgainAsItWas) {
	Instruments world;
	makeFm18p(world);
	const std::string record(2600, 'd');
	const auto later = [&](std::string& text) {
		replaceOnce(text, "hostedEngine=\"fm1-8p\"", "hostedEngine=\"later\"");
		replaceRecord(text, record);
		replaceOnce(text, "hostedSoundRevision=\"6\"", "hostedSoundRevision=\"12\"");
		replaceOnce(text, "hostedVoices=\"6\"", "hostedVoices=\"1\"");
	};
	LoadedSynth loaded = fm18pAfterLoad(world, later);
	CHECK_FALSE(loaded.synth->hosted_);
	CHECK_TRUE(loaded.synth->synthMode == SynthMode::FM);
	const std::string again = save(*loaded.song);
	CHECK_TRUE(again.find("hostedEngine=\"later\"") != std::string::npos);
	CHECK_TRUE(again.find("hostedRecord=\"" + record + "\"") != std::string::npos);
	CHECK_TRUE(again.find("hostedSoundRevision=\"12\"") != std::string::npos);
	CHECK_TRUE(again.find("hostedVoices=\"1\"") != std::string::npos);

	loaded.synth->setSynthMode(SynthMode::SUBTRACTIVE, loaded.song);
	CHECK_EQUAL(std::string::npos, save(*loaded.song).find("hosted"));
}

// A file that names FM1-8P beside another mode: hosted, and in the FM mode
TEST(SongRoundTripTests, AHostedSoundIsAlwaysInTheFmMode) {
	Instruments world;
	makeFm18p(world);
	LoadedSynth wrongMode = fm18pAfterLoad(world, [](std::string& text) {
		const size_t at = text.find("hostedEngine=");
		const size_t mode = text.rfind("mode=\"fm\"", at);
		text.replace(mode, 9, "mode=\"subtractive\"");
	});
	CHECK_TRUE(wrongMode.synth->hosted_);
	CHECK_TRUE(wrongMode.synth->synthMode == SynthMode::FM);
}

// No Sound is ever copied: a clone would share the engine, and free it twice. (The firmware makes a Sound new or
// reads it from a file; hosted::Slot has no copy, so a copy written one day does not compile.)
static_assert(!std::is_copy_constructible_v<SoundInstrument> && !std::is_copy_assignable_v<SoundInstrument>);
static_assert(!std::is_move_constructible_v<SoundInstrument> && !std::is_move_assignable_v<SoundInstrument>);
static_assert(!std::is_copy_constructible_v<SoundDrum> && !std::is_copy_assignable_v<SoundDrum>);
static_assert(!std::is_move_constructible_v<SoundDrum> && !std::is_move_assignable_v<SoundDrum>);

// Had the engine not been made (no memory, or the trap: a mode chosen inside the audio routine, which nothing does),
// the sound is a plain FM synth and the menu says FM, not FM1-8P
TEST(SongRoundTripTests, AnEngineThatCouldNotBeMadeLeavesAPlainFmSynthAndTheMenuSaysSo) {
	Instruments world;
	deluge::gui::setRootUILowLevel(&instrumentClipView);
	world.song->setCurrentClip(world.synth_clip);
	soundEditor.currentSound = world.synth;
	soundEditor.currentModControllable = world.synth;
	soundEditor.currentParamManager = &world.synth_clip->paramManager;
	deluge::gui::menu_item::SynthModeSelection menu{l10n::String::STRING_FOR_SYNTH_MODE};
	const uint32_t before = hosted::Slot::refusedSets();
	{
		hosted::InAudioRoutine inRoutine;
		menu.setValue(util::to_underlying(SynthMode::PHYSICAL)); // FM1-8P's option
		menu.writeCurrentValue();
	}
	LONGS_EQUAL(before + 1, hosted::Slot::refusedSets());
	CHECK_TRUE(world.synth->synthMode == SynthMode::FM);
	CHECK_FALSE(world.synth->hosted_);
	CHECK_EQUAL(util::to_underlying(SynthMode::FM), static_cast<int32_t>(menu.getValue()));

	soundEditor.currentSound = nullptr;
	soundEditor.currentModControllable = nullptr;
	soundEditor.currentParamManager = nullptr;
	firmware_host::showNoUI();
}

// With no memory for the engine it is a plain FM synth too, and the player is told why: it came up as FM without a word (engine
// patch 0145)
TEST(SongRoundTripTests, AnEngineChosenByHandWithoutMemoryForItSaysSo) {
	Instruments world;
	deluge::gui::setRootUILowLevel(&instrumentClipView);
	world.song->setCurrentClip(world.synth_clip);
	soundEditor.currentSound = world.synth;
	soundEditor.currentModControllable = world.synth;
	soundEditor.currentParamManager = &world.synth_clip->paramManager;
	deluge::gui::menu_item::SynthModeSelection menu{l10n::String::STRING_FOR_SYNTH_MODE};
	firmware_host::shownError() = Error::NONE;
	{
		hosted::Slot::NoMemoryForTest const none(hosted::Slot::Lack::ENGINES);
		menu.setValue(util::to_underlying(SynthMode::PHYSICAL)); // FM1-8P's option
		menu.writeCurrentValue();
	}
	CHECK_FALSE(world.synth->hosted_);
	CHECK_EQUAL(util::to_underlying(SynthMode::FM), static_cast<int32_t>(menu.getValue()));
	CHECK(firmware_host::shownError() == Error::INSUFFICIENT_RAM);
	CHECK(menu.lastEditRefused()); // so that a horizontal menu leaves that showing

	menu.setValue(util::to_underlying(SynthMode::PHYSICAL));
	menu.writeCurrentValue();
	CHECK_TRUE(world.synth->hosted_);
	CHECK_FALSE(menu.lastEditRefused());

	soundEditor.currentSound = nullptr;
	soundEditor.currentModControllable = nullptr;
	soundEditor.currentParamManager = nullptr;
	firmware_host::showNoUI();
}

// No memory for a song's hosted engine, or for what its file says of it: the song is refused, as any that doesn't fit. It loaded
// with a plain FM synth in the engine's place, and saved again the engine and its sound were gone.
TEST(SongRoundTripTests, ASongWithAHostedSynthThatMemoryIsShortForIsRefused) {
	using Lack = hosted::Slot::Lack;
	Instruments world;
	makeFm18p(world);
	world.drum->setSynthMode(SynthMode::FM, world.song);
	for (hosted::EngineInfo const& engine : hosted::kEngines) {
		for (bool const inTheKit : {false, true}) {
			world.synth->hosted_.set(inTheKit ? hosted::Kind::NONE : engine.kind);
			world.drum->hosted_.set(inTheKit ? engine.kind : hosted::Kind::NONE);
			std::string const saved = save(*world.song);
			CHECK(saved.find(std::string("hostedEngine=\"") + engine.savedName + "\"") != std::string::npos);
			std::string unreadable = saved;
			replaceRecord(unreadable, "zz");
			std::string later = saved;
			replaceOnce(later, std::string("hostedEngine=\"") + engine.savedName + "\"", "hostedEngine=\"later\"");
			struct Case {
				char const* what;
				std::string const& text;
				Lack lack;
				bool loads;
			};
			for (Case const& c : {Case{"enough", saved, Lack::NOTHING, true}, Case{"no engine", saved, Lack::ENGINES, false},
			                      Case{"its record is read", saved, Lack::TEXTS, true},
			                      Case{"a record to keep", unreadable, Lack::TEXTS, false},
			                      Case{"a later engine to keep", later, Lack::TEXTS, false}}) {
				hosted::Slot::NoMemoryForTest const none(c.lack);
				std::string text = c.text;
				Song* loaded = nullptr;
				Error const error = load(text, &loaded);
				std::string const when = std::string(engine.savedName) + ", " + c.what;
				CHECK_TEXT(error == (c.loads ? Error::NONE : Error::INSUFFICIENT_RAM), when.c_str());
				if (loaded != nullptr) {
					CHECK_TEXT(save(*loaded).find(c.text.substr(c.text.find("hostedEngine"), 60)) != std::string::npos,
					           when.c_str());
					loaded->~Song();
					delugeDealloc(loaded);
				}
			}
		}
	}
}

// The firmware's own memory runs short as the engine's tags are read, once at each point in turn: the record came out cut short or
// empty, the engine played its first sound, and that was saved.
TEST(SongRoundTripTests, AHostedSoundIsLoadedWholeOrNotAtAll) {
	Instruments world;
	makeFm18p(world);
	CHECK_TRUE(static_cast<hosted::Fm18p*>(world.synth->hosted_.get())->loadFactoryTone(3));
	std::string const record = recordOf(*world.synth);
	// Only the engine's tags: a name or a path that gets no memory is another matter.
	std::string const saved = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<sound mode=\"fm\" hostedEngine=\"fm1-8p\" hostedRecord=\""
	                          + record + "\" hostedSoundRevision=\"6\" hostedVoices=\"6\">\n</sound>\n";
	size_t refused = 0;
	for (size_t n = 0;; n++) {
		auto* const synth = static_cast<SoundInstrument*>(StorageManager::createNewInstrument(OutputType::SYNTH));
		std::string text = saved;
		parameter_test::resetAllocator();
		parameter_test::failAllocationsAfter(n, 1);
		Error const error = readPreset(text, *synth);
		bool const enough = parameter_test::allocationAttempts() <= n;
		parameter_test::resetAllocator();
		if (error == Error::NONE) {
			CHECK_TRUE(synth->hosted_);
			STRCMP_EQUAL(record.c_str(), recordOf(*synth).c_str());
		}
		synth->deleteBackedUpParamManagers(world.song);
		void* const memory = dynamic_cast<void*>(synth);
		synth->~SoundInstrument();
		delugeDealloc(memory);
		if (enough) {
			CHECK(error == Error::NONE);
			break;
		}
		refused += error == Error::NONE ? 0 : 1;
	}
	CHECK(refused > 1);
}

// The synth mode menu: each hosted engine is an option by its own name, before the physical mode's. Choosing it puts
// the sound in the FM mode with the engine; choosing FM, or any other mode, takes the engine away
TEST(SongRoundTripTests, TheSynthModeMenuOffersFm18pAsIfItWereAMode) {
	Instruments world;
	deluge::gui::setRootUILowLevel(&instrumentClipView);
	world.song->setCurrentClip(world.synth_clip);
	soundEditor.currentSound = world.synth;
	soundEditor.currentModControllable = world.synth;
	soundEditor.currentParamManager = &world.synth_clip->paramManager;
	deluge::gui::menu_item::SynthModeSelection menu{l10n::String::STRING_FOR_SYNTH_MODE};
	const int32_t fm18p = util::to_underlying(SynthMode::PHYSICAL);
	deluge::gui::menu_item::Selection& selection = menu;
	CHECK_TRUE(selection.getOptions()[fm18p] == "FM1-8P");

	for (SynthMode mode : {SynthMode::SUBTRACTIVE, SynthMode::FM, SynthMode::RINGMOD, SynthMode::VIRTUAL_ANALOG}) {
		world.synth->setSynthMode(mode, world.song);
		menu.readCurrentValue();
		CHECK_EQUAL(util::to_underlying(mode), static_cast<int32_t>(menu.getValue()));
	}
	menu.setValue(fm18p);
	menu.writeCurrentValue();
	CHECK_TRUE(world.synth->synthMode == SynthMode::FM);
	CHECK_TRUE(world.synth->hosted_.kind() == hosted::Kind::FM1_8P);
	STRCMP_EQUAL("SOUNDTRACK", world.synth->hosted_->name());
	menu.readCurrentValue();
	CHECK_EQUAL(fm18p, static_cast<int32_t>(menu.getValue()));
	CHECK_TRUE(static_cast<size_t>(menu.getValue()) < selection.getOptions().size());

	menu.setValue(util::to_underlying(SynthMode::FM)); // from FM1-8P to the Deluge's FM: the mode stays, the engine goes
	menu.writeCurrentValue();
	CHECK_TRUE(world.synth->synthMode == SynthMode::FM);
	CHECK_FALSE(world.synth->hosted_);
	menu.readCurrentValue();
	CHECK_EQUAL(util::to_underlying(SynthMode::FM), static_cast<int32_t>(menu.getValue()));

	menu.setValue(fm18p);
	menu.writeCurrentValue();
	menu.setValue(util::to_underlying(SynthMode::SUBTRACTIVE));
	menu.writeCurrentValue();
	CHECK_TRUE(world.synth->synthMode == SynthMode::SUBTRACTIVE);
	CHECK_FALSE(world.synth->hosted_);

	soundEditor.currentSound = nullptr;
	soundEditor.currentModControllable = nullptr;
	soundEditor.currentParamManager = nullptr;
	firmware_host::showNoUI();
}

namespace {
// A song file's text without the first of a tag, after the first `after`: its attributes and all inside it.
void removeFirst(std::string& text, std::string const& tag, std::string const& after = "") {
	size_t const from = text.find("<" + tag, text.find(after) + 1);
	size_t const end = text.find("</" + tag + ">", from);
	CHECK(from != std::string::npos && end != std::string::npos);
	text.erase(from, end + tag.size() + 3 - from);
}

void setVersion(std::string& text, std::string const& version) {
	for (std::string const attribute : {"firmwareVersion=\"", "earliestCompatibleFirmware=\""}) {
		size_t const from = text.find(attribute) + attribute.size();
		text.replace(from, text.find('"', from) - from, version);
	}
}

// The song loaded back from its file without the tag, as an old or a hand-made file can be, for `check` to look at.
template <typename Check>
void loadedWithout(Song& song, std::string const& tag, char const* version, Check const& check) {
	std::string text = save(song);
	removeFirst(text, tag);
	if (version != nullptr) {
		setVersion(text, version);
	}
	Song* loaded = load(text);
	check(*loaded);
	loaded->~Song();
	delugeDealloc(loaded);
}

int32_t volumeOf(Clip* synth_clip) {
	return synth_clip->paramManager.getPatchedParamSet()->params[params::GLOBAL_VOLUME_POST_FX].getCurrentValue();
}
} // namespace

// A clip whose file has no parameters for it still has a set of its own once loaded: without one, the engine froze (E412
// as the song loaded, for a synth's).
TEST(SongRoundTripTests, ASynthClipWithoutParametersGetsPlainOnes) {
	Instruments world;
	ParamManagerForTimeline plain;
	CHECK(plain.setupWithPatching() == Error::NONE);
	Sound::initParams(&plain);
	int32_t const volume = plain.getPatchedParamSet()->params[params::GLOBAL_VOLUME_POST_FX].getCurrentValue();
	// before 4.0, a load adds the default expression routes to each synth clip's
	for (char const* version : {static_cast<char const*>(nullptr), "3.1.5"}) {
		loadedWithout(*world.song, "soundParams", version, [&](Song& song) {
			CHECK(clipFor(song, OutputType::SYNTH)->paramManager.containsAnyMainParamCollections());
			LONGS_EQUAL(volume, volumeOf(clipFor(song, OutputType::SYNTH)));
		});
	}
}

// An earlier clip of the same synth has some: a copy of those.
TEST(SongRoundTripTests, ASynthClipWithoutParametersGetsItsSynthsEarlierClips) {
	Instruments world;
	auto* second = create<InstrumentClip>(world.song);
	second->loopLength = 96;
	CHECK(world.song->sessionClips.insertClipAtIndex(second, 0) == Error::NONE);
	CHECK(second->setAudioInstrument(world.synth, world.song, false, nullptr, world.synth_clip) == Error::NONE);
	constexpr int32_t kVolume = 0x12345678;
	for (Clip* clip : {static_cast<Clip*>(world.synth_clip), static_cast<Clip*>(second)}) {
		clip->paramManager.getPatchedParamSet()->params[params::GLOBAL_VOLUME_POST_FX].setCurrentValueBasicForSetup(
		    kVolume);
	}
	std::string text = save(*world.song);
	removeFirst(text, "soundParams", "</soundParams>"); // the second clip's
	Song* loaded = load(text);
	for (int32_t c = 0; c < 2; c++) {
		Clip* clip = loaded->sessionClips.getClipAtIndex(c);
		CHECK(clip->output->type == OutputType::SYNTH && clip->paramManager.containsAnyMainParamCollections());
		LONGS_EQUAL(kVolume, volumeOf(clip));
	}
	loaded->~Song();
	delugeDealloc(loaded);
}

// Only its parameters say in the file that a clip is a kit's: without them it is read as a synth's, and goes to the synth
// of its name if there is one (here neither has a name), or else the load is refused. It doesn't freeze.
TEST(SongRoundTripTests, AKitClipWithoutParametersGoesToTheSynthOfItsName) {
	Instruments world;
	loadedWithout(*world.song, "kitParams", nullptr, [](Song& song) {
		Clip* clip = song.sessionClips.getClipAtIndex(1);
		CHECK(clip->output == clipFor(song, OutputType::SYNTH)->output);
		CHECK(clip->paramManager.containsAnyMainParamCollections());
	});
}

TEST(SongRoundTripTests, AnAudioClipWithoutParametersGetsPlainOnes) {
	Instruments world;
	loadedWithout(*world.song, "params", nullptr, [](Song& song) {
		CHECK(clipFor(song, OutputType::AUDIO)->paramManager.containsAnyMainParamCollections());
	});
}

// Memory runs short at each point of the load in turn, for good. The song is refused, as is any that doesn't fit: an audio
// clip's or an audio track's parameters that got no memory froze the firmware (E410).
TEST(SongRoundTripTests, ASongWithAudioThatMemoryRunsOutForIsRefused) {
	Instruments world;
	for (int32_t c = 2; c > 0; c--) { // the audio clip and its track alone
		currentSong->deleteClipObject(currentSong->sessionClips.getClipAtIndex(c - 1));
		currentSong->sessionClips.deleteAtIndex(c - 1);
	}
	std::string const saved = save(*world.song);
	size_t refused = 0;
	for (size_t n = 0;; n++) {
		parameter_test::resetAllocator();
		parameter_test::failAllocationsAfter(n, 1 << 20);
		std::string text = saved; // the reader writes in it
		Song* loaded = nullptr;
		Error const error = load(text, &loaded);
		bool const enough = parameter_test::allocationAttempts() <= n;
		parameter_test::resetAllocator();
		if (loaded != nullptr) {
			CHECK(clipFor(*loaded, OutputType::AUDIO)->paramManager.containsAnyMainParamCollections());
			loaded->~Song();
			delugeDealloc(loaded);
		}
		if (enough) {
			CHECK(error == Error::NONE);
			break;
		}
		refused += error == Error::INSUFFICIENT_RAM ? 1 : 0;
	}
	CHECK(refused > 0);
}

// One piece of memory after another refused as a song with a synth, a kit and audio is read: once, and from there on for good. The
// song is refused, or it is whole. A sound that couldn't be put in the engine's list ended in an exception that nothing caught; a
// row's parameters, a name or an audio clip's file that got no memory were left out without a word, and the next save lost
// them (engine patch 0144).
TEST(SongRoundTripTests, ASongIsLoadedWholeOrNotAtAll) {
	Instruments world;
	world.drum->drumName = "A name that is longer than a string holds in itself";
	world.audio_clip->sampleHolder.filePath.set("SAMPLES/CLIPS/A TAKE.WAV");
	std::string const saved = save(*world.song);
	std::string whole;
	{
		std::string text = saved;
		Song* const loaded = load(text);
		whole = save(*loaded);
		loaded->~Song();
		delugeDealloc(loaded);
	}
	CHECK(whole.find("A TAKE.WAV") != std::string::npos);
	for (size_t const failures : {size_t{1}, size_t{1} << 20}) {
		size_t refused = 0;
		for (size_t n = 0;; n++) {
			std::string const when = std::format("{} refused from piece {}", failures, n);
			parameter_test::resetAllocator();
			AudioEngine::sounds.shrink_to_fit(); // so that it has to grow for each song
			size_t const before = parameter_test::liveAllocations();
			parameter_test::failAllocationsAfter(n, failures);
			std::string text = saved;
			Song* loaded = nullptr;
			Error error = Error::NONE;
			try {
				error = load(text, &loaded);
			} catch (deluge::exception) {
				FAIL((when + ": an exception").c_str());
			}
			bool const enough = parameter_test::allocationAttempts() <= n;
			parameter_test::resetAllocator();
			if (loaded != nullptr) {
				std::string const is = save(*loaded);
				loaded->~Song();
				delugeDealloc(loaded);
				size_t const at = std::ranges::mismatch(whole, is).in1 - whole.begin();
				if (is != whole) {
					size_t const from = at < 80 ? 0 : at - 80;
					FAIL((when + ": not whole:\n" + whole.substr(from, 160) + "\nbut\n" + is.substr(from, 160)).c_str());
				}
			}
			AudioEngine::sounds.shrink_to_fit();
			LONGS_EQUAL_TEXT(before, parameter_test::liveAllocations(), when.c_str());
			if (enough) {
				CHECK(error == Error::NONE);
				break;
			}
			LONGS_EQUAL_TEXT(static_cast<int>(error == Error::NONE ? Error::NONE : Error::INSUFFICIENT_RAM), static_cast<int>(error), when.c_str());
			refused += error == Error::INSUFFICIENT_RAM ? 1 : 0;
		}
		CHECK(refused > 10);
	}
}

// A new audio clip with a new track, as the song view makes one (SessionView::createNewAudioClip()), with one piece of memory
// refused in turn: it is not made, or it has its parameters. It froze (E051), as the track was made without any.
TEST(SongRoundTripTests, AnAudioClipIsMadeWithItsParametersOrNotAtAll) {
	size_t refused = 0;
	for (size_t n = 0;; n++) {
		Instruments world;
		auto* const clip = create<AudioClip>();
		clip->loopLength = 96;
		int32_t const tracks = world.song->getNumOutputs();
		std::array<char, MODEL_STACK_MAX_SIZE> memory{};
		parameter_test::resetAllocator();
		parameter_test::failAllocationsAfter(n, 1);
		AudioOutput* const track = world.song->createNewAudioOutput();
		Error const error =
		    track == nullptr ? Error::INSUFFICIENT_RAM
		                     : clip->setOutput(world.stack(memory)->addTimelineCounter(clip), track);
		bool const enough = parameter_test::allocationAttempts() <= n;
		parameter_test::resetAllocator();
		CHECK(clip->paramManager.containsAnyMainParamCollections() == (error == Error::NONE));
		LONGS_EQUAL(tracks + (track == nullptr ? 0 : 1), world.song->getNumOutputs());
		if (track != nullptr) {
			track->setActiveClip(nullptr);
		}
		clip->~AudioClip();
		delugeDealloc(clip);
		if (enough) {
			CHECK(error == Error::NONE);
			break;
		}
		refused += error == Error::NONE ? 0 : 1;
	}
	CHECK(refused > 0);
}

// And on a track that has a clip, as in the arranger and for an overdub: its parameters are a copy of that one's, and it froze
// (E050) with no memory for them, though whoever makes it says so and goes on.
TEST(SongRoundTripTests, AnAudioClipOnATrackThatHasOneIsMadeWithItsParametersOrNotAtAll) {
	Instruments world;
	size_t refused = 0;
	for (AudioClip* const like : {static_cast<AudioClip*>(nullptr), world.audio_clip}) { // an overdub's is like the first
		for (size_t n = 0;; n++) {
			auto* const clip = create<AudioClip>();
			clip->loopLength = 96;
			std::array<char, MODEL_STACK_MAX_SIZE> memory{};
			parameter_test::resetAllocator();
			parameter_test::failAllocationsAfter(n, 1 << 20);
			Error const error = clip->setOutput(world.stack(memory)->addTimelineCounter(clip), world.audio, like);
			bool const enough = parameter_test::allocationAttempts() <= n;
			parameter_test::resetAllocator();
			CHECK(clip->paramManager.containsAnyMainParamCollections() == (error == Error::NONE));
			clip->~AudioClip();
			delugeDealloc(clip);
			if (enough) {
				CHECK(error == Error::NONE);
				break;
			}
			refused += error == Error::INSUFFICIENT_RAM ? 1 : 0;
		}
	}
	CHECK(refused > 1);
}

// The hosted controls (engine patch 0020): eight params of a Sound, which a hosted engine names and plays. One nobody
// has set holds a marker and plays the engine's record.
namespace {
AutoParam& hostedControl(ParamManager& manager, int32_t control) {
	return manager.getUnpatchedParamSet()->params[params::UNPATCHED_HOSTED_1 + control];
}
ParamManager& synthParams(Song& song) {
	return clipFor(song, OutputType::SYNTH)->paramManager;
}
} // namespace

// Unset, a control is not in the song: a song of plain sounds is the file it was before the controls. Loaded back it
// is unset again
TEST(SongRoundTripTests, AHostedControlNobodySetIsNotInTheSongAndLoadsBackUnset) {
	Instruments world;
	CHECK_EQUAL(std::string::npos, save(*world.song).find("hostedControl"));
	CHECK_EQUAL(std::string::npos, savePreset(*world.synth, world.synth_clip, *world.song).find("hostedControl"));
	makeFm18p(world);
	for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
		LONGS_EQUAL(hosted::Slot::kUnset, hostedControl(synthParams(*world.song), control).getCurrentValue());
		LONGS_EQUAL(hosted::Slot::kUnset, hostedControl(world.row->paramManager, control).getCurrentValue());
	}
	CHECK_EQUAL(std::string::npos, save(*world.song).find("hostedControl"));
	CHECK_EQUAL(std::string::npos, savePreset(*world.synth, world.synth_clip, *world.song).find("hostedControl"));
	LoadedSynth loaded = fm18pAfterLoad(world, [](std::string&) {});
	CHECK_TRUE(loaded.synth->hosted_);
	for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
		LONGS_EQUAL(hosted::Slot::kUnset, hostedControl(synthParams(*loaded.song), control).getCurrentValue());
	}
}

// Set, it is in the song under its own name, and in the preset; the others are still left out
TEST(SongRoundTripTests, ASetHostedControlIsSavedInTheSongAndThePresetAndLoadsBack) {
	Instruments world;
	makeFm18p(world);
	hostedControl(synthParams(*world.song), 0).setCurrentValueBasicForSetup(INT32_MAX);
	hostedControl(synthParams(*world.song), 7).setCurrentValueBasicForSetup(-0x40000000);
	std::string text = save(*world.song);
	CHECK_TRUE(text.find("hostedControl1") != std::string::npos);
	CHECK_TRUE(text.find("hostedControl8") != std::string::npos);
	CHECK_EQUAL(std::string::npos, text.find("hostedControl2"));

	std::string preset = savePreset(*world.synth, world.synth_clip, *world.song);
	CHECK_TRUE(preset.find("hostedControl1=\"0x7FFFFFFF\"") != std::string::npos);
	CHECK_TRUE(preset.find("hostedControl8=\"0xC0000000\"") != std::string::npos);
	CHECK_EQUAL(std::string::npos, preset.find("hostedControl2"));
	CHECK_TRUE(preset.find("hostedEngine=\"fm1-8p\"") != std::string::npos);

	LoadedSynth loaded = fm18pAfterLoad(world, [](std::string&) {});
	LONGS_EQUAL(INT32_MAX, hostedControl(synthParams(*loaded.song), 0).getCurrentValue());
	LONGS_EQUAL(-0x40000000, hostedControl(synthParams(*loaded.song), 7).getCurrentValue());
	LONGS_EQUAL(hosted::Slot::kUnset, hostedControl(synthParams(*loaded.song), 1).getCurrentValue());
	// saved again, the clip's values are as they were
	std::string again = save(*loaded.song);
	CHECK_TRUE(again.find("hostedControl1=\"1:7FFFFFFF\"") != std::string::npos);
	CHECK_TRUE(again.find("hostedControl8=\"1:C0000000\"") != std::string::npos);
	CHECK_EQUAL(std::string::npos, again.find("hostedControl2"));
}

namespace {
// Sound > Actions > Reset Param Values, for a sound's clip or kit row: whether it changed anything
bool resetParamValues(Song& song, ModControllable& sound, TimelineCounter& clip, ParamManager& manager) {
	std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	auto* stack = setupModelStackWithThreeMainThingsButNoNoteRow(memory.data(), &song, &sound, &clip, &manager);
	Action* action =
	    actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED, ActionOrigin::RESET_PARAM_VALUES);
	CHECK(action != nullptr);
	bool changed = false;
	CHECK(manager.resetValuesAsAction(stack, *action, changed) == Error::NONE);
	actionLogger.deleteAllLogs();
	return changed;
}
} // namespace

// A control edited in the clip alone goes back to the preset's unset, where the engine's own record plays, by Reset
// Param Values, after a save and a load as before them: the song leaves an unset baseline out, and the edit was once
// taken for it
TEST(SongRoundTripTests, AResetHostedControlIsThePresetsAfterALoadToo) {
	Instruments world;
	makeFm18p(world);
	world.drum->setSynthMode(SynthMode::FM, world.song);
	world.drum->hosted_.set(hosted::Kind::FM1_8P);
	hostedControl(synthParams(*world.song), 0).setCurrentValueBasicForSetup(0x30000000);
	hostedControl(world.row->paramManager, 3).setCurrentValueBasicForSetup(0x20000000);
	std::string text = save(*world.song);
	CHECK_TRUE(text.find("presetUnpatchedParams") != std::string::npos);

	LoadedSynth loaded = fm18pAfterLoad(world, [](std::string&) {});
	LONGS_EQUAL(0x30000000, hostedControl(synthParams(*loaded.song), 0).getCurrentValue());
	CHECK_TRUE(resetParamValues(*loaded.song, *loaded.synth, *clipFor(*loaded.song, OutputType::SYNTH),
	                            synthParams(*loaded.song)));
	for (int32_t control = 0; control < hosted::Engine::kControls; control++) {
		LONGS_EQUAL(hosted::Slot::kUnset, hostedControl(synthParams(*loaded.song), control).getCurrentValue());
	}

	auto* kit_clip = static_cast<InstrumentClip*>(clipFor(*loaded.song, OutputType::KIT));
	NoteRow* row = kit_clip->noteRows.getElement(0);
	LONGS_EQUAL(0x20000000, hostedControl(row->paramManager, 3).getCurrentValue());
	CHECK_TRUE(resetParamValues(*loaded.song, *static_cast<SoundDrum*>(row->drum), *kit_clip, row->paramManager));
	LONGS_EQUAL(hosted::Slot::kUnset, hostedControl(row->paramManager, 3).getCurrentValue());
}

// The controls of a sound whose engine this firmware doesn't know are kept as read and saved again, with its record
TEST(SongRoundTripTests, AnUnknownEnginesHostedControlsAreKeptAndSavedAgain) {
	Instruments world;
	makeFm18p(world);
	hostedControl(synthParams(*world.song), 2).setCurrentValueBasicForSetup(0x12345678);
	LoadedSynth loaded = fm18pAfterLoad(world, [&](std::string& text) {
		replaceOnce(text, "hostedEngine=\"fm1-8p\"", "hostedEngine=\"later\"");
	});
	CHECK_FALSE(loaded.synth->hosted_);
	LONGS_EQUAL(0x12345678, hostedControl(synthParams(*loaded.song), 2).getCurrentValue());
	std::string again = save(*loaded.song);
	CHECK_TRUE(again.find("hostedEngine=\"later\"") != std::string::npos);
	CHECK_TRUE(again.find("hostedControl3=\"1:12345678\"") != std::string::npos);
	CHECK_EQUAL(std::string::npos, again.find("hostedControl1"));
}

// A kit's drum has the same eight
TEST(SongRoundTripTests, AKitDrumsHostedControlIsSavedAndLoadsBack) {
	Instruments world;
	world.drum->setSynthMode(SynthMode::FM, world.song);
	world.drum->hosted_.set(hosted::Kind::FM1_8P);
	CHECK_TRUE(world.drum->hosted_);
	hostedControl(world.row->paramManager, 3).setCurrentValueBasicForSetup(0x20000000);
	std::string text = save(*world.song);
	CHECK_TRUE(text.find("hostedControl4") != std::string::npos);
	CHECK_EQUAL(std::string::npos, text.find("hostedControl1"));
	std::string read = text; // the reader works in the text it is given
	Song* loaded = load(read);
	auto* clip = static_cast<InstrumentClip*>(clipFor(*loaded, OutputType::KIT));
	NoteRow* row = clip->noteRows.getElement(0);
	CHECK_TRUE(static_cast<SoundDrum*>(row->drum)->hosted_);
	LONGS_EQUAL(0x20000000, hostedControl(row->paramManager, 3).getCurrentValue());
	LONGS_EQUAL(hosted::Slot::kUnset, hostedControl(row->paramManager, 0).getCurrentValue());
	const std::string again = save(*loaded);
	loaded->~Song();
	delugeDealloc(loaded);
	CHECK_TRUE(again.find("hostedControl4=\"1:20000000\"") != std::string::npos);
	CHECK_EQUAL(std::string::npos, again.find("hostedControl1"));
=======
namespace {
// Each of a song's outputs' Track Link, in the song's order: "1" for on, "0" for off.
std::string trackLinks(Song const& song) {
	std::string links;
	for (Output* output = song.firstOutput; output != nullptr; output = output->next) {
		links += output->isTrackLinked() ? '1' : '0';
	}
	return links;
}
// A song with every kind of track: a synth, a kit, an audio track, and a MIDI and a CV track.
void addMidiAndCv(Instruments& world) {
	world.addMidiClip();
	world.addCvClip();
}
} // namespace

// A new song's tracks are created with Track Link on, whatever their kind
TEST(SongRoundTripTests, ANewSongsTracksAreCreatedWithTrackLinkOn) {
	Instruments world;
	addMidiAndCv(world);
	STRCMP_EQUAL("11111", trackLinks(*world.song).c_str());
}

// A song saved before Track Link, which wrote none, loads with every track's Track Link on
TEST(SongRoundTripTests, ASongFromBeforeTrackLinkLoadsWithItOn) {
	Instruments world;
	addMidiAndCv(world);
	for (Output* output = world.song->firstOutput; output != nullptr; output = output->next) {
		output->setTrackLink(false);
	}
	std::string text = save(*world.song);
	CHECK_EQUAL(5U, occurrences(text, "trackLink=\"0\""));
	Loaded loaded{without(text, "trackLink=\"0\"")};
	STRCMP_EQUAL("11111", trackLinks(*loaded.song).c_str());
}

// A track saved with Track Link off loads with it off, and one saved with it on loads with it on
TEST(SongRoundTripTests, EachTracksTrackLinkLoadsBackAsSaved) {
	Instruments world;
	addMidiAndCv(world);
	bool on = false;
	for (Output* output = world.song->firstOutput; output != nullptr; output = output->next) {
		output->setTrackLink(on);
		on = !on;
	}
	const std::string saved = trackLinks(*world.song);
	Loaded loaded{save(*world.song)};
	STRCMP_EQUAL(saved.c_str(), trackLinks(*loaded.song).c_str());
>>>>>>> upstream 65351ac67461cd24e3d1851d2dde9fa07f88354d
}
