/* SPDX-License-Identifier: GPL-3.0-or-later */
// Whether a song, kit, synth or MIDI preset file was damaged in the middle: a card that has lost a sector, or a copy that
// went wrong, leaves a stretch of zeros or of something else in it, and its start and end as they were. The firmware reads
// such a file without a word: what it can't make out it skips, with every track after it perhaps. For the loading of songs
// and presets (engine patch 0092), after the look at the file's end (cut_off.h).
//
// One rule comes first: no file that the firmware has saved, and none that it reads soundly, may be told as damaged. Where
// that and the catching of damage collide, the file passes. So this is told, once the outermost element has begun:
// - a zero byte: the firmware's writer can't write one;
// - in XML, elements closed out of step: a closing tag too few or too many, so that what follows is read as part of
//   something else. A closing tag that only has the wrong name is as good as the right one, to the reader too;
// - in a field that holds hexadecimal data, such as the notes, a value that starts so (0x) and has something else in it;
//   in one that holds a number or a word of the firmware's own, as syncLevel, a value with = < or > in it; and behind either a stray quote. The fields are listed by name (field_names): any other may be a text;
// - in JSON, brackets that don't match, or a letter or digit right behind a text;
// - an outermost element that isn't closed.
//
// And this passes: a name with quotes in it, which the firmware writes as it is, and reads back cut short, so that all that
// follows in its tag is let pass too, and if that tag's end isn't sure, how the elements close as well; any spacing, unknown
// elements, attributes and texts of any length, comments, zeros before the outermost element or in a comment, whatever
// follows it, commas missing or too many. One known file lacks a closing tag, a kit on the card that Deluges came with
// (kitThatLacksOne()).
//
// What can't be told is damage that leaves a text the reader can follow: one digit for another, attributes gone from the
// middle of a tag, elements gone with their closing tags, or a sector of a song that happens to fit.
//
// Plain C++ with no firmware.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" {
#if __has_include("fatfs/ff.h")
#include "fatfs/ff.h"
#else
#include "ff.h"
#endif
}

namespace hosted {

namespace field_names {
constexpr uint32_t kNoHash = 2166136261U; // FNV-1a
constexpr uint32_t hashOf(std::string_view name) {
	uint32_t hash = kNoHash;
	for (char const c : name) {
		hash = (hash ^ static_cast<uint8_t>(c)) * 16777619U;
	}
	return hash;
}
/// The fields that hold hexadecimal data behind 0x: the notes, the arrangement, and the params, which may be automated.
/// Attributes now, elements in old firmware's files.
constexpr auto kHexFields = [] {
	std::array hashes{
	    hashOf("noteData"), hashOf("noteDataWithLift"), hashOf("noteDataWithSplitProb"), hashOf("noteAnchors"),
	    hashOf("noteLocks"), hashOf("clipInstances"), hashOf("volume"), hashOf("pan"), hashOf("reverbAmount"),
	    hashOf("amount"), hashOf("oscAVolume"), hashOf("oscBVolume"), hashOf("noiseVolume"), hashOf("oscAPulseWidth"),
	    hashOf("oscBPulseWidth"), hashOf("oscAWavetablePosition"), hashOf("oscBWavetablePosition"),
	    hashOf("lpfFrequency"), hashOf("lpfResonance"), hashOf("lpfMorph"), hashOf("hpfFrequency"),
	    hashOf("hpfResonance"), hashOf("hpfMorph"), hashOf("frequency"), hashOf("resonance"), hashOf("attack"),
	    hashOf("decay"), hashOf("sustain"), hashOf("release"), hashOf("lfo1Rate"), hashOf("lfo2Rate"),
	    hashOf("lfo3Rate"), hashOf("lfo4Rate"), hashOf("modulator1Amount"), hashOf("modulator1Feedback"),
	    hashOf("modulator2Amount"), hashOf("modulator2Feedback"), hashOf("carrier1Feedback"),
	    hashOf("carrier2Feedback"), hashOf("pitchAdjust"), hashOf("oscAPitchAdjust"), hashOf("oscBPitchAdjust"),
	    hashOf("mod1PitchAdjust"), hashOf("mod2PitchAdjust"), hashOf("modFXRate"), hashOf("modFXDepth"),
	    hashOf("modFXOffset"), hashOf("modFXFeedback"), hashOf("delayRate"), hashOf("delayFeedback"),
	    hashOf("arpeggiatorRate"), hashOf("arpeggiatorGate"), hashOf("stutterRate"), hashOf("sampleRateReduction"),
	    hashOf("bitCrush"), hashOf("waveFold"), hashOf("portamento"), hashOf("compressorShape"),
	    hashOf("compressorThreshold"), hashOf("bass"), hashOf("treble"), hashOf("bassFrequency"),
	    hashOf("trebleFrequency"), hashOf("hostedControl1"), hashOf("hostedControl2"), hashOf("hostedControl3"),
	    hashOf("hostedControl4"), hashOf("hostedControl5"), hashOf("hostedControl6"), hashOf("hostedControl7"),
	    hashOf("hostedControl8"), hashOf("reverseProbability"), hashOf("ratchetProbability"),
	    hashOf("glideProbability"), hashOf("chordProbability"), hashOf("bassProbability"), hashOf("swapProbability"),
	    hashOf("noteProbability"), hashOf("sequenceLength"), hashOf("chordPolyphony"), hashOf("spreadVelocity"),
	    hashOf("spreadOctave"), hashOf("spreadGate"), hashOf("ratchetAmount"), hashOf("rhythm"), hashOf("saturation"),
	    hashOf("modulator1PulseWidth"), hashOf("modulator2PulseWidth"), hashOf("sidechainCompressorVolume"),
	    hashOf("sidechainCompressorShape")};
	std::sort(hashes.begin(), hashes.end());
	return hashes;
}();
/// Attributes that the firmware writes numbers, hexadecimal or not, or its own few words to, and whose names no other program
/// has a use for.
constexpr auto kPlainFields = [] {
	std::array hashes{
	    hashOf("controlsParam"), hashOf("syncLevel"), hashOf("syncType"), hashOf("amountLayered"),
	    hashOf("reverbAmount"), hashOf("sampleRateReduction"), hashOf("modFXDepth"), hashOf("lpfFrequency"),
	    hashOf("lpfResonance"), hashOf("hpfFrequency"), hashOf("hpfResonance"), hashOf("stutterRate"),
	    hashOf("modFXOffset"), hashOf("modFXFeedback"), hashOf("modFXRate"), hashOf("delayFeedback"),
	    hashOf("delayRate"), hashOf("compressorShape"), hashOf("sequenceLength"), hashOf("oscAVolume"),
	    hashOf("oscBVolume"), hashOf("noiseVolume"), hashOf("carrier1Feedback"), hashOf("carrier2Feedback"),
	    hashOf("compressorThreshold"), hashOf("lpfMorph"), hashOf("hpfMorph"), hashOf("noteData"),
	    hashOf("ratchetAmount"), hashOf("ratchetProbability"), hashOf("lfo2Rate"), hashOf("lfo1Rate"),
	    hashOf("modulator1Feedback"), hashOf("modulator2Feedback"), hashOf("patchAmountFromSource"),
	    hashOf("oscAWavetablePosition"), hashOf("oscBWavetablePosition"), hashOf("waveFold"), hashOf("chordPolyphony"),
	    hashOf("noteProbability"), hashOf("reverseProbability"), hashOf("bassProbability"), hashOf("swapProbability"),
	    hashOf("glideProbability"), hashOf("chordProbability"), hashOf("spreadGate"), hashOf("spreadOctave"),
	    hashOf("spreadVelocity"), hashOf("pingPong"), hashOf("lfo4Rate"), hashOf("lfo3Rate"), hashOf("colourOffset"),
	    hashOf("drumIndex"), hashOf("bassFreq"), hashOf("trebleFreq"), hashOf("bitcrushAmount"), hashOf("arpGate"),
	    hashOf("arpRate"), hashOf("numRepeats"), hashOf("startSamplePos"), hashOf("endSamplePos"),
	    hashOf("modulator1Volume"), hashOf("modulator2Volume"), hashOf("env1Sustain"), hashOf("env2Sustain"),
	    hashOf("env3Sustain"), hashOf("env4Sustain"), hashOf("oscAPhaseWidth"), hashOf("oscBPhaseWidth"),
	    hashOf("oscAPitch"), hashOf("oscBPitch"), hashOf("modulator1Pitch"), hashOf("modulator2Pitch"),
	    hashOf("env1Attack"), hashOf("env2Attack"), hashOf("env3Attack"), hashOf("env4Attack"), hashOf("env1Decay"),
	    hashOf("env2Decay"), hashOf("env3Decay"), hashOf("env4Decay"), hashOf("env1Release"), hashOf("env2Release"),
	    hashOf("env3Release"), hashOf("env4Release"), hashOf("volumePostFX"), hashOf("volumePostReverbSend"),
	    hashOf("modulator1PulseWidth"), hashOf("modulator2PulseWidth"), hashOf("retrigPhase"), hashOf("numOctaves"),
	    hashOf("noteDataWithSplitProb"), hashOf("lpfMode"), hashOf("arpMode"), hashOf("modFXType"), hashOf("noteMode"),
	    hashOf("octaveMode"), hashOf("mpeVelocity"), hashOf("loopMode"), hashOf("timeStretchEnable"),
	    hashOf("timeStretchAmount"), hashOf("polyphonic"), hashOf("voicePriority"), hashOf("bitCrush"),
	    hashOf("compHPF"), hashOf("compBlend"), hashOf("hpfMode"), hashOf("filterRoute"), hashOf("bassFrequency"),
	    hashOf("trebleFrequency"), hashOf("arpeggiatorRate"), hashOf("modulator1Amount"), hashOf("modulator2Amount"),
	    hashOf("arpeggiatorGate"), hashOf("oscAPulseWidth"), hashOf("oscBPulseWidth"), hashOf("maxVoices"),
	    hashOf("chordType"), hashOf("randomizerLock"), hashOf("kitArp"), hashOf("lastLockedNoteProb"),
	    hashOf("lockedNoteProbArray"), hashOf("lastLockedBassProb"), hashOf("lockedBassProbArray"),
	    hashOf("lastLockedSwapProb"), hashOf("lockedSwapProbArray"), hashOf("lastLockedGlideProb"),
	    hashOf("lockedGlideProbArray"), hashOf("lastLockedReverseProb"), hashOf("lockedReverseProbArray"),
	    hashOf("lastLockedChordProb"), hashOf("lockedChordProbArray"), hashOf("lastLockedRatchetProb"),
	    hashOf("lockedRatchetProbArray"), hashOf("lastLockedVelocitySpread"), hashOf("lockedVelocitySpreadArray"),
	    hashOf("lastLockedGateSpread"), hashOf("lockedGateSpreadArray"), hashOf("lastLockedOctaveSpread"),
	    hashOf("lockedOctaveSpreadArray"), hashOf("notePattern"), hashOf("isArmedForRecording"), hashOf("stepRepeat"),
	    hashOf("noteForDrum"), hashOf("distortionMode"), hashOf("isPlaying"), hashOf("isSoloing"),
	    hashOf("rangeTopNote"), hashOf("inKeyMode"), hashOf("yScroll"), hashOf("yScrollKeyboard"),
	    hashOf("drumsScrollOffset"), hashOf("keyboardLayout"), hashOf("keyboardRowInterval"),
	    hashOf("inKeyScrollOffset"), hashOf("inKeyRowInterval"), hashOf("drumsZoomLevel"), hashOf("noteDataWithLift"),
	    hashOf("activeModFunction"), hashOf("defaultVelocity"), hashOf("beingEdited"), hashOf("hostedSoundRevision"),
	    hashOf("hostedVoices"), hashOf("affectEntire"), hashOf("clipInstances"), hashOf("trackLink"),
	    hashOf("sidechainCompressorVolume"), hashOf("pitchAdjust"), hashOf("modFXCurrentParam"),
	    hashOf("currentFilterType"), hashOf("toModulator1"), hashOf("sidechainCompressorShape"),
	    hashOf("patchAmountFromSecondSource"), hashOf("xZoom"), hashOf("yScrollSongView"),
	    hashOf("yScrollArrangementView"), hashOf("timePerTimerTick"), hashOf("timerTickFraction"),
	    hashOf("inputTickMagnitude"), hashOf("swingAmount"), hashOf("swingInterval"), hashOf("xScroll"),
	    hashOf("roomSize"), hashOf("xZoomArrangementView"), hashOf("rootNote"), hashOf("arrangementAutoScrollOn"),
	    hashOf("xScrollArrangementView"), hashOf("previewNumPads"), hashOf("songGridScrollX"),
	    hashOf("songGridScrollY"), hashOf("sessionLayout"), hashOf("sideChainSend"), hashOf("ccNumber"),
	    hashOf("clippingAmount"), hashOf("drumsEdgeSize"), hashOf("loopSong"), hashOf("hostedControl1"),
	    hashOf("midiChannel"), hashOf("startLoopPos"), hashOf("hostedControl4"), hashOf("oscillatorSync"),
	    hashOf("pitchSpeedIndependent"), hashOf("overdubsShouldCloneAudioTrack"), hashOf("endLoopPos"),
	    hashOf("inputChannel"), hashOf("chokeGroup"), hashOf("inArrangementView"), hashOf("instrumentPresetSlot"),
	    hashOf("instrumentPresetSubSlot"), hashOf("outputRecordingIndex"), hashOf("crossScreenEditLevel"),
	    hashOf("noteAnchors"), hashOf("noteLocks"), hashOf("oscAPitchAdjust"), hashOf("oscBPitchAdjust"),
	    hashOf("mod1PitchAdjust"), hashOf("mod2PitchAdjust"), hashOf("hostedControl2"), hashOf("hostedControl3"),
	    hashOf("hostedControl5"), hashOf("hostedControl6"), hashOf("hostedControl7"), hashOf("hostedControl8")};
	std::sort(hashes.begin(), hashes.end());
	return hashes;
}();
/// And the same with names that could mean anything in an element the firmware doesn't know, but not in these.
constexpr std::array kPlainInOwn{hashOf("source"), hashOf("destination"), hashOf("polarity"), hashOf("type"), hashOf("y"),
                                 hashOf("num"), hashOf("detune"), hashOf("spread"), hashOf("transpose"), hashOf("cents"),
                                 hashOf("reversed"), hashOf("length"), hashOf("section")};
constexpr std::array kOwnElements{hashOf("patchCable"), hashOf("osc1"), hashOf("osc2"), hashOf("lfo1"),
                                  hashOf("lfo2"), hashOf("lfo3"), hashOf("lfo4"), hashOf("noteRow"),
                                  hashOf("unison"), hashOf("instrumentClip"), hashOf("audioClip"), hashOf("sampleRange")};
/// Attributes that this firmware writes names to, as they are (Serializer::writeAttribute()). Besides these the labels of a
/// MIDI device's controllers, whose attributes are called by their numbers.
constexpr std::array kTextFields{
    hashOf("name"), hashOf("clipName"), hashOf("trackName"), hashOf("presetName"), hashOf("presetFolder"),
    hashOf("instrumentPresetName"), hashOf("instrumentPresetFolder"), hashOf("fileName"), hashOf("filePath"),
    hashOf("path"), hashOf("hostedEngine"), hashOf("hostedRecord")};
} // namespace field_names

class DamagedText {
public:
	enum class Fault : uint8_t { none, zero, attribute, outOfStep, bracket, hexValue, plainValue, notClosed };

	/// The next piece of the text.
	void feed(std::string_view piece) {
		char const* at = piece.data();
		char const* const end = at + piece.size();
		while (at != end && !over()) {
			if (tagEnded_) {
				tagEnded_ = false;
				// The firmware goes to a new line then. If not, the tag may go on, as with the name a" /> b
				unsure_ = unsure_ || (*at != '\n' && *at != '\r');
			}
			// Most of a song is long values, names and line starts, which need no more than counting
			switch (state_) {
			case State::value:
			case State::text:
			case State::string: {
				if (length_ == 0) {
					first_ = *at;
				}
				char const* const from = at;
				while (at != end && is(*at, kHex)) {
					if (state_ == State::string && length_ + (at - from) < kLongestField) {
						name_ = (name_ ^ static_cast<uint8_t>(*at)) * 16777619U;
					}
					at++;
				}
				length_ += at - from;
				break;
			}
			case State::tagName:
			case State::attributeName:
			case State::closingName:
				while (at != end && !is(*at, kNoName)) {
					nameGoesOn(*at++);
				}
				break;
			default:
				break;
			}
			if (state_ == State::inTag || state_ == State::text) {
				while (at != end && is(*at, kBlank)) {
					at++;
					length_++;
				}
			}
			if (at != end) {
				take(*at++);
			}
		}
	}
	/// Whether the rest needn't be fed: it is damaged, or its outermost element is closed.
	[[nodiscard]] bool over() const { return fault_ != Fault::none || state_ == State::done; }
	/// What is wrong with the text, once all of it was fed.
	[[nodiscard]] Fault fault() const {
		bool const open = begun_ && !unsure_ && state_ != State::done && state_ != State::pastOnlyOne;
		return fault_ == Fault::none && open ? Fault::notClosed : fault_;
	}

private:
	static constexpr uint32_t kLongestField = 32; ///< Of a name in JSON that matters
	static constexpr int kDeepest = 64; ///< Below this the names aren't kept, only the depth. A song is 10 deep

	enum class State : uint8_t {
		start,
		done,
		pastOnlyOne, ///< The outermost element closed itself: <kit />
		// XML
		text,
		tagBegins,
		tagName,
		closingName,
		closingRest,
		inTag,
		slash,
		attributeName,
		pastName,
		pastEquals,
		value,
		loose,        ///< Behind a stray quote, until the tag ends
		looseBracket, ///< Behind a > there
		instruction,
		comment,
		// JSON
		json,
		string,
		escaped,
		pastString,
		pastText, ///< That, and a blank
	};

	static constexpr uint8_t kHex = 1;
	static constexpr uint8_t kBlank = 2;
	static constexpr uint8_t kNoName = 4; ///< What ends the name of an element or attribute, or matters in it
	static constexpr std::array<uint8_t, 256> kKinds = [] {
		std::array<uint8_t, 256> kinds{};
		for (char const c : std::string_view("0123456789ABCDEFabcdef")) {
			kinds[static_cast<uint8_t>(c)] = kHex;
		}
		for (char const c : std::string_view(" \t\r\n")) {
			kinds[static_cast<uint8_t>(c)] = kBlank | kNoName;
		}
		for (char const c : std::string_view("<>/=\"\0", 6)) {
			kinds[static_cast<uint8_t>(c)] = kNoName;
		}
		return kinds;
	}();
	static bool is(char c, uint8_t kind) { return (kKinds[static_cast<uint8_t>(c)] & kind) != 0; }
	static bool blank(char c) { return is(c, kBlank); }

	static constexpr uint32_t hashOf(std::string_view name) { return field_names::hashOf(name); }
	static bool holdsHex(uint32_t name) {
		using field_names::kHexFields;
		return std::binary_search(kHexFields.begin(), kHexFields.end(), name);
	}
	[[nodiscard]] bool isPlain(uint32_t name) const {
		using namespace field_names;
		auto const in = [](auto const& names, uint32_t which) {
			return std::find(names.begin(), names.end(), which) != names.end();
		};
		return std::binary_search(kPlainFields.begin(), kPlainFields.end(), name)
		       || (in(kPlainInOwn, name) && in(kOwnElements, element_));
	}
	/// Whether the attribute whose name was just read is one of a name's.
	[[nodiscard]] bool holdsText() const {
		using field_names::kTextFields;
		return onlyDigits_ || std::find(kTextFields.begin(), kTextFields.end(), name_) != kTextFields.end();
	}
	static bool outermost(uint32_t name) {
		return name == hashOf("song") || name == hashOf("kit") || name == hashOf("sound") || name == hashOf("synth")
		       || name == hashOf("midi");
	}

	void wrong(Fault fault) { fault_ = fault; }

	void take(char c) {
		if (c == 0 && begun_ && state_ != State::comment && state_ != State::instruction && state_ != State::pastOnlyOne) {
			return wrong(Fault::zero);
		}
		if (state_ == State::comment) {
			comment(c);
		}
		else if (state_ >= State::json) {
			json(c);
		}
		else {
			xml(c);
		}
	}

	void nameBegins() {
		name_ = field_names::kNoHash;
		quoteInName_ = false;
		onlyDigits_ = true;
		length_ = 0;
	}
	void nameGoesOn(char c) {
		name_ = (name_ ^ static_cast<uint8_t>(c)) * 16777619U;
		quoteInName_ = quoteInName_ || c == '"';
		onlyDigits_ = onlyDigits_ && c >= '0' && c <= '9';
		length_++;
	}

	/// The value or text of this field begins.
	void valueBegins(uint32_t field) {
		field_ = field;
		length_ = 0;
		hex_ = false;
		onlyHex_ = true;
		markup_ = bracketInValue_ = false;
	}
	void valueGoesOn(char c) {
		if (length_ == 1 && c == 'x' && first_ == '0') {
			hex_ = true;
		}
		else if (!is(c, kBlank | kHex)) {
			onlyHex_ = false;
			bracketInValue_ = bracketInValue_ || c == '<' || c == '>';
			markup_ = markup_ || bracketInValue_ || c == '=';
		}
		length_++;
	}
	void valueEnds() {
		if (hex_ && !onlyHex_ && !unsure_ && holdsHex(field_)) {
			wrong(Fault::hexValue);
		}
		if (markup_ && state_ != State::text && isPlain(field_)) {
			wrong(Fault::plainValue);
		}
	}
	/// The value just read is one that no quote can be in.
	[[nodiscard]] bool noText() const { return (hex_ && holdsHex(field_)) || isPlain(field_); }

	void text(uint32_t field = 0) {
		state_ = State::text;
		valueBegins(field);
	}
	void opened() {
		if (depth_ == 0 && outermost(element_)) {
			kit_ = element_ == hashOf("kit");
		}
		if (depth_ < kDeepest) {
			names_[depth_] = element_;
			outOfStep_[depth_] = false;
		}
		depth_++;
		knobs_ = element_ == hashOf("modKnobs") ? 0 : knobs_;
		tagEnded_ = textBefore_;
		text(element_);
	}
	void closedItself() {
		tagEnded_ = textBefore_;
		if (depth_ == 0 && outermost(element_)) {
			state_ = State::pastOnlyOne;
			only_ = element_;
			found_ = 0;
			nameBegins();
			return;
		}
		text();
	}
	/// The kit on the card that Deluges came with that lacks </modKnobs> in one of its drums. From firmware so old that it
	/// doesn't say its version, and with all 16 knobs before.
	[[nodiscard]] bool kitThatLacksOne() const {
		return kit_ && !version_ && !lacksOne_ && depth_ == 4 && names_[1] == hashOf("soundSources")
		       && names_[2] == hashOf("sound") && names_[3] == hashOf("modKnobs") && knobs_ == 16 && !outOfStep_[3] && name_ == names_[2];
	}
	/// The firmware's reader counts, and doesn't look at the names: with one wrong all is in step. But if the element around
	/// it is closed by another's name too, a closing tag is missing, or there is one too many.
	void closed() {
		if (kitThatLacksOne()) {
			lacksOne_ = true;
			depth_--;
		}
		depth_--;
		if (depth_ < 0) {
			depth_ = 0;
			return begun_ && !unsure_ ? wrong(Fault::outOfStep) : text();
		}
		if (depth_ < kDeepest) {
			knobs_ += names_[depth_] == hashOf("modKnob") ? 1 : 0;
			if (names_[depth_] != name_ && !unsure_) {
				if (depth_ == 0 ? begun_ : bool(outOfStep_[depth_])) {
					return wrong(Fault::outOfStep);
				}
				if (depth_ > 0) {
					outOfStep_[depth_ - 1] = true;
				}
			}
		}
		if (begun_ && (unsure_ ? name_ == names_[0] : depth_ == 0)) {
			state_ = State::done;
			return;
		}
		text();
	}

	void xml(char c) {
		switch (state_) {
		case State::start:
			if (c == '{') {
				state_ = State::json;
				begun_ = true;
				return json(c);
			}
			if (c == '<') {
				state_ = State::tagBegins;
			}
			return;
		case State::pastOnlyOne: {
			// What follows it doesn't matter; but if it is closed once more, only damage closed it before
			constexpr std::string_view kCloses = "</";
			if (found_ < kCloses.size()) {
				found_ = c == kCloses[found_] ? found_ + 1 : (c == '<' ? 1 : 0);
				nameBegins();
			}
			else if (is(c, kNoName)) {
				if (name_ == only_ && !unsure_) {
					wrong(Fault::outOfStep);
				}
				found_ = c == '<' ? 1 : 0;
			}
			else {
				nameGoesOn(c);
			}
			return;
		}
		case State::text:
			if (c == '<') {
				valueEnds();
				state_ = State::tagBegins;
				return;
			}
			return valueGoesOn(c);
		case State::tagBegins:
			nameBegins();
			if (c == '/') {
				state_ = State::closingName;
			}
			else if (c == '!') {
				state_ = State::comment;
				comment_ = 0;
			}
			else if (c == '?') {
				state_ = State::instruction;
				questionMark_ = bracket_ = false;
			}
			else if (blank(c) || c == '>' || c == '<') { // a < by itself, in a text
				unsure_ = true;
				if (c != '<') {
					text();
				}
			}
			else {
				state_ = State::tagName;
				nameGoesOn(c);
			}
			return;
		case State::tagName:
			if (!blank(c) && c != '/' && c != '>') {
				return nameGoesOn(c);
			}
			element_ = name_;
			version_ = version_ || element_ == hashOf("firmwareVersion");
			begun_ = begun_ || (depth_ == 0 && outermost(element_));
			valueBegins(0);
			textBefore_ = false;
			state_ = State::inTag;
			return xml(c);
		case State::inTag:
			if (blank(c)) {
				return;
			}
			if (c == '>') {
				return opened();
			}
			if (c == '/') {
				state_ = State::slash;
				return;
			}
			nameBegins();
			state_ = State::attributeName;
			[[fallthrough]];
		case State::attributeName:
			if (c == '=') {
				state_ = State::pastEquals;
			}
			else if (blank(c)) {
				state_ = State::pastName;
			}
			else if (c == '>' || c == '<') {
				notAnAttribute(c);
			}
			else {
				nameGoesOn(c);
			}
			return;
		case State::pastName:
			if (c == '=') {
				state_ = State::pastEquals;
			}
			else if (!blank(c)) {
				notAnAttribute(c);
			}
			return;
		case State::pastEquals:
			if (c == '\'' && textBefore_) { // as in the name a"='b
				notAnAttribute(c);
			}
			else if (c == '"' || c == '\'') {
				quote_ = c;
				isText_ = holdsText();
				version_ = version_ || name_ == hashOf("firmwareVersion");
				state_ = State::value;
				valueBegins(name_);
			}
			else if (!blank(c)) {
				notAnAttribute(c);
			}
			return;
		case State::value:
			if (c == quote_) {
				valueEnds();
				if (!noText()) {
					// With a quote and a = in the name before, this may have run on past the end of the tag
					unsure_ = unsure_ || (textBefore_ && bracketInValue_);
					textBefore_ = textBefore_ || isText_;
				}
				state_ = State::inTag;
				return;
			}
			return valueGoesOn(c);
		case State::loose:
			// A tag ends with > and a new line, as the firmware writes it, or with another right behind
			if (c == '>') {
				state_ = State::looseBracket;
				return;
			}
			unsure_ = unsure_ || c == '<';
			slashBefore_ = c == '/';
			return;
		case State::looseBracket:
			if (c == '\n' || c == '\r' || c == '<') {
				slashBefore_ ? closedItself() : opened();
				tagEnded_ = false; // that is seen
				return xml(c);
			}
			unsure_ = true;
			state_ = State::loose;
			return xml(c);
		case State::slash:
			if (c == '>') {
				closedItself();
			}
			else if (!blank(c)) {
				notAnAttribute(c);
			}
			return;
		case State::closingName:
			if (!blank(c) && c != '>') {
				return nameGoesOn(c);
			}
			state_ = State::closingRest;
			[[fallthrough]];
		case State::closingRest:
			if (c == '>') {
				closed();
			}
			return;
		case State::instruction:
			// Ends with ?>, or, as the firmware's reader has it, with the next > and <
			if (c == '>') {
				if (questionMark_) {
					return text();
				}
				bracket_ = true;
			}
			else if (c == '<' && bracket_) {
				state_ = State::tagBegins;
				return;
			}
			questionMark_ = c == '?';
			return;
		default:
			return;
		}
	}
	/// Something between the attributes that is none: behind a value that is no name, damage, and behind any other perhaps the rest
	/// of a name with a quote in it.
	void notAnAttribute(char c) {
		if (noText() && (quoteInName_ || c == '"' || c == '<')) {
			return wrong(Fault::attribute);
		}
		slashBefore_ = false;
		state_ = State::loose;
		xml(c);
	}

	/// <!-- ends with -->, <![CDATA[ with ]]>, and anything else, as <!DOCTYPE, with >.
	void comment(char c) {
		if (comment_ == 0) {
			ends_ = c == '-' ? '-' : c == '[' ? ']' : 0;
			comment_ = 1;
			run_ = 0;
			opening_ = ends_ == '-' ? 1 : 0; // the second - of <!-- is no part of its end
			return;
		}
		if (opening_ > 0) {
			opening_--;
			return;
		}
		if (c == '>' && (ends_ == 0 || run_ >= 2)) {
			return text();
		}
		run_ = ends_ != 0 && c == ends_ ? run_ + 1 : 0;
	}

	void json(char c) {
		switch (state_) {
		case State::json:
			switch (c) {
			case '"':
				state_ = State::string;
				nameBegins();
				valueBegins(field_);
				return;
			case ',':
				field_ = 0;
				return;
			case '{':
			case '[':
				field_ = 0;
				if (depth_ < kDeepest) {
					names_[depth_] = c;
				}
				depth_++;
				return;
			case '}':
			case ']':
				field_ = 0;
				depth_--;
				if (depth_ < 0 || (depth_ < kDeepest && names_[depth_] != static_cast<uint32_t>(c - 2))) {
					return wrong(Fault::bracket);
				}
				if (depth_ == 0) {
					state_ = State::done;
				}
				return;
			default:
				return;
			}
		case State::string:
			if (c == '\\') {
				state_ = State::escaped;
			}
			else if (c == '"') {
				valueEnds();
				state_ = State::pastString;
			}
			else {
				nameGoesOn(c);
				length_--; // counted as the value's
				valueGoesOn(c);
			}
			return;
		case State::escaped:
			state_ = State::string;
			onlyHex_ = false;
			length_++;
			return;
		case State::pastString:
		case State::pastText:
			if (blank(c)) {
				state_ = State::pastText;
				return;
			}
			// A comma may be missing, but no number or word follows a text at once
			if (state_ == State::pastString && std::string_view(":,}]{[\"").find(c) == std::string_view::npos) {
				return wrong(Fault::bracket);
			}
			field_ = c == ':' ? name_ : 0;
			state_ = State::json;
			return json(c);
		default:
			return;
		}
	}

	State state_ = State::start;
	Fault fault_ = Fault::none;
	bool begun_ = false;  ///< The outermost element was opened
	bool unsure_ = false; ///< Where a tag ended is not sure, so neither is what closes what
	bool version_ = false;
	bool kit_ = false;
	bool lacksOne_ = false; ///< It is the kit that lacks a closing tag, and that was passed
	int knobs_ = 0;         ///< modKnob elements closed since modKnobs was opened
	int depth_ = 0;
	std::array<uint32_t, kDeepest> names_{};   ///< Of the open elements, or the open brackets
	std::array<bool, kDeepest> outOfStep_{};   ///< The last one in it closed by another's name was not made good
	uint32_t name_ = 0;                        ///< The one being read, hashed
	uint32_t element_ = 0;                     ///< The last one opened
	uint32_t only_ = 0;                        ///< The outermost one, closed where it was opened
	size_t found_ = 0;                         ///< Of "</" behind that
	uint32_t field_ = 0;                       ///< Whose value or text is read, or was last
	uint32_t length_ = 0;                      ///< Of the value or name so far
	char first_ = 0;                           ///< Its first character
	char quote_ = 0;
	bool hex_ = false;
	bool onlyHex_ = false;
	bool onlyDigits_ = false; ///< The name is a number
	bool isText_ = false;     ///< The value is a name's, so there may be quotes in it
	bool textBefore_ = false; ///< There was such a value in this tag
	bool tagEnded_ = false;   ///< Such a tag, just now
	bool bracketInValue_ = false;
	bool markup_ = false; ///< There is a =, < or > in the value
	bool quoteInName_ = false;
	bool slashBefore_ = false;
	bool questionMark_ = false;
	bool bracket_ = false;
	char ends_ = 0; ///< A comment's end
	int comment_ = 0;
	int run_ = 0;
	int opening_ = 0;
};

enum class Look : uint8_t { whole, damaged, unreadable };

/// Looks through a file on the card, open for reading, and leaves it where it was. between() is called after each piece, as
/// the firmware's reader does, for the audio. Unreadable: the card reported an error, which the file keeps (f_error()).
template <typename Between>
Look lookThrough(FIL& file, Between&& between) {
	alignas(32) char piece[4096];
	FSIZE_t const was = f_tell(&file);
	DamagedText text;
	if (f_lseek(&file, 0) != FR_OK) {
		return Look::unreadable;
	}
	while (!text.over()) {
		UINT got = 0;
		if (f_read(&file, piece, sizeof piece, &got) != FR_OK) {
			return Look::unreadable;
		}
		if (got == 0) {
			break;
		}
		text.feed({piece, got});
		between();
	}
	if (f_lseek(&file, was) != FR_OK) {
		return Look::unreadable;
	}
	return text.fault() == DamagedText::Fault::none ? Look::whole : Look::damaged;
}

} // namespace hosted
