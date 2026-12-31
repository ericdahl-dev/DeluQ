// For the tests of an export (clip_loops_tests.cpp, live_set_tests.cpp): notes and more clips for a song's text (../headless/song_content.h), and a disk
// that refuses files.
#pragma once
#include "exported_audio.h"
#include "host_stop.h"
#include "master_record.h"
#include <cerrno>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

namespace exported {

/// A note of a row as a song file has it: at, for, and its last two digits: 14 always, 0A half the time, 15 the first of two rounds, 00 with Fill.
inline std::string note(int at, int length, char const* condition = "14") {
	std::ostringstream text;
	text << std::hex << std::uppercase << std::setfill('0') << std::setw(8) << at << std::setw(8) << length << "64" << condition;
	return text.str();
}
inline std::string row(int pitch, std::string const& notes, std::string const& attributes = "") {
	return "<noteRow y=\"" + std::to_string(pitch) + "\" " + attributes + " noteData=\"0x" + notes + "\" />\n";
}
/// Another clip like the song's first (synth 0's), with these notes, in this section.
inline void addClip(std::string& song, std::string const& notes, int ticks, int section, bool on = false) {
	size_t const from = song.find("<instrumentClip ");
	std::string const end = "</instrumentClip>\n";
	std::string clip = song.substr(from, song.find(end, from) + end.size() - from);
	size_t const rows = clip.find("<noteRows>\n") + 11;
	clip.replace(rows, clip.find("</noteRows>") - rows, notes);
	size_t const length = clip.find(" length=\"");
	clip.replace(length, clip.find('"', length + 9) + 1 - length, " length=\"" + std::to_string(ticks) + "\"");
	replace(clip, "section=\"0\"", "section=\"" + std::to_string(section) + "\"");
	replace(clip, "isPlaying=\"1\"", std::string("isPlaying=\"") + (on ? "1" : "0") + "\"");
	song.insert(song.find("</sessionClips>"), clip);
}

/// A disk that won't take the files with this in their names.
class SmallDisk : public master_record::Files {
public:
	explicit SmallDisk(std::string refuses) : refuses_(std::move(refuses)) {}
	int create(std::string const& path) override { return path.find(refuses_) != std::string::npos ? -ENOSPC : files_.create(path); }
	long write(int fd, void const* bytes, size_t count, uint64_t at) override { return files_.write(fd, bytes, count, at); }
	void close(int fd) override { files_.close(fd); }
	int rename(std::string const& from, std::string const& to) override { return files_.rename(from, to); }
	bool exists(std::string const& path) override { return files_.exists(path); }
	bool makeFolder(std::string const& path) override {
		if (stopAtTheClips && path.ends_with("Clips")) {
			host_stop::request();
		}
		return files_.makeFolder(path);
	}
	int sync(int fd) override { return files_.sync(fd); }
	void syncFolder(std::string const& path) override { files_.syncFolder(path); }
	int truncate(int fd, uint64_t bytes) override { return files_.truncate(fd, bytes); }
	void remove(std::string const& path) override { files_.remove(path); }
	bool stopAtTheClips = false;

private:
	std::string refuses_;
	master_record::Files& files_ = master_record::posixFiles();
};

} // namespace exported
