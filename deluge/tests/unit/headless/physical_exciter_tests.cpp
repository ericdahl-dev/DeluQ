// The physical synth mode's sustained exciters, as a player hears them with no resonator: noise, whose timbre thins it
// or holds it, and the two that repeat at the note's pitch. Each is loaded from the card as a preset and played, and
// what the song renders is checked for its spectrum. Upstream's own specs (deluge/tests/spec) test the exciters alone.
#include "CppUTest/TestHarness.h"
#include "preset_from_the_card.h"
#include "spectrum.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr char const* kBottom = "0x80000000"; // timbre -25
constexpr char const* kZero = "0x00000000";
constexpr char const* kTop = "0x7FFFFFFF"; // +25

/// A physical synth: this osc type's exciter at this timbre, with its resonators off, so it is heard as it is.
std::string exciterXml(char const* oscType, char const* timbre) {
	mountTheCard();
	std::string text =
	    presetXml(std::string("type=\"") + oscType + "\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"", kZero);
	for (auto const& [from, to] :
	     {std::pair{std::string("mode=\"subtractive\""), std::string("mode=\"physical\"")},
	      std::pair{std::string("<unison "),
	                std::string("<modulator1 warp=\"off\" />\n<modulator2 warp=\"off\" />\n<unison ")},
	      std::pair{std::string("oscAPulseWidth=\"0x00000000\""), std::string("oscAPulseWidth=\"") + timbre + "\""}}) {
		size_t const at = text.find(from);
		CHECK(at != std::string::npos);
		text.replace(at, from.size(), to);
	}
	return text;
}
std::vector<double> playExciter(char const* oscType, char const* timbre, int note) {
	PresetFromTheCard preset("EXCITER", exciterXml(oscType, timbre));
	CHECK(preset.synth->synthMode == SynthMode::PHYSICAL);
	return preset.play(note, 32768);
}

double rms(std::vector<double> const& heard) {
	double sum = 0;
	for (double const sample : heard) {
		sum += sample * sample;
	}
	return std::sqrt(sum / heard.size());
}
/// How much of the sound changes from a sample to the next, against its level: about 1.4 for white noise, less the
/// lower it is.
double roughness(std::vector<double> const& heard) {
	std::vector<double> steps;
	for (size_t i = 1; i < heard.size(); i++) {
		steps.push_back(heard[i] - heard[i - 1]);
	}
	return rms(steps) / rms(heard);
}
/// How many dB louder the first 8 harmonics of this pitch are than what lies halfway between them: about 0 for noise.
double pitchedAt(std::vector<double> const& heard, double hz) {
	Spectrum const spectrum(heard);
	double on = 0;
	double between = 0;
	for (int n = 1; n <= 8; n++) {
		on += std::pow(spectrum.at(n * hz), 2);
		between += std::pow(spectrum.at((n + 0.5) * hz), 2);
	}
	return 10 * std::log10(on / std::max(between, 1e-9));
}
/// How much of the sound's power is in the first 16 harmonics of this pitch, up to 1.
double shareAt(std::vector<double> const& heard, double hz) {
	Spectrum const spectrum(heard);
	double on = 0;
	for (int n = 1; n <= 16; n++) {
		on += std::pow(spectrum.at(n * hz), 2) / 2;
	}
	return on / std::pow(rms(heard), 2);
}
} // namespace

TEST_GROUP(PhysicalExciters){};

// Below 0 the noise thins out to single ticks and bursts, so its peaks stand far over its level; above 0 each value is
// held for longer, up to about a cycle of the note, so it turns darker. It stays about as loud either way.
TEST(PhysicalExciters, TheNoisesTimbreThinsItOrDarkensIt) {
	if (noCard()) {
		return;
	}
	auto const sparse = playExciter("square", kBottom, 69);
	auto const smooth = playExciter("square", kZero, 69);
	auto const held = playExciter("square", kTop, 69);
	auto const crest = [](std::vector<double> const& heard) { return Spectrum(heard).peak() / rms(heard); };
	CHECK(rms(smooth) > 1 << 14);
	CHECK(crest(sparse) > 1.5 * crest(smooth));
	CHECK(roughness(held) < 0.7 * roughness(smooth));
	DOUBLES_EQUAL(0, 20 * std::log10(rms(sparse) / rms(smooth)), 6);
	DOUBLES_EQUAL(0, 20 * std::log10(rms(held) / rms(smooth)), 6);
}

// Pitched (triangle in the file) repeats at the note's pitch, whichever note it is and however rich its timbre.
TEST(PhysicalExciters, PitchedFollowsTheNote) {
	if (noCard()) {
		return;
	}
	for (char const* const timbre : {kBottom, kTop}) {
		for (int const note : {45, 57, 64}) {
			auto const heard = playExciter("triangle", timbre, note);
			CHECK(rms(heard) > 1 << 14);
			CHECK(pitchedAt(heard, frequencyOf(note)) > 40);
		}
	}
}

// Pulsed (analogSaw in the file) is a buzz at the note's pitch, which its timbre breaks up into a crackle with none.
TEST(PhysicalExciters, PulsedFollowsTheNoteUntilItsTimbreBreaksItUp) {
	if (noCard()) {
		return;
	}
	for (int const note : {45, 57, 64}) {
		auto const buzz = playExciter("analogSaw", kBottom, note);
		auto const crackle = playExciter("analogSaw", kTop, note);
		CHECK(rms(buzz) > 1 << 14);
		CHECK(rms(crackle) > 1 << 14);
		CHECK(pitchedAt(buzz, frequencyOf(note)) > 40);
		CHECK(shareAt(buzz, frequencyOf(note)) > 0.5);
		CHECK(shareAt(crackle, frequencyOf(note)) < 0.3);
	}
}
