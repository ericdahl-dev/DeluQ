// The master bus's glue compressor and limiter (community features) and the stereo width of a sound and of the song, as
// a player hears them: a sine synth loaded from the card is played, and the levels of what the master renders are
// checked against what each setting says it does. Upstream's own specs (deluge/tests/spec) test the stages alone.
#include "CppUTest/TestHarness.h"
#include "model/settings/runtime_feature_settings.h"
#include "preset_from_the_card.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace {
/// 0 dBFS where the master renders: the output clips just above it.
constexpr double kFullScale = 1 << 24;

double dB(double ratio) {
	return 20 * std::log10(std::max(ratio, 1e-9));
}
double peak(std::vector<StereoSample> const& heard) {
	double most = 0;
	for (auto const& frame : heard) {
		most = std::max({most, std::abs(static_cast<double>(frame.l)), std::abs(static_cast<double>(frame.r))});
	}
	return most;
}
/// The RMS of l * left + r * right.
double rms(std::vector<StereoSample> const& heard, double left, double right) {
	double sum = 0;
	for (auto const& frame : heard) {
		double const value = left * frame.l + right * frame.r;
		sum += value * value;
	}
	return std::sqrt(sum / heard.size());
}
double mid(std::vector<StereoSample> const& heard) {
	return rms(heard, 0.5, 0.5);
}
double side(std::vector<StereoSample> const& heard) {
	return rms(heard, 0.5, -0.5);
}

/// A sine synth at this volume and pan, played through the master, with the song's volume all the way up if it is to be
/// loud.
struct Sine : PresetFromTheCard {
	Sine(char const* volume, char const* pan, bool loud = false) : PresetFromTheCard("MASTER", xml(volume, pan)) {
		throughTheMaster();
		if (loud) {
			currentSong->paramManager.getUnpatchedParamSet()
			    ->params[deluge::modulation::params::UNPATCHED_VOLUME]
			    .setCurrentValueBasicForSetup(INT32_MAX);
		}
	}
	static std::string xml(char const* volume, char const* pan) {
		mountTheCard();
		std::string text = presetXml("type=\"sine\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"", "0x00000000");
		for (auto const& [from, to] : {std::pair{"\" volume=\"0x4CCCCCA8\"", std::string("\" volume=\"") + volume + "\""},
		                               std::pair{"\" pan=\"0x00000000\"", std::string("\" pan=\"") + pan + "\""}}) {
			size_t const at = text.find(from);
			CHECK(at != std::string::npos);
			text.replace(at, std::string(from).size(), to);
		}
		return text;
	}
};
constexpr char const* kMiddle = "0x00000000";
constexpr char const* kLeft = "0x80000000";

/// A second and a half into a held A2 (the glue settled), a quarter of a second of it.
std::vector<StereoSample> settled(PresetFromTheCard& synth, std::vector<int> const& notes = {45}) {
	return synth.playStereo(notes, 11025, 66150);
}

/// What the test switches on is off again after it, as it is on a new card.
void masterOff() {
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::MasterGlue, RuntimeFeatureStateToggle::Off);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::MasterLimiter, RuntimeFeatureStateToggle::Off);
}
void turnOn(RuntimeFeatureSettingType setting) {
	runtimeFeatureSettings.set(setting, RuntimeFeatureStateToggle::On);
}
} // namespace

TEST_GROUP(MasterBus) {
	void teardown() override { masterOff(); }
};

// The glue: 2 dB of make-up, and above -10 dBFS (a 6 dB knee round it) 1 dB out for 2 dB in.
TEST(MasterBus, TheGlueTurnsLoudMusicDownAndQuietMusicUp) {
	if (noCard()) {
		return;
	}
	for (auto const& [volume, loud] : {std::pair{"0x7FFFFFFF", true}, std::pair{"0xD0000000", false}}) {
		std::vector<int> const notes = loud ? std::vector{45, 52, 57, 61, 64, 69, 73, 76} : std::vector{45};
		double before = 0;
		double after = 0;
		{
			Sine synth(volume, kMiddle, loud);
			before = dB(rms(settled(synth, notes), 1, 0) / kFullScale);
		}
		turnOn(RuntimeFeatureSettingType::MasterGlue);
		{
			Sine synth(volume, kMiddle, loud);
			after = dB(rms(settled(synth, notes), 1, 0) / kFullScale);
		}
		masterOff();
		if (loud) {
			CHECK_TEXT(before > -7, "not above the knee");
			DOUBLES_EQUAL(2 - (before + 10) / 2, after - before, 0.3);
		}
		else {
			CHECK_TEXT(before < -13, "not below the knee");
			DOUBLES_EQUAL(2, after - before, 0.05);
		}
	}
}

// The limiter: nothing past -0.5 dBFS, however far over the mix is, and what is under it is left alone to the bit.
TEST(MasterBus, TheLimiterHoldsTheMixUnderItsCeiling) {
	if (noCard()) {
		return;
	}
	double const ceiling = kFullScale * std::pow(10, -0.5 / 20);
	std::vector<int> const chord{45, 52, 57, 61, 64, 69, 73, 76};
	auto const chordPeak = [&chord] {
		Sine synth("0x7FFFFFFF", kMiddle, true);
		return peak(settled(synth, chord)) / kFullScale;
	};
	auto const quiet = [] {
		Sine synth("0xD0000000", kMiddle);
		return settled(synth);
	};
	double const unlimited = chordPeak();
	auto const quietBefore = quiet();
	turnOn(RuntimeFeatureSettingType::MasterLimiter);
	double const limited = chordPeak();
	auto const quietAfter = quiet();
	CHECK_TEXT(unlimited > 1.1, "the chord doesn't clip without the limiter");
	CHECK(limited * kFullScale <= ceiling + 1);
	CHECK(limited * kFullScale > 0.9 * ceiling);
	CHECK(peak(quietBefore) > 0);
	for (size_t i = 0; i < quietBefore.size(); i++) {
		CHECK_EQUAL(quietBefore[i].l, quietAfter[i].l);
		CHECK_EQUAL(quietBefore[i].r, quietAfter[i].r);
	}
}

// The width of a sound panned to the left, and of the song: at the bottom the sides are gone (both channels alike), at
// the top they are twice as loud, and what they add up to in mono stays the same.
TEST(MasterBus, TheWidthTakesTheSidesAwayOrDoublesThem) {
	if (noCard()) {
		return;
	}
	for (bool const ofTheSong : {false, true}) {
		std::array<std::vector<StereoSample>, 3> heard;
		for (int const step : {0, 1, 2}) {
			Sine synth("0x20000000", kLeft);
			(ofTheSong ? currentSong->globalEffectable.stereoWidth : synth.synth->stereoWidth) = (step - 1) * 25;
			heard[step] = settled(synth);
		}
		CHECK(side(heard[1]) > 100000);
		CHECK(side(heard[0]) < side(heard[1]) / 10000);
		DOUBLES_EQUAL(2, side(heard[2]) / side(heard[1]), 0.02);
		DOUBLES_EQUAL(1, mid(heard[0]) / mid(heard[1]), 0.001);
		DOUBLES_EQUAL(1, mid(heard[2]) / mid(heard[1]), 0.001);
	}
}
