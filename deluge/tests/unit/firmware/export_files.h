// How an export's folder is named while it is being written (../bounce/export_folder.h), and what is left of one that was cut
// off: for the exporter, and for the engine, which clears that when it starts (export_job.h). No firmware.
#pragma once
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <unistd.h>
#include <vector>

namespace export_files {
/// The hidden folder's name: a dot, the folder's, and this, by which the next export knows one that was left.
constexpr char const* kUnfinished = ".deluq-tracks";
/// In the hidden folder until it has its name: a finished export, or another's folder, whatever its name, has none.
constexpr char const* kMark = ".unfinished";

/// A name that every computer's file system takes.
inline std::string inAFileName(std::string const& name) {
	std::string safe;
	for (unsigned char const c : name) {
		safe += c < ' ' || c > '~' || std::string_view("<>:\"/\\|?*").find(char(c)) != std::string_view::npos ? '_' : char(c);
	}
	safe.erase(safe.find_last_not_of(" .") + 1);
	return safe.substr(0, 100);
}

struct Unfinished {
	int cleared = 0;      ///< Nobody held them, and they are gone
	bool running = false; ///< An export holds one: it is being written
};
/// The unfinished exports in this folder: a hidden folder of such a name, with the mark in it. An export holds its own until it is
/// finished. With clear, those that nobody holds are removed.
inline Unfinished unfinishedIn(std::filesystem::path const& beside, bool clear) {
	namespace fs = std::filesystem;
	Unfinished found;
	std::error_code error;
	std::vector<fs::path> left;
	for (fs::directory_iterator entry(beside, error), end; !error && entry != end; entry.increment(error)) {
		std::string const name = entry->path().filename().string();
		std::error_code ignored;
		// The mark is made once the folder is held: looking at it before that could be in the way of whoever is about to hold it.
		if (name.front() == '.' && name.ends_with(kUnfinished) && entry->is_directory(ignored) && !entry->is_symlink(ignored)
		    && fs::exists(entry->path() / kMark, ignored)) {
			left.push_back(entry->path());
		}
	}
	for (auto const& folder : left) {
		int const fd = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (fd < 0) {
			continue;
		}
		if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
			found.running = true;
		}
		else if (std::error_code failed; clear && fs::exists(folder / kMark, failed)) { // else it was finished meanwhile
			fs::remove_all(folder, failed);
			found.cleared += !failed;
		}
		::close(fd);
	}
	return found;
}
} // namespace export_files
