// The master recorder (master_record.h). Only FrameRing::push() runs on the player's thread; everything else on a
// writer thread or the thread that starts and stops a recording.
#include "master_record.h"
#include "free_room.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <regex>
#include <sched.h>
#include <sys/stat.h>
#include <unistd.h>

namespace master_record {
namespace {
void put32(uint8_t* at, uint32_t value) {
	at[0] = value & 0xFF;
	at[1] = (value >> 8) & 0xFF;
	at[2] = (value >> 16) & 0xFF;
	at[3] = (value >> 24) & 0xFF;
}
void put16(uint8_t* at, uint16_t value) {
	at[0] = value & 0xFF;
	at[1] = value >> 8;
}

/// The file system. Large-file offsets (pwrite64), so a 32-bit build (the board's armhf, the PC's -m32) writes past
/// 2 GB.
class PosixFiles : public Files {
public:
	int create(std::string const& path) override {
		int const fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_LARGEFILE, 0644);
		return fd < 0 ? -errno : fd;
	}
	long write(int fd, void const* bytes, size_t count, uint64_t at) override {
		ssize_t n;
		do {
			n = ::pwrite64(fd, bytes, count, (off64_t)at);
		} while (n < 0 && errno == EINTR);
		return n < 0 ? -errno : (long)n;
	}
	int openExisting(std::string const& path) override {
		int const fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC | O_LARGEFILE);
		return fd < 0 ? -errno : fd;
	}
	int sync(int fd) override { return ::fdatasync(fd) == 0 ? 0 : -errno; }
	void syncFolder(std::string const& path) override {
		int const fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (fd >= 0) {
			::fsync(fd);
			::close(fd);
		}
	}
	int truncate(int fd, uint64_t bytes) override { return ::ftruncate64(fd, (off64_t)bytes) == 0 ? 0 : -errno; }
	void remove(std::string const& path) override { ::unlink(path.c_str()); }
	std::vector<std::string> list(std::string const& folder) override {
		std::vector<std::string> names;
		if (DIR* dir = ::opendir(folder.c_str()); dir != nullptr) {
			while (dirent* entry = ::readdir(dir)) {
				names.emplace_back(entry->d_name);
			}
			::closedir(dir);
		}
		return names;
	}
	int64_t size(std::string const& path) override {
		struct stat64 st{};
		return ::stat64(path.c_str(), &st) == 0 ? (int64_t)st.st_size : -1;
	}
	void close(int fd) override { ::close(fd); }
	int rename(std::string const& from, std::string const& to) override {
		return ::rename(from.c_str(), to.c_str()) == 0 ? 0 : -errno;
	}
	bool exists(std::string const& path) override {
		struct stat st{};
		return ::stat(path.c_str(), &st) == 0;
	}
	bool makeFolder(std::string const& path) override {
		for (size_t slash = path.find('/', 1); slash != std::string::npos; slash = path.find('/', slash + 1)) {
			::mkdir(path.substr(0, slash).c_str(), 0755);
		}
		::mkdir(path.c_str(), 0755);
		struct stat st{};
		return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
	}
};
} // namespace

Files& posixFiles() {
	static PosixFiles files;
	return files;
}

char const* stopText(Stop stop) {
	switch (stop) {
	case Stop::none:
		return "";
	case Stop::cantCreate:
		return "can't create the file";
	case Stop::diskFull:
		return "disk full (or a write failed)";
	case Stop::sizeCap:
		return "reached the WAV format's 4 GB limit";
	case Stop::cantFinish:
		return "couldn't finish the WAV";
	case Stop::noRoom:
		return "32 MB kept free";
	}
	return "";
}

void wavHeader(uint8_t (&header)[kWavHeaderBytes], uint32_t dataBytes) {
	std::memcpy(header, "RIFF", 4);
	put32(header + 4, 36 + dataBytes);
	std::memcpy(header + 8, "WAVEfmt ", 8);
	put32(header + 16, 16);
	put16(header + 20, 1); // PCM
	put16(header + 22, kWavChannels);
	put32(header + 24, kSampleRate);
	put32(header + 28, kSampleRate * kWavBytesPerFrame);
	put16(header + 32, kWavBytesPerFrame);
	put16(header + 34, 24);
	std::memcpy(header + 36, "data", 4);
	put32(header + 40, dataBytes);
}

namespace {
std::string songPrefix(std::string_view song) {
	// Keep a dated take short enough for the Push's saved banner. A leading dot would hide the finished file.
	constexpr std::string_view trim = " .\t\r\n\v\f";
	auto const first = song.find_first_not_of(trim);
	if (first == std::string_view::npos) {
		return "DELUQ";
	}
	song.remove_prefix(first);
	song = song.substr(0, song.find_last_not_of(trim) + 1);
	std::string prefix;
	for (unsigned char c : song) {
		if (prefix.size() == 12) {
			break;
		}
		if ((c & 0xC0) == 0x80) {
			continue; // one underscore for the whole UTF-8 character
		}
		if (c < ' ' || c > '~' || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) {
			c = '_';
		}
		prefix += c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
	}
	prefix.erase(prefix.find_last_not_of(" .") + 1);
	// Windows treats CON.MIX-... as a device even with the rest of the name after the dot.
	if (auto const dot = prefix.find('.'); dot != std::string::npos) {
		std::string base = prefix.substr(0, dot);
		base.erase(base.find_last_not_of(' ') + 1);
		if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL"
		    || (base.size() == 4 && (base.starts_with("COM") || base.starts_with("LPT"))
		        && base[3] >= '1' && base[3] <= '9')) {
			prefix[dot] = '_';
		}
	}
	return prefix.empty() ? "DELUQ" : prefix;
}
} // namespace

std::string recordingName(std::string_view song, std::time_t when, int64_t bootSeconds, int counter) {
	std::string text = songPrefix(song);
	std::tm local{};
	if (localtime_r(&when, &local) && local.tm_year >= 2026 - 1900) {
		char stamp[48];
		std::strftime(stamp, sizeof(stamp), "-%Y%m%d-%H%M%S", &local);
		text += stamp;
	}
	else {
		text += "-UNDATED-" + std::to_string(bootSeconds);
	}
	if (counter > 1) {
		text += "-" + std::to_string(counter);
	}
	return text + ".WAV";
}

WavFile::~WavFile() {
	if (fd_ >= 0) {
		discard(); // only finish() publishes; a failed finish has already closed its .part
	}
}

bool WavFile::create(std::string const& folder, std::string const& name) {
	folder_ = folder;
	path_ = folder + "/" + name;
	partPath_ = folder + "/." + name + ".part";
	frames_ = framesAtHeader_ = 0;
	stopAt_ = UINT64_MAX;
	stopped_ = Stop::none;
	fd_ = files_.create(partPath_);
	if (fd_ < 0 || !writeHeader()) {
		if (fd_ >= 0) {
			files_.close(fd_);
			files_.remove(partPath_); // no file without its header
		}
		fd_ = -1;
		partPath_.clear();
		path_.clear();
		stopped_ = Stop::cantCreate;
		return false;
	}
	return true;
}

bool WavFile::writeHeader() {
	uint8_t header[kWavHeaderBytes];
	wavHeader(header, (uint32_t)(frames_ * kWavBytesPerFrame));
	if (files_.write(fd_, header, sizeof(header), 0) != (long)sizeof(header)) {
		return false;
	}
	framesAtHeader_ = frames_;
	return true;
}

bool WavFile::write(int32_t const* frames, size_t count, size_t stride) {
	if (fd_ < 0 || stopped_ != Stop::none) {
		return false;
	}
	uint64_t const underCap = (options_.maxDataBytes - frames_ * kWavBytesPerFrame) / kWavBytesPerFrame;
	uint64_t const onDisk = stopAt_ > frames_ ? stopAt_ - frames_ : 0;
	uint64_t const room = std::min(underCap, onDisk);
	bool const capped = count >= room;
	if (capped) {
		count = (size_t)room;
	}
	packed_.resize(count * kWavBytesPerFrame);
	uint8_t* to = packed_.data();
	for (size_t i = 0; i < count; i++) {
		for (unsigned c = 0; c < kWavChannels; c++) {
			// The top 24 bits, little-endian: the sample's bytes 1 to 3.
			uint32_t const sample = (uint32_t)frames[i * stride + c];
			*to++ = (sample >> 8) & 0xFF;
			*to++ = (sample >> 16) & 0xFF;
			*to++ = (sample >> 24) & 0xFF;
		}
	}
	uint64_t const at = kWavHeaderBytes + frames_ * kWavBytesPerFrame;
	size_t done = 0;
	while (done < packed_.size()) {
		long const n = files_.write(fd_, packed_.data() + done, packed_.size() - done, at + done);
		if (n <= 0) {
			break;
		}
		done += (size_t)n;
	}
	// A frame cut short by a full disk isn't counted: the header's size says whole frames.
	frames_ += done / kWavBytesPerFrame;
	if (done < packed_.size()) {
		stopped_ = Stop::diskFull;
		return false;
	}
	if (capped) {
		stopped_ = underCap <= onDisk ? Stop::sizeCap : Stop::noRoom;
		return false;
	}
	if (frames_ - framesAtHeader_ >= options_.headerEveryFrames) {
		// The sizes, then the file on the disk: a power cut leaves a file that plays up to here.
		if (!writeHeader() || files_.sync(fd_) != 0) {
			stopped_ = Stop::diskFull;
			return false;
		}
	}
	return true;
}

bool WavFile::finalize() {
	bool const headerOk = writeHeader();
	if (!headerOk) {
		writeHeader(); // try to leave a playable .part even if the first write was short
	}
	uint64_t const bytes = kWavHeaderBytes + frames_ * kWavBytesPerFrame;
	bool const truncateOk = files_.truncate(fd_, bytes) == 0;
	if (!truncateOk) {
		files_.truncate(fd_, bytes); // part of a frame a full disk took: try again to cut it off
	}
	bool const syncOk = files_.sync(fd_) == 0; // the data on the disk before the name says it's finished
	files_.close(fd_);
	fd_ = -1;
	return headerOk && truncateOk && syncOk;
}

std::string WavFile::finish() {
	if (fd_ >= 0) {
		if (!finalize() || files_.rename(partPath_, path_) != 0) {
			stopped_ = Stop::cantFinish;
		}
		else {
			partPath_.clear();
			files_.syncFolder(folder_);
		}
	}
	return partPath_.empty() ? path_ : partPath_;
}

void WavFile::discard() {
	if (fd_ >= 0) {
		files_.close(fd_);
		fd_ = -1;
	}
	if (!partPath_.empty()) {
		files_.remove(partPath_);
		partPath_.clear();
		path_.clear();
	}
}

} // namespace master_record

namespace master_record {
namespace {
uint32_t powerOfTwoAtLeast(size_t frames) {
	uint32_t size = 1;
	while (size < frames) {
		size <<= 1;
	}
	return size;
}

/// The calling thread an ordinary one, whatever made it (the firmware's SCHED_FIFO thread, say): a writer waits on the
/// disk and must never hold up the engine or the player.
void becomeOrdinary() {
	sched_param param{};
	pthread_setschedparam(pthread_self(), SCHED_OTHER, &param);
}

void sleepSeconds(double seconds) {
	usleep((useconds_t)(seconds * 1e6));
}

std::string lengthText(uint64_t frames) {
	uint64_t const ms = frames * 1000 / kSampleRate + (frames * 1000 % kSampleRate >= kSampleRate / 2 ? 1 : 0);
	char text[48];
	std::snprintf(text, sizeof(text), "%llu:%02llu.%03llu", (unsigned long long)(ms / 60000),
	              (unsigned long long)(ms / 1000 % 60), (unsigned long long)(ms % 1000));
	return text;
}
} // namespace

FrameRing::FrameRing(size_t frames)
    : samples_((size_t)powerOfTwoAtLeast(frames) * kCardChannels, 0), mask_(powerOfTwoAtLeast(frames) - 1) {
}

bool FrameRing::push(int32_t const* frames, size_t count) noexcept {
	// Against close(): either it sees pushing_ and waits, or this sees the ring closed (both sequentially consistent).
	pushing_.store(true, std::memory_order_seq_cst);
	if (!open_.load(std::memory_order_seq_cst)) {
		pushing_.store(false, std::memory_order_release);
		return false;
	}
	uint32_t const write = write_.load(std::memory_order_relaxed);
	uint32_t const read = read_.load(std::memory_order_acquire);
	uint32_t const pendingGap = pendingGap_.load(std::memory_order_relaxed);
	uint32_t const gapWrite = gapWrite_.load(std::memory_order_relaxed);
	bool const noRoom = (size_t)(mask_ + 1) - (write - read) < count;
	// A gap must be placed before frames go in after it; with no room for it either, this period joins it.
	bool const noGapRoom = pendingGap > 0 && gapWrite - gapRead_.load(std::memory_order_acquire) >= kGaps;
	if (noRoom || noGapRoom) {
		dropped_.fetch_add((uint32_t)count, std::memory_order_relaxed);
		pendingGap_.store(pendingGap + (uint32_t)count, std::memory_order_relaxed);
		pushing_.store(false, std::memory_order_release);
		return false;
	}
	if (pendingGap > 0) {
		gaps_[gapWrite % kGaps] = {.at = write, .count = pendingGap};
		gapWrite_.store(gapWrite + 1, std::memory_order_release);
		pendingGap_.store(0, std::memory_order_relaxed);
	}
	for (size_t i = 0; i < count; i++) {
		std::memcpy(&samples_[((write + i) & mask_) * kCardChannels], frames + i * kCardChannels,
		            sizeof(int32_t) * kCardChannels);
	}
	write_.store(write + (uint32_t)count, std::memory_order_release);
	pushing_.store(false, std::memory_order_release);
	return true;
}

size_t FrameRing::pop(int32_t* into, size_t maxFrames, uint32_t& silenceBefore) {
	uint32_t const read = read_.load(std::memory_order_relaxed);
	uint32_t const write = write_.load(std::memory_order_acquire);
	size_t count = std::min<size_t>(write - read, maxFrames);
	silenceBefore = 0;
	// A gap is published before the frames after it (both release), so one at read is seen with them.
	uint32_t const gapRead = gapRead_.load(std::memory_order_relaxed);
	uint32_t const gapWrite = gapWrite_.load(std::memory_order_acquire);
	if (gapRead != gapWrite && count > 0) {
		// A copy: once gapRead_ moves on, the producer may write a new gap into this slot.
		Gap const gap = gaps_[gapRead % kGaps];
		if (gap.at == read) {
			silenceBefore = gap.count;
			gapRead_.store(gapRead + 1, std::memory_order_release);
		}
		// The next gap ends this pop.
		uint32_t const next = gapRead + (gap.at == read ? 1u : 0u);
		if (next != gapWrite) {
			count = std::min<size_t>(count, gaps_[next % kGaps].at - read);
		}
	}
	for (size_t i = 0; i < count; i++) {
		std::memcpy(into + i * kCardChannels, &samples_[((read + i) & mask_) * kCardChannels],
		            sizeof(int32_t) * kCardChannels);
	}
	read_.store(read + (uint32_t)count, std::memory_order_release);
	return count;
}

void FrameRing::open() {
	// Closed: the producer only reads read_, and writes nothing until open_ below.
	read_.store(write_.load(std::memory_order_acquire), std::memory_order_release);
	gapRead_.store(gapWrite_.load(std::memory_order_acquire), std::memory_order_release);
	pendingGap_.store(0, std::memory_order_relaxed);
	dropped_.store(0, std::memory_order_relaxed);
	open_.store(true, std::memory_order_seq_cst);
}

void FrameRing::close() {
	open_.store(false, std::memory_order_seq_cst);
	while (pushing_.load(std::memory_order_seq_cst)) {
		std::this_thread::yield(); // a push is at most a period's copy
	}
}

namespace {
constexpr size_t kChunkFrames = 4096; // what a writer takes from its ring at a time
}

Recorder::Recorder(Options options)
    : options_(std::move(options)), ring_(options_.ringFrames), wav_(*options_.files, options_.wav),
      chunk_(kChunkFrames * kCardChannels), silence_(kChunkFrames * kCardChannels, 0) {
	recoverParts(*options_.files, options_.folder, [this](std::string const& line) {
		if (options_.log) {
			options_.log(line);
		}
		else {
			std::printf("%s\n", line.c_str());
		}
	});
}

std::vector<std::string> Recorder::recoverParts(Files& files, std::string const& folder,
                                                std::function<void(std::string const&)> const& log) {
	std::vector<std::string> recovered;
	// Bounces share the folder and the .WAV.part ending. Only repair names the recorder makes.
	std::regex const take(R"(\.(.{1,12})-([0-9]{8}-[0-9]{6}|UNDATED-[0-9]+)(-[0-9]+)?\.WAV\.part)");
	for (std::string const& entry : files.list(folder)) {
		std::smatch match;
		if (!std::regex_match(entry, match, take) || songPrefix(match[1].str()) != match[1].str()) {
			continue;
		}
		std::string const part = folder + "/" + entry;
		std::string name = entry.substr(1, entry.size() - 1 - 5); // strip the leading dot and .part
		if (files.exists(folder + "/" + name)) {
			name = name.substr(0, name.size() - 4) + "-RECOVERED.WAV";
		}
		int64_t const size = files.size(part);
		int const fd = files.openExisting(part);
		if (size < 0 || fd < 0 || files.exists(folder + "/" + name)) {
			if (fd >= 0) {
				files.close(fd);
			}
			log("master record: can't recover " + part);
			continue;
		}
		uint64_t const data =
		    std::min<uint64_t>(size > kWavHeaderBytes ? (uint64_t)size - kWavHeaderBytes : 0, kMaxWavDataBytes)
		    / kWavBytesPerFrame * kWavBytesPerFrame;
		uint8_t header[kWavHeaderBytes];
		wavHeader(header, (uint32_t)data);
		bool const ok = files.write(fd, header, sizeof(header), 0) == (long)sizeof(header)
		                && files.truncate(fd, kWavHeaderBytes + data) == 0;
		bool const synced = files.sync(fd) == 0;
		files.close(fd);
		if (!ok || !synced || files.rename(part, folder + "/" + name) != 0) {
			log("master record: can't recover " + part);
			continue;
		}
		files.syncFolder(folder);
		uint64_t const frames = data / kWavBytesPerFrame;
		log("master record: recovered " + folder + "/" + name + ", " + lengthText(frames) + " ("
		    + std::to_string(frames) + " frames), left unfinished by a crash or power cut");
		recovered.push_back(folder + "/" + name);
	}
	return recovered;
}

Recorder::~Recorder() {
	stop();
}

std::string Recorder::folderFromEnvironment() {
	if (char const* folder = std::getenv("DELUQ_RECORDINGS"); folder != nullptr && folder[0] != '\0') {
		return folder;
	}
	if (char const* share = std::getenv("DELUQ_SHARE"); share != nullptr && share[0] != '\0') {
		return std::string(share) + "/RECORDINGS";
	}
	char const* home = std::getenv("HOME");
	return std::string(home != nullptr ? home : "") + "/deluq-share/RECORDINGS";
}

std::string Recorder::name() const {
	std::lock_guard lock(control_);
	return name_;
}

bool Recorder::start(std::string_view song) {
	std::lock_guard lock(control_);
	if (shutDown_) {
		return false;
	}
	if (writer_.joinable()) {
		if (recording_.load() && !stopping_.load() && stopped_.load() == Stop::none) {
			return false; // recording
		}
		writer_.join(); // a stop asked for, or stopped by itself (the disk filled): its file finished first
	}
	Files& files = *options_.files;
	uint32_t const reading = options_.room != nullptr ? options_.room->last().number : 0;
	std::optional<uint64_t> const left = framesLeft(); // the last reading: a press never waits for the disk
	if (left && *left < (uint64_t)free_room::kFullSeconds * kSampleRate) {
		stopped_.store(Stop::noRoom);
		say("master record: refused (disk full)");
		return false;
	}
	roomSeen_.store(reading);
	endAt_.store(left.value_or(UINT64_MAX));
	frames_.store(0);
	gaps_.store(0);
	lastGapAt_.store(0);
	silenced_ = 0;
	stopped_.store(Stop::none);
	result_ = {};
	auto const log = [this](std::string const& line) { say(line); };
	if (!files.makeFolder(options_.folder)) {
		stopped_.store(Stop::cantCreate);
		log("master record: can't make the folder " + options_.folder);
		return false;
	}
	std::time_t const now = options_.now();
	timespec uptime{};
	clock_gettime(CLOCK_BOOTTIME, &uptime); // once for all tries, even if the next second ticks over

	std::string name;
	for (int counter = 1;; counter++) {
		name = recordingName(song, now, uptime.tv_sec, counter);
		if (!files.exists(options_.folder + "/" + name) && !files.exists(options_.folder + "/." + name + ".part")) {
			break;
		}
	}
	name_ = name;
	if (!wav_.create(options_.folder, name)) {
		stopped_.store(Stop::cantCreate);
		log("master record: can't create " + options_.folder + "/" + name);
		return false;
	}
	wav_.stopAt(endAt_.load());
	stopping_.store(false);
	ring_.open();
	recording_.store(true);
	writer_ = std::thread([this] { write(); });
	return true;
}

void Recorder::write() {
	becomeOrdinary();
	for (;;) {
		bool const stopping = stopping_.load(std::memory_order_acquire);
		if (stopping) {
			ring_.close(); // nothing more after this, so the drain below is everything handed on before stop()
		}
		countRoom();
		uint32_t silence = 0;
		size_t const count = ring_.pop(chunk_.data(), kChunkFrames, silence);
		if (count > 0) {
			if (!writeSilence(silence) || !wav_.write(chunk_.data(), count, kCardChannels)) {
				ring_.close();
				stopped_.store(wav_.stopped());
				break;
			}
			frames_.store(wav_.frames(), std::memory_order_relaxed);
			continue;
		}
		if (stopping) {
			// Frames dropped after the last that went in: silence at the end, so the file covers the time recorded.
			if (!writeSilence(ring_.dropped() - silenced_)) {
				stopped_.store(wav_.stopped());
			}
			break;
		}
		sleepSeconds(options_.pollSeconds);
	}
	finished();
}

bool Recorder::writeSilence(uint32_t frames) {
	if (frames == 0) {
		return true;
	}
	gaps_.fetch_add(1, std::memory_order_relaxed);
	lastGapAt_.store(wav_.frames(), std::memory_order_relaxed);
	silenced_ += frames;
	while (frames > 0) {
		uint32_t const now = std::min<uint32_t>(frames, kChunkFrames);
		if (!wav_.write(silence_.data(), now, kCardChannels)) {
			return false;
		}
		frames -= now;
	}
	frames_.store(wav_.frames(), std::memory_order_relaxed);
	return true;
}

void Recorder::finished() {
	result_.dropped = ring_.dropped();
	result_.gaps = gaps_.load();
	result_.path = wav_.finish();
	result_.frames = wav_.frames();
	result_.stopped = wav_.stopped();
	frames_.store(result_.frames);
	stopped_.store(result_.stopped);
	std::string line = "master record: " + result_.path + ", " + lengthText(result_.frames) + " ("
	                   + std::to_string(result_.frames) + " frames), " + std::to_string(result_.dropped) + " dropped";
	if (result_.dropped > 0) {
		line += " (the disk too slow: silence in their place, " + std::to_string(result_.gaps) + " gaps)";
	}
	if (result_.stopped != Stop::none) {
		line += std::string(", stopped: ") + stopText(result_.stopped);
	}
	if (options_.log) {
		options_.log(line);
	}
	else {
		std::printf("%s\n", line.c_str());
	}
	recording_.store(false, std::memory_order_release);
	if (options_.room != nullptr) {
		options_.room->look();
	}
}

void Recorder::say(std::string const& line) const {
	if (options_.log) {
		options_.log(line);
	}
	else {
		std::printf("%s\n", line.c_str());
	}
}

/// The frames a take can still write: by the last reading, less what has been written since a take took it in.
std::optional<uint64_t> Recorder::framesLeft() const {
	if (options_.room == nullptr) {
		return std::nullopt;
	}
	free_room::Reader::Reading const reading = options_.room->last();
	if (recording_.load(std::memory_order_acquire) || reading.number == roomSeen_.load()) {
		uint64_t const endAt = endAt_.load(), frames = frames_.load();
		if (endAt == UINT64_MAX) {
			return std::nullopt;
		}
		return endAt > frames ? endAt - frames : 0;
	}
	if (!reading.freeBytes) {
		return std::nullopt;
	}
	return free_room::forTakes(*reading.freeBytes) / kWavBytesPerFrame;
}

/// The writer's: a new reading moves the take's end, nearer at once, further only by a minute or more.
void Recorder::countRoom() {
	if (options_.room == nullptr) {
		return;
	}
	free_room::Reader::Reading const reading = options_.room->last();
	if (reading.number == roomSeen_.load()) {
		return;
	}
	if (reading.freeBytes) { // else it is counted on from the last one that could be read
		uint64_t const now = wav_.frames() + free_room::forTakes(*reading.freeBytes) / kWavBytesPerFrame;
		uint64_t const endAt = endAt_.load();
		if (now < endAt || now - endAt >= (uint64_t)free_room::kRaiseSeconds * kSampleRate) {
			endAt_.store(now);
			wav_.stopAt(now);
		}
	}
	roomSeen_.store(reading.number);
}

void Recorder::requestStop() {
	std::lock_guard lock(control_);
	if (writer_.joinable()) {
		stopping_.store(true, std::memory_order_release);
	}
}

Recorder::Result Recorder::stop() {
	std::lock_guard lock(control_);
	if (!writer_.joinable()) {
		return result_;
	}
	stopping_.store(true, std::memory_order_release);
	writer_.join();
	return result_;
}

Recorder::Result Recorder::shutdown() {
	{
		std::lock_guard lock(control_);
		shutDown_ = true;
	}
	return stop();
}

bool Recorder::toggle() {
	if (recording_.load()) { // stop() and start() each take the lock
		stop();
		return false;
	}
	return start();
}

Recorder::Status Recorder::status() const {
	std::optional<uint64_t> const left = framesLeft();
	return {.recording = recording_.load(std::memory_order_acquire),
	        .stopped = stopped_.load(std::memory_order_relaxed),
	        .frames = frames_.load(std::memory_order_relaxed),
	        .dropped = ring_.dropped(),
	        .gaps = gaps_.load(std::memory_order_relaxed),
	        .lastGapAt = lastGapAt_.load(std::memory_order_relaxed),
	        .left = left ? std::optional((uint32_t)std::min<uint64_t>(*left / kSampleRate, UINT32_MAX)) : std::nullopt};
}

RawTap::RawTap(size_t ringFrames) : ring_(ringFrames), chunk_(kChunkFrames * kCardChannels) {
}

RawTap::~RawTap() {
	stop();
}

bool RawTap::start(char const* path) {
	stop();
	file_ = std::fopen(path, "wb");
	if (file_ == nullptr) {
		return false;
	}
	stopping_.store(false);
	ring_.open();
	writer_ = std::thread([this] {
		becomeOrdinary();
		for (;;) {
			bool const stopping = stopping_.load(std::memory_order_acquire);
			if (stopping) {
				ring_.close();
			}
			uint32_t silence = 0; // the raw tap leaves gaps out: it is a test's copy, not a recording
			size_t const count = ring_.pop(chunk_.data(), kChunkFrames, silence);
			if (count > 0) {
				std::fwrite(chunk_.data(), sizeof(int32_t) * kCardChannels, count, file_);
				continue;
			}
			if (stopping) {
				break;
			}
			sleepSeconds(0.01);
		}
	});
	return true;
}

void RawTap::stop() {
	if (writer_.joinable()) {
		stopping_.store(true, std::memory_order_release);
		writer_.join();
	}
	if (file_ != nullptr) {
		std::fclose(file_);
		file_ = nullptr;
	}
}

} // namespace master_record
