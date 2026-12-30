#include "track_files.h"
#include "definitions.h"
#include "dsp/stereo_sample.h"
#include "haze/haze.h"
#include "model/output.h"
#include "model/song/song.h"
#include "track_outputs.h"
#include "util/functions.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <span>
#include <string_view>
#include <sys/file.h>
#include <unistd.h>
#include <utility>

extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace AudioEngine {
/// The reverb's sound of the last render, if it ran (audio_engine.cpp's own, which its header doesn't declare).
extern std::array<StereoSample, SSI_TX_BUFFER_NUM_SAMPLES> reverbOutputMemory;
} // namespace AudioEngine

namespace bounce {
namespace fs = std::filesystem;
namespace {
constexpr size_t kMostFrames = SSI_TX_BUFFER_NUM_SAMPLES; ///< Of a render
/// A track's level in the mix, up to a file's: as on the tracks' own outputs (track_outputs.cpp, which says why).
constexpr uint8_t kGainDoublings = 4;

constexpr size_t kBlock = 16384; ///< Frames gathered before they are written
/// -72 dBFS. The engine's reverb can go on for ever at -78, its arithmetic's own noise.
constexpr int32_t kQuiet = 1 << 19;
/// The hidden folder's name: a dot, the folder's, and this, by which the next export knows one that was left.
constexpr char const* kUnfinished = ".deluq-tracks";
constexpr StereoSample kNothing[kMostFrames]{};

int32_t in24Bits(int32_t sample) {
	return sample >> 8;
}
bool isSilent(StereoSample const& frame) {
	return in24Bits(frame.l) == 0 && in24Bits(frame.r) == 0;
}
uint8_t* put(uint8_t* to, int32_t sample) {
	*to++ = uint8_t(sample >> 8);
	*to++ = uint8_t(sample >> 16);
	*to++ = uint8_t(sample >> 24);
	return to;
}

/// One track's WAV. There is no file until something sounds, and it has one channel until left and right differ. Blocks of
/// silence aren't written: the file system reads them as zeros.
class TrackWav {
public:
	TrackWav(master_record::Files& files, std::string path) : files_(files), path_(std::move(path)) { block_.reserve(kBlock); }
	~TrackWav() { remove(); }
	TrackWav(TrackWav const&) = delete;
	TrackWav& operator=(TrackWav const&) = delete;

	void write(StereoSample const* frames, size_t count) {
		while (count > 0) {
			size_t const now = std::min(count, kBlock - block_.size());
			block_.insert(block_.end(), frames, frames + now);
			frames += now;
			count -= now;
			if (block_.size() == kBlock) {
				flush();
			}
		}
	}
	/// Writes what is gathered.
	void flush() {
		size_t const count = block_.size();
		if (!std::all_of(block_.begin(), block_.end(), isSilent)) {
			for (size_t i = 0; i < count; i++) {
				int32_t const loudest = int32_t(std::max(magnitude(block_[i].l), magnitude(block_[i].r)));
				peak_ = std::max(peak_, loudest);
				soundsUntil_ = loudest > kQuiet ? at_ + i + 1 : soundsUntil_;
			}
			if (failed_.empty()) {
				writeBlock();
			}
		}
		at_ += count;
		block_.clear();
	}
	/// Cut or filled up to this many frames, with its header. Not yet on the disk.
	void close(uint64_t frames) {
		if (fd_ < 0) {
			return;
		}
		uint64_t const data = frames * frameBytes();
		uint8_t header[master_record::kWavHeaderBytes];
		master_record::wavHeader(header, uint32_t(data));
		uint32_t const riff = uint32_t(36 + data + (data & 1)); // a chunk of odd length has a byte more after it
		for (int i = 0; i < 4; i++) {
			header[4 + i] = uint8_t(riff >> (8 * i));
		}
		if (!stereo_) {
			header[22] = 1;
			uint32_t const bytesASecond = master_record::kSampleRate * 3;
			for (int i = 0; i < 4; i++) {
				header[28 + i] = uint8_t(bytesASecond >> (8 * i));
			}
			header[32] = 3;
		}
		if (files_.truncate(fd_, sizeof(header) + data + (data & 1)) != 0 || !writeAll(header, sizeof(header), 0)) {
			fail("the disk is full, or a write failed");
		}
	}
	/// On the disk.
	void sync() {
		if (fd_ >= 0 && files_.sync(fd_) != 0) {
			fail("the disk couldn't take it");
		}
		if (fd_ >= 0) {
			files_.close(std::exchange(fd_, -1));
			done_ = true;
		}
	}
	/// Gone from the folder. Nothing if there was no file.
	void remove() {
		if (fd_ >= 0) {
			files_.close(std::exchange(fd_, -1));
			files_.remove(path_);
		}
		else if (std::exchange(done_, false)) {
			files_.remove(path_);
		}
	}
	/// The folder has its name: the file stays.
	void keep() { done_ = false; }

	[[nodiscard]] bool stereo() const { return stereo_; }
	[[nodiscard]] int32_t peak() const { return peak_; }
	[[nodiscard]] uint64_t soundsUntil() const { return soundsUntil_; }
	[[nodiscard]] std::string const& failed() const { return failed_; }

private:
	static uint32_t magnitude(int32_t sample) {
		return sample == INT32_MIN ? uint32_t(INT32_MAX) : uint32_t(std::abs(sample));
	}
	[[nodiscard]] unsigned frameBytes() const { return stereo_ ? 6 : 3; }
	[[nodiscard]] uint64_t placeOf(uint64_t frame) const { return master_record::kWavHeaderBytes + frame * frameBytes(); }

	void writeBlock() {
		if (fd_ < 0) {
			fd_ = files_.create(path_);
			if (fd_ < 0) {
				fail("the file couldn't be made");
				return;
			}
		}
		bool const differs = std::any_of(block_.begin(), block_.end(), [](StereoSample const& frame) {
			return in24Bits(frame.l) != in24Bits(frame.r); });
		if (!stereo_ && differs && !widen()) {
			fail("the disk is full, or a write failed");
			return;
		}
		packed_.resize(block_.size() * frameBytes());
		uint8_t* to = packed_.data();
		for (StereoSample const& frame : block_) {
			to = put(to, frame.l);
			to = stereo_ ? put(to, frame.r) : to;
		}
		if (!writeAll(packed_.data(), packed_.size(), placeOf(at_))) {
			fail("the disk is full, or a write failed");
		}
	}
	/// Two channels from now on: what is written gets its second, from its end to its start, as each frame's new place is
	/// after its old one.
	bool widen() {
		int const in = ::open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_LARGEFILE);
		bool ok = in >= 0;
		std::vector<uint8_t> narrow(kBlock * 3);
		std::vector<uint8_t> wide(kBlock * 6);
		for (uint64_t end = at_; ok && end > 0; end -= std::min<uint64_t>(end, kBlock)) {
			size_t const count = size_t(std::min<uint64_t>(end, kBlock));
			uint64_t const first = end - count;
			std::fill(narrow.begin(), narrow.end(), 0); // past the file's end is silence that wasn't written
			ssize_t const got = ::pread64(in, narrow.data(), count * 3, off64_t(master_record::kWavHeaderBytes + first * 3));
			for (size_t i = 0; i < count; i++) {
				std::copy_n(&narrow[i * 3], 3, &wide[i * 6]);
				std::copy_n(&narrow[i * 3], 3, &wide[i * 6 + 3]);
			}
			ok = got >= 0 && writeAll(wide.data(), count * 6, master_record::kWavHeaderBytes + first * 6);
		}
		if (in >= 0) {
			::close(in);
		}
		stereo_ = true;
		return ok;
	}
	bool writeAll(uint8_t const* bytes, size_t count, uint64_t at) {
		while (count > 0) {
			long const n = files_.write(fd_, bytes, count, at);
			if (n <= 0) {
				return false;
			}
			bytes += n;
			at += uint64_t(n);
			count -= size_t(n);
		}
		return true;
	}
	void fail(char const* why) {
		failed_ = why;
		remove();
	}

	master_record::Files& files_;
	std::string path_;
	int fd_ = -1;
	bool done_ = false; ///< Written, and in a folder that may yet be given up
	bool stereo_ = false;
	uint64_t at_ = 0; ///< Frames ahead of the block
	uint64_t soundsUntil_ = 0;
	int32_t peak_ = 0;
	std::string failed_;
	std::vector<StereoSample> block_;
	std::vector<uint8_t> packed_;
};

struct Track {
	Track(Output const* output, std::string name, std::string file, master_record::Files& files, std::string const& folder)
	    : output(output), name(std::move(name)), file(std::move(file)), wav(files, folder + "/" + this->file) {}
	Output const* output; ///< Null: a return
	std::string name;
	std::string file;
	TrackWav wav;
	std::array<StereoSample, kMostFrames> window; ///< What it added in this render, if it did
	bool rendered = false;

	/// after less before: what was added to the mix, in 32 bits, wrapping as the mix itself does.
	void add(StereoSample const* before, StereoSample const* after, size_t frames) {
		for (size_t i = 0; i < frames; i++) {
			window[i].l = lshiftAndSaturate<kGainDoublings>(int32_t(uint32_t(after[i].l) - uint32_t(before[i].l)));
			window[i].r = lshiftAndSaturate<kGainDoublings>(int32_t(uint32_t(after[i].r) - uint32_t(before[i].r)));
		}
		rendered = true;
	}
};

/// A name that every computer's file system takes.
std::string inAFileName(std::string const& name) {
	std::string safe;
	for (unsigned char const c : name) {
		safe += c < ' ' || c > '~' || std::string_view("<>:\"/\\|?*").find(char(c)) != std::string_view::npos ? '_' : char(c);
	}
	safe.erase(safe.find_last_not_of(" .") + 1);
	return safe.substr(0, 100);
}

/// Removes what an export that was cut short left beside this one: a hidden folder of its name that nobody holds. An export
/// holds its own until it is finished.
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
		if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0) {
			fs::remove_all(folder, error);
		}
		if (fd >= 0) {
			::close(fd);
		}
	}
}
} // namespace

struct TrackFiles::State {
	explicit State(master_record::Files& files) : files(files) {}
	~State() {
		all.clear(); // their files first
		if (held >= 0) {
			std::error_code error;
			fs::remove(hidden, error);
			::close(held);
		}
	}
	master_record::Files& files;
	fs::path folder;
	fs::path hidden;
	int held = -1; ///< The hidden folder, open and locked
	std::vector<std::unique_ptr<Track>> all; ///< The song's tracks, then REVERB and HAZE
	std::vector<TrackFile> told;
	uint64_t skip = 0; ///< Frames to come that aren't the files'
	uint64_t left = 0; ///< Frames still to come after them

	Track& reverb() { return *all[all.size() - 2]; }
	Track& haze() { return *all[all.size() - 1]; }
	Track* of(Output const& output) {
		auto const at = std::find_if(all.begin(), all.end(), [&](auto const& track) { return track->output == &output; });
		return at == all.end() ? nullptr : at->get();
	}
	void sent(size_t frames, size_t offset) {
		size_t const skipped = size_t(std::min<uint64_t>(frames, skip));
		skip -= skipped;
		offset += skipped;
		frames -= skipped;
		frames = size_t(std::min<uint64_t>(frames, left));
		left -= frames;
		for (auto& track : all) {
			track->wav.write((track->rendered ? track->window.data() : kNothing) + offset, frames);
		}
	}
};

namespace {
TrackFiles::State* running = nullptr; ///< The one there is, for the engine's calls
deluq::OutputRenderedTap tapBefore = nullptr;

void tap(int32_t index, Output const& output, std::span<StereoSample const> before, std::span<StereoSample const> after) {
	if (tapBefore != nullptr) {
		tapBefore(index, output, before, after);
	}
	if (before.empty()) {
		return;
	}
	if (Track* const track = running->of(output); track != nullptr) {
		track->add(before.data(), after.data(), after.size());
	}
}
void stopListening() {
	if (std::exchange(running, nullptr) != nullptr) {
		deluq::outputRenderedTap = std::exchange(tapBefore, nullptr);
	}
}
} // namespace

TrackFiles::TrackFiles(master_record::Files& files) : state_(std::make_unique<State>(files)) {
}
TrackFiles::~TrackFiles() {
	if (running == state_.get()) {
		stopListening();
	}
}

std::string TrackFiles::open(std::string const& folder) {
	State& state = *state_;
	state.folder = fs::path(folder).lexically_normal();
	if (!state.folder.has_filename()) {
		state.folder = state.folder.parent_path();
	}
	if (state.files.exists(state.folder.string())) {
		return folder + " is there already";
	}
	fs::path const beside = state.folder.has_parent_path() ? state.folder.parent_path() : fs::path(".");
	removeLeftovers(beside);
	state.hidden = beside / ("." + state.folder.filename().string() + kUnfinished);
	if (state.files.exists(state.hidden.string()) || !state.files.makeFolder(state.hidden.string())) {
		return state.hidden.string() + ": can't make the folder, or another export is writing it";
	}
	state.held = ::open(state.hidden.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (state.held < 0 || ::flock(state.held, LOCK_EX | LOCK_NB) != 0) {
		return state.hidden.string() + ": can't hold the folder";
	}

	auto const add = [&](Output const* output, std::string const& name, std::string const& file) {
		state.all.push_back(std::make_unique<Track>(output, name, file + ".WAV", state.files, state.hidden.string()));
	};
	// The song view's first column is the song's last track.
	std::vector<Output const*> outputs;
	for (Output const* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output->type == OutputType::SYNTH || output->type == OutputType::KIT || output->type == OutputType::AUDIO) {
			outputs.insert(outputs.begin(), output);
		}
	}
	for (size_t i = 0; i < outputs.size(); i++) {
		std::string const number = (i < 9 ? "0" : "") + std::to_string(i + 1);
		add(outputs[i], outputs[i]->name.get(), inAFileName(number + " " + outputs[i]->name.get()));
	}
	add(nullptr, "REVERB", "REVERB");
	add(nullptr, "HAZE", "HAZE");
	running = state_.get();
	tapBefore = std::exchange(deluq::outputRenderedTap, tap);
	return "";
}

void TrackFiles::take(uint64_t skipped, uint64_t frames) {
	state_->skip += skipped;
	state_->left += frames;
}

uint64_t TrackFiles::soundsUntil() {
	uint64_t until = 0;
	for (auto& track : state_->all) {
		track->wav.flush();
		until = std::max(until, track->wav.soundsUntil());
	}
	return until;
}

std::string TrackFiles::finish(uint64_t frames, bool diedAway) {
	State& state = *state_;
	stopListening();
	for (auto& track : state.all) {
		track->wav.flush();
		track->wav.close(frames);
	}
	int files = 0;
	for (auto& track : state.all) {
		TrackWav& wav = track->wav;
		wav.sync();
		bool const sounded = wav.peak() > 0;
		bool const there = sounded && wav.failed().empty();
		files += there;
		state.told.push_back({.name = track->name, .file = there ? track->file : "", .stereo = wav.stereo(), .peak = wav.peak(),
		                      .clipped = wav.peak() == INT32_MAX, .missing = wav.failed(),
		                      .cutOff = !diedAway && there && wav.soundsUntil() + kBlock >= frames});
	}
	if (files == 0) {
		auto const failed = std::find_if(state.told.begin(), state.told.end(), [](auto const& track) { return !track.missing.empty(); });
		return failed == state.told.end() ? "no track makes a sound" : "no track could be written: " + failed->missing;
	}
	state.files.syncFolder(state.hidden.string());
	if (int const error = state.files.rename(state.hidden.string(), state.folder.string()); error != 0) {
		return state.folder.string() + ": the folder couldn't get its name: " + std::strerror(-error);
	}
	fs::path const beside = state.folder.has_parent_path() ? state.folder.parent_path() : fs::path(".");
	state.files.syncFolder(beside.string());
	for (auto& track : state.all) {
		track->wav.keep();
	}
	::close(std::exchange(state.held, -1));
	return "";
}

std::vector<TrackFile> const& TrackFiles::tracks() const {
	return state_->told;
}
} // namespace bounce

// What the engine tells of its renders (track_outputs.h), in the bounce profile: there is no sound card, so no pairs of it.
namespace track_outputs {
void follow(unsigned /*pairs*/) {
}
void songGone() {
}
bool wanted() {
	return bounce::running != nullptr;
}
void renderStarts(bool /*heard*/) {
	if (bounce::running != nullptr) {
		for (auto& track : bounce::running->all) {
			track->rendered = false;
		}
		// The engine clears it only when the reverb runs.
		AudioEngine::reverbOutputMemory.fill(StereoSample{});
	}
}
void sent(size_t frames, size_t renderOffset) {
	if (bounce::running != nullptr) {
		if (renderOffset == 0) {
			bounce::running->reverb().add(bounce::kNothing, AudioEngine::reverbOutputMemory.data(), bounce::kMostFrames);
		}
		bounce::running->sent(frames, renderOffset);
	}
}
} // namespace track_outputs

// HAZE's return: what this call of the engine's adds to the mix (CMakeLists.txt, --wrap).
// NOLINTBEGIN(readability-identifier-naming,bugprone-reserved-identifier): the linker's names
extern "C" {
void __real__ZN6hosted4haze7returnsERNS0_4PartEPijRKNS0_6MomentE(hosted::haze::Part& part, int32_t* mix, size_t frames,
                                                                 hosted::haze::Moment const& moment);
void __wrap__ZN6hosted4haze7returnsERNS0_4PartEPijRKNS0_6MomentE(hosted::haze::Part& part, int32_t* mix, size_t frames,
                                                                 hosted::haze::Moment const& moment) {
	std::array<StereoSample, bounce::kMostFrames> before;
	auto const* const mixed = reinterpret_cast<StereoSample const*>(mix);
	bool const wanted = bounce::running != nullptr && frames <= before.size();
	if (wanted) {
		std::copy_n(mixed, frames, before.begin());
	}
	__real__ZN6hosted4haze7returnsERNS0_4PartEPijRKNS0_6MomentE(part, mix, frames, moment);
	if (wanted) {
		bounce::running->haze().add(before.data(), mixed, frames);
	}
}
}
// NOLINTEND(readability-identifier-naming,bugprone-reserved-identifier)
