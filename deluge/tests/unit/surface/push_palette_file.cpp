#include "push_palette_file.h"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace surface::push_palette_file {
namespace {
constexpr char const* kFirstLine = "DeluQ 1: a Push 2's factory colors, entries 1 to 63: red green blue white";

std::string asText(PushPalette::Colors const& colors) {
	std::ostringstream text;
	text << kFirstLine << '\n';
	int entry = 1;
	for (auto const& color : colors) {
		text << entry++;
		for (int const level : color) {
			text << ' ' << level;
		}
		text << '\n';
	}
	text << "end\n";
	return text.str();
}

/// The colors in the text, if it is what asText() writes for them, to the byte.
std::optional<PushPalette::Colors> fromText(std::string const& text) {
	std::istringstream in(text);
	std::string line;
	std::getline(in, line);
	PushPalette::Colors colors{};
	for (auto& color : colors) {
		int entry = 0;
		in >> entry;
		for (auto& level : color) {
			int value = 0;
			in >> value;
			level = uint8_t(value);
		}
	}
	return in && asText(colors) == text ? std::optional(colors) : std::nullopt;
}

bool writeAll(int descriptor, std::string const& text) {
	for (size_t done = 0; done < text.size();) {
		ssize_t const n = ::write(descriptor, text.data() + done, text.size() - done);
		if (n < 0 && errno != EINTR) {
			return false;
		}
		done += n > 0 ? size_t(n) : 0;
	}
	return true;
}

/// The rename itself on the disk. Some file systems can't sync a folder: the rename is then theirs to keep.
void syncFolderOf(std::string const& file) {
	size_t const slash = file.rfind('/');
	std::string const folder = slash == std::string::npos ? "." : file.substr(0, slash + 1);
	if (int const descriptor = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); descriptor >= 0) {
		::fsync(descriptor);
		::close(descriptor);
	}
}
} // namespace

Loaded load(std::string const& file) {
	errno = 0;
	std::ifstream in(file, std::ios::binary);
	if (!in) {
		return {{}, errno == ENOENT ? "no file " + file + " yet" : "can't read " + file + " (" + std::strerror(errno) + ")"};
	}
	std::ostringstream text;
	text << in.rdbuf();
	auto const colors = fromText(text.str());
	if (!colors) {
		return {{}, file + " is damaged: not used"};
	}
	if (PushPalette::delugeEntries(*colors) > 0) {
		return {{}, file + " holds DeluQ's own colors: not used"};
	}
	return {colors, "the factory colors, from " + file};
}

std::string save(std::string const& file, PushPalette::Colors const& colors) {
	std::string const fresh = file + ".new";
	int const descriptor = ::open(fresh.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (descriptor < 0) {
		return std::strerror(errno);
	}
	int why = writeAll(descriptor, asText(colors)) && ::fsync(descriptor) == 0 ? 0 : errno;
	if (::close(descriptor) != 0 && why == 0) {
		why = errno;
	}
	if (why == 0 && ::rename(fresh.c_str(), file.c_str()) != 0) {
		why = errno;
	}
	if (why != 0) {
		::unlink(fresh.c_str());
		return std::strerror(why);
	}
	syncFolderOf(file);
	return {};
}
} // namespace surface::push_palette_file
