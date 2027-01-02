// A cable to a parameter of the whole track (delay rate, say), whose depth another cable controls. The track has only
// the three global sources (Sound::globalSourceValues); a note's own (velocity, an envelope) belong to its voices.
//
// Proof of a fault, not yet cured (Dex 702eqr0e): the ADepthFromANote... tests are red. A note's source that controls such
// a depth isn't refused when the patching is set up (PatchCableSet::patchCableIsUsable() asks only about the cable it
// controls), and the patcher then reads the track's table of three at index 3 to 14: what Sound keeps after it.
#include "CppUTest/TestHarness.h"
#include "firmware_host.h"
#include "gui/menu_item/patch_cable_strength/range.h"
#include "gui/menu_item/source_selection/range.h"
#include "gui/menu_item/source_selection/regular.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/view.h"
#include "instruments.h"
#include "song_files.h"
#include "processing/engines/audio_engine.h"
#include "util/functions.h"
#include <array>
#include <string>

namespace {
constexpr int32_t kQuarter = 0x20000000;

// A cable from LFO 1 to a parameter, as a song or preset saves it, with what is inside it.
std::string fromLfo1(int32_t param, std::string const& more = "", std::string const& inside = "") {
	return std::string("<patchCable source=\"lfo1\" destination=\"")
	       + params::paramNameForFile(params::Kind::UNPATCHED_SOUND, param) + "\" amount=\"0x20000000\"" + more
	       + (inside.empty() ? " />" : ">" + inside + "</patchCable>");
}
// Its depth controlled by another source.
std::string ranged(int32_t param, PatchSource depth) {
	return fromLfo1(param, "", std::string("<depthControlledBy><patchCable source=\"") + std::string(sourceToString(depth))
	                               + "\" polarity=\"bipolar\" amount=\"0x20000000\" /></depthControlledBy>");
}
// As firmware before V3.2 saved it: a cable to "range", and the one cable it is the range of marked.
std::string oldRanged(int32_t param, PatchSource depth) {
	return fromLfo1(param, " rangeAdjustable=\"1\"") + "<patchCable source=\"" + std::string(sourceToString(depth))
	       + "\" destination=\"range\" amount=\"0x20000000\" />";
}

// The song's synth, its cables read from a file and its patching set up, as loading it does.
class Track {
public:
	Instruments world;
	Sound& sound = *world.synth;
	ParamManagerForTimeline& manager = world.synth_clip->paramManager;
	PatchCableSet& cables = *manager.getPatchCableSet();

	void load(std::string const& saved) {
		std::string file = "<patchCables>" + saved + "</patchCables>";
		XmlInMemory reader(file);
		STRCMP_EQUAL("patchCables", reader.readNextTagOrAttributeName());
		cables.readPatchCablesFromFile(reader, 0);
		std::array<char, MODEL_STACK_MAX_SIZE> memory{};
		auto* stack = world.stack(memory)
		                  ->addTimelineCounter(world.synth_clip)
		                  ->addOtherTwoThingsButNoNoteRow(world.synth, &manager);
		CHECK(cables.setupPatching(stack->addParamCollection(&cables, manager.getPatchCableSetSummary())));
	}
	// The parameter's value with the three sources as given.
	int32_t value(int32_t param, std::array<int32_t, 3> sources) {
		sound.globalSourceValues = sources;
		sound.patcher.performInitialPatching(sound, manager);
		return sound.paramFinalValues[param - params::FIRST_GLOBAL];
	}
	// What Sound keeps after the table: where its LFOs are, and their and its envelopes' settings. None is a source's
	// value. LFO 1's place becomes its value only when it is rendered, which value() doesn't.
	void otherwiseKept(bool other) {
		for (LFO* lfo : {&sound.globalLFO1, &sound.globalLFO3}) {
			lfo->phase = other ? 0x60000000 : 0;
			lfo->holdValue = lfo->target = lfo->speed = other ? 0x60000000 : 0;
		}
		for (LFOConfig& lfo : sound.lfoConfig) {
			lfo.syncType = other ? SYNC_TYPE_DOTTED : SYNC_TYPE_EVEN;
			lfo.syncLevel = other ? SYNC_LEVEL_256TH : SYNC_LEVEL_WHOLE;
		}
		sound.lfoConfig[LFO1_ID].syncLevel = SYNC_LEVEL_NONE;
		sound.lfoConfig[LFO3_ID].syncLevel = SYNC_LEVEL_NONE;
		for (auto& envelope : sound.envelopeConfig) {
			envelope.setCurve(other ? 40 : 0);
		}
	}
};

// How many of the track's cables are used and control the depth of another.
int32_t usedDepthCables(PatchCableSet& cables) {
	int32_t used = 0;
	for (int32_t c = 0; c < cables.numUsablePatchCables; c++) {
		used += !cables.patchCables[c].destinationParamDescriptor.isJustAParam();
	}
	return used;
}
// Whether the parameter's value is the same whatever Sound keeps after its table of sources.
void checkReadsOnlySources(PatchSource depth) {
	for (int32_t param : {static_cast<int32_t>(params::GLOBAL_DELAY_RATE), static_cast<int32_t>(params::GLOBAL_DELAY_FEEDBACK),
	                      static_cast<int32_t>(params::GLOBAL_REVERB_AMOUNT), static_cast<int32_t>(params::GLOBAL_MOD_FX_RATE),
	                      static_cast<int32_t>(params::GLOBAL_LFO_FREQ_2), static_cast<int32_t>(params::GLOBAL_ARP_RATE)}) {
		Track track;
		track.manager.getPatchedParamSet()->params[param].setCurrentValueBasicForSetup(0);
		track.load(ranged(param, depth));
		LONGS_EQUAL(1, usedDepthCables(track.cables)); // Else there is nothing to see
		track.otherwiseKept(false);
		const int32_t one = track.value(param, {kQuarter, 0, 0});
		track.otherwiseKept(true);
		const int32_t two = track.value(param, {kQuarter, 0, 0});
		track.otherwiseKept(false);
		LONGS_EQUAL_TEXT(one, two, params::paramNameForFile(params::Kind::UNPATCHED_SOUND, param));
	}
}
} // namespace

TEST_GROUP(DepthCables){};

// The controls: the track's own sources, which the table has.
TEST(DepthCables, ADepthFromLfo3OnAWholeTrackCableFollowsItAndNothingElse) {
	checkReadsOnlySources(PatchSource::LFO_GLOBAL_2);
	Track track;
	track.load(ranged(params::GLOBAL_DELAY_RATE, PatchSource::LFO_GLOBAL_2));
	LONGS_EQUAL(1, usedDepthCables(track.cables));
	CHECK(track.value(params::GLOBAL_DELAY_RATE, {kQuarter, 0, 0})
	      != track.value(params::GLOBAL_DELAY_RATE, {kQuarter, 0x60000000, 0}));
}
TEST(DepthCables, ADepthFromTheSidechainOnAWholeTrackCableReadsOnlySources) {
	checkReadsOnlySources(PatchSource::SIDECHAIN);
}

// A note's sources, one test each, as the first failure ends a test. Red: each reads something else of Sound's.
TEST(DepthCables, ADepthFromANotesVelocityReadsOnlySources) { checkReadsOnlySources(PatchSource::VELOCITY); }
TEST(DepthCables, ADepthFromANotesPitchReadsOnlySources) { checkReadsOnlySources(PatchSource::NOTE); }
TEST(DepthCables, ADepthFromANotesRandomReadsOnlySources) { checkReadsOnlySources(PatchSource::RANDOM); }
TEST(DepthCables, ADepthFromANotesAftertouchReadsOnlySources) { checkReadsOnlySources(PatchSource::AFTERTOUCH); }
TEST(DepthCables, ADepthFromANotesXReadsOnlySources) { checkReadsOnlySources(PatchSource::X); }
TEST(DepthCables, ADepthFromANotesYReadsOnlySources) { checkReadsOnlySources(PatchSource::Y); }
TEST(DepthCables, ADepthFromANotesEnvelope1ReadsOnlySources) { checkReadsOnlySources(PatchSource::ENVELOPE_0); }
TEST(DepthCables, ADepthFromANotesEnvelope2ReadsOnlySources) { checkReadsOnlySources(PatchSource::ENVELOPE_1); }
TEST(DepthCables, ADepthFromANotesEnvelope3ReadsOnlySources) { checkReadsOnlySources(PatchSource::ENVELOPE_2); }
TEST(DepthCables, ADepthFromANotesEnvelope4ReadsOnlySources) { checkReadsOnlySources(PatchSource::ENVELOPE_3); }
TEST(DepthCables, ADepthFromANotesLfo2ReadsOnlySources) { checkReadsOnlySources(PatchSource::LFO_LOCAL_1); }
TEST(DepthCables, ADepthFromANotesLfo4ReadsOnlySources) { checkReadsOnlySources(PatchSource::LFO_LOCAL_2); }

// Who can make one. These say what is so today: a cure may change the files' and the knob's.

// A plain cable from a note's source to the whole track is refused when the patching is set up; one that controls a depth
// there isn't, from a file of today's or of the firmware before V3.2.
TEST(DepthCables, AFileBringsADepthCableFromANoteOnAWholeTrackCable) {
	for (bool old : {false, true}) {
		Track track;
		track.load(old ? oldRanged(params::GLOBAL_DELAY_RATE, PatchSource::VELOCITY)
		               : ranged(params::GLOBAL_DELAY_RATE, PatchSource::VELOCITY));
		LONGS_EQUAL(2, track.cables.numUsablePatchCables);
		LONGS_EQUAL(1, usedDepthCables(track.cables));
	}
	Track track;
	track.load(R"(<patchCable source="velocity" destination="delayRate" amount="0x20000000" />)");
	LONGS_EQUAL(1, track.cables.numPatchCables);
	LONGS_EQUAL(0, track.cables.numUsablePatchCables);
}

// The menu of a depth's strength opens for the track's sources only, and the list of sources offers no other.
TEST(DepthCables, TheMenusRefuseADepthFromANoteOnAWholeTrackCable) {
	namespace menu = deluge::gui::menu_item;
	Track track;
	track.load(ranged(params::GLOBAL_DELAY_RATE, PatchSource::LFO_GLOBAL_2));
	firmware_host::showNoUI();
	deluge::gui::setRootUILowLevel(&instrumentClipView);
	track.world.song->setCurrentClip(track.world.synth_clip);
	CHECK(soundEditor.setup(track.world.synth_clip, nullptr, 0));
	auto opens = [&](int32_t param, PatchSource depth) {
		soundEditor.patchingParamSelected = param;
		menu::source_selection::regularMenu.s = PatchSource::LFO_GLOBAL_1;
		menu::source_selection::rangeMenu.s = depth;
		MultiRange* range = nullptr;
		return menu::patch_cable_strength::rangeMenu.checkPermissionToBeginSession(&track.sound, 0, &range)
		       != MenuPermission::NO;
	};
	for (int32_t s = 0; s < kNumPatchSources; s++) {
		const auto source = static_cast<PatchSource>(s);
		CHECK_EQUAL(source < kFirstLocalSource, opens(params::GLOBAL_DELAY_RATE, source));
		CHECK(opens(params::LOCAL_PAN, source));
	}
	// Turned through its whole list, the source stays one of the track's
	soundEditor.patchingParamSelected = params::GLOBAL_DELAY_RATE;
	menu::source_selection::rangeMenu.beginSession(nullptr);
	for (int32_t turn = 0; turn < 2 * kNumPatchSources; turn++) {
		menu::source_selection::rangeMenu.selectEncoderAction(turn < kNumPatchSources ? 1 : -1);
		CHECK(menu::source_selection::rangeMenu.s < kFirstLocalSource);
	}
	soundEditor.currentSound = nullptr;
	soundEditor.currentModControllable = nullptr;
	soundEditor.currentParamManager = nullptr;
	track.world.song->setCurrentClip(nullptr);
	firmware_host::showNoUI();
}

// A gold knob that a file assigned to such a depth makes the cable when it is turned, where the sound lacks it.
TEST(DepthCables, AKnobAssignedToOneMakesItWhenTurned) {
	Track track;
	track.load(fromLfo1(params::GLOBAL_DELAY_RATE));
	LONGS_EQUAL(0, usedDepthCables(track.cables));
	track.sound.modKnobs[*track.world.synth->getModKnobMode()][0].paramDescriptor.setToHaveParamAndTwoSources(
	    params::GLOBAL_DELAY_RATE, PatchSource::LFO_GLOBAL_1, PatchSource::VELOCITY);
	view.setActiveModControllableTimelineCounter(track.world.synth_clip);
	view.modEncoderAction(0, 1);
	LONGS_EQUAL(1, usedDepthCables(track.cables));
}
