// A song's WARBLER LFOs are played at the depth the file has, whichever version of the warble it says. Between upstream's #5561
// and #5589 a warble saved warbleVersion="2", and one with less, or none, had its cables' depths turned down as it was loaded. Since
// #5589 nothing is converted: an old song's are as they were, and nothing makes up for a version 2, whose depths were set for a stronger
// warble (docs/manual.md, "Warble LFOs and envelopes 2 to 4").
#include "CppUTest/TestHarness.h"
#include "loaded_song.h"
#include <string>

namespace {
constexpr int32_t kDepth = 1 << 29;
constexpr int32_t kLpf = params::LOCAL_LPF_FREQ;

int32_t depthIn(ParamManager& manager) {
	ParamDescriptor destination{};
	destination.setToHaveParamOnly(kLpf);
	uint8_t const c = manager.getPatchCableSet()->getPatchCableIndex(PatchSource::LFO_GLOBAL_1, destination);
	CHECK(c != 255);
	return manager.getPatchCableSet()->patchCables[c].param.getCurrentValue();
}
} // namespace

TEST_GROUP(WarbleVersionTests){};

TEST(WarbleVersionTests, AWarblesDepthIsTheFilesWhateverItsVersion) {
	Instruments world;
	world.synth->lfoConfig[LFO1_ID].waveType = LFOType::WARBLER;
	ParamManager& manager = world.synth_clip->paramManager;
	turnPreset(*world.synth, manager, params::GLOBAL_LFO_FREQ_1, 30);
	PatchCableSet& set = *manager.getPatchCableSet();
	ParamDescriptor destination{};
	destination.setToHaveParamOnly(kLpf);
	set.patchCables[set.numPatchCables++].setup(PatchSource::LFO_GLOBAL_1, kLpf, kDepth);
	*world.synth->getPresetValueStorage(params::Kind::PATCH_CABLE,
	                                    PatchCableSet::getParamId(destination, PatchSource::LFO_GLOBAL_1)) = kDepth;
	parameterBaselinesChanged();
	CHECK(world.synth->bindPresetValues(&manager));

	std::string const saved = save(*world.song);
	std::string const now = R"(warbleVersion="0")";
	CHECK_EQUAL(1, occurrences(saved, now));
	std::string savedAgain;
	for (std::string const version : {R"(warbleVersion="0")", R"(warbleVersion="2")", R"(warbleVersion="1")", ""}) {
		std::string text = saved;
		text.replace(text.find(now), now.size(), version);
		Loaded const loaded(text);
		CHECK(loaded.synth()->lfoConfig[LFO1_ID].waveType == LFOType::WARBLER);
		LONGS_EQUAL(0, loaded.synth()->legacyConversions);
		LONGS_EQUAL(kDepth, depthIn(loaded.synthParams()));
		std::string const again = loaded.saveAgain(); // as version 0, and the same file whichever it was
		CHECK_EQUAL(1, occurrences(again, now));
		CHECK(savedAgain.empty() || savedAgain == again);
		savedAgain = again;
	}
}
