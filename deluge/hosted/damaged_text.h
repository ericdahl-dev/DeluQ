/* SPDX-License-Identifier: GPL-3.0-or-later */
// Whether a song, kit, synth or MIDI preset file was damaged in the middle: a card that has lost a sector, or a copy that
// went wrong, leaves a stretch of zeros or of something else in it, and its start and end as they were. The firmware reads
// such a file without a word: what it can't make out it skips, with every track after it perhaps. For the loading of songs
// and presets (engine patch 0092), after the look at the file's end (cut_off.h).
//
// The text tells for certain only a zero byte inside the outermost element: nobody writes one. Such a file is damaged, and
// refused. All else that looks wrong may be meant, or be harmless to the reader: the firmware itself writes names with
// quotes in them as they are, and other programs add what they like. Such a file is suspect: it loads, and the player is
// told. So a wrong suspicion costs a message, and damage that reads like a song isn't told.
//
// Suspect are, in XML, elements that aren't closed in turn, and anything but name="value" in a tag; in JSON, brackets that
// don't match, and a letter or digit right behind a text; and in both a value that starts as a hexadecimal one and isn't.
//
// Plain C++ with no firmware.
#pragma once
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

enum class Look : uint8_t { whole, suspect, damaged, unreadable };
constexpr char const* kMayBeDamaged = "FILE MAY BE DAMAGED"; ///< Said of a suspect one, once it has loaded

class DamagedText {
public:
	/// The next piece of the text.
	void feed(std::string_view piece) {
		for (size_t at = 0; at < piece.size() && !over(); at++) {
			char const c = piece[at];
			if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
				// Most of a song, and most of it in names and values, with no more to see
				last_ = last_ << 8 | static_cast<uint8_t>(c);
				bool const inValue = state_ == State::value && length_ > 1 && (!hex_ || hexDigit(c));
				length_ += inValue ? 1 : 0;
				if (inValue || state_ == State::text || state_ == State::attribute) {
					continue;
				}
			}
			else {
				certain(c);
			}
			if (!suspect_ && !comment_ && !closed_) {
				json_ ? json(c) : xml(c);
			}
		}
	}
	/// Whether the rest needn't be fed: it is damaged, or its outermost element is closed.
	[[nodiscard]] bool over() const { return damaged_ || closed_; }
	/// What the text is worth, once all of it was fed.
	[[nodiscard]] Look look() const {
		return damaged_ ? Look::damaged : suspect_ || (root_ != 0 && !closed_ && !closedItself_) ? Look::suspect : Look::whole;
	}

	/// For the share sync, which asks more than the loaders: whether there is a zero between two characters that are more than
	/// a blank, up to the end of the outermost element if that is one of ours, and in no comment.
	[[nodiscard]] bool holed() const { return holed_; }
	/// Whether an XML text ends inside its outermost element, whatever that is called. Not told of one whose elements don't
	/// match before that: it is suspect.
	[[nodiscard]] bool unfinished() const {
		return !json_ && !suspect_ && !closed_ && (depth_ > 0 || state_ != State::text);
	}

private:
	static bool blank(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }
	static bool hexDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'); }
	/// The last characters of a text, as last_ has them.
	static constexpr uint64_t packed(std::string_view text) {
		uint64_t all = 0;
		for (char const c : text) {
			all = all << 8 | static_cast<uint8_t>(c);
		}
		return all;
	}
	[[nodiscard]] bool endsWith(std::string_view text) const {
		return (last_ & (~uint64_t{0} >> (64 - 8 * text.size()))) == packed(text);
	}

	/// Looks for a zero between the start of the outermost element and its end, whatever else there is. One in a comment
	/// is no matter, nor are any behind the end; where that is, tells its closing tag.
	void certain(char c) {
		if (c == 0) {
			hole_ = hole_ || (begun_ && !comment_);
		}
		else if (!blank(c)) {
			begun_ = true;
			holed_ = holed_ || hole_;
		}
		if (c == 0) {
			zero_ = zero_ || (root_ != 0 && !comment_);
		}
		else if (root_ == 0 && !comment_ && c == '{') {
			json_ = true;
			root_ = 1;
		}
		else if (json_) {
			damaged_ = zero_ && c == '}';
		}
		else if (blank(c) || c == '>' || c == '/') {
			if (comment_ && c == '>' && (endsWith("--") || !dashes_)) {
				comment_ = false;
			}
			else if (!comment_ && root_ == 0) {
				for (std::string_view const root : {"<song", "<kit", "<sound", "<synth", "<midi"}) {
					if (endsWith(root)) {
						root_ = packed("</") << 8 * (root.size() - 1) | packed(root.substr(1));
						rootMask_ = ~uint64_t{0} >> (64 - 8 * (root.size() + 1));
					}
				}
			}
			else if (!comment_ && (last_ & rootMask_) == root_) {
				damaged_ = zero_;
				closed_ = !damaged_;
				suspect_ = suspect_ || depth_ != 1 || state_ != State::closing;
			}
		}
		last_ = last_ << 8 | static_cast<uint8_t>(c);
		if ((c == '-' || c == '?') && !comment_ && !json_ && (endsWith("<!--") || endsWith("<?"))) {
			comment_ = true; // or <?...>, which ends with any >
			dashes_ = c == '-';
			state_ = State::text;
		}
	}

	enum class State : uint8_t { text, tag, name, inTag, slash, attribute, pastName, equals, value, closing, pastClosing, escaped, pastText };

	void valueBegins(char quote) {
		quote_ = quote;
		state_ = State::value;
		length_ = 0;
	}
	/// One that starts with 0x has only digits and blanks after it, and none has a tag in it.
	void valueGoesOn(char c) {
		hex_ = length_ == 0 ? c == '0' : hex_ && (length_ == 1 ? c == 'x' : true);
		suspect_ = suspect_ || (hex_ && length_ > 1 && !hexDigit(c) && !blank(c)) || c == '<';
		length_++;
	}
	void nameBegins(State state) {
		state_ = state;
		name_ = 0;
	}
	void nameGoesOn(char c) { name_ = name_ * 31 + static_cast<uint8_t>(c); }
	static constexpr uint32_t hashOf(std::string_view name) {
		uint32_t hash = 0;
		for (char const c : name) {
			hash = hash * 31 + static_cast<uint8_t>(c);
		}
		return hash;
	}

	void xml(char c) {
		switch (state_) {
		case State::text:
			state_ = c == '<' ? State::tag : State::text;
			return;
		case State::tag:
			if (c == '!') { // <!DOCTYPE
				state_ = State::text;
				return;
			}
			nameBegins(c == '/' ? State::closing : State::name);
			if (c == '/') {
				return;
			}
			[[fallthrough]];
		case State::name:
			if (!blank(c) && c != '/' && c != '>') {
				suspect_ = c == '<' || c == '"' || c == '=';
				return nameGoesOn(c);
			}
			open_[depth_ % open_.size()] = name_;
			depth_++;
			state_ = State::inTag;
			[[fallthrough]];
		case State::inTag:
			if (c == '>') {
				state_ = State::text;
			}
			else if (c == '/') {
				state_ = State::slash;
			}
			else if (!blank(c)) {
				state_ = State::attribute;
				suspect_ = c == '<' || c == '"' || c == '=';
			}
			return;
		case State::slash:
			suspect_ = c != '>' && !blank(c);
			if (c == '>') {
				depth_--;
				closedItself_ = closedItself_ || (root_ != 0 && depth_ == 0);
				state_ = State::text;
			}
			return;
		case State::attribute:
		case State::pastName:
			if (c == '=') {
				state_ = State::equals;
			}
			else if (blank(c)) {
				state_ = State::pastName;
			}
			else {
				suspect_ = state_ == State::pastName || c == '"' || c == '<' || c == '>';
			}
			return;
		case State::equals:
			if (c == '"' || c == '\'') {
				valueBegins(c);
			}
			else {
				suspect_ = !blank(c);
			}
			return;
		case State::value:
			if (c == quote_) {
				state_ = State::inTag;
				return;
			}
			return valueGoesOn(c);
		case State::closing:
			if (!blank(c) && c != '>') {
				return nameGoesOn(c);
			}
			// A kit on the card that Deluges came with lacks one </modKnobs>
			if (depth_ > 1 && open(1) == hashOf("modKnobs") && name_ == hashOf("sound") && open(2) == name_ && !lacksOne_) {
				lacksOne_ = true;
				depth_--;
			}
			depth_--;
			suspect_ = depth_ < 0 || open(0) != name_;
			state_ = State::pastClosing;
			[[fallthrough]];
		case State::pastClosing:
			suspect_ = suspect_ || (c != '>' && !blank(c));
			state_ = c == '>' ? State::text : State::pastClosing;
			return;
		default:
			return;
		}
	}
	/// The open element, or bracket, so many up from the one that was last closed. A song is 10 deep.
	[[nodiscard]] uint32_t open(int up) const { return depth_ < up ? 0 : open_[(depth_ - up) % open_.size()]; }

	void json(char c) {
		if (state_ == State::value) {
			if (c == quote_) {
				state_ = State::pastText;
			}
			else if (c == '\\') {
				state_ = State::escaped;
			}
			else {
				valueGoesOn(c);
			}
			return;
		}
		if (state_ == State::escaped) {
			state_ = State::value;
			length_ += 2; // no 0x any more
			hex_ = false;
			return;
		}
		suspect_ = state_ == State::pastText && !blank(c) && std::string_view(":,}]{[\"").find(c) == std::string_view::npos;
		state_ = State::text;
		if (c == '"') {
			valueBegins(c);
		}
		else if (c == '{' || c == '[') {
			open_[depth_ % open_.size()] = static_cast<uint8_t>(c + 2);
			depth_++;
		}
		else if (c == '}' || c == ']') {
			depth_--;
			suspect_ = open(0) != static_cast<uint8_t>(c);
			closed_ = depth_ == 0 && !suspect_ && !damaged_;
		}
	}

	bool damaged_ = false;
	bool suspect_ = false;
	bool closed_ = false;       ///< The outermost element
	bool closedItself_ = false; ///< It was, where it was opened: <kit />
	bool json_ = false;
	bool comment_ = false;
	bool dashes_ = false; ///< The comment ends with -->
	bool zero_ = false;
	bool begun_ = false; ///< Something more than a blank was there,
	bool hole_ = false;  ///< then a zero,
	bool holed_ = false; ///< then something again
	uint64_t last_ = 0;     ///< The last eight characters
	uint64_t root_ = 0;     ///< What closes the outermost element, as last_ has it
	uint64_t rootMask_ = 0; ///< And how long that is
	State state_ = State::text;
	int depth_ = 0;
	std::array<uint32_t, 64> open_{};
	uint32_t name_ = 0; ///< Hashed
	uint32_t length_ = 0;
	char quote_ = 0;
	bool hex_ = false;
	bool lacksOne_ = false;
};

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
	return text.look();
}

} // namespace hosted
