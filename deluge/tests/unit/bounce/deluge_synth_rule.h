// Whether another developer's plugin, DelugeSynth (deluge-vst), plays a track's sound as DeluQ does (Dex 97qr2sfg): then an export to Ableton Live can
// have the track as notes with that plugin on it, else as audio. For the Deluge's own synths; DeluQ's hosted ones have a plugin of their own.
//
// That plugin has the engine of the Deluge's firmware 1.3. It reads a setting that it doesn't know without a word and plays something else. So this is a list
// of what sounds the same there, and all that isn't in the list is audio. Each feature was held against DeluQ's own render on 2026-12-31, and again on 2027-01-01
// after two syncs with upstream (#378, #462) and four changes of sound (#458), but
// that of settings of a kind one stands for the others: the decay of envelope 1 for those of 2 to 4, oscillator 1's for 2's.
//
// Give it the preset writer's <sound> for the clip, with automation, song swing, and notes with pressure or Y of their own refused by
// the caller: every sound compared had cables from aftertouch and Y, but nobody pressed. X wasn't compared.
// For older songs it can also read <sound> followed by the clip's <soundParams> and <arpeggiator>.
// It knows nothing of the engine, takes no lock and can run on any thread. It says nothing about the notes, or about samples too large for a set.
#pragma once
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace bounce {

/// The plugin's VST3 class, in the order that its moduleinfo.json has.
inline constexpr char const* kDelugeSynthClassId = "ABCDEF019182FAEB446C7567446C7379";

struct DelugeSynthVerdict {
	std::vector<std::string> why;     ///< What the plugin may not play as DeluQ does: "its lowpass gate". Empty: notes
	std::vector<std::string> samples; ///< The files its oscillators play, which have to go into the plugin's state
	[[nodiscard]] bool asNotes() const { return why.empty(); }
};

namespace deluge_synth_rule {

using Words = std::initializer_list<std::string_view>;
inline bool isOneOf(std::string_view word, Words words) { return std::find(words.begin(), words.end(), word) != words.end(); }

struct Element {
	std::string name;
	std::map<std::string, std::string, std::less<>> attributes;
	std::vector<Element> inside;

	[[nodiscard]] std::string_view operator[](std::string_view wanted) const {
		auto const at = attributes.find(wanted);
		return at == attributes.end() ? std::string_view() : std::string_view(at->second);
	}
	[[nodiscard]] Element const* child(std::string_view wanted) const {
		auto const at = std::find_if(inside.begin(), inside.end(), [&](Element const& one) { return one.name == wanted; });
		return at == inside.end() ? nullptr : &*at;
	}
};

/// The firmware's XML: tags, attributes, and tags with nothing but a value in them, which its reader takes for attributes. False if it is cut off or damaged.
class Reader {
public:
	explicit Reader(std::string_view text) : left_(text) {}
	bool read(std::vector<Element>& all) {
		while (true) {
			space();
			if (left_.empty()) {
				return true;
			}
			if (!left_.starts_with('<')) {
				return false;
			}
			if (left_.starts_with("<?")) {
				if (!skipPast("?>")) {
					return false;
				}
				continue;
			}
			all.emplace_back();
			if (!element(all.back(), 0)) {
				return false;
			}
		}
	}

private:
	static constexpr int kDeepest = 32;
	static constexpr std::string_view kSpace = " \t\r\n";

	bool skipPast(std::string_view what) {
		size_t const at = left_.find(what);
		if (at == std::string_view::npos) {
			return false;
		}
		left_.remove_prefix(at + what.size());
		return true;
	}
	void space() { left_.remove_prefix(std::min(left_.find_first_not_of(kSpace), left_.size())); }
	std::string word() {
		size_t const end = std::min(left_.find_first_of(" \t\r\n=/><"), left_.size());
		std::string const all(left_.substr(0, end));
		left_.remove_prefix(end);
		return all;
	}
	bool element(Element& here, int depth) {
		left_.remove_prefix(1);
		here.name = word();
		if (here.name.empty() || depth > kDeepest) {
			return false;
		}
		while (true) {
			space();
			if (left_.starts_with("/>")) {
				left_.remove_prefix(2);
				return true;
			}
			if (left_.starts_with('>')) {
				left_.remove_prefix(1);
				break;
			}
			std::string name = word();
			space();
			if (name.empty() || !left_.starts_with('=')) {
				return false;
			}
			left_.remove_prefix(1);
			space();
			size_t const end = left_.starts_with('"') ? left_.find('"', 1) : std::string_view::npos;
			if (end == std::string_view::npos || end == 1 || !here.attributes.emplace(name, left_.substr(1, end - 1)).second) {
				return false;
			}
			left_.remove_prefix(end + 1);
		}
		std::string value;
		while (true) {
			size_t const at = left_.find('<');
			if (at == std::string_view::npos) {
				return false;
			}
			value += left_.substr(0, at);
			left_.remove_prefix(at);
			if (left_.starts_with("</")) {
				left_.remove_prefix(2);
				if (word() != here.name) {
					return false;
				}
				space();
				if (!left_.starts_with('>')) {
					return false;
				}
				left_.remove_prefix(1);
				break;
			}
			Element one;
			if (!element(one, depth + 1)) {
				return false;
			}
			if (one.inside.empty() && one.attributes.size() == 1 && one.attributes.contains("")) {
				if (!here.attributes.emplace(one.name, one.attributes.begin()->second).second) {
					return false;
				}
			}
			else {
				if (!isOneOf(one.name, {"patchCable", "sampleRange", "wavetableRange", "modKnob", "midiKnob"}) && here.child(one.name)) {
					return false;
				}
				here.inside.push_back(std::move(one));
			}
		}
		size_t const from = value.find_first_not_of(kSpace);
		if (from != std::string::npos) {
			if (!here.inside.empty() || !here.attributes.empty()) {
				return false;
			}
			here.attributes[""] = value.substr(from, value.find_last_not_of(kSpace) + 1 - from);
		}
		return true;
	}
	std::string_view left_;
};

class Rule {
public:
	DelugeSynthVerdict verdict;

	void sound(std::vector<Element> const& all, bool ducked) {
		Element const* sound = nullptr;
		Element const* params = nullptr;
		Element const* arpeggiator = nullptr;
		for (Element const& one : all) {
			if (one.name == "sound" && !sound) {
				sound = &one;
			}
			else if (one.name == "soundParams" && !params) {
				params = &one;
			}
			else if (one.name == "arpeggiator" && !arpeggiator) {
				arpeggiator = &one;
			}
			else {
				unknown(one.name);
			}
		}
		if (sound == nullptr) {
			against("a sound that can't be read");
			return;
		}
		// A clip's own come before the preset's.
		params = params != nullptr ? params : sound->child("defaultParams");
		arpeggiator = arpeggiator != nullptr ? arpeggiator : sound->child("arpeggiator");
		if (params == nullptr) {
			against("a sound that can't be read");
			return;
		}
		parameters(*params, ducked);
		head(*sound, *params);
		if (!zero((*sound)["sideChainSend"]) && (isMovedBy("compressor") || isMovedBy("sidechain"))) {
			against("the ducking by its own notes"); // The plugin makes hits in time with the song for that, too
		}
		bool const isNewer = isOneOf((*sound)["mode"], {"va", "physical"}); // refused already, and their modulators have settings of their own
		for (Element const& part : sound->inside) {
			if (!(isNewer && part.name.starts_with("modulator"))) {
				partOf(part);
			}
		}
		morph(*sound, *params);
		openLowpass(*sound, *params);
		highpassResonance(*sound, *params);
		pulseWidth(*sound, *params);
		if (arpeggiator != nullptr) {
			arpeggio(*arpeggiator, *params);
		}
		else {
			chance(*params, {"noteProbability", "reverseProbability"});
		}
	}

private:
	static constexpr std::string_view kOff = "0x80000000"; // The bottom of a parameter
	static constexpr std::string_view kTop = "0x7FFFFFFF";

	[[nodiscard]] bool isMovedBy(std::string_view source) const { return std::find(sources_.begin(), sources_.end(), source) != sources_.end(); }
	[[nodiscard]] bool isMoved(std::string_view setting) const { return std::find(moved_.begin(), moved_.end(), setting) != moved_.end(); }
	void against(std::string what) {
		if (std::find(verdict.why.begin(), verdict.why.end(), what) == verdict.why.end()) {
			verdict.why.push_back(std::move(what));
		}
	}
	void unknown(std::string const& name) {
		if (isOneOf(name, {"layeredPatchedParams", "layeredUnpatchedParams", "amountLayered"})) {
			against("its layered song settings need the preset writer");
		}
		else if (name == "roundRobinAlternates") {
			against("samples of its that take turns");
		}
		else {
			against("a setting nobody has compared (" + name + ")");
		}
	}
	static bool hex(std::string_view value) { return value.find_first_not_of("0123456789ABCDEFabcdef") == std::string_view::npos; }
	static bool inRange(std::string_view value, int32_t low, int32_t high) {
		if (value.empty()) {
			return false;
		}
		int32_t n;
		auto const end = value.data() + value.size();
		auto const read = std::from_chars(value.data(), end, n);
		return read.ec == std::errc{} && read.ptr == end && n >= low && n <= high;
	}
	static bool number(std::string_view value) {
		if (value.starts_with("0x")) {
			return value.size() == 10 && hex(value.substr(2));
		}
		return inRange(value, INT32_MIN, INT32_MAX);
	}
	static bool setting(std::string_view name, std::string_view value) {
		if (name == "controlsParam") {
			return destination(value) || parameter(value) || isOneOf(value, {"none", "bass", "treble", "bassFreq", "trebleFreq", "bitcrushAmount", "arpGate"});
		}
		if (name == "patchAmountFromSource" || name == "patchAmountFromSecondSource") {
			return sourceKnown(value);
		}
		if (name == "notePattern" || name.ends_with("Array")) {
			return hex(value) && (value.size() == 32 || (name == "notePattern" && value.size() == 16));
		}
		if (name == "syncType") {
			return isOneOf(value, {"0", "10", "19", "20"}); // The dotted trial used 20
		}
		if (name == "syncLevel") {
			return inRange(value, 0, 9);
		}
		if (name == "num" || name == "numOctaves") {
			return inRange(value, 1, 8);
		}
		if (name == "detune" || name == "spread") {
			return inRange(value, 0, 50);
		}
		if (name == "voicePriority" || name == "warbleVersion") {
			return inRange(value, 0, 2);
		}
		if (name == "maxVoices") {
			return inRange(value, 1, 16) || value == "127";
		}
		if (isOneOf(name, {"toModulator1", "pingPong", "analog", "oscillatorSync", "reversed", "quantized", "reverse", "kitArp", "rangeAdjustable", "relative",
		                   "isArmedForRecording", "isMutedInArrangement", "isSoloingInArrangement", "trackLink"})) {
			return isOneOf(value, {"0", "1"});
		}
		return number(value);
	}
	/// The other attributes have checks of their own or are text.
	void only(Element const& element, Words settings, Words other = {}, Words children = {}) {
		for (auto const& [name, value] : element.attributes) {
			if (!isOneOf(name, other) && !(isOneOf(name, settings) && setting(name, value))) {
				unknown(name);
			}
		}
		for (Element const& child : element.inside) {
			if (!isOneOf(child.name, children)) {
				unknown(child.name);
			}
		}
	}
	static bool off(std::string_view value) { return value.empty() || value == kOff; }
	static bool zero(std::string_view value) { return isOneOf(value, {"", "0", "0x00000000"}); }

	/// All of the sound's own attributes.
	void head(Element const& sound, Element const& params) {
		// Without a mode, saturation alone leaves the reader's default of smooth.
		std::string_view const mode = sound["distortionMode"];
		bool const saturation = !off(params["saturation"]);
		bool const distorts = saturation || !zero(sound["clippingAmount"]) || !off(params["bitCrush"]) || !off(params["sampleRateReduction"]);
		if ((mode.empty() && saturation) || (mode == "smooth" && distorts)) {
			against("its smooth distortion");
		}
		for (auto const& [name, value] : sound.attributes) {
			if (name.starts_with("hosted")) {
				against("one of DeluQ's own synths");
			}
			else if (name == "mode") {
				allow(value, {"subtractive", "fm", "ringmod"}, "its synth mode");
			}
			else if (name == "modFXType") {
				// 1.3 stops them between notes. A chorus without depth adds nothing.
				if (value != "none" && !(value == "chorus" && params["modFXDepth"] == kOff && !isMoved("modFXDepth"))) {
					against("its modulation effect");
				}
			}
			else if (name == "lpfMode") {
				allow(value, {"12dB", "24dB", "24dBDrive", "SVF_Band", "SVF_Notch", "Off"}, value == "LPG" ? "its lowpass gate" : "its low-pass filter");
			}
			else if (name == "hpfMode") {
				allow(value, {"HPLadder", "SVF_Band", "SVF_Notch", "Off"}, "its high-pass filter");
			}
			else if (name == "filterRoute") {
				allow(value, {"H2L", "L2H", "PARA"}, "the order of its filters");
			}
			else if (name == "polyphonic") {
				allow(value, {"poly", "mono", "legato", "auto", "choke", "0", "1", "2"}, "how its voices are shared");
			}
			else if (name == "distortionMode") {
				allow(value, {"legacy", "smooth"}, "its distortion mode");
			}
			else if (name == "stereoWidth") {
				if (!zero(value)) {
					against("its stereo width");
				}
			}
			else if (name == "inputMPEZone") {
				allow(value, {"lower", "upper"}, "its MPE zone");
			}
			else if (!isOneOf(name, {"name", "path", "presetName", "presetFolder", "firmwareVersion", "earliestCompatibleFirmware"})
			         && !(isOneOf(name, {"presetSlot", "presetSubSlot", "defaultVelocity", "isArmedForRecording", "isMutedInArrangement", "isSoloingInArrangement", "activeModFunction",
			                            "colour", "usbBus", "trackLink", "inputMidiChannel", "voicePriority", "sideChainSend", "transpose", "cents", "clippingAmount", "maxVoices", "modFXVersion"}) && setting(name, value))) {
				unknown(name);
			}
		}
	}
	void allow(std::string_view value, Words known, std::string what) {
		if (!isOneOf(value, known)) {
			against(std::move(what));
		}
	}

	void partOf(Element const& part) {
		std::string const& name = part.name;
		if (name == "osc1" || name == "osc2") {
			oscillator(part);
		}
		else if (isOneOf(name, {"lfo1", "lfo2", "lfo3", "lfo4"})) {
			lfo(part);
		}
		else if (isOneOf(name, {"envelope1Settings", "envelope2Settings", "envelope3Settings", "envelope4Settings"})) {
			against("the form of its envelopes"); // Written only if it isn't 1.3's
		}
		else if (name == "modulator1" || name == "modulator2") {
			only(part, {"transpose", "cents", "retrigPhase", "toModulator1"});
		}
		else if (name == "unison") {
			only(part, {"num", "detune", "spread"});
		}
		else if (name == "delay") {
			only(part, {"pingPong", "analog", "syncLevel", "syncType", "rate", "feedback"});
		}
		else if (name == "audioCompressor") {
			only(part, {"attack", "release", "thresh", "ratio", "compHPF", "compBlend"});
		}
		else if (name == "sidechain" || name == "compressor") {
			only(part, {"attack", "release", "syncLevel", "syncType"});
		}
		else if (name == "stutter") {
			only(part, {"quantized", "reverse", "pingPong"});
		}
		else if (name == "midiOutput" || name == "midiInput") {
			only(part, {"channel", "noteForDrum"});
		}
		else if (name == "modKnobs" || name == "midiKnobs") {
			only(part, {}, {}, {name == "modKnobs" ? "modKnob" : "midiKnob"});
			for (Element const& knob : part.inside) {
				if (knob.name == "midiKnob") {
					only(knob, {"channel", "ccNumber", "relative", "controlsParam", "patchAmountFromSource", "patchAmountFromSecondSource"}, {"mpeZone"});
					allow(knob["mpeZone"], {"", "lower", "upper"}, "its MPE zone");
				}
				else {
					only(knob, {"controlsParam", "patchAmountFromSource", "patchAmountFromSecondSource"});
				}
			}
		}
		else if (!isOneOf(name, {"defaultParams", "arpeggiator"})) {
			unknown(name);
		}
	}

	void oscillator(Element const& osc) {
		std::string_view const type = osc["type"];
		allow(type, {"", "sine", "triangle", "square", "analogSquare", "saw", "analogSaw", "dx7", "sample", "wavetable"}, "its oscillator (" + std::string(type) + ")");
		if (type == "dx7") {
			only(osc, {"transpose", "cents", "retrigPhase", "oscillatorSync"}, {"type", "dx7patch", "dx7enginemode", "dx7randomdetune"});
			std::string_view const patch = osc["dx7patch"];
			if (!zero(osc["dx7randomdetune"]) || !isOneOf(osc["dx7enginemode"], {"", "0"}) || (!patch.empty() && (patch.size() != 312 || !hex(patch)))) {
				against("its DX7 engine's settings");
			}
			return;
		}
		else if (type == "sample") {
			only(osc, {"transpose", "cents", "retrigPhase", "oscillatorSync", "reversed", "timeStretchAmount"},
			     {"type", "fileName", "loopMode", "loopCrossfadeMs", "timeStretchEnable", "linearInterpolation"}, {"zone", "sampleRanges"});
			allow(osc["loopMode"], {"", "0", "1", "2"}, "how its sample repeats");
			if (!zero(osc["linearInterpolation"])) {
				against("its sample's linear interpolation");
			}
			if (!zero(osc["loopCrossfadeMs"])) {
				against("its sample's crossfade");
			}
			if (!zero(osc["timeStretchEnable"])) {
				against("its sample's time stretching");
			}
		}
		else if (type == "wavetable") {
			only(osc, {"transpose", "cents", "retrigPhase", "oscillatorSync"}, {"type", "fileName"}, {"wavetableRanges"});
		}
		else {
			only(osc, {"transpose", "cents", "retrigPhase", "oscillatorSync"}, {"type"});
			return;
		}
		file(osc);
		for (Element const& part : osc.inside) {
			range(part);
		}
	}
	void range(Element const& part) {
		if (part.name == "zone") {
			only(part, {"startSamplePos", "endSamplePos", "startLoopPos", "endLoopPos", "startMilliseconds", "endMilliseconds", "startSeconds", "endSeconds"});
		}
		else if (part.name == "sampleRanges" || part.name == "wavetableRanges") {
			only(part, {}, {}, {part.name == "sampleRanges" ? "sampleRange" : "wavetableRange"});
			for (Element const& one : part.inside) {
				only(one, {"rangeTopNote", "transpose", "cents"}, {"fileName"}, {"zone"});
				file(one);
				for (Element const& child : one.inside) {
					range(child);
				}
			}
		}
	}
	void file(Element const& of) {
		std::string const name(of["fileName"]);
		if (!name.empty() && std::find(verdict.samples.begin(), verdict.samples.end(), name) == verdict.samples.end()) {
			verdict.samples.push_back(name);
		}
	}

	void lfo(Element const& part) {
		only(part, {"syncLevel", "syncType", "warbleVersion"}, {"type"});
		std::string_view const type = part["type"];
		if (isOneOf(type, {"sah", "rwalk", "warbler"})) {
			if (isMovedBy(part.name)) {
				against("an LFO that moves by chance");
			}
		}
		else {
			allow(type, {"triangle", "sine", "square", "saw"}, "an LFO's shape");
		}
		// The voices' own LFOs start with the note. The other two are elsewhere in their sweep there.
		if (isMovedBy(part.name) && isOneOf(part.name, {"lfo1", "lfo3"}) && !zero(part["syncLevel"])) {
			against("an LFO in time with the song");
		}
	}

	void parameters(Element const& params, bool ducked) {
		for (auto const& [name, value] : params.attributes) {
			if (!parameter(name)
			    && !(zero(value) && isOneOf(name, {"hostedControl1", "hostedControl2", "hostedControl3", "hostedControl4", "hostedControl5", "hostedControl6", "hostedControl7", "hostedControl8"}))) {
				unknown(name);
			}
			still(name, value);
		}
		for (Element const& part : params.inside) {
			if (isOneOf(part.name, {"envelope1", "envelope2", "envelope3", "envelope4"})) {
				only(part, {}, {"attack", "decay", "sustain", "release"});
			}
			else if (part.name == "equalizer") {
				only(part, {}, {"bass", "treble", "bassFrequency", "trebleFrequency"});
			}
			else if (part.name == "patchCables") {
				cables(part, ducked);
				continue;
			}
			else {
				unknown(part.name);
				continue;
			}
			for (auto const& [name, value] : part.attributes) {
				still(name, value);
			}
		}
		if (!off(params["sampleRateReduction"])) {
			against("its lowered sample rate");
		}
		plainSteps(params);
	}
	static bool parameter(std::string_view name) {
		return isOneOf(name, {"portamento", "compressorShape", "oscAVolume", "oscAPulseWidth", "oscAWavetablePosition", "oscBVolume", "oscBPulseWidth", "oscBWavetablePosition", "noiseVolume",
		                      "volume", "pan", "lpfFrequency", "lpfResonance", "lpfMorph", "hpfFrequency", "hpfResonance", "hpfMorph", "waveFold", "lfo1Rate", "lfo2Rate", "lfo3Rate", "lfo4Rate",
		                      "modulator1Amount", "modulator1Feedback", "modulator2Amount", "modulator2Feedback", "modulator1PulseWidth", "modulator2PulseWidth", "carrier1Feedback", "carrier2Feedback",
		                      "pitchAdjust", "oscAPitchAdjust", "oscBPitchAdjust", "mod1PitchAdjust", "mod2PitchAdjust", "modFXRate", "modFXDepth", "modFXOffset", "modFXFeedback", "delayRate",
		                      "delayFeedback", "reverbAmount", "stutterRate", "sampleRateReduction", "bitCrush", "compressorThreshold", "saturation", "arpeggiatorRate", "arpeggiatorGate",
		                      "noteProbability", "bassProbability", "swapProbability", "glideProbability", "reverseProbability", "chordProbability", "ratchetProbability", "ratchetAmount",
		                      "sequenceLength", "chordPolyphony", "rhythm", "spreadVelocity", "spreadGate", "spreadOctave"});
	}
	/// A song has what a parameter does in the clip after its value.
	void still(std::string const& name, std::string_view value) {
		if (value.starts_with("0x") && value.size() > 10) {
			against("a setting of its that moves in the clip");
		}
		else if (!number(value)) {
			unknown(name);
		}
	}

	static bool destination(std::string_view to) {
		return isOneOf(to, {"reverbAmount", "volumePostFX", "volumePostReverbSend", "volume", "pan", "pitch", "oscAVolume", "oscBVolume", "noiseVolume", "oscAPhaseWidth", "oscBPhaseWidth",
		                    "oscAWavetablePosition", "oscBWavetablePosition", "oscAPitch", "oscBPitch", "modulator1Volume", "modulator2Volume", "modulator1Pitch", "modulator2Pitch", "modulator1Feedback",
		                    "modulator2Feedback", "carrier1Feedback", "carrier2Feedback", "lpfFrequency", "lpfResonance", "lpfMorph", "hpfFrequency", "hpfResonance", "hpfMorph", "waveFold", "delayRate",
		                    "delayFeedback", "modFXRate", "modFXDepth", "arpRate", "lfo1Rate", "lfo2Rate", "lfo3Rate", "lfo4Rate", "env1Attack", "env2Attack", "env3Attack", "env4Attack", "env1Decay",
		                    "env2Decay", "env3Decay", "env4Decay", "env1Sustain", "env2Sustain", "env3Sustain", "env4Sustain", "env1Release", "env2Release", "env3Release", "env4Release"});
	}
	static bool sourceKnown(std::string_view source) {
		return isOneOf(source, {"velocity", "note", "envelope1", "envelope2", "envelope3", "envelope4", "lfo1", "lfo2", "lfo3", "lfo4", "random", "compressor", "sidechain", "aftertouch", "y"});
	}
	void cables(Element const& all, bool ducked) {
		only(all, {}, {}, {"patchCable"});
		for (Element const& one : all.inside) {
			if (one.name == "patchCable") {
				cable(one, ducked, all.name == "depthControlledBy");
			}
		}
	}
	void cable(Element const& cable, bool ducked, bool controlsDepth) {
		if (controlsDepth) {
			only(cable, {}, {"source", "polarity", "amount"});
		}
		else {
			only(cable, {"rangeAdjustable"}, {"source", "destination", "polarity", "amount"}, {"depthControlledBy"});
		}
		allow(cable["polarity"], {"", "bipolar", "unipolar", "unipolar2"}, "a patch cable's polarity");
		if (cable.attributes.contains("amountLayered")) {
			return; // Already refused by only().
		}
		still("amount", cable["amount"]);
		Element const* const depth = cable.child("depthControlledBy");
		bool const moves = !zero(cable["amount"]) || depth;
		std::string_view const source = cable["source"];
		if (moves && cable["polarity"] == "unipolar2" && source != "y") {
			against("a unipolar modulation"); // The older engine knows only "unipolar", whose amounts are others, and takes this for bipolar
		}
		if (depth && std::any_of(depth->inside.begin(), depth->inside.end(), [](Element const& one) { return !zero(one["amount"]); })) {
			against("a modulation whose depth is modulated"); // By reading, the older engine forgets that depth when another cable to the same place moves
		}
		if (!sourceKnown(source)) {
			against("what moves its settings");
		}
		else if (moves && source == "random") {
			against("a setting of its that is another by chance with each note");
		}
		else if (moves && ducked && (source == "compressor" || source == "sidechain")) {
			against("the ducking by other tracks");
		}
		std::string_view const to = cable["destination"];
		if (moves) {
			sources_.emplace_back(source);
			moved_.emplace_back(to);
			if (to == "lpfFrequency" && !controlsDepth && source != "y" && source != "aftertouch") { // those two rest
				cutoffMovesBy_ += std::abs(int64_t(valueOf(cable["amount"]))) / 2;                // with its source all the way up or down
			}
		}
		if (moves && to == "reverbAmount") {
			against("its reverb send moves"); // Live's send stands still
		}
		if (!controlsDepth && !destination(to)) {
			against("a setting that is moved there (" + std::string(to) + ")");
		}
		if (depth && !controlsDepth) {
			cables(*depth, ducked);
		}
	}

	/// Each engine decides once for all voices whether a filter runs. In DeluQ a cable to its morph counts for that (engine patch 0142).
	void morph(Element const& sound, Element const& params) {
		auto const alone = [&](std::string const& filter, bool open) {
			return open && isMoved(filter + "Morph") && !isMoved(filter + "Frequency") && off(params[filter + "Morph"]);
		};
		std::string_view const cutoff = params["lpfFrequency"];
		bool const lowpassRuns = sound["lpfMode"] == "24dBDrive" || sound["lpfMode"] == "Off";
		if ((!lowpassRuns && alone("lpf", cutoff.empty() || (cutoff >= "0x7FFFFFD2" && cutoff <= kTop))) || (sound["hpfMode"] != "Off" && alone("hpf", off(params["hpfFrequency"])))) {
			against("a modulation of a filter's morph alone");
		}
	}
	static int32_t valueOf(std::string_view hexadecimal) { return number(hexadecimal) ? int32_t(std::strtoul(std::string(hexadecimal).c_str(), nullptr, 0)) : INT32_MIN; }
	/// DeluQ leaves a 12dB or 24dB low-pass out of a voice until it first closes, if it is wide open with a resonance of half at most (Voice::lpfIsOpen()). The
	/// older engine runs it as soon as something moves its cutoff.
	void openLowpass(Element const& sound, Element const& params) {
		constexpr int64_t kRange = 751619276; // Both engines' getParamRange(LOCAL_LPF_FREQ): 2^29 times 1.4
		auto const byTheKnob = [](int64_t position) { return (position * kRange) >> 32; };
		bool const staysOut = isOneOf(sound["lpfMode"], {"", "12dB", "24dB"}) && (off(params["lpfMorph"]) || isMoved("lpfMorph"))
		                      && (valueOf(params["lpfResonance"]) <= 0 || isMoved("lpfResonance"));
		if (staysOut && isMoved("lpfFrequency") && byTheKnob(valueOf(params["lpfFrequency"])) + cutoffMovesBy_ >= byTheKnob(0x7FFFFFD2)) {
			against("a modulated low-pass filter that opens all the way");
		}
	}
	/// The older engine's ladder clicks as a note begins, louder with its resonance.
	void highpassResonance(Element const& sound, Element const& params) {
		bool const runs = !off(params["hpfFrequency"]) || !off(params["hpfMorph"]) || isMoved("hpfFrequency") || isMoved("hpfMorph");
		if (isOneOf(sound["hpfMode"], {"", "HPLadder"}) && runs && (valueOf(params["hpfResonance"]) > 0 || isMoved("hpfResonance"))) {
			against("the resonance of its high-pass filter");
		}
	}
	/// At the very bottom of the pulse width the plugin divided by 0 before its version 0.3.0, and the host went down with it. A set can't tell the versions apart.
	void pulseWidth(Element const& sound, Element const& params) {
		for (std::string const letter : {"A", "B"}) {
			Element const* const osc = sound.child(letter == "A" ? "osc1" : "osc2");
			if (osc == nullptr || (*osc)["type"] != "analogSquare") {
				continue;
			}
			if (isMoved("osc" + letter + "PhaseWidth")) {
				against("an analog square whose pulse width moves");
			}
			if (params["osc" + letter + "PulseWidth"] == kOff) {
				against("an analog square with its pulse width all the way down");
			}
		}
	}

	void plainSteps(Element const& part) {
		if (!off(part["rhythm"])) {
			against("its arpeggiator's rhythm");
		}
		if (!off(part["sequenceLength"])) {
			against("its arpeggiator's sequence length");
		}
	}
	void arpeggio(Element const& arp, Element const& params) {
		only(arp, {"syncLevel", "syncType", "numOctaves", "kitArp", "gate", "rate", "noteProbability", "bassProbability", "swapProbability", "glideProbability", "reverseProbability",
		           "chordProbability", "ratchetProbability", "ratchetAmount", "sequenceLength", "chordPolyphony", "rhythm", "spreadVelocity", "spreadGate", "spreadOctave",
		           "lastLockedNoteProb", "lastLockedBassProb", "lastLockedSwapProb", "lastLockedGlideProb", "lastLockedReverseProb", "lastLockedChordProb", "lastLockedRatchetProb",
		           "lastLockedVelocitySpread", "lastLockedGateSpread", "lastLockedOctaveSpread", "notePattern",
		           "lockedNoteProbArray", "lockedBassProbArray", "lockedSwapProbArray", "lockedGlideProbArray", "lockedReverseProbArray", "lockedChordProbArray", "lockedRatchetProbArray",
		           "lockedVelocitySpreadArray", "lockedGateSpreadArray", "lockedOctaveSpreadArray"},
		     {"mode", "arpMode", "chordType", "noteMode", "octaveMode", "mpeVelocity", "stepRepeat", "randomizerLock"});
		plainSteps(arp);
		allow(arp["stepRepeat"], {"", "1"}, "its arpeggiator's repeated steps");
		allow(arp["chordType"], {"", "0"}, "its arpeggiator's chords");
		allow(arp["mpeVelocity"], {"", "off"}, "its arpeggiator's velocity");
		allow(arp["randomizerLock"], {"", "0"}, "its arpeggiator plays by chance");
		allow(arp["mode"], {"", "off", "arp", "up", "down", "both"}, "its arpeggiator's mode");
		allow(arp["arpMode"], {"", "off", "arp"}, "its arpeggiator's mode");
		allow(arp["noteMode"], {"", "up", "down", "upDown", "asPlayed", "pattern"}, "the order of its arpeggiator's notes");
		allow(arp["octaveMode"], {"", "up", "down", "upDown", "alt"}, "the order of its arpeggiator's octaves");
		// Songs from before 1.1 have the mode alone, as "up" and the like.
		std::string_view const mode = arp["arpMode"].empty() ? arp["mode"] : arp["arpMode"];
		if (mode == "off" || mode.empty()) {
			chance(params, {"noteProbability", "reverseProbability"});
			chance(arp, {"noteProbability", "reverseProbability"});
			return;
		}
		if (arp["noteMode"] == "pattern" && arp["notePattern"].empty()) {
			against("its arpeggiator's pattern, made anew each time it is loaded");
		}
		if (zero(arp["syncLevel"])) {
			against("its arpeggiator, which isn't in time with the song"); // Its steps drift apart
		}
		Words const chances = {"noteProbability", "bassProbability", "swapProbability", "glideProbability", "reverseProbability", "chordProbability", "ratchetProbability", "spreadVelocity", "spreadGate", "spreadOctave"};
		chance(params, chances);
		chance(arp, chances);
	}
	void chance(Element const& params, Words names) {
		for (std::string_view const name : names) {
			std::string_view const value = params[name];
			if (!off(value) && !(name == "noteProbability" && value == kTop)) {
				against("notes of its that come by chance");
			}
			else if (name == "noteProbability" && value == kOff) {
				against("notes of its that come by chance");
			}
		}
	}

	std::vector<std::string> sources_; ///< What moves something
	std::vector<std::string> moved_;   ///< What is moved
	int64_t cutoffMovesBy_ = 0;        ///< As far as all that moves the low-pass filter's cutoff can take it together
};

} // namespace deluge_synth_rule

/// Of a sound in the firmware's own text. `ducked`: another track of the song sends to the sidechain.
inline DelugeSynthVerdict delugeSynthPlays(std::string_view sound, bool ducked = false) {
	std::vector<deluge_synth_rule::Element> all;
	deluge_synth_rule::Rule rule;
	if (!deluge_synth_rule::Reader(sound).read(all)) {
		rule.verdict.why.emplace_back("a sound that can't be read");
		return rule.verdict;
	}
	rule.sound(all, ducked);
	return rule.verdict;
}

} // namespace bounce
