// The folder an export writes (bounce.h, Options::tracks). Until publish() it has a hidden name, so nobody finds half an
// export, and it is locked, so that no other export takes it for one that a power cut left. A hidden folder that was left is removed by
// the next export beside it.
#pragma once
#include "master_record.h"
#include <filesystem>
#include <string>
#include <vector>

class Output;

namespace bounce {

class ExportFolder {
public:
	explicit ExportFolder(master_record::Files& files) : files_(files) {}
	/// Without publish(): nothing is left of it.
	~ExportFolder();
	ExportFolder(ExportFolder const&) = delete;
	ExportFolder& operator=(ExportFolder const&) = delete;

	/// Makes it, for this folder, which must not be there. What went wrong, or "".
	std::string open(std::string const& folder);
	/// Makes a folder in it.
	bool add(std::string const& name);
	/// Writes a text file in it, onto the disk.
	bool write(std::string const& name, std::string const& text);
	/// Gives it its name; its files must be on the disk. What went wrong, or "".
	std::string publish();

	/// Where a file of this name goes.
	[[nodiscard]] std::string pathOf(std::string const& name) const { return (hidden_ / name).string(); }
	[[nodiscard]] master_record::Files& files() const { return files_; }

private:
	master_record::Files& files_;
	std::filesystem::path folder_;
	std::filesystem::path hidden_;
	std::vector<std::string> added_;
	int held_ = -1; ///< The hidden folder, open and locked
};

/// A name that every computer's file system takes.
std::string inAFileName(std::string const& name);

/// A track of the current song, as the song view shows it.
struct Column {
	Output const* output;
	int number; ///< Its column, from 1; a track without a clip comes after them
	/// It has a sound of its own: a synth, a kit or an audio track, not MIDI or CV.
	[[nodiscard]] bool sounds() const;
	/// What its files' names begin with: "01 BASS".
	[[nodiscard]] std::string fileName() const;
};
/// All of them, in the song's order from its last track.
std::vector<Column> columns();

} // namespace bounce
