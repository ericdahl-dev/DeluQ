#include "export_folder.h"
#include "definitions.h"
#include "model/instrument/kit.h"
#include "model/output.h"
#include "model/song/song.h"
#include "processing/sound/sound_drum.h"
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <sys/file.h>
#include <unistd.h>
#include <utility>

extern Song* currentSong;

namespace bounce {
namespace fs = std::filesystem;
namespace {
/// The hidden folder's name: a dot, the folder's, and this, by which the next export knows one that was left.
constexpr char const* kUnfinished = ".deluq-tracks";

/// In the hidden folder until it has its name: a finished export, or another's folder, whatever its name, has none.
constexpr char const* kMark = ".unfinished";

/// Removes what an export that was cut short left beside this one: a hidden folder of such a name, with the mark in it, that nobody
/// holds. An export holds its own until it is finished.
void removeLeftovers(fs::path const& beside) {
	std::error_code error;
	std::vector<fs::path> left;
	for (auto const& entry : fs::directory_iterator(beside, error)) {
		std::string const name = entry.path().filename().string();
		if (name.front() == '.' && name.ends_with(kUnfinished) && entry.is_directory(error) && !entry.is_symlink(error)) {
			left.push_back(entry.path());
		}
	}
	for (auto const& folder : left) {
		int const fd = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0 && fs::exists(folder / kMark, error)) {
			fs::remove_all(folder, error);
		}
		if (fd >= 0) {
			::close(fd);
		}
	}
}
fs::path beside(fs::path const& folder) {
	return folder.has_parent_path() ? folder.parent_path() : fs::path(".");
}
} // namespace

std::string inAFileName(std::string const& name) {
	std::string safe;
	for (unsigned char const c : name) {
		safe += c < ' ' || c > '~' || std::string_view("<>:\"/\\|?*").find(char(c)) != std::string_view::npos ? '_' : char(c);
	}
	safe.erase(safe.find_last_not_of(" .") + 1);
	return safe.substr(0, 100);
}

ExportFolder::~ExportFolder() {
	if (held_ >= 0) {
		std::error_code error;
		fs::remove_all(hidden_, error); // its own: it made it, and holds it
		::close(held_);
	}
}

std::string ExportFolder::open(std::string const& folder) {
	folder_ = fs::path(folder).lexically_normal();
	if (!folder_.has_filename()) {
		folder_ = folder_.parent_path();
	}
	if (files_.exists(folder_.string())) {
		return folder + " is there already";
	}
	removeLeftovers(beside(folder_));
	hidden_ = beside(folder_) / ("." + folder_.filename().string() + kUnfinished);
	if (files_.exists(hidden_.string()) || !files_.makeFolder(hidden_.string())) {
		return hidden_.string() + ": can't make the folder, or another export is writing it";
	}
	held_ = ::open(hidden_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (held_ < 0 || ::flock(held_, LOCK_EX | LOCK_NB) != 0) {
		if (held_ >= 0) {
			::close(std::exchange(held_, -1)); // another's, then: not to be removed
		}
		return hidden_.string() + ": can't hold the folder";
	}
	int const mark = ::open((hidden_ / kMark).c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
	if (mark < 0) {
		return hidden_.string() + ": can't write in the folder";
	}
	::close(mark);
	return "";
}

bool ExportFolder::add(std::string const& name) {
	added_.push_back(pathOf(name));
	bool const made = files_.makeFolder(added_.back());
	failed_ |= !made;
	return made;
}

bool ExportFolder::write(std::string const& name, std::string const& text) {
	int const fd = files_.create(pathOf(name));
	if (fd < 0) {
		failed_ = true;
		return false;
	}
	bool ok = true;
	for (size_t at = 0; ok && at < text.size();) {
		long const n = files_.write(fd, text.data() + at, text.size() - at, at);
		ok = n > 0;
		at += size_t(ok ? n : 0);
	}
	ok = ok && files_.sync(fd) == 0;
	files_.close(fd);
	if (!ok) {
		failed_ = true;
		files_.remove(pathOf(name));
	}
	return ok;
}

std::string ExportFolder::publish() {
	for (std::string const& folder : added_) {
		files_.syncFolder(folder);
	}
	files_.syncFolder(hidden_.string());
	if (int const error = files_.rename(hidden_.string(), folder_.string()); error != 0) {
		return folder_.string() + ": the folder couldn't get its name: " + std::strerror(-error);
	}
	::unlink((folder_ / kMark).c_str());
	files_.syncFolder(beside(folder_).string());
	::close(std::exchange(held_, -1));
	return "";
}

std::string ExportFolder::publishIncomplete() {
	fs::path const wanted = folder_;
	for (int i = 1; i == 1 || files_.exists(folder_.string()); i++) {
		folder_ = wanted.string() + " INCOMPLETE" + (i > 1 ? " " + std::to_string(i) : "");
	}
	return publish();
}

std::vector<Column> columns() {
	// The song view's first column is the song's last track, and a track without a clip has none (SessionView::gridTrackIndexFromTrack()).
	std::vector<Column> all;
	int number = 0;
	int withoutClips = 0;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		(output->getActiveClip() != nullptr ? number : withoutClips)++;
	}
	int after = number + withoutClips;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		all.insert(all.begin(), {output, output->getActiveClip() != nullptr ? number-- : after--});
	}
	return all;
}

bool Column::sounds() const {
	return output->type == OutputType::SYNTH || output->type == OutputType::KIT || output->type == OutputType::AUDIO;
}
namespace {
std::string numbered(int number, std::string const& name) {
	return inAFileName((number < 10 ? "0" : "") + std::to_string(number) + " " + name);
}
} // namespace
std::string Column::fileName() const {
	return numbered(number, output->name.get());
}
std::string DrumOfKit::fileName() const {
	return numbered(number, name);
}
namespace {
Drum const* firstDrumOf(Output const* output) {
	return output->type == OutputType::KIT ? static_cast<Kit const*>(output)->firstDrum : nullptr;
}
} // namespace
int Column::drumsElsewhere() const {
	int count = 0;
	for (Drum const* drum = firstDrumOf(output); drum != nullptr; drum = drum->next) {
		count += drum->type != DrumType::SOUND;
	}
	return count;
}
std::vector<DrumOfKit> Column::drums() const {
	std::vector<DrumOfKit> all;
	int place = 0;
	for (Drum const* drum = firstDrumOf(output); drum != nullptr; drum = drum->next) {
		place++;
		if (drum->type == DrumType::SOUND) {
			all.push_back({static_cast<SoundDrum const*>(drum), place, drum->drumName.empty() ? "DRUM " + std::to_string(place) : drum->drumName});
		}
	}
	return all;
}

} // namespace bounce
