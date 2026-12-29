// The firmware's own stem export of a song's clips (Song menu, EXPORT CLIPS), run here to the end: each clip rendered
// alone, offline, to a WAV on the card. scripts/hardware-compare.sh uses it to export the songs a real Deluge exported,
// and compares the two (docs/benchmarks/hardware-compare.md).
#include "sampled_song.h"
#include "nearly_full.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "gui/context_menu/stem_export/done_stem_export.h"
#include "model/voice/voice.h"
#include "processing/engines/audio_engine.h"
#include "processing/stem_export/stem_export.h"

using namespace sampled_song;

namespace {
/// The files in this folder of the card and below it, by path.
std::vector<std::string> filesIn(std::string const& folder) {
	std::vector<std::string> files;
	std::vector<std::string> folders;
	DIR dir;
	FILINFO info;
	if (f_opendir(&dir, folder.c_str()) != FR_OK) {
		return files;
	}
	while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0) {
		((info.fattrib & AM_DIR) != 0 ? folders : files).push_back(folder + "/" + info.fname);
	}
	f_closedir(&dir);
	for (auto const& inner : folders) {
		auto const more = filesIn(inner);
		files.insert(files.end(), more.begin(), more.end());
	}
	return files;
}
/// Loads the card's song of this name and exports its clips, with the song's effects or without. The WAVs' paths.
std::vector<std::string> exportClips(std::string const& name, bool songFx) {
	loadSong("SONGS/" + name + ".XML");
	host_main::run(0);
	jcong = 380116160; // the firmware's random numbers, from their start-up value
	bool const was = std::exchange(stemExport.includeSongFX, songFx);
	stemExport.startStemExportProcess(StemExportType::CLIP);
	stemExport.includeSongFX = was;
	return filesIn("SAMPLES/EXPORTS/" + name);
}
} // namespace

TEST_GROUP(ClipExport){};

TEST(ClipExport, WritesAWavForEachClip) {
	if (noRealCard()) {
		return;
	}
	std::string const song = SongFile(120)
	                             .synth("type=\"square\" retrigPhase=\"0\"", "", SongFile::row(57, {{0, 96}}), 192)
	                             .synth("type=\"sine\" retrigPhase=\"0\"", "", SongFile::row(69, {{0, 96}}), 192)
	                             .text();
	mountTheCard();
	writeCardFile("SONGS/CLIPS.XML", song.data(), song.size());
	auto const wavs = exportClips("CLIPS", false);
	CHECK_EQUAL(2, wavs.size());
	for (auto const& path : wavs) {
		auto const wav = readCardFile(path);
		CHECK(wav.starts_with("RIFF"));
		CHECK(wav.size() > 44100 * 3); // the clip's second, at 24 bits
		f_unlink(path.c_str());
	}
}

// The firmware's export renders 32 samples at a time itself, without asking how much room the codec's ring has, so whole
// periods (engine patch 0025, DELUQ_WHOLE_PERIODS) don't change it, and the hardware comparison doesn't depend on them.
TEST(ClipExport, IsTheSameWithRendersOfEitherLength) {
	if (noRealCard()) {
		return;
	}
	std::string const song = SongFile(97)
	                             .synth("type=\"square\" retrigPhase=\"0\"", "", SongFile::row(57, {{0, 48}, {55, 48}, {130, 48}}), 192)
	                             .text();
	mountTheCard();
	writeCardFile("SONGS/LENGTHS.XML", song.data(), song.size());
	uint32_t const was = AudioEngine::codecPeriod;
	auto const exported = [](uint32_t codecPeriod) {
		AudioEngine::codecPeriod = codecPeriod;
		std::string wav;
		for (auto const& path : exportClips("LENGTHS", false)) {
			wav += readCardFile(path);
			f_unlink(path.c_str());
		}
		return wav;
	};
	std::string const upstreams = exported(0);
	std::string const whole = exported(32);
	AudioEngine::codecPeriod = was;
	// The sound, not the files: how much silence follows it, and so the sizes in the header, vary from run to run.
	size_t const from = upstreams.find("data") + 8;
	size_t const both = std::min(upstreams.size(), whole.size());
	CHECK(both > from + 44100 * 3); // the clip's second, at 24 bits
	CHECK(upstreams.compare(from, both - from, whole, from, both - from) == 0);
}

// The card fills up in the second of three stems. The menu at the end said "Export Done!" all the same (engine patch 0109).
TEST(ClipExport, SaysHowManyStemsTheCardHadNoRoomFor) {
	if (noRealCard()) {
		return;
	}
	SongFile song(120);
	for (int const note : {57, 64, 69}) {
		song.synth("type=\"square\" retrigPhase=\"0\"", "", SongFile::row(note, {{0, 96}}), 192);
	}
	std::string const text = song.text();
	mountTheCard();
	writeCardFile("SONGS/FULLCARD.XML", text.data(), text.size());
	bool const was = std::exchange(stemExport.exportToSilence, false);
	auto const saysAtTheEnd = [] {
		auto const wavs = exportClips("FULLCARD", false);
		POINTERS_EQUAL(&deluge::gui::context_menu::doneStemExport, getCurrentUI());
		std::string const title = deluge::gui::context_menu::doneStemExport.getTitle();
		getCurrentUI()->close();
		for (auto const& path : wavs) {
			f_unlink(path.c_str());
		}
		return title;
	};
	STRCMP_EQUAL("Export Done!", saysAtTheEnd().c_str());
	{
		// A stem is a second: 9 clusters. Its folder takes one more
		NearlyFull const full(14);
		STRCMP_EQUAL("2 of 3 failed", saysAtTheEnd().c_str());
	}
	STRCMP_EQUAL("Export Done!", saysAtTheEnd().c_str()); // with room again
	stemExport.exportToSilence = was;
}

// For scripts/hardware-compare.sh. HEADLESS_EXPORT_SONGS: the names of songs on the card, one a line, each with a + in
// front to export it with the song's effects. HEADLESS_EXPORT_TO: the folder here that each song's WAVs go to, in a
// folder of its name. HEADLESS_EXPORT_NOTES_AT_ONCE=1: with voices sounding at once (engine patch 0018).
TEST(ClipExport, ExportsTheSongsNamed) {
	char const* const songs = std::getenv("HEADLESS_EXPORT_SONGS");
	char const* const to = std::getenv("HEADLESS_EXPORT_TO");
	if (songs == nullptr || to == nullptr || std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	mountTheCard();
	char const* const atOnce = std::getenv("HEADLESS_EXPORT_NOTES_AT_ONCE");
	bool const was = std::exchange(Voice::soundsAtOnce, atOnce != nullptr && atOnce[0] == '1');
	std::istringstream list(songs);
	for (std::string name; std::getline(list, name);) {
		if (name.empty()) {
			continue;
		}
		bool const songFx = name.front() == '+';
		if (songFx) {
			name.erase(0, 1);
		}
		auto const folder = std::filesystem::path(to) / name;
		std::filesystem::create_directories(folder);
		auto const wavs = exportClips(name, songFx);
		CHECK_TEXT(!wavs.empty(), name.c_str());
		for (auto const& path : wavs) {
			std::string const wav = readCardFile(path);
			std::FILE* const file = std::fopen((folder / path.substr(path.rfind('/') + 1)).c_str(), "wb");
			CHECK(file != nullptr);
			CHECK_EQUAL(wav.size(), std::fwrite(wav.data(), 1, wav.size(), file));
			CHECK_EQUAL(0, std::fclose(file));
		}
		printf("\nexported %zu clips of %s\n", wavs.size(), name.c_str());
	}
	Voice::soundsAtOnce = was;
}
