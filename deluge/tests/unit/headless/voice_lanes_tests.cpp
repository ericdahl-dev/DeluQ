// The voices' lanes in the firmware (../firmware/voice_lanes.h, docs/studies/multicore.md): for each kind of voice they
// share out, chords rendered with 2 and 3 lanes are the same to the bit as with one thread doing the lanes' work
// ("solo"), and with the lanes off the engine is upstream's. In a DELUQ_LANES_CHECK build the overlap check
// (../firmware/voice_lanes_check.h) looks at every load and store of the solo renders instead: what fails an upstream
// sync that adds something the voices share. A new kind of voice is a line in patches().
#ifdef DELUQ_LANES
#include "CppUTest/TestHarness.h"
#include "preset_from_the_card.h"
#include "util/waves.h"
#include "voice_lanes.h"
#include "voice_lanes_check.h"
#include <functional>
#include <string>
#include <vector>

namespace {
struct Patch {
	char const* name;
	std::string xml;
	std::function<void(Sound&)> adjust = [](Sound&) {};
	bool shared = true; ///< The lanes share its voices out
};
std::string with(std::string text, std::string const& from, std::string const& to) {
	size_t const at = text.find(from);
	CHECK_TEXT(at != std::string::npos, from.c_str());
	return text.replace(at, from.size(), to);
}
std::string osc(std::string const& type, std::string const& more = "") {
	return presetXml("type=\"" + type + "\" transpose=\"0\" cents=\"0\" retrigPhase=\"-1\" " + more, "0x00000000");
}
/// Osc 2 up, the filters' frequencies inside their ranges, noise, and what each voice modulates by itself.
std::string busy(std::string xml) {
	xml = with(xml, "oscBVolume=\"0x80000000\"", "oscBVolume=\"0x40000000\"");
	xml = with(xml, "noiseVolume=\"0x80000000\"", "noiseVolume=\"0x00000000\"");
	xml = with(xml, "lpfFrequency=\"0x7FFFFFFF\"", "lpfFrequency=\"0x10000000\"");
	xml = with(xml, "lpfResonance=\"0x80000000\"", "lpfResonance=\"0x20000000\"");
	xml = with(xml, "hpfFrequency=\"0x80000000\"", "hpfFrequency=\"0xC0000000\"");
	xml = with(xml, "waveFold=\"0x80000000\"", "waveFold=\"0x00000000\" lfo2Rate=\"0x20000000\"");
	return with(xml, "</defaultParams>",
	            "<envelope2 attack=\"0xA0000000\" decay=\"0x10000000\" sustain=\"0x00000000\" release=\"0x10000000\" />\n"
	            "<patchCables>\n"
	            "<patchCable source=\"velocity\" destination=\"volume\" amount=\"0x3FFFFFE8\" />\n"
	            "<patchCable source=\"envelope2\" destination=\"lpfFrequency\" amount=\"0x20000000\" />\n"
	            "<patchCable source=\"lfo2\" destination=\"pitch\" amount=\"0x04000000\" />\n"
	            "<patchCable source=\"lfo2\" destination=\"pan\" amount=\"0x20000000\" />\n"
	            "<patchCable source=\"random\" destination=\"lpfFrequency\" amount=\"0x10000000\" />\n"
	            "</patchCables>\n</defaultParams>");
}
std::string unison(std::string const& xml) {
	return with(xml, "<unison num=\"1\" detune=\"8\" />", "<unison num=\"4\" detune=\"8\" spread=\"20\" />");
}
std::string mode(std::string const& xml, char const* name) {
	return with(xml, "mode=\"subtractive\"", std::string("mode=\"") + name + "\"");
}
/// Three pairs of a modulator on a carrier with feedback (algorithm 5), every operator held.
std::string dx7(int engine) {
	std::array<uint8_t, 156> b{};
	for (int op = 0; op < 6; op++) {
		std::fill_n(&b[op * 21], 7, 99);
		b[op * 21 + 16] = op % 2 == 0 ? 78 : 90;
		b[op * 21 + 18] = 1 + op / 2;
		b[op * 21 + 20] = 7;
	}
	std::fill_n(&b[126], 8, 99);
	std::fill_n(&b[130], 4, 50);
	b[134] = 4;
	b[135] = 6;
	b[144] = 24;
	b[155] = 0x3F;
	std::string hex;
	for (uint8_t const byte : b) {
		hex += "0123456789ABCDEF"[byte >> 4];
		hex += "0123456789ABCDEF"[byte & 15];
	}
	return osc("dx7", "dx7patch=\"" + hex + "\" dx7enginemode=\"" + std::to_string(engine) + "\"");
}
std::string wavetable() {
	std::vector<uint8_t> wav;
	auto const put = [&wav](uint32_t value, int bytes) {
		for (int i = 0; i < bytes; i++) {
			wav.push_back((value >> (8 * i)) & 0xFF);
		}
	};
	auto const tag = [&wav](char const* four) { wav.insert(wav.end(), four, four + 4); };
	constexpr uint32_t frames = 2 * 2048;
	tag("RIFF"), put(36 + frames * 2, 4), tag("WAVE"), tag("fmt "), put(16, 4), put(1, 2), put(1, 2), put(44100, 4);
	put(88200, 4), put(2, 2), put(16, 2), tag("data"), put(frames * 2, 4);
	for (uint32_t i = 0; i < frames; i++) {
		double const phase = 2 * M_PI * (i % 2048) / 2048;
		put(static_cast<uint16_t>(static_cast<int16_t>(16000 * std::sin(i < 2048 ? phase : phase + 2 * std::sin(phase)))), 2);
	}
	std::string const path = std::string(kFolder) + "/LANES.WAV";
	writeToCard(path, wav.data(), wav.size());
	return osc("wavetable", "fileName=\"" + path + "\"");
}
Patch filtered(char const* name, FilterMode lpf, FilterMode hpf) {
	return {name, busy(osc("saw")), [lpf, hpf](Sound& s) {
		        s.lpfMode = lpf;
		        s.hpfMode = hpf;
	        }};
}

std::vector<Patch> patches() {
	mountTheCard();
	auto const type = [](OscType t) { return [t](Sound& s) { s.sources[1].oscType = t; }; };
	std::vector<Patch> all{
	    {"SAW", osc("saw")},
	    {"SINE", busy(osc("sine")), type(OscType::TRIANGLE)},
	    {"SQUARE", busy(osc("square")), type(OscType::SAW)},
	    {"ANALOG", busy(osc("analogSaw")), type(OscType::ANALOG_SQUARE)},
	    {"SPREAD", unison(busy(osc("saw")))},
	    {"SYNC", busy(osc("saw")), [](Sound& s) { s.oscillatorSync = true; s.sources[1].oscType = OscType::SQUARE; }},
	    {"CLIP", busy(osc("saw")), [](Sound& s) { s.clippingAmount = 4; }},
	    filtered("LADDER12", FilterMode::TRANSISTOR_12DB, FilterMode::HPLADDER),
	    filtered("LADDER24", FilterMode::TRANSISTOR_24DB, FilterMode::OFF),
	    filtered("DRIVE", FilterMode::TRANSISTOR_24DB_DRIVE, FilterMode::SVF_BAND),
	    filtered("SVF", FilterMode::SVF_BAND, FilterMode::SVF_NOTCH),
	    filtered("GATE", FilterMode::LPG, FilterMode::OFF),
	    {"RING", mode(busy(osc("saw")), "ringmod")},
	    {"FM", with(mode(unison(osc("sine")), "fm"), "oscBVolume=\"0x80000000\"",
	                "oscBVolume=\"0x40000000\" modulator1Amount=\"0x10000000\" modulator2Amount=\"0x10000000\" "
	                "modulator1Feedback=\"0x10000000\" carrier1Feedback=\"0x10000000\"")},
	    {"VIRTUAL", mode(unison(busy(osc("saw"))), "va"), [](Sound& s) {
		     s.analogWarpTypes = {AnalogWarpType::FM, AnalogWarpType::RING};
	     }},
	    {"TABLE", unison(busy(wavetable()))},
	    {"DXMODERN", busy(dx7(1))},
	    {"DXMKI", unison(dx7(2))},
	    // Rendered as upstream does: a string's memory comes from a pool
	    {"PHYSICAL", mode(osc("square"), "physical"), [](Sound&) {}, false},
	};
#if defined(__arm__) // its source is ARM's alone
	all.push_back({"SUPERSAW", busy(osc("supersaw"))});
#endif
	return all;
}
std::vector<StereoSample> played(Patch const& patch) {
	PresetFromTheCard preset(patch.name, patch.xml);
	patch.adjust(*preset.synth);
	jcong = 380116160; // the same random numbers each time
	auto heard = preset.playStereo({45, 52, 57, 60, 64, 69, 76, 81}, 8192, 256);
	for (StereoSample const& s : preset.released(4096)) { // the notes' ends too: voices that stop midway
		heard.push_back(s);
	}
	return heard;
}
bool same(std::vector<StereoSample> const& a, std::vector<StereoSample> const& b) {
	return std::ranges::equal(a, b, [](StereoSample const& x, StereoSample const& y) { return x.l == y.l && x.r == y.r; });
}
bool silent(std::vector<StereoSample> const& a) {
	return std::ranges::all_of(a, [](StereoSample const& x) { return std::abs(x.l) < 1 << 12; });
}
} // namespace

TEST_GROUP(VoiceLanes) {
	void teardown() override {
		voice_lanes::set(1);
		voice_lanes::helpAlways(false);
	}
};

#ifndef DELUQ_LANES_CHECK
TEST(VoiceLanes, AChordIsTheSameToTheBitWhateverTheLanes) {
	if (noCard()) {
		return;
	}
	for (Patch const& patch : patches()) {
		if (!patch.shared) { // each of its voices starts its own random numbers from a count that goes on: never the same twice
			voice_lanes::solo();
			voice_lanes::resetStats();
			CHECK_TEXT(!silent(played(patch)), patch.name);
			CHECK_EQUAL_TEXT(0, voice_lanes::stats().voices, patch.name);
			continue;
		}
		voice_lanes::set(1);
		auto const upstream = played(patch);
		CHECK_TEXT(same(upstream, played(patch)), (std::string(patch.name) + " doesn't play the same twice").c_str());
		CHECK_TEXT(!silent(upstream), patch.name);
		voice_lanes::solo();
		voice_lanes::resetStats();
		auto const one = played(patch);
		CHECK_TEXT(voice_lanes::stats().voices != 0, patch.name);
		CHECK_TEXT(!silent(one), patch.name);
		voice_lanes::helpAlways(true);
		for (int const lanes : {2, 3}) {
			voice_lanes::set(lanes);
			for (int again = 0; again < 3; again++) {
				CHECK_TEXT(same(one, played(patch)), (std::string(patch.name) + " on " + std::to_string(lanes) + " lanes").c_str());
			}
		}
		CHECK_EQUAL(0, voice_lanes::stats().misfits);
	}
}
#else
TEST(VoiceLanes, NoVoiceTouchesWhatAnotherDoes) {
	if (noCard()) {
		return;
	}
	for (Patch const& patch : patches()) {
		uint64_t const before = voice_lanes::check::accesses();
		uint64_t const overlaps = voice_lanes::check::overlaps();
		voice_lanes::solo();
		played(patch);
		printf("%s: %llu accesses\n", patch.name, (unsigned long long)(voice_lanes::check::accesses() - before));
		CHECK_EQUAL_TEXT(patch.shared, voice_lanes::check::accesses() != before, patch.name);
		CHECK_EQUAL_TEXT(overlaps, voice_lanes::check::overlaps(), patch.name);
	}
}
#endif
#endif
