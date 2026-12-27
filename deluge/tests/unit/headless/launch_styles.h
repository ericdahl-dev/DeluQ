// Songs of clips with a launch style, FILL or ONCE, for fill_clip_tests.cpp and load_wait_fill_tests.cpp.
#pragma once
#include "sampled_song.h"
#include <string>
#include <vector>

namespace launch_styles {
struct Styled {
	char const* style = "default"; ///< As a song file has it: default, fill or once
	bool on = true;
	int section = 0;
	int ticks = 384; ///< A bar
};

/// A song at 120 BPM, a bar in 2 s, with a synth for each of these clips.
inline std::string songText(std::vector<Styled> const& clips) {
	using sampled_song::SongFile;
	SongFile file(120);
	for (size_t i = 0; i < clips.size(); i++) {
		file.synth("type=\"sine\"", "", SongFile::row(60 + int(i), {{0, 90}}), clips[i].ticks);
	}
	std::string text = file.text();
	size_t at = 0;
	auto const put = [&](std::string const& from, std::string const& to) {
		at = text.find(from, at);
		CHECK(at != std::string::npos);
		text.replace(at, from.size(), to);
		at += to.size();
	};
	for (Styled const& clip : clips) {
		put("isPlaying=\"1\"",
		    std::string("isPlaying=\"") + (clip.on ? "1" : "0") + "\" launchStyle=\"" + clip.style + "\"");
		put("section=\"0\"", "section=\"" + std::to_string(clip.section) + "\"");
	}
	return text;
}
} // namespace launch_styles
