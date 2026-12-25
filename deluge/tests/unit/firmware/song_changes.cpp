#include "song_changes.h"
#include "extern.h"
#include "host_main.h"
#include "model/song/song.h"
#include "processing/engines/audio_engine.h"
#include "storage/storage_manager.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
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

private:
	static constexpr uint64_t kStart = 0xCBF29CE484222325ull; // FNV-1a's

	static void add(uint64_t& sum, std::string_view text) {
		for (char const c : text) {
			sum = (sum ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
		}
		sum = (sum ^ 0x1FF) * 0x100000001B3ull; // where one ends
	}
	void open(char const* tag) {
		path_.emplace_back(tag);
		add(sums.work, tag); // a clip or a note row made or deleted
	}
	void close() {
		if (!path_.empty()) {
			path_.pop_back();
		}
		add(sums.work, ">");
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
		Kind const kind = kindOf(name, text);
		// An automated parameter: 0x, its value now, which moves as the song plays, then its nodes, which are the work.
		// (Notes are written so too, but all of those are work.)
		if (text.size() > 10 && (text.size() - 10) % 16 == 0 && text.starts_with("0x") && !name.starts_with("note")) {
			text.remove_prefix(10);
		}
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
			each(kind, where + std::string(name), std::string(text));
		}
		if (++values_ % 32 == 0) {
			// As a save lets it: with the card's routine locked, so that nothing it asks of the card is done in here.
			bool const locked = sdRoutineLock;
			sdRoutineLock = true;
			host_main::audioRoutineIfDue();
			sdRoutineLock = locked;
		}
	}

	std::vector<std::string> path_;
	std::string name_;
	std::string pieces_;
	bool inQuotes_ = false;
	uint32_t values_ = 0;
};

Adder* adder = nullptr; ///< While now() runs
} // namespace

namespace song_changes {
Song now(std::function<void(Kind, std::string const&, std::string const&)> const& each) {
	if (currentSong == nullptr) {
		return {};
	}
	Adder adding;
	adding.each = each;
	adder = &adding;
	currentSong->writeToFile();
	adder = nullptr;
	return adding.sums;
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
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
