#include "plugin_sound.h"
#include "definitions.h"
#include "deluge_synth_rule.h"
#include "drum/drum_hosted.h"
#include "hosted_slot.h"
#include "model/clip/instrument_clip.h"
#include "model/song/song.h"
#include "modulation/params/param_set.h"
#include "modulation/patch/patch_cable_set.h"
#include "numbered_values.h"
#include "processing/sound/sound_instrument.h"
#include "storage/storage_manager.h"
#include "util/d_stringbuf.h"
#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

extern Song* currentSong;

namespace bounce {
namespace {
namespace params = deluge::modulation::params;

std::string escaped(std::string_view text) {
	std::string all;
	for (char const c : text) {
		switch (c) {
		case '&':
			all += "&amp;";
			break;
		case '<':
			all += "&lt;";
			break;
		case '>':
			all += "&gt;";
			break;
		case '"':
			all += "&quot;";
			break;
		default:
			all += c;
		}
	}
	return all;
}

struct Tag {
	std::string name;
	std::vector<std::pair<std::string, std::string>> attributes;
	std::vector<Tag> inside;

	[[nodiscard]] std::string attribute(std::string_view wanted) const {
		auto const at = std::find_if(attributes.begin(), attributes.end(), [&](auto const& one) { return one.first == wanted; });
		return at == attributes.end() ? "" : at->second;
	}
	void write(std::string& xml, int depth) const {
		xml.append(size_t(depth), '\t') += '<' + name;
		for (auto const& [key, value] : attributes) {
			xml += ' ' + key + "=\"" + escaped(value) + '"';
		}
		if (inside.empty()) {
			xml += " />\n";
			return;
		}
		xml += ">\n";
		for (Tag const& tag : inside) {
			tag.write(xml, depth + 1);
		}
		xml.append(size_t(depth), '\t') += "</" + name + ">\n";
	}
};

/// Takes what the firmware writes to a file, as tags in memory. Nothing is written anywhere.
class Collector : public Serializer {
public:
	Collector() { open_.push_back(&root); }
	Tag root;

	void writeAttribute(char const* name, int32_t number, bool /*onNewLine*/) override { add(name, std::to_string(number)); }
	void writeAttribute(char const* name, char const* value, bool /*onNewLine*/) override { add(name, value); }
	void writeAttributeHex(char const* name, int32_t number, int32_t numChars, bool /*onNewLine*/) override {
		char digits[9];
		intToHex(uint32_t(number), digits, numChars);
		add(name, std::string("0x") + digits);
	}
	void writeAttributeHexBytes(char const* name, uint8_t* data, int32_t numBytes, bool /*onNewLine*/) override {
		std::string all;
		for (int32_t i = 0; i < numBytes; i++) {
			char digits[3];
			intToHex(data[i], digits, 2);
			all += digits;
		}
		add(name, all);
	}
	// A value written in pieces: its name, then write() from one quote to the next.
	void writeTagNameAndSeperator(char const* tag) override {
		name_ = tag;
		quoted_ = false;
	}
	void write(char const* output) override {
		for (char const* at = output; !name_.empty() && *at != '\0'; at++) {
			if (*at != '"') {
				if (quoted_) {
					pieces_ += *at;
				}
			}
			else if (!std::exchange(quoted_, true)) {
				pieces_.clear();
			}
			else {
				add(std::exchange(name_, "").c_str(), pieces_);
			}
		}
	}
	// A preset's reader takes a tag with a value for an attribute.
	void writeTag(char const* tag, int32_t number, bool /*box*/) override { add(tag, std::to_string(number)); }
	void writeTag(char const* tag, char const* contents, bool /*box*/, bool /*quote*/) override { add(tag, contents); }
	void writeOpeningTag(char const* tag, bool /*startNewLineAfter*/, bool /*box*/) override { open(tag); }
	void writeOpeningTagBeginning(char const* tag, bool /*box*/, bool /*newLineBefore*/) override { open(tag); }
	void writeOpeningTagEnd(bool /*startNewLineAfter*/) override {}
	void closeTag(bool /*box*/) override { open_.pop_back(); }
	void writeClosingTag(char const* /*tag*/, bool /*shouldPrintIndents*/, bool /*box*/) override { open_.pop_back(); }
	void writeArrayStart(char const* tag, bool /*startNewLineAfter*/, bool /*box*/) override { open(tag); }
	void writeArrayEnding(char const* /*tag*/, bool /*shouldPrintIndents*/, bool /*box*/) override { open_.pop_back(); }
	void printIndents() override {}
	void insertCommaIfNeeded() override {}
	Error closeFileAfterWriting(char const* /*path*/, char const* /*beginning*/, char const* /*end*/) override { return Error::NONE; }
	void reset() override {}

private:
	void add(char const* name, std::string value) { open_.back()->attributes.emplace_back(name, std::move(value)); }
	void open(char const* tag) {
		// The tags around the open ones don't grow while they are open, so their places stay.
		open_.back()->inside.push_back({tag, {}, {}});
		open_.push_back(&open_.back()->inside.back());
	}
	std::vector<Tag*> open_;
	std::string name_;
	std::string pieces_;
	bool quoted_ = false;
};

/// Settings of the arpeggiator that aren't heard: each clip has its own, some at random (its pattern), and they'd make two clips' sounds differ.
void withoutIdleArpeggiator(Tag& sound, ArpeggiatorSettings const& arp) {
	if (arp.mode == ArpMode::OFF) {
		std::erase_if(sound.inside, [](Tag const& tag) { return tag.name == "arpeggiator"; });
	}
	else if (arp.noteMode != ArpNoteMode::PATTERN) {
		for (Tag& tag : sound.inside) {
			if (tag.name == "arpeggiator") {
				std::erase_if(tag.attributes, [](auto const& one) { return one.first == "notePattern"; });
			}
		}
	}
}

/// Nothing goes to the plugin's own reverb. Nor does it keep what a controller on DeluQ was learned to.
void withoutReverb(Tag& sound) {
	std::erase_if(sound.inside, [](Tag const& tag) { return tag.name == "midiKnobs"; });
	for (Tag& params : sound.inside) {
		if (params.name != "defaultParams") {
			continue;
		}
		for (auto& [name, value] : params.attributes) {
			if (name == "reverbAmount") {
				value = "0x80000000";
			}
		}
		for (Tag& cables : params.inside) {
			std::erase_if(cables.inside, [](Tag const& cable) { return cable.name == "patchCable" && cable.attribute("destination") == "reverbAmount"; });
		}
	}
}

/// How hard a key is pressed counts from nothing, and a cable from it is unipolar as it comes. DeluQ calls that "unipolar2", which the older engine takes for
/// bipolar: with no key pressed it would turn the sound down. By its old name it does nothing there either while nobody presses, as in DeluQ. Pressed, it goes
/// another way than in DeluQ, but a clip with pressure isn't notes.
void withPressureOfTheOldForm(Tag& sound) {
	for (Tag& params : sound.inside) {
		for (Tag& cables : params.inside) {
			for (Tag& cable : cables.inside) {
				if (cable.name == "patchCable" && cable.attribute("source") == "aftertouch") {
					for (auto& [name, value] : cable.attributes) {
						value = name == "polarity" && value == "unipolar2" ? "unipolar" : value;
					}
				}
			}
		}
	}
}

/// A new synth has a modulation of its low-pass filter by Y, and its filter may be wide open. While Y rests that does nothing, but the older engine runs a filter
/// for it, a little duller at the top, where DeluQ passes the sound by it. Without the cable it passes it by too.
void withoutIdleLowpass(Tag& sound) {
	std::string const mode = sound.attribute("lpfMode");
	for (Tag& params : sound.inside) {
		if (params.name != "defaultParams" || (mode != "12dB" && mode != "24dB") || params.attribute("lpfMorph") != "0x80000000" || params.attribute("lpfResonance") != "0x80000000"
		    || params.attribute("lpfFrequency") < "0x7FFFFFD2" || params.attribute("lpfFrequency") > "0x7FFFFFFF") { // as the engines have it: 0x80000000 on is below the middle
			continue;
		}
		for (Tag& cables : params.inside) {
			auto const isAtRest = [](Tag const& cable) { return cable.attribute("source") == "y" || cable.attribute("source") == "aftertouch"; };
			auto const isTheLowpass = [](Tag const& cable) { return cable.name == "patchCable" && cable.attribute("destination").starts_with("lpf"); };
			if (std::all_of(cables.inside.begin(), cables.inside.end(), [&](Tag const& cable) { return !isTheLowpass(cable) || isAtRest(cable); })) {
				std::erase_if(cables.inside, isTheLowpass);
			}
		}
	}
}

/// A clip never lets go of a note whose envelope 1 doesn't hold it (Sound::allowNoteTails()). Live does.
bool neverLetsGo(SoundInstrument& synth, InstrumentClip& clip) {
	return clip.arpSettings.mode == ArpMode::OFF && !synth.envelopeHasSustainEver(0, &clip.paramManager);
}
constexpr char const* kNeverLetsGo = "an envelope 1 without a sustain";

/// Whether a cable changes what one of DeluQ's synths plays. Those have none of the Deluge's voices, so only a cable to what the whole sound has does: its
/// delay, its volume, its arpeggiator. The reverb isn't in the plugin's sound, and a sound with a modulation effect is audio in any case.
bool isHeard(PatchCable& cable, SoundInstrument& synth, ParamManager& manager) {
	int32_t const to = cable.destinationParamDescriptor.getJustTheParam();
	return cable.destinationParamDescriptor.isJustAParam() && cable.param.containsSomething(0) && to >= params::FIRST_GLOBAL && to < params::GLOBAL_NONE
	       && to != params::GLOBAL_REVERB_AMOUNT && to != params::GLOBAL_MOD_FX_DEPTH && to != params::GLOBAL_MOD_FX_RATE
	       && synth.maySourcePatchToParam(cable.from, to, &manager) == PatchCableAcceptance::ALLOWED;
}

/// What the plugin's older engine doesn't have, or plays otherwise (Dex 97qr2sfg; measured for the plugin's trial, 2026-12-29), and what nobody has compared.
std::vector<std::string> unknownToThePlugin(SoundInstrument& synth, InstrumentClip& clip) {
	std::vector<std::string> unknown;
	ParamManagerForTimeline& manager = clip.paramManager;
	UnpatchedParamSet& unpatched = *manager.getUnpatchedParamSet();
	auto const at = [&](int32_t param) { return unpatched.params[param].getCurrentValue(); };
	constexpr int32_t kOff = -2147483647 - 1;
	// Remove when the plugin has DRUM's newer noise and EQ settings. It reads only versions 1 and 2.
	if (synth.hosted_.kind() == hosted::Kind::DRUM) {
		uint8_t record[hosted::Drum::kRecordBytes];
		if (synth.hosted_->save(record) >= 5 && record[4] > 2) { // "DRUM", then the version
			unknown.emplace_back("its newer DRUM noise or EQ settings");
		}
	}
	if (synth.getModFXType() != ModFXType::NONE) {
		unknown.emplace_back("its modulation effect"); // the older engine stops it between notes
	}
	if (synth.lpfMode == FilterMode::LPG) {
		unknown.emplace_back("its lowpass gate");
	}
	PatchCableSet& cables = *manager.getPatchCableSet();
	auto const anyCable = [&](auto const& is) { return std::any_of(cables.patchCables, cables.patchCables + cables.numPatchCables, is); };
	if (manager.getPatchedParamSet()->params[params::LOCAL_PAN].getCurrentValue() != 0
	    || anyCable([](PatchCable& cable) { return cable.destinationParamDescriptor.isSetToParamWithNoSource(params::LOCAL_PAN) && cable.param.containsSomething(0); })) {
		unknown.emplace_back("its pan"); // the older engine leaves a hosted synth in the middle
	}
	if (synth.stereoWidth != 0) {
		unknown.emplace_back("its stereo width");
	}
	if (synth.smoothDistortion()
	    && (at(params::UNPATCHED_SATURATION) != kOff || synth.isBitcrushingEnabled(at(params::UNPATCHED_BITCRUSHING)) || synth.isSRREnabled(at(params::UNPATCHED_SAMPLE_RATE_REDUCTION)))) {
		unknown.emplace_back("its distortion");
	}
	if (at(params::UNPATCHED_COMPRESSOR_THRESHOLD) > 0) {
		unknown.emplace_back("its compressor");
	}
	if (at(params::UNPATCHED_PORTAMENTO) != kOff) {
		unknown.emplace_back("its portamento");
	}
	if (std::any_of(synth.envelopeConfig.begin(), synth.envelopeConfig.end(), [](auto const& envelope) { return !envelope.isDefault(); })) {
		unknown.emplace_back("the form of its envelopes");
	}
	// On one of our synths too. Two of ours don't heed it.
	bool const heedsTheEnd = synth.hosted_.kind() != hosted::Kind::DRUM && synth.hosted_.kind() != hosted::Kind::RXL;
	if (heedsTheEnd && synth.envelopeConfig[0].isDefault() && neverLetsGo(synth, clip)) {
		unknown.emplace_back(kNeverLetsGo);
	}
	auto const heard = [&](PatchCable& cable) { return isHeard(cable, synth, manager); };
	if (anyCable([&](PatchCable& cable) { return heard(cable) && cable.isAdditiveUnipolar(); })) {
		unknown.emplace_back("a unipolar modulation"); // DeluQ writes "unipolar2", and the older engine takes that for bipolar
	}
	// When another cable to the same parameter moves, the older engine forgets the depth of this one.
	if (anyCable([&](PatchCable& cable) {
		    ParamDescriptor depth = cable.destinationParamDescriptor;
		    depth.addSource(cable.from);
		    return heard(cable) && anyCable([&](PatchCable& other) { return other.destinationParamDescriptor == depth && other.param.containsSomething(0); });
	    })) {
		unknown.emplace_back("a modulation whose depth is modulated");
	}
	for (int32_t i = 0; i < cables.numPatchCables; i++) {
		constexpr std::pair<PatchSource, LFO_ID> kLfos[] = {
		    {PatchSource::LFO_GLOBAL_1, LFO1_ID}, {PatchSource::LFO_LOCAL_1, LFO2_ID}, {PatchSource::LFO_GLOBAL_2, LFO3_ID}, {PatchSource::LFO_LOCAL_2, LFO4_ID}};
		auto const lfo = std::find_if(std::begin(kLfos), std::end(kLfos), [&](auto const& one) { return one.first == cables.patchCables[i].from; });
		if (lfo == std::end(kLfos) || !cables.patchCables[i].param.containsSomething(0)) {
			continue;
		}
		LFOConfig const& config = synth.lfoConfig[lfo->second];
		if (config.waveType == LFOType::WARBLER || config.syncLevel != SYNC_LEVEL_NONE) {
			unknown.emplace_back(config.waveType == LFOType::WARBLER ? "its warbling LFO" : "an LFO in time with the song");
			break;
		}
	}
	return unknown;
}
} // namespace

PluginInfo const& infoOf(Plugin plugin) {
	static constexpr PluginInfo kDeluQ{"DeluQ", "0.1.82", "ABCDEF019182FAEB446C7571446C7131", kPluginKnobs};
	static constexpr PluginInfo kDelugeSynth{"DelugeSynth", "0.3.0", kDelugeSynthClassId, 0};
	return plugin == Plugin::DELUQ ? kDeluQ : kDelugeSynth;
}

PluginSound pluginSoundOf(SoundInstrument& synth, InstrumentClip& clip) {
	PluginSound sound;
	sound.plugin = synth.hosted_.kind() == hosted::Kind::NONE ? Plugin::DELUGE_SYNTH : Plugin::DELUQ;
	Collector all;
	all.root.name = "sound";
	all.writeAttribute("firmwareVersion", "c1.3.0", true); // the plugin's own, whose settings these are
	all.writeAttribute("earliestCompatibleFirmware", "4.1.0", true);
	synth.writeDataToFile(all, &clip, currentSong);
	withoutReverb(all.root);
	withoutIdleArpeggiator(all.root, clip.arpSettings);
	if (sound.plugin == Plugin::DELUQ) {
		sound.unknown = unknownToThePlugin(synth, clip);
	}
	else {
		withPressureOfTheOldForm(all.root);
		withoutIdleLowpass(all.root);
		std::string text;
		all.root.write(text, 0);
		DelugeSynthVerdict verdict = delugeSynthPlays(text);
		sound.unknown = std::move(verdict.why);
		sound.playsFiles = !verdict.samples.empty();
		if (neverLetsGo(synth, clip)) {
			sound.unknown.emplace_back(kNeverLetsGo);
		}
	}

	sound.state = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<delugeVstState version=\"1\" patchName=\"" + escaped(synth.name.get()) + "\">\n<vstSettings mpe=\"0\" outputTrimDb=\"0\" arpBypass=\"0\" reverbModel=\"1\" "
	              "reverbRoom=\"0.6\" reverbDamp=\"0.72\" reverbWidth=\"1\" reverbHpf=\"0\" reverbLpf=\"1\" />\n";
	all.root.write(sound.state, 0);
	sound.state += "</delugeVstState>\n";
	UnpatchedParamSet& unpatched = *clip.paramManager.getUnpatchedParamSet();
	for (size_t i = 0; i < infoOf(sound.plugin).knobs; i++) {
		sound.knobs[i] = hosted::numbered::hostValueOf(synth.hosted_.controlPosition(int32_t(i), unpatched.params[params::UNPATCHED_HOSTED_1 + int32_t(i)].getCurrentValue()));
	}
	return sound;
}

} // namespace bounce
