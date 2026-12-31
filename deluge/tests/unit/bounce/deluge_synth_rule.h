// Whether another developer's plugin, DelugeSynth (deluge-vst), plays a track's sound as DeluQ does (Dex 97qr2sfg): then an export to Ableton Live can
// have the track as notes with that plugin on it, else as audio. For the Deluge's own synths; DeluQ's hosted ones have a plugin of their own.
//
// That plugin has the engine of the Deluge's firmware 1.3. It reads a setting that it doesn't know without a word and plays something else. So this is a list
// of what sounds the same there, and all that isn't in the list is audio. Each feature was held against DeluQ's own render on 2026-12-31, but
// that of settings of a kind one stands for the others: the decay of envelope 1 for those of 2 to 4, oscillator 1's for 2's.
//
// The rule reads the text of a sound: a preset's <sound>, or a song's <sound> with the clip's <soundParams> and <arpeggiator> after it.
// It knows nothing of the engine, takes no lock and can run on any thread. It says nothing about the notes, or about samples too large for a set.
#pragma once
#include <algorithm>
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
	std::vector<std::string> why;     ///< What stands against notes, each a sentence's end after "since": "its lowpass gate". Empty: notes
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
			size_t const at = left_.find('<');
			if (at == std::string_view::npos) {
				return true;
			}
			left_.remove_prefix(at);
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
			if (end == std::string_view::npos) {
				return false;
			}
			here.attributes[std::move(name)] = left_.substr(1, end - 1);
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
				if (word() != here.name || !skipPast(">")) {
					return false;
				}
				break;
			}
			Element one;
			if (!element(one, depth + 1)) {
				return false;
			}
			if (one.inside.empty() && one.attributes.size() == 1 && one.attributes.contains("")) {
				here.attributes[one.name] = one.attributes.begin()->second;
			}
			else {
				here.inside.push_back(std::move(one));
			}
		}
		size_t const from = value.find_first_not_of(kSpace);
		if (here.inside.empty() && here.attributes.empty() && from != std::string::npos) {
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
			if (one.name == "sound") {
				sound = &one;
			}
			else if (one.name == "soundParams") {
				params = &one;
			}
			else if (one.name == "arpeggiator") {
				arpeggiator = &one;
			}
			else {
				unknown(one.name);
			}
		}
		if (sound == nullptr) {
			against("its sound can't be read");
			return;
		}
		// A clip's own come before the preset's.
		params = params != nullptr ? params : sound->child("defaultParams");
		arpeggiator = arpeggiator != nullptr ? arpeggiator : sound->child("arpeggiator");
		if (params == nullptr) {
			against("its sound can't be read");
			return;
		}
		parameters(*params);
		cables(*params, ducked);
		head(*sound, *params);
		if (!zero((*sound)["sideChainSend"]) && (isMovedBy("compressor") || isMovedBy("sidechain"))) {
			against("it ducks itself"); // The plugin makes hits in time with the song for that, too
		}
		for (Element const& part : sound->inside) {
			partOf(part);
		}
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
	void unknown(std::string const& name) { against("a setting nobody has compared (" + name + ")"); }
	/// Each attribute of the element is one of these.
	void only(Element const& element, Words known) {
		for (auto const& [name, value] : element.attributes) {
			if (!isOneOf(name, known)) {
				unknown(name);
			}
		}
	}
	static bool off(std::string_view value) { return value.empty() || value == kOff; }
	static bool zero(std::string_view value) { return value.empty() || value.find_first_not_of(value.starts_with("0x") ? "0x" : "0") == std::string_view::npos; }

	/// All of the sound's own attributes.
	void head(Element const& sound, Element const& params) {
		for (auto const& [name, value] : sound.attributes) {
			if (name.starts_with("hosted")) {
				against("it is one of DeluQ's own synths");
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
				// 1.3 has the older distortion alone. While nothing distorts they are one.
				bool const distorts = !zero(sound["clippingAmount"]) || !off(params["saturation"]) || !off(params["bitCrush"]) || !off(params["sampleRateReduction"]);
				if (value != "legacy" && distorts) {
					against("its smooth distortion");
				}
			}
			else if (name == "stereoWidth") {
				if (!zero(value)) {
					against("its stereo width");
				}
			}
			else if (!isOneOf(name, {"name", "path", "presetName", "presetFolder", "presetSlot", "presetSubSlot", "firmwareVersion", "earliestCompatibleFirmware", "defaultVelocity",
			                         "isArmedForRecording", "isMutedInArrangement", "isSoloingInArrangement", "activeModFunction", "colour", "usbBus", "trackLink", "inputMidiChannel", "inputMPEZone",
			                         "voicePriority", "sideChainSend", "transpose", "cents", "clippingAmount", "maxVoices"})) {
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
		else if (name.starts_with("lfo") && name.size() == 4) {
			lfo(part);
		}
		else if (name.starts_with("envelope") && name.ends_with("Settings")) {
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
		else if (!isOneOf(name, {"defaultParams", "arpeggiator", "sidechain", "compressor", "stutter", "midiKnobs", "modKnobs", "midiOutput", "midiInput"})) {
			unknown(name);
		}
	}

	void oscillator(Element const& osc) {
		std::string_view const type = osc["type"];
		allow(type, {"", "sine", "triangle", "square", "analogSquare", "saw", "analogSaw", "dx7", "sample", "wavetable"}, "its oscillator (" + std::string(type) + ")");
		only(osc, {"type", "transpose", "cents", "retrigPhase", "oscillatorSync", "dx7patch", "dx7enginemode", "dx7randomdetune", "loopMode", "loopCrossfadeMs", "reversed", "timeStretchEnable",
		           "timeStretchAmount", "linearInterpolation", "fileName"});
		if (type == "dx7" && (!zero(osc["dx7randomdetune"]) || !isOneOf(osc["dx7enginemode"], {"", "0", "1"}))) {
			against("its DX7 engine's settings"); // Not compared
		}
		if (type == "sample") {
			allow(osc["loopMode"], {"", "0", "1", "2"}, "how its sample repeats");
			if (!zero(osc["loopCrossfadeMs"])) {
				against("its sample's crossfade");
			}
			if (!zero(osc["timeStretchEnable"])) {
				against("its sample's time stretching");
			}
		}
		if (type == "sample" || type == "wavetable") {
			file(osc);
			for (Element const& part : osc.inside) {
				range(part);
			}
		}
	}
	void range(Element const& part) {
		if (part.name == "zone") {
			only(part, {"startSamplePos", "endSamplePos", "startLoopPos", "endLoopPos", "startMilliseconds", "endMilliseconds", "startSeconds", "endSeconds"});
		}
		else if (isOneOf(part.name, {"sampleRanges", "wavetableRanges", "sampleRange", "wavetableRange"})) {
			only(part, {"rangeTopNote", "transpose", "cents", "fileName"});
			file(part);
			for (Element const& one : part.inside) {
				range(one);
			}
		}
		else {
			against("samples of its that take turns");
		}
	}
	void file(Element const& of) {
		std::string const name(of["fileName"]);
		if (!name.empty() && std::find(verdict.samples.begin(), verdict.samples.end(), name) == verdict.samples.end()) {
			verdict.samples.push_back(name);
		}
	}

	void lfo(Element const& part) {
		only(part, {"type", "syncLevel", "syncType", "warbleVersion"});
		if (!isMovedBy(part.name)) {
			return; // It moves nothing
		}
		std::string_view const type = part["type"];
		if (isOneOf(type, {"sah", "rwalk", "warbler"})) {
			against("an LFO that moves by chance");
		}
		else {
			allow(type, {"triangle", "sine", "square", "saw"}, "an LFO's shape");
		}
		// The voices' own LFOs start with the note. The other two are elsewhere in their sweep there.
		if (isOneOf(part.name, {"lfo1", "lfo3"}) && !zero(part["syncLevel"])) {
			against("an LFO in time with the song");
		}
	}

	void parameters(Element const& params) {
		for (auto const& [name, value] : params.attributes) {
			known(name, value);
		}
		for (Element const& part : params.inside) {
			if (part.name.starts_with("envelope") && part.name.size() == 9) {
				only(part, {"attack", "decay", "sustain", "release"});
			}
			else if (part.name == "equalizer") {
				only(part, {"bass", "treble", "bassFrequency", "trebleFrequency"});
			}
			else if (part.name != "patchCables") {
				unknown(part.name);
			}
			for (auto const& [name, value] : part.attributes) {
				still(value);
			}
		}
		if (!off(params["sampleRateReduction"])) {
			against("its lowered sample rate");
		}
	}
	void known(std::string const& name, std::string_view value) {
		if (!isOneOf(name, {"portamento", "compressorShape", "oscAVolume", "oscAPulseWidth", "oscAWavetablePosition", "oscBVolume", "oscBPulseWidth", "oscBWavetablePosition", "noiseVolume",
		                    "volume", "pan", "lpfFrequency", "lpfResonance", "lpfMorph", "hpfFrequency", "hpfResonance", "hpfMorph", "waveFold", "lfo1Rate", "lfo2Rate", "lfo3Rate", "lfo4Rate",
		                    "modulator1Amount", "modulator1Feedback", "modulator2Amount", "modulator2Feedback", "modulator1PulseWidth", "modulator2PulseWidth", "carrier1Feedback", "carrier2Feedback",
		                    "pitchAdjust", "oscAPitchAdjust", "oscBPitchAdjust", "mod1PitchAdjust", "mod2PitchAdjust", "modFXRate", "modFXDepth", "modFXOffset", "modFXFeedback", "delayRate",
		                    "delayFeedback", "reverbAmount", "stutterRate", "sampleRateReduction", "bitCrush", "compressorThreshold", "saturation", "arpeggiatorRate", "arpeggiatorGate",
		                    "noteProbability", "bassProbability", "swapProbability", "glideProbability", "reverseProbability", "chordProbability", "ratchetProbability", "ratchetAmount",
		                    "sequenceLength", "chordPolyphony", "rhythm", "spreadVelocity", "spreadGate", "spreadOctave"})
		    && !(name.starts_with("hostedControl") && zero(value))) {
			unknown(name);
		}
		still(value);
	}
	/// A song has what a parameter does in the clip after its value.
	void still(std::string_view value) {
		if (value.starts_with("0x") && value.size() > 10) {
			against("a setting of its that moves in the clip");
		}
	}

	void cables(Element const& params, bool ducked) {
		Element const* const all = params.child("patchCables");
		for (Element const& cable : all != nullptr ? all->inside : std::vector<Element>()) {
			this->cable(cable, ducked);
		}
	}
	void cable(Element const& cable, bool ducked) {
		if (cable.name != "patchCable") {
			unknown(cable.name);
			return;
		}
		only(cable, {"source", "destination", "polarity", "amount", "rangeAdjustable"});
		still(cable["amount"]);
		Element const* const depth = cable.child("depthControlledBy");
		if (zero(cable["amount"]) && depth == nullptr) {
			return;
		}
		std::string_view const source = cable["source"];
		if (source == "random") {
			against("a setting of its that is another by chance with each note");
		}
		else if (source == "compressor" || source == "sidechain") {
			if (ducked) {
				against("other tracks duck it");
			}
		}
		else {
			allow(source, {"velocity", "note", "envelope1", "envelope2", "envelope3", "envelope4", "lfo1", "lfo2", "lfo3", "lfo4", "aftertouch", "x", "y"}, "what moves its settings");
		}
		sources_.emplace_back(source);
		std::string_view const to = cable["destination"];
		moved_.emplace_back(to);
		if (to == "reverbAmount") {
			against("its reverb send moves"); // Live's send stands still
		}
		allow(to, {"", "reverbAmount", "volumePostFX", "volumePostReverbSend", "volume", "pan", "pitch", "oscAVolume", "oscBVolume", "noiseVolume", "oscAPhaseWidth", "oscBPhaseWidth",
		           "oscAWavetablePosition", "oscBWavetablePosition", "oscAPitch", "oscBPitch", "modulator1Volume", "modulator2Volume", "modulator1Pitch", "modulator2Pitch", "modulator1Feedback",
		           "modulator2Feedback", "carrier1Feedback", "carrier2Feedback", "lpfFrequency", "lpfResonance", "lpfMorph", "hpfFrequency", "hpfResonance", "hpfMorph", "waveFold", "delayRate",
		           "delayFeedback", "modFXRate", "modFXDepth", "arpRate", "lfo1Rate", "lfo2Rate", "lfo3Rate", "lfo4Rate", "env1Attack", "env2Attack", "env3Attack", "env4Attack", "env1Decay",
		           "env2Decay", "env3Decay", "env4Decay", "env1Sustain", "env2Sustain", "env3Sustain", "env4Sustain", "env1Release", "env2Release", "env3Release", "env4Release"},
		      "a setting that is moved there (" + std::string(to) + ")");
		for (Element const& one : depth != nullptr ? depth->inside : std::vector<Element>()) {
			this->cable(one, ducked);
		}
	}

	void arpeggio(Element const& arp, Element const& params) {
		// Songs from before 1.1 have the mode alone, as "up" and the like.
		std::string_view const mode = arp["arpMode"].empty() ? arp["mode"] : arp["arpMode"];
		if (mode == "off" || mode.empty()) {
			chance(params, {"noteProbability", "reverseProbability"});
			return;
		}
		for (auto const& [name, value] : arp.attributes) {
			bool const locked = name.starts_with("lastLocked") || (name.starts_with("locke") && name.ends_with("Array")); // Read with randomizerLock alone
			if (!locked
			    && !isOneOf(name, {"mode", "arpMode", "syncLevel", "syncType", "numOctaves", "chordType", "noteMode", "octaveMode", "mpeVelocity", "stepRepeat", "randomizerLock", "kitArp", "notePattern",
			                       "gate", "rate", "noteProbability", "bassProbability", "swapProbability", "glideProbability", "reverseProbability", "chordProbability", "ratchetProbability",
			                       "ratchetAmount", "sequenceLength", "chordPolyphony", "rhythm", "spreadVelocity", "spreadGate", "spreadOctave"})) {
				unknown(name);
			}
		}
		allow(mode, {"arp", "up", "down", "both"}, "its arpeggiator's mode");
		allow(arp["noteMode"], {"", "up", "down", "upDown", "asPlayed", "pattern"}, "the order of its arpeggiator's notes");
		allow(arp["octaveMode"], {"", "up", "down", "upDown", "alt"}, "the order of its arpeggiator's octaves");
		if (arp["noteMode"] == "pattern" && arp["notePattern"].empty()) {
			against("its arpeggiator's pattern, made anew each time it is loaded");
		}
		if (zero(arp["syncLevel"])) {
			against("its arpeggiator, which isn't in time with the song"); // Its steps drift apart
		}
		if (!zero(arp["randomizerLock"])) {
			against("its arpeggiator plays by chance");
		}
		chance(params, {"noteProbability", "bassProbability", "swapProbability", "glideProbability", "reverseProbability", "chordProbability", "ratchetProbability", "spreadVelocity", "spreadGate", "spreadOctave"});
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
};

} // namespace deluge_synth_rule

/// Of a sound in the firmware's own text. `ducked`: another track of the song sends to the sidechain.
inline DelugeSynthVerdict delugeSynthPlays(std::string_view sound, bool ducked = false) {
	std::vector<deluge_synth_rule::Element> all;
	deluge_synth_rule::Rule rule;
	if (!deluge_synth_rule::Reader(sound).read(all)) {
		rule.verdict.why.emplace_back("its sound can't be read");
		return rule.verdict;
	}
	rule.sound(all, ducked);
	return rule.verdict;
}

} // namespace bounce
