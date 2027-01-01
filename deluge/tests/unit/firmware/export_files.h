// How an export's folder is named while it is being written (../bounce/export_folder.h), and what is left of one that was cut
// off, its copy of the card and its song's file with it: for the exporter, and for the engine, which clears that when it starts
// (export_job.h, export_command_engine.cpp). Only what has a name that an export gives is ever removed, and nothing by way of a
// symbolic link. No firmware.
#pragma once
#include <algorithm>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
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

/// For the exporter's copy of the card: a folder of this name and six letters or digits (mkdtemp), held while its job is there;
/// in it, a file of this name and six more (mkstemp).
constexpr std::string_view kCopyFolder = "deluq-export-";
constexpr std::string_view kCopy = "deluq-bounce-card-";

namespace detail {
inline bool isLetterOrDigit(char c) {
	return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
inline bool isWithSix(std::string_view name, std::string_view before) {
	return name.size() == before.size() + 6 && name.starts_with(before)
	       && std::all_of(name.end() - 6, name.end(), isLetterOrDigit);
}
/// A folder itself, not one that a link leads to.
class Folder {
public:
	Folder(int in, char const* name) : fd_(::openat(in, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) {}
	~Folder() {
		if (fd_ >= 0) {
			::close(fd_);
		}
	}
	Folder(Folder const&) = delete;
	Folder& operator=(Folder const&) = delete;
	[[nodiscard]] int fd() const { return fd_; }
	[[nodiscard]] std::vector<std::string> names() const {
		namespace fs = std::filesystem;
		std::vector<std::string> all;
		// By its descriptor, so that it is this folder whatever its name leads to by now. Not readdir(): FatFs has a DIR of its own
		std::error_code error;
		fs::directory_iterator entry(fd_ < 0 ? fs::path() : fs::path("/proc/self/fd") / std::to_string(fd_), error);
		for (fs::directory_iterator const end; !error && entry != end; entry.increment(error)) {
			all.push_back(entry->path().filename().string());
		}
		return all;
	}
	/// Removes a file in it: a file itself, no link and no folder.
	bool removeFile(std::string const& name) const {
		struct stat64 what {};
		return ::fstatat64(fd_, name.c_str(), &what, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(what.st_mode)
		       && ::unlinkat(fd_, name.c_str(), 0) == 0;
	}

private:
	int fd_;
};
} // namespace detail

/// The copies of the card that a power cut or a crash left in this folder, removed: how many. One that is held is a running job's.
/// Its folder goes only if nothing else is in it.
inline int clearCopies(std::filesystem::path const& temp) {
	int cleared = 0;
	detail::Folder const all(AT_FDCWD, temp.c_str());
	for (std::string const& name : all.names()) {
		if (!detail::isWithSix(name, kCopyFolder)) {
			continue;
		}
		detail::Folder const one(all.fd(), name.c_str());
		if (one.fd() < 0 || ::flock(one.fd(), LOCK_EX | LOCK_NB) != 0) {
			continue;
		}
		bool any = false;
		for (std::string const& copy : one.names()) {
			any = (detail::isWithSix(copy, kCopy) && one.removeFile(copy)) || any;
		}
		any = ::unlinkat(all.fd(), name.c_str(), AT_REMOVEDIR) == 0 || any;
		cleared += any;
	}
	return cleared;
}

/// The songs' files left in the folder that is only for them, removed: each has its export's date and time at the end.
inline void clearSongs(std::filesystem::path const& folder) {
	constexpr std::string_view kEnd = "-dddddddd-dddddd.XML"; // d: a digit
	detail::Folder const songs(AT_FDCWD, folder.c_str());
	for (std::string const& name : songs.names()) {
		if (name.size() > kEnd.size()
		    && std::equal(kEnd.begin(), kEnd.end(), name.end() - ptrdiff_t(kEnd.size()),
		                  [](char wanted, char c) { return wanted == 'd' ? c >= '0' && c <= '9' : c == wanted; })) {
			songs.removeFile(name);
		}
	}
}
} // namespace export_files
