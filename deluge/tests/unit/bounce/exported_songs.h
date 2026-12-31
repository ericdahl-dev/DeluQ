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
#include <vector>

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

/// A drum of a kit: a sine, with what else its sound and its row's params have.
struct DrumOfAKit {
	std::string name;
	int transpose = 0;
	std::string notes;                                   ///< As note()s
	std::string sound = "polyphonic=\"poly\"";           ///< Attributes of the sound
	std::string params = "reverbAmount=\"0x80000000\""; ///< Attributes of the row's params
};
/// A clip of a kit with these drums' rows. A drum without notes has a row all the same.
inline std::string kitClip(std::string const& name, std::vector<DrumOfAKit> const& drums, int ticks, int section, std::string const& kitParams) {
	std::string rows;
	for (size_t i = 0; i < drums.size(); i++) {
		rows += "<noteRow drumIndex=\"" + std::to_string(i) + "\"" + (drums[i].notes.empty() ? "" : " noteData=\"0x" + drums[i].notes + "\"")
		        + ">\n<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\" " + drums[i].params
		        + ">\n<envelope1 attack=\"0x80000000\" decay=\"0x90000000\" sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n</soundParams>\n</noteRow>\n";
	}
	return "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"" + name + "\" instrumentPresetFolder=\"KITS\" isPlaying=\""
	       + (section == 0 ? "1" : "0") + "\" isSoloing=\"0\" length=\"" + std::to_string(ticks) + "\" section=\"" + std::to_string(section)
	       + "\" affectEntire=\"0\">\n<kitParams " + kitParams + " />\n<noteRows>\n" + rows + "</noteRows>\n</instrumentClip>\n";
}
constexpr char const* kPlainKit = "volume=\"0x00000000\" pan=\"0x00000000\" reverbAmount=\"0x80000000\"";
/// A kit as the song's last track, so the song view's first, with a clip in the first section.
inline void addKit(std::string& song, std::string const& name, std::vector<DrumOfAKit> const& drums, std::string const& kitParams = kPlainKit, int ticks = 384) {
	std::string sounds;
	for (DrumOfAKit const& drum : drums) {
		sounds += "<sound name=\"" + drum.name + "\" voicePriority=\"1\" " + drum.sound + " mode=\"subtractive\" lpfMode=\"24dB\" modFXType=\"none\">\n"
		          "<osc1 type=\"sine\" transpose=\"" + std::to_string(drum.transpose) + "\" retrigPhase=\"0\" />\n<osc2 type=\"sine\" />\n</sound>\n";
	}
	replace(song, "</instruments>", "<kit presetName=\"" + name + "\" presetFolder=\"KITS\">\n<soundSources>\n" + sounds
	                                    + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n</instruments>");
	replace(song, "</sessionClips>", kitClip(name, drums, ticks, 0, kitParams) + "</sessionClips>");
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
		return (refusesFolder.empty() || !path.ends_with(refusesFolder)) && files_.makeFolder(path);
	}
	int sync(int fd) override { return files_.sync(fd); }
	void syncFolder(std::string const& path) override { files_.syncFolder(path); }
	int truncate(int fd, uint64_t bytes) override { return files_.truncate(fd, bytes); }
	void remove(std::string const& path) override { files_.remove(path); }
	bool stopAtTheClips = false;
	std::string refusesFolder; ///< The end of its name

private:
	std::string refuses_;
	master_record::Files& files_ = master_record::posixFiles();
};

} // namespace exported
