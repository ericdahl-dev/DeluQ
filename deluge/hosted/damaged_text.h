/* SPDX-License-Identifier: GPL-3.0-or-later */
// Whether a song, kit or synth file was damaged in the middle: a card that has lost a sector, or a copy that went wrong,
// leaves a stretch of zeros or of something else in it, and its start and end as they were. The firmware reads such a file
// without a word: what it can't make out it skips, with every track after it perhaps. For the loading of songs and presets
// (engine patch 0092), after the look at the file's end (cut_off.h).
//
// The whole text is looked at once, a piece at a time, for what nobody who wrote it can have meant:
// - a zero byte;
// - 512 times the same character, a sector's worth, other than blanks and hexadecimal digits, or a name as long as that;
// - in XML, an element closed by another's name, more than once: a kit on the factory's card lacks one closing tag. An
//   attribute without = or quotes, or a < between attributes;
// - in JSON, brackets that don't match, or a text with something else right after it than a comma, a colon or a bracket;
// - a hexadecimal value as long as a sector with something else in it;
// - an outermost element that isn't closed.
//
// All else is let pass, as the firmware reads it or skips it soundly: any spacing, comments, unknown names, entities, text
// between elements, commas too many or too few, and whatever follows the outermost element. So is the name of a USB MIDI
// device, which the firmware writes as the device gives it, quotes and all. What can't be told is damage that leaves a
// proper text: one digit for another, or a sector of another song that happens to fit.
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

class DamagedText {
public:
	enum class Fault : uint8_t { none, zero, sameCharacter, name, attribute, closedByAnother, bracket, hexValue, notClosed };

	/// The next piece of the text.
	void feed(std::string_view piece) {
		char const* at = piece.data();
		char const* const end = at + piece.size();
		while (at != end && !over()) {
			// Most of a song is long values, names and line starts, which need no more than counting
			switch (state_) {
			case State::value:
			case State::text:
			case State::string: {
				char const* const from = at;
				while (at != end && is(*at, kHex)) {
					at++;
				}
				if (at != from) {
					length_ += at - from;
					repeats_ = 0;
				}
				break;
			}
			case State::tagName:
			case State::attributeName:
			case State::closingName: {
				while (at != end && !is(*at, kNoName)) {
					nameGoesOn(*at++);
				}
				if (length_ >= kSector) {
					return wrong(Fault::name);
				}
				break;
			}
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
		return fault_ == Fault::none && begun_ && !onlyThis_ && state_ != State::done ? Fault::notClosed : fault_;
	}

private:
	static constexpr uint32_t kSector = 512;
	static constexpr int kDeepest = 64; ///< Below this the names aren't kept, only the depth. A song is 10 deep

	enum class State : uint8_t {
		start,
		done,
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
		deviceName,
		instruction,
		comment,
		// JSON
		json,
		string,
		escaped,
		pastString,
	};

	static constexpr uint8_t kHex = 1;
	static constexpr uint8_t kBlank = 2;
	static constexpr uint8_t kNoName = 4; ///< What ends the name of an element or attribute, rightly or not
	static constexpr std::array<uint8_t, 256> kKinds = [] {
		std::array<uint8_t, 256> kinds{};
		for (char const c : std::string_view("0123456789ABCDEFabcdef")) {
			kinds[static_cast<uint8_t>(c)] = kHex;
		}
		for (char const c : std::string_view(" \t\r\n")) {
			kinds[static_cast<uint8_t>(c)] = kBlank | kNoName;
		}
		for (char const c : std::string_view("<>/=\"'\0", 7)) {
			kinds[static_cast<uint8_t>(c)] = kNoName;
		}
		return kinds;
	}();
	static bool is(char c, uint8_t kind) { return (kKinds[static_cast<uint8_t>(c)] & kind) != 0; }
	static bool blank(char c) { return is(c, kBlank); }

	void wrong(Fault fault) { fault_ = fault; }

	void take(char c) {
		if (state_ == State::comment) {
			comment(c);
			return;
		}
		if (c == 0) {
			return wrong(Fault::zero);
		}
		repeats_ = c == last_ && !is(c, kBlank | kHex) ? repeats_ + 1 : 1;
		last_ = c;
		if (repeats_ >= kSector) {
			return wrong(Fault::sameCharacter);
		}
		if (state_ >= State::json) {
			json(c);
		}
		else {
			xml(c);
		}
	}

	/// A text or value begins, or goes on: whether it is a hexadecimal one, and with nothing else in it.
	void valueBegins() {
		length_ = 0;
		hex_ = false;
		onlyHex_ = true;
	}
	void valueGoesOn(char c) {
		if (length_ == 1 && c == 'x') { // the 0 before it is a digit, and was counted
			hex_ = true;
		}
		else if (!is(c, kBlank | kHex)) {
			onlyHex_ = false;
		}
		length_++;
	}
	/// Names can be anything, but none is that long.
	void valueEnds() {
		if (hex_ && !onlyHex_ && length_ >= kSector) {
			wrong(Fault::hexValue);
		}
	}

	void nameBegins() {
		name_ = 2166136261U;
		length_ = 0;
	}
	void nameGoesOn(char c) { // FNV-1a
		name_ = (name_ ^ static_cast<uint8_t>(c)) * 16777619U;
		tail_ = tail_ << 8 | static_cast<uint8_t>(c);
		length_++;
	}
	static constexpr uint32_t hashOf(std::string_view name) {
		uint32_t hash = 2166136261U;
		for (char const c : name) {
			hash = (hash ^ static_cast<uint8_t>(c)) * 16777619U;
		}
		return hash;
	}

	void opened() {
		begun_ = begun_ || (depth_ == 0 && rootOf(element_));
		if (depth_ < kDeepest) {
			names_[depth_] = element_;
		}
		depth_++;
		text();
	}
	void text() {
		state_ = State::text;
		valueBegins();
	}
	static bool rootOf(uint32_t name) {
		return name == hashOf("song") || name == hashOf("kit") || name == hashOf("sound") || name == hashOf("synth");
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
		case State::text:
			if (c == '<') {
				valueEnds();
				state_ = State::tagBegins;
				return;
			}
			return valueGoesOn(c);
		case State::tagBegins:
			nameBegins();
			if (onlyThis_ && c != '!' && c != '?') {
				return wrong(Fault::closedByAnother);
			}
			if (c == '/') {
				state_ = State::closingName;
			}
			else if (c == '!') {
				state_ = State::comment;
				comment_ = 0;
			}
			else if (c == '?') {
				state_ = State::instruction;
			}
			else if (blank(c) || c == '>' || c == '<') {
				wrong(Fault::attribute);
			}
			else {
				state_ = State::tagName;
				nameGoesOn(c);
			}
			return;
		case State::tagName:
			if (!blank(c) && c != '/' && c != '>' && c != '<') {
				return nameGoesOn(c);
			}
			element_ = name_;
			// device, inputMidiDevice, midiCommandDevice
			device_ = tail_ == (uint32_t{'v'} << 24 | uint32_t{'i'} << 16 | uint32_t{'c'} << 8 | uint32_t{'e'});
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
			state_ = State::attributeName;
			nameBegins();
			[[fallthrough]];
		case State::attributeName:
			if (c == '=') {
				state_ = State::pastEquals;
			}
			else if (blank(c)) {
				state_ = State::pastName;
			}
			else if (c == '"' || c == '\'' || c == '<' || c == '>' || c == '/') {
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
			if (c == '"' || c == '\'') {
				quote_ = c;
				state_ = State::value;
				valueBegins();
			}
			else if (!blank(c)) {
				notAnAttribute(c);
			}
			return;
		case State::value:
			if (c == quote_) {
				valueEnds();
				state_ = State::inTag;
				return;
			}
			return valueGoesOn(c);
		case State::deviceName:
			if (c == '>') {
				state_ = State::inTag;
				return xml(c);
			}
			if (c == '/') {
				state_ = State::slash;
			}
			return;
		case State::slash:
			if (c == '>') {
				// The outermost one, if nothing is in it: <kit />. What follows tells whether it was meant
				onlyThis_ = onlyThis_ || (depth_ == 0 && rootOf(element_));
				text();
			}
			else if (device_) {
				state_ = State::deviceName;
			}
			else if (!blank(c)) {
				wrong(Fault::attribute);
			}
			return;
		case State::closingName:
			if (!blank(c) && c != '>') {
				return nameGoesOn(c);
			}
			state_ = State::closingRest;
			[[fallthrough]];
		case State::closingRest:
			if (blank(c)) {
				return;
			}
			// One closing tag may be missing, as in a kit of the factory's
			if (depth_ >= 2 && depth_ <= kDeepest && names_[depth_ - 1] != name_ && names_[depth_ - 2] == name_
			    && !oneMissing_) {
				oneMissing_ = true;
				depth_--;
			}
			depth_--;
			if (c != '>' || depth_ < 0 || (depth_ < kDeepest && names_[depth_] != name_)) {
				return wrong(Fault::closedByAnother);
			}
			if (depth_ == 0 && rootOf(name_)) {
				state_ = State::done;
				return;
			}
			text();
			return;
		case State::instruction:
			if (c == '>') {
				text();
			}
			return;
		default:
			return;
		}
	}
	void notAnAttribute(char c) {
		if (!device_) {
			return wrong(Fault::attribute);
		}
		state_ = State::deviceName;
		xml(c);
	}

	/// <!-- ends with -->, <![CDATA[ with ]]>, and anything else, as <!DOCTYPE, with >.
	void comment(char c) {
		if (comment_ == 0) {
			ends_ = c == '-' || c == '[' ? (c == '-' ? '-' : ']') : 0;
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
			text();
			return;
		}
		run_ = ends_ != 0 && c == ends_ ? run_ + 1 : 0;
	}

	void json(char c) {
		switch (state_) {
		case State::json:
			switch (c) {
			case '"':
				state_ = State::string;
				valueBegins();
				return;
			case '{':
			case '[':
				if (depth_ < kDeepest) {
					names_[depth_] = c;
				}
				depth_++;
				return;
			case '}':
			case ']':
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
				valueGoesOn(c);
			}
			return;
		case State::escaped:
			state_ = State::string;
			return;
		case State::pastString:
			if (!blank(c) && c != ':' && c != ',' && c != '}' && c != ']') {
				return wrong(Fault::bracket);
			}
			state_ = State::json;
			return json(c);
		default:
			return;
		}
	}

	State state_ = State::start;
	Fault fault_ = Fault::none;
	bool begun_ = false; ///< The outermost element of a song, kit or synth was opened
	bool onlyThis_ = false; ///< It was closed where it was opened
	int depth_ = 0;
	std::array<uint32_t, kDeepest> names_{}; ///< Of the open elements, or the open brackets
	uint32_t name_ = 0;                      ///< The one being read, hashed
	uint32_t tail_ = 0;                      ///< Its last four characters
	uint32_t element_ = 0;                   ///< The last element opened or closed
	uint32_t length_ = 0;                    ///< Of the value or name so far
	uint32_t repeats_ = 0;
	char last_ = 0;
	char quote_ = 0;
	bool hex_ = false;
	bool onlyHex_ = false;
	bool device_ = false; ///< The element is a USB MIDI device's
	bool oneMissing_ = false; ///< A closing tag was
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
