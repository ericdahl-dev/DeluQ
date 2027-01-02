// A voice that a new note takes over while it sounds (a mono or legato synth's) keeps its filter as it was: the note
// sounds as it does on a voice of its own (engine patch 0124). The lowpass gate shares its memory with the other
// filters, and a new note told it that it may ring out whichever filter was running.
#include "CppUTest/TestHarness.h"
#include "preset_from_the_card.h"
#include "spectrum.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

extern uint32_t jcong; // the firmware's random numbers' state (util/waves.cpp)

namespace {
constexpr int kFirst = 45;
constexpr int kNote = 57;

/// A saw through this low-pass filter, resonant and held still, one voice at a time.
std::string monoXml(char const* polyphony, char const* lpfMode) {
	mountTheCard();
	std::string text = presetXml("type=\"saw\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"", "0x00000000");
	for (auto const& [from, to] : {std::pair{std::string("polyphonic=\"poly\""), "polyphonic=\"" + std::string(polyphony) + "\""},
	                               std::pair{std::string("lpfMode=\"24dB\""), "lpfMode=\"" + std::string(lpfMode) + "\""},
	                               std::pair{std::string("lpfFrequency=\"0x7FFFFFFF\""), std::string("lpfFrequency=\"0x10000000\"")},
	                               std::pair{std::string("lpfResonance=\"0x80000000\""), std::string("lpfResonance=\"0x20000000\"")}}) {
		size_t const at = text.find(from);
		CHECK(at != std::string::npos);
		text.replace(at, from.size(), to);
	}
	return text;
}
/// The ladders' cutoff wavers with the firmware's random numbers, which a new song seeds from a running timer. Two notes with
/// other numbers are up to 0.6 dB apart through the drive ladder, on voices of their own too: so each starts from these.
void sameNoise() {
	jcong = 380116160; // the value at start-up
}
/// The note's first 12 harmonics, in dB.
std::vector<double> harmonicsOf(std::vector<double> const& heard) {
	Spectrum const spectrum(heard);
	std::vector<double> levels;
	for (int n = 1; n <= 12; n++) {
		levels.push_back(20 * std::log10(spectrum.at(n * frequencyOf(kNote)) + 1));
	}
	return levels;
}
} // namespace

TEST_GROUP(ReusedVoiceFilter){};

TEST(ReusedVoiceFilter, ANoteOnAVoiceThatSoundsIsFilteredAsOnANewOne) {
	if (noCard()) {
		return;
	}
	for (char const* const polyphony : {"mono", "legato"}) {
		for (char const* const mode : {"12dB", "24dB", "24dBDrive", "SVF_Band", "LPG"}) {
			std::string const xml = monoXml(polyphony, mode);
			PresetFromTheCard alone("REUSEDA", xml);
			sameNoise();
			auto const expected = harmonicsOf(alone.play(kNote));
			PresetFromTheCard taken("REUSEDB", xml);
			sameNoise();
			taken.note(true, kFirst);
			taken.loudestOf(40);
			sameNoise();
			auto const heard = harmonicsOf(taken.play(kNote));
			for (size_t n = 0; n < expected.size(); n++) {
				std::string const which = std::string(polyphony) + " " + mode + ", harmonic " + std::to_string(n + 1)
				                          + ": " + std::to_string(expected[n]) + " alone, " + std::to_string(heard[n]);
				CHECK_TEXT(std::abs(expected[n] - heard[n]) < 0.5, which.c_str());
			}
		}
	}
}
