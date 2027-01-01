// The complex synth mode's modulators, as a player gets them: a preset with a phase distortion modulator is loaded from
// the card, played and written back, and the sound's menu, which the Push shows as the Deluge draws it, offers the type
// and the detune. Upstream's own specs (deluge/tests/spec) test the warpers alone.
#include "CppUTest/TestHarness.h"
#include "preset_from_the_card.h"
#include "spectrum.h"
#include <cmath>
#include <cstdio> // before the firmware's printf.h, which the menus bring and which renames its functions
#include <string>
#include <utility>
#include <vector>

#include "gui/menu_item/modulator/detune.h"
#include "gui/menu_item/modulator/warp_type.h"
#include "gui/ui/sound_editor.h"

// menus.cpp's, which menus.h doesn't declare.
namespace deluge::gui {
extern menu_item::modulator::WarpType modulator0WarpTypeMenu;
extern menu_item::modulator::Detune modulator0DetuneMenu;
} // namespace deluge::gui

namespace {
constexpr int kNote = 57;

/// A complex synth: one sine, whose modulator is this one at full level.
std::string complexXml(std::string const& modulator) {
	mountTheCard();
	std::string text = presetXml("type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"", "0x80000000");
	for (auto const& [from, to] :
	     {std::pair{std::string("mode=\"subtractive\""), std::string("mode=\"va\"")},
	      std::pair{std::string("<unison "),
	                "<modulator1 retrigPhase=\"0\" " + modulator + " />\n<modulator2 warp=\"off\" />\n<unison "},
	      std::pair{std::string("oscBVolume="),
	                std::string("modulator1Amount=\"0x7FFFFFFF\" modulator1Feedback=\"0x80000000\" oscBVolume=")}}) {
		size_t const at = text.find(from);
		CHECK(at != std::string::npos);
		text.replace(at, from.size(), to);
	}
	return text;
}
/// How loud the note's harmonics 2 to 9 are against its first, in dB.
double harmonics(std::vector<double> const& heard) {
	Spectrum const spectrum(heard);
	double above = 0;
	for (int n = 2; n <= 9; n++) {
		above += std::pow(spectrum.at(n * frequencyOf(kNote)), 2);
	}
	return 10 * std::log10(above / std::pow(spectrum.at(frequencyOf(kNote)), 2) + 1e-12);
}
} // namespace

TEST_GROUP(ComplexWarpers){};

// Phase distortion bends the sine, and it stays at the note's pitch: with the modulator off there are no harmonics.
TEST(ComplexWarpers, PhaseDistortionBendsTheWave) {
	if (noCard()) {
		return;
	}
	PresetFromTheCard plain("WARPOFF", complexXml("warp=\"off\" ratio=\"200\""));
	CHECK(plain.synth->synthMode == SynthMode::VIRTUAL_ANALOG);
	double const without = harmonics(plain.play(kNote));
	CHECK(without < -40);
	PresetFromTheCard bent("WARPPD", complexXml("warp=\"phaseDistortion\" ratio=\"200\""));
	CHECK(bent.synth->analogWarpTypes[0] == AnalogWarpType::PHASE_DISTORTION);
	double const with = harmonics(bent.play(kNote));
	printf("\nharmonics: %.1f dB, with the modulator off %.1f\n", with, without);
	CHECK(with > -25);
}

// The modulator's TYPE goes on to PHASE DIST after RINGMOD, and its DETUNE turns, for the sound whose menu is open.
TEST(ComplexWarpers, TheSoundsMenuSetsTheTypeAndTheDetune) {
	if (noCard()) {
		return;
	}
	PresetFromTheCard preset("WARPMENU", complexXml("warp=\"ring\" ratio=\"200\""));
	auto open = [&](MenuItem& item) {
		currentSong->setCurrentClip(preset.synth->getActiveClip());
		soundEditor.currentSound = preset.synth;
		CHECK(item.isRelevant(preset.synth, 0));
		item.beginSession();
	};
	auto& type = deluge::gui::modulator0WarpTypeMenu;
	open(type);
	type.selectEncoderAction(1);
	CHECK(preset.synth->analogWarpTypes[0] == AnalogWarpType::PHASE_DISTORTION);
	STRCMP_EQUAL("Phase dist", std::string(type.getOptions(deluge::gui::menu_item::Selection::OptType::FULL).back()).c_str());
	auto& detune = deluge::gui::modulator0DetuneMenu;
	open(detune);
	detune.selectEncoderAction(7);
	CHECK_EQUAL(7, preset.synth->analogWarpDetunes[0]);
	soundEditor.currentSound = nullptr;
}
