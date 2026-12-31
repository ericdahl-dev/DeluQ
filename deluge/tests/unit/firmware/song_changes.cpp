#include "song_changes.h"
#include "extern.h"
#include "host_main.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/note/note_row.h"
#include "model/song/song.h"
#include "processing/engines/audio_engine.h"
#include "song_file_hooks.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

extern ::Song* currentSong;

namespace {
using song_changes::Kind;

/// Sorted, for a binary search by name.
template <size_t N>
constexpr bool sorted(std::array<std::string_view, N> const& names) {
	return std::is_sorted(names.begin(), names.end());
}
template <size_t N>
bool has(std::array<std::string_view, N> const& names, std::string_view name) {
	return std::binary_search(names.begin(), names.end(), name);
}
// What a save writes of where the player is looking, and of the moment: no change to the song.
constexpr std::array<std::string_view, 39> kView{
    "activeModFunction", "affectEntire", "arrangementAutoScrollOn", "beingEdited", "crossScreenEditLevel",
    "currentTrackInstanceArrangementPos", "deluqSongGridScrollY", "drumsScrollOffset", "drumsZoomLevel",
    "earliestCompatibleFirmware", "firmwareVersion", "inArrangementView", "inKeyRowInterval", "inKeyScrollOffset",
    "isArmedForRecording", "keyboardLayout", "keyboardRowInterval", "lastSelectedInstrumentType",
    "lastSelectedParamArrayPosition", "lastSelectedParamID", "lastSelectedParamKind", "lastSelectedParamName",
    "lastSelectedParamShortcutX", "lastSelectedParamShortcutY", "lastSelectedPatchSource",
    "onAutomationInstrumentClipView", "onKeyboardScreen", "preview", "previewNumPads", "selected", "selectedDrumIndex",
    "sessionLayout", "songGridScrollX", "songGridScrollY", "xScroll", "xScrollArrangementView", "xScrollSongView", "xZoom",
    "xZoomArrangementView"};
constexpr std::array<std::string_view, 5> kViewToo{"xZoomSongView", "yScroll", "yScrollArrangementView", "yScrollKeyboard",
                                                   "yScrollSongView"};
constexpr std::array<std::string_view, 7> kPerformance{"isMutedInArrangement", "isPlaying", "isSoloing",
                                                       "isSoloingInArrangement", "muted", "timePerTimerTick",
                                                       "timerTickFraction"};
static_assert(sorted(kView) && sorted(kViewToo) && sorted(kPerformance));

class Adder;
Adder* adder = nullptr; ///< While now() runs, but for the audio routine's turns in it

/// Takes what Song::writeToFile() writes, value by value, and adds it up. Nothing is written anywhere.
class Adder : public Serializer {
public:
	std::function<void(Kind, std::string const&, std::string const&)> each;
	song_changes::Song sums{.work = kStart, .performance = kStart};

	void writeAttribute(char const* name, int32_t number, bool /*onNewLine*/) override {
		std::array<char, 16> text{};
		auto const end = std::to_chars(text.data(), text.data() + text.size(), number).ptr;
		value(name, {text.data(), static_cast<size_t>(end - text.data())});
	}
	void writeAttribute(char const* name, char const* text, bool /*onNewLine*/) override { value(name, text); }
	void writeAttributeHex(char const* name, int32_t number, int32_t /*numChars*/, bool onNewLine) override {
		writeAttribute(name, number, onNewLine);
	}
	void writeAttributeHexBytes(char const* name, uint8_t* data, int32_t numBytes, bool /*onNewLine*/) override {
		value(name, {reinterpret_cast<char const*>(data), static_cast<size_t>(numBytes)});
	}
	// A value written in pieces: its name, then write() from one quote to the next.
	void writeTagNameAndSeperator(char const* tag) override {
		name_ = tag;
		inQuotes_ = false;
	}
	void write(char const* output) override {
		if (name_.empty()) {
			return; // a line's end, an indent
		}
		for (char const* at = output; *at != '\0'; at++) {
			if (*at != '"') {
				if (inQuotes_) {
					pieces_ += *at;
				}
			}
			else if (!inQuotes_) {
				inQuotes_ = true;
			}
			else {
				value(name_, pieces_);
				pieces_.clear();
				name_.clear();
				return;
			}
		}
	}
	void writeTag(char const* tag, int32_t number, bool /*box*/) override { writeAttribute(tag, number, true); }
	void writeTag(char const* tag, char const* contents, bool /*box*/, bool /*quote*/) override { value(tag, contents); }
	void writeOpeningTag(char const* tag, bool /*startNewLineAfter*/, bool /*box*/) override { open(tag); }
	void writeOpeningTagBeginning(char const* tag, bool /*box*/, bool /*newLineBefore*/) override { open(tag); }
	void writeOpeningTagEnd(bool /*startNewLineAfter*/) override {}
	void closeTag(bool /*box*/) override { close(); }
	void writeClosingTag(char const* /*tag*/, bool /*shouldPrintIndents*/, bool /*box*/) override { close(); }
	void writeArrayStart(char const* tag, bool /*startNewLineAfter*/, bool /*box*/) override { open(tag); }
	void writeArrayEnding(char const* /*tag*/, bool /*shouldPrintIndents*/, bool /*box*/) override { close(); }
	void printIndents() override {}
	void insertCommaIfNeeded() override {}
	Error closeFileAfterWriting(char const* /*path*/, char const* /*beginning*/, char const* /*end*/) override {
		return Error::NONE;
	}
	void reset() override {}

	/// The drums of a kit that a save would write, in the order it would give them (hosted::song_file::drumsForALook): those of
	/// this clip's rows, then the others that a clip has a row for. All, for a kit with no clip.
	std::span<Drum* const> drumsOf(Kit& kit, InstrumentClip* orderFrom, ::Song& song) {
		drums_.clear();
		auto const add = [this](Drum* drum) {
			if (drumIndexes_.try_emplace(drum, int32_t(drums_.size())).second) {
				drums_.push_back(drum);
			}
		};
		for (int32_t i = 0; orderFrom != nullptr && i < orderFrom->noteRows.getNumElements(); i++) {
			if (Drum* const drum = orderFrom->noteRows.getElement(i)->drum) {
				add(drum);
			}
		}
		for (Drum* drum = kit.firstDrum; drum != nullptr; drum = drum->next) {
			if (!drumIndexes_.contains(drum)
			    && (kit.getActiveClip() == nullptr || song.findNoteRowForDrum(&kit, drum) != nullptr)) {
				add(drum);
			}
		}
		return drums_;
	}
	/// Its place in the file, which the clips' rows have; -1 for one that wouldn't be there.
	[[nodiscard]] int32_t drumIndex(Drum const* drum) const {
		auto const found = drumIndexes_.find(drum);
		return found != drumIndexes_.end() ? found->second : -1;
	}

private:
	static constexpr uint64_t kStart = 0xCBF29CE484222325ull; // FNV-1a's

	static void add(uint64_t& sum, std::string_view text) {
		for (char const c : text) {
			sum = (sum ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
		}
		sum = (sum ^ 0x1FF) * 0x100000001B3ull; // where one ends
	}
	void open(char const* tag) {
		if (std::string_view(tag) == "noteRow") {
			rowAt_ = sums;
			rowsOwn_ = 0;
			rowsValues_.clear();
			inARow_ = true;
		}
		else if (inARow_) {
			rowsOwn_++; // a kit row's sound
		}
		path_.emplace_back(tag);
		add(sums.work, tag); // a clip or a note row made or deleted
	}
	void close() {
		bool const rowEnds = inARow_ && !path_.empty() && path_.back() == "noteRow";
		if (!path_.empty()) {
			path_.pop_back();
		}
		add(sums.work, ">");
		if (!rowEnds) {
			return;
		}
		inARow_ = false;
		// A row with nothing but its pitch: a note put in and undone, or taken out, leaves one, and a save writes it. No work.
		if (rowsOwn_ == 0) {
			sums = rowAt_;
			return;
		}
		for (auto const& [kind, where, text] : rowsValues_) {
			each(kind, where, text);
		}
	}
	[[nodiscard]] Kind kindOf(std::string_view name, std::string_view text) const {
		if (has(kView, name) || has(kViewToo, name)) {
			return Kind::view;
		}
		// With the reverb's ducking on automatic, the engine copies these from the track with the most reverb
		// (AudioEngine::updateReverbParams()), which a launch can change.
		if (AudioEngine::reverbSidechainVolume < 0 && path_.size() > 1 && path_.back() == "compressor"
		    && path_[path_.size() - 2] == "reverb" && (name == "attack" || name == "release" || name == "syncLevel")) {
			return Kind::view;
		}
		// The song's own volume and tempo; a track's volume is work, and so is an automation of the song's. Without one it is
		// "0x" or "1:" (the layered form, auto_param_storage.cpp) and eight digits.
		bool const songs = std::find(path_.begin(), path_.end(), "songParams") != path_.end();
		if (has(kPerformance, name) || (songs && (name == "volume" || name == "tempo") && text.size() == 10)) {
			return Kind::performance;
		}
		return Kind::work;
	}
	void value(std::string_view name, std::string_view text) {
		// All of a value counts. An automated parameter's too: a song has the clip's own value there, which stays as the
		// automation plays, not where the curve is just now (AutoParamData::writeLayeredToFile()).
		Kind const kind = kindOf(name, text);
		if (kind != Kind::view) {
			uint64_t& sum = kind == Kind::work ? sums.work : sums.performance;
			add(sum, name);
			add(sum, text);
		}
		if (kind == Kind::performance) {
			bool const tempo = name == "tempo" || name == "timePerTimerTick" || name == "timerTickFraction";
			uint64_t& part = name == "volume" ? sums.volume : tempo ? sums.tempo : sums.mutes;
			add(part, name);
			add(part, text);
		}
		if (each) {
			std::string where;
			for (std::string const& tag : path_) {
				where += tag + "/";
			}
			if (inARow_) {
				rowsValues_.emplace_back(kind, where + std::string(name), std::string(text)); // said if the row counts
			}
			else {
				each(kind, where + std::string(name), std::string(text));
			}
		}
		if (inARow_ && name != "y") {
			rowsOwn_++;
		}
		if (++values_ % 32 == 0) {
			sound();
		}
	}

protected:
	/// The audio routine's turn. As a save lets it: with the card's routine locked, so that nothing it asks of the card is done
	/// in here. What it does is no part of the look.
	static void sound() {
		bool const locked = sdRoutineLock;
		sdRoutineLock = true;
		Adder* const looking = std::exchange(adder, nullptr);
		host_main::audioRoutineIfDue();
		adder = looking;
		sdRoutineLock = locked;
	}

private:

	std::vector<std::string> path_;
	std::string name_;
	std::string pieces_;
	bool inQuotes_ = false;
	uint32_t values_ = 0;
	bool inARow_ = false;                 ///< Between a note row's start and its end
	song_changes::Song rowAt_;            ///< The sums before that row
	int rowsOwn_ = 0;                     ///< What it has besides its pitch
	std::vector<std::tuple<Kind, std::string, std::string>> rowsValues_; ///< Its values, for each, held until it counts
	std::vector<Drum*> drums_; ///< Of the kit written last
	std::unordered_map<Drum const*, int32_t> drumIndexes_; ///< Of every kit so far, in the file's order
};

/// Takes what Song::writeToFile() writes and makes the file's text of it, as the firmware's XMLSerializer does (Serializer.cpp),
/// into memory. The drums' order is the look's (Adder).
class Writer final : public Adder {
public:
	std::string text;

	void writeAttribute(char const* name, int32_t number, bool onNewLine) override {
		writeAttribute(name, std::to_string(number).c_str(), onNewLine);
	}
	void writeAttribute(char const* name, char const* value, bool onNewLine) override {
		// Engine patch 0147's rule: a value with a double quote goes between single ones; one with both kinds has its double quotes
		// written as single ones, for the readers know no escape.
		std::string_view const all(value);
		bool const hasDouble = all.find('"') != std::string_view::npos;
		bool const single = hasDouble && all.find('\'') == std::string_view::npos;
		attribute(name, onNewLine, single ? '\'' : '"');
		size_t const from = text.size();
		text += all;
		if (hasDouble && !single) {
			std::replace(text.begin() + ptrdiff_t(from), text.end(), '"', '\'');
		}
		text += single ? '\'' : '"';
		turn();
	}
	void writeAttributeHex(char const* name, int32_t number, int32_t numChars, bool onNewLine) override {
		attribute(name, onNewLine);
		text += "0x";
		hex(uint32_t(number), numChars);
		text += '"';
		turn();
	}
	void writeAttributeHexBytes(char const* name, uint8_t* data, int32_t numBytes, bool onNewLine) override {
		attribute(name, onNewLine);
		for (int32_t i = 0; i < numBytes; i++) {
			hex(data[i], 2);
		}
		text += '"';
		turn();
	}
	void writeTagNameAndSeperator(char const* tag) override {
		text += tag;
		text += '=';
	}
	void write(char const* output) override { text += output; }
	void writeTag(char const* tag, int32_t number, bool box) override { writeTag(tag, std::to_string(number).c_str(), box, true); }
	void writeTag(char const* tag, char const* contents, bool /*box*/, bool /*quote*/) override {
		printIndents();
		((((text += '<') += tag) += '>') += contents) += "</";
		(text += tag) += ">\n";
		turn();
	}
	void writeOpeningTag(char const* tag, bool startNewLineAfter, bool /*box*/) override {
		writeOpeningTagBeginning(tag, false, true);
		writeOpeningTagEnd(startNewLineAfter);
	}
	void writeOpeningTagBeginning(char const* tag, bool /*box*/, bool /*newLineBefore*/) override {
		printIndents();
		(text += '<') += tag;
		indent_++;
	}
	void writeOpeningTagEnd(bool startNewLineAfter) override { text += startNewLineAfter ? ">\n" : ">"; }
	void closeTag(bool /*box*/) override {
		text += " />\n";
		indent_--;
	}
	void writeClosingTag(char const* tag, bool shouldPrintIndents, bool /*box*/) override {
		indent_--;
		if (shouldPrintIndents) {
			printIndents();
		}
		((text += "</") += tag) += ">\n";
	}
	void writeArrayStart(char const* tag, bool startNewLineAfter, bool box) override { writeOpeningTag(tag, startNewLineAfter, box); }
	void writeArrayEnding(char const* tag, bool shouldPrintIndents, bool box) override { writeClosingTag(tag, shouldPrintIndents, box); }
	void printIndents() override { text.append(size_t(std::max(indent_, 0)), '\t'); }
	void reset() override {
		text.clear();
		indent_ = 0;
	}

private:
	void attribute(char const* name, bool onNewLine, char quote = '"') {
		if (onNewLine) {
			text += '\n';
			printIndents();
		}
		else {
			text += ' ';
		}
		((text += name) += '=') += quote;
	}
	void hex(uint32_t number, int32_t digits) { // as intToHex(): upper case, the lowest digits
		for (int32_t at = digits - 1; at >= 0; at--) {
			text += "0123456789ABCDEF"[(number >> (at * 4)) & 0xF];
		}
	}
	void turn() {
		if (++written_ % 32 == 0) {
			sound();
		}
	}
	int indent_ = 0;
	uint32_t written_ = 0;
};

std::span<Drum* const> drumsForALook(Kit& kit, InstrumentClip* orderFrom, ::Song& song) {
	return adder->drumsOf(kit, orderFrom, song);
}
} // namespace

namespace song_changes {
Song now(std::function<void(Kind, std::string const&, std::string const&)> const& each) {
	if (currentSong == nullptr) {
		return {};
	}
	Adder adding;
	adding.each = each;
	adder = &adding;
	hosted::song_file::drumsForALook = &drumsForALook;
	currentSong->writeToFile();
	hosted::song_file::drumsForALook = nullptr;
	adder = nullptr;
	return adding.sums;
}

std::string asAFile() {
	if (currentSong == nullptr) {
		return {};
	}
	Writer writing;
	adder = &writing;
	hosted::song_file::drumsForALook = &drumsForALook;
	currentSong->writeToFile();
	hosted::song_file::drumsForALook = nullptr;
	adder = nullptr;
	return std::move(writing.text);
}
} // namespace song_changes

// GetSerializer() (storage_manager.h), which Song::writeToFile() and all it calls write to: wrapped at link time
// (CMakeLists.txt), by the compiler's name for it.
// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
Serializer& real() asm("__real__Z13GetSerializerv");
Serializer& wrapped() asm("__wrap__Z13GetSerializerv");
Serializer& wrapped() {
	return adder != nullptr ? *adder : real();
}
// Kit::getDrumIndex(Drum*), wrapped too: a clip writes its rows' drums by their places in the file, and a look leaves the
// kit's own list in another order.
int32_t realDrumIndex(Kit* kit, Drum* drum) asm("__real__ZN3Kit12getDrumIndexEP4Drum");
int32_t wrappedDrumIndex(Kit* kit, Drum* drum) asm("__wrap__ZN3Kit12getDrumIndexEP4Drum");
int32_t wrappedDrumIndex(Kit* kit, Drum* drum) {
	return adder != nullptr ? adder->drumIndex(drum) : realDrumIndex(kit, drum);
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
