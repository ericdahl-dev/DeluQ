// What an export (../bounce, deluq-bounce --progress) tells the program that started it (export_job.h), a line each on its
// standard output, among the lines for a person:
//   export progress TRACKS 23 32 1016064 4457600   the step; which bar or section of how many; frames done and to do in the step
//   export check CLIPPED 01 BASS                   something isn't right in the finished folder
//   export failed SHARE                            nothing is left of it, and why
// Both sides use this file, so that the format is in one place. No firmware.
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace export_lines {

enum class Step : uint8_t { song, tracks, loops, set };
constexpr std::array<std::string_view, 4> kSteps{"SONG", "TRACKS", "LOOPS", "SET"};

struct Progress {
	Step step = Step::song;
	uint32_t at = 0;    ///< The bar or section it is in, from 1; more than of: only the tails are left
	uint32_t of = 0;
	uint64_t done = 0;  ///< Frames rendered in this step; bytes read in the first, which only show that it moves
	uint64_t total = 0; ///< Frames it will be, as far as can be told
	bool operator==(Progress const&) const = default;
};

/// What isn't right in a finished export, in the order it is listed.
enum class Kind : uint8_t { missing, silent, clipped, cutOff };
constexpr std::array<std::string_view, 4> kKinds{"MISSING", "SILENT", "CLIPPED", "CUTOFF"};
struct Thing {
	Kind kind = Kind::missing;
	std::string name; ///< The file's or sample's, without its folder and ending
	bool operator==(Thing const&) const = default;
};

/// Why an export left nothing, as far as the exporter can tell.
enum class Why : uint8_t { card, share, ended };
constexpr std::array<std::string_view, 3> kWhys{"CARD", "SHARE", "ENDED"};

inline std::string line(Progress const& p) {
	std::string text = "export progress " + std::string(kSteps[size_t(p.step)]);
	for (uint64_t const number : {uint64_t(p.at), uint64_t(p.of), p.done, p.total}) {
		text += " " + std::to_string(number);
	}
	return text;
}
inline std::string nameAlone(std::string_view file) {
	file = file.substr(file.find_last_of('/') + 1); // npos + 1 is 0
	size_t const dot = file.find_last_of('.');
	return std::string(dot == std::string_view::npos || dot == 0 || file.size() - dot > 5 ? file : file.substr(0, dot));
}
inline std::string line(Thing const& thing) {
	return "export check " + std::string(kKinds[size_t(thing.kind)]) + " " + thing.name;
}
inline std::string line(Why why) {
	return "export failed " + std::string(kWhys[size_t(why)]);
}

namespace detail {
/// Takes the text's first word if it is one of these.
template <typename Enum, size_t kCount>
std::optional<Enum> word(std::string_view& text, std::array<std::string_view, kCount> const& words) {
	std::string_view const first = text.substr(0, text.find(' '));
	for (size_t i = 0; i < kCount; i++) {
		if (words[i] == first) {
			text.remove_prefix(first.size() < text.size() ? first.size() + 1 : first.size());
			return Enum(i);
		}
	}
	return std::nullopt;
}
inline bool after(std::string_view& text, std::string_view start) {
	if (!text.starts_with(start)) {
		return false;
	}
	text.remove_prefix(start.size());
	return true;
}
} // namespace detail

inline std::optional<Progress> progressIn(std::string_view text) {
	if (!detail::after(text, "export progress ")) {
		return std::nullopt;
	}
	auto const step = detail::word<Step>(text, kSteps);
	unsigned long long at = 0, of = 0, done = 0, total = 0;
	if (!step || std::sscanf(std::string(text).c_str(), "%llu %llu %llu %llu", &at, &of, &done, &total) != 4) {
		return std::nullopt;
	}
	return Progress{*step, uint32_t(at), uint32_t(of), done, total};
}
inline std::optional<Thing> thingIn(std::string_view text) {
	if (!detail::after(text, "export check ")) {
		return std::nullopt;
	}
	auto const kind = detail::word<Kind>(text, kKinds);
	return kind ? std::optional<Thing>({*kind, std::string(text)}) : std::nullopt;
}
inline std::optional<Why> whyIn(std::string_view text) {
	return detail::after(text, "export failed ") ? detail::word<Why>(text, kWhys) : std::nullopt;
}

} // namespace export_lines
