#include "export_job.h"
#include "export_files.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <poll.h>
#include <sched.h>
#include <spawn.h>
#include <string_view>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <utility>

extern char** environ;

namespace export_job {
namespace fs = std::filesystem;
namespace {
using Clock = std::chrono::steady_clock;
constexpr double kRate = 44100;
constexpr std::array<char const*, 3> kOf{"arrangement", "song-view", "nothing"};
/// What the exporter adds to the folder's name if the WAVs are there, but not all of the lists and the set (export_folder.h).
constexpr char const* kIncomplete = " INCOMPLETE";

double secondsSince(Clock::time_point then) {
	return std::chrono::duration<double>(Clock::now() - then).count();
}

std::optional<uint64_t> freeOnDisk(std::string const& folder) {
	std::error_code error;
	auto const space = fs::space(folder, error);
	return error ? std::nullopt : std::optional<uint64_t>(space.available);
}

/// The exports folder is there and takes files. It is made if it isn't, but not the share round it: if that isn't there, its disk isn't, and
/// another would be filled.
bool canWrite(std::string const& folder) {
	std::error_code error;
	fs::create_directory(folder, error);
	return fs::is_directory(folder, error) && ::access(folder.c_str(), W_OK | X_OK) == 0;
}

/// Whether both are on one disk, so that what is written to the one is off the room of the other.
bool onOneDisk(std::string const& a, std::string const& b) {
	struct stat64 inA {}, inB {};
	return ::stat64(a.c_str(), &inA) == 0 && ::stat64(b.c_str(), &inB) == 0 && inA.st_dev == inB.st_dev;
}

/// Whoever made this thread may have real-time rights, which it inherits, and the exporter after it. Its processors stay its
/// maker's: the exporter's own are for that process alone (Child::start).
void lowestPriority() {
	sched_param none{};
	sched_setscheduler(0, SCHED_OTHER, &none);
	setpriority(PRIO_PROCESS, 0, 19); // on Linux, this thread's alone
	constexpr int kThisThread = 1, kIdleDisk = 3 << 13; // IOPRIO_WHO_PROCESS, IOPRIO_CLASS_IDLE
	syscall(SYS_ioprio_set, kThisThread, 0, kIdleDisk);
}

/// The exporter's process: what it prints, line by line, and its end.
class Child {
public:
	/// It runs on these processors, or on its maker's with none named or one that isn't there. False: errno says why.
	bool start(std::vector<std::string> const& command, std::vector<int> const& cores) {
		int ends[2], go[2];
		if (::pipe2(ends, O_CLOEXEC) != 0) {
			return false;
		}
		if (::pipe2(go, O_CLOEXEC) != 0) {
			int const why = errno;
			::close(ends[0]);
			::close(ends[1]);
			errno = why;
			return false;
		}
		::fcntl(ends[0], F_SETFL, O_NONBLOCK);
		// By way of a shell, which takes its real-time rights from it for good, and has the kernel end it first should memory run
		// out, not the instrument. The shell waits until it has been put on its processors: no thread of this process is ever on
		// those, not even for the moment it takes to start it.
		std::vector<std::string> words{"/bin/sh", "-c", "ulimit -r 0 2> /dev/null; echo 1000 > /proc/self/oom_score_adj; read -r go || exit 1; exec \"$@\" < /dev/null", "sh"};
		words.insert(words.end(), command.begin(), command.end());
		std::vector<char*> arguments;
		for (std::string& word : words) {
			arguments.push_back(word.data());
		}
		arguments.push_back(nullptr);
		posix_spawn_file_actions_t files;
		posix_spawn_file_actions_init(&files);
		posix_spawn_file_actions_adddup2(&files, go[0], 0);
		posix_spawn_file_actions_adddup2(&files, ends[1], 1);
		posix_spawn_file_actions_adddup2(&files, ends[1], 2);
		posix_spawn_file_actions_addclosefrom_np(&files, 3); // the sound card, the card's image
		posix_spawnattr_t how;
		posix_spawnattr_init(&how);
		// The engine blocks the signals that stop it (host_stop.h).
		sigset_t none, usual;
		sigemptyset(&none);
		sigemptyset(&usual);
		for (int const signal : {SIGTERM, SIGINT, SIGHUP, SIGPIPE, SIGCHLD}) {
			sigaddset(&usual, signal);
		}
		posix_spawnattr_setsigmask(&how, &none);
		posix_spawnattr_setsigdefault(&how, &usual);
		posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
		int const error = posix_spawn(&pid_, arguments[0], &files, &how, arguments.data(), environ);
		posix_spawnattr_destroy(&how);
		posix_spawn_file_actions_destroy(&files);
		::close(ends[1]);
		out_ = ends[0];
		if (error == 0) {
			putOn(cores);
			(void)!::write(go[1], "\n", 1); // its other end is still open here: no SIGPIPE, should the shell be gone
		}
		::close(go[0]);
		::close(go[1]);
		if (error != 0) {
			pid_ = -1;
			errno = error;
		}
		return error == 0;
	}
	~Child() {
		if (pid_ > 0) {
			::kill(pid_, SIGKILL);
			::waitpid(pid_, nullptr, 0);
		}
		if (out_ >= 0) {
			::close(out_);
		}
	}
	Child() = default;
	Child(Child const&) = delete;
	Child& operator=(Child const&) = delete;

	void signal(int which) const {
		if (pid_ > 0) {
			::kill(pid_, which);
		}
	}

	/// Waits for lines, for this long at most.
	void read(std::chrono::milliseconds atMost, std::function<void(std::string_view)> const& line) {
		pollfd waiting{out_, POLLIN, 0};
		if (atEnd_ || ::poll(&waiting, 1, int(atMost.count())) <= 0) {
			if (atEnd_) {
				std::this_thread::sleep_for(atMost);
			}
			return;
		}
		char buffer[4096];
		for (ssize_t n; (n = ::read(out_, buffer, sizeof buffer)) != 0;) {
			if (n < 0) {
				return; // no more for now
			}
			text_.append(buffer, size_t(n));
			for (size_t end; (end = text_.find('\n')) != std::string::npos; text_.erase(0, end + 1)) {
				line(std::string_view(text_).substr(0, end));
			}
		}
		atEnd_ = true;
	}
	/// Its status as waitpid() has it, once it has ended. If nobody can tell, it has, and its number may be another's by now.
	std::optional<int> ended() {
		int status = 0;
		pid_t const which = ::waitpid(pid_, &status, WNOHANG);
		if (which == 0 || (which < 0 && errno == EINTR)) {
			return std::nullopt;
		}
		pid_ = -1;
		return status;
	}

private:
	void putOn(std::vector<int> const& cores) const {
		cpu_set_t set;
		CPU_ZERO(&set);
		for (int const core : cores) {
			if (core >= 0 && core < CPU_SETSIZE) {
				CPU_SET(core, &set);
			}
		}
		if (!cores.empty()) {
			sched_setaffinity(pid_, sizeof set, &set);
		}
	}
	pid_t pid_ = -1;
	int out_ = -1;
	bool atEnd_ = false;
	std::string text_;
};

/// A folder for the exporter's copy of the card, gone with what is in it. Held while it is there, so that another engine that
/// starts doesn't take it for one that was left (export_files::clearCopies()).
class TempFolder {
public:
	explicit TempFolder(std::string const& in) : path_(in + "/" + std::string(export_files::kCopyFolder) + "XXXXXX") {
		there_ = ::mkdtemp(path_.data()) != nullptr;
		held_ = there_ ? ::open(path_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
		if (held_ >= 0) {
			::flock(held_, LOCK_EX | LOCK_NB);
		}
	}
	~TempFolder() {
		if (there_) {
			std::error_code error;
			fs::remove_all(path_, error);
		}
		if (held_ >= 0) {
			::close(held_);
		}
	}
	TempFolder(TempFolder const&) = delete;
	TempFolder& operator=(TempFolder const&) = delete;
	[[nodiscard]] bool there() const { return there_; }
	[[nodiscard]] std::string const& path() const { return path_; }

private:
	std::string path_;
	bool there_ = false;
	int held_ = -1;
};

/// How much of the sound is rendered, by what was reckoned beforehand until the exporter says better.
class Done {
public:
	explicit Done(Order const& order) : tracks_(order.tracksSeconds * kRate), loops_(order.loopsSeconds * kRate) {}
	void take(export_lines::Progress const& at) {
		switch (at.step) {
		case Step::song: return;
		case Step::tracks:
			tracks_ = at.total > 0 ? double(at.total) : tracks_;
			frames_ = std::min(double(at.done), tracks_);
			wereTracks_ = true;
			break;
		case Step::loops:
			tracks_ = wereTracks_ ? tracks_ : 0; // left out
			loops_ = at.total > 0 ? double(at.total) : loops_;
			frames_ = tracks_ + std::min(double(at.done), loops_);
			break;
		case Step::set: frames_ = total(); break;
		}
		part_ = std::max(part_, total() > 0 ? std::min(1.0, frames_ / total()) : 0);
	}
	[[nodiscard]] double part() const { return part_; }
	[[nodiscard]] double frames() const { return frames_; }
	[[nodiscard]] double total() const { return tracks_ + loops_; }

private:
	double tracks_;
	double loops_;
	double frames_ = 0;
	double part_ = 0;
	bool wereTracks_ = false;
};

void count(fs::path const& folder, State& state) {
	std::error_code error;
	for (fs::recursive_directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error)) {
		std::error_code ignored;
		if (!entry->is_regular_file(ignored)) {
			continue;
		}
		auto const size = entry->file_size(ignored);
		state.bytes += ignored ? 0 : size;
		if (entry->path().extension() == ".WAV") {
			(entry.depth() == 0 ? state.trackFiles : state.loopFiles)++;
		}
	}
}
} // namespace

Need need(double fileSeconds) {
	constexpr double kBytesInOneChannel = kRate * 3; // 24 bits
	auto const low = uint64_t(std::ceil(std::max(0.0, fileSeconds) * kBytesInOneChannel));
	return {low, low * 2};
}

std::optional<int> TimeLeft::after(double seconds, double doneFrames, double totalFrames) {
	if (seconds < 5 || doneFrames <= 0 || (said_ && seconds - saidAt_ < 1)) {
		return said_;
	}
	auto const minutes = [](int left) { return left < 60 ? 0 : (left + 59) / 60; }; // as they are shown
	int const left = int(std::ceil(std::max(0.0, totalFrames - doneFrames) * seconds / doneFrames));
	if (said_ && minutes(left) > minutes(*said_)) {
		moreSince_ = moreSince_ < 0 ? seconds : moreSince_;
		if (seconds - moreSince_ < 10) {
			return said_;
		}
	}
	moreSince_ = -1;
	saidAt_ = seconds;
	return said_ = left;
}

ExportJob::ExportJob(Places places, Limits limits)
    : places_(std::move(places)), limits_([&] {
	      if (!limits.freeBytes) {
		      limits.freeBytes = freeOnDisk;
	      }
	      return std::move(limits);
      }()),
      thread_([this] { work(); }) {}

ExportJob::~ExportJob() {
	quit_ = true;
	cancel_ = true;
	wake_.release();
	thread_.join();
}

bool ExportJob::start(Order const& order) {
	if (busy_.load(std::memory_order_acquire)) {
		return false;
	}
	order_ = order;
	cancel_ = false;
	busy_.store(true, std::memory_order_release);
	wake_.release();
	return true;
}

void ExportJob::cancel() {
	cancel_ = true;
}

void ExportJob::watchRoom(bool on) {
	if (watch_.exchange(on) != on && on) {
		wake_.release();
	}
}

bool ExportJob::look(State& state) {
	std::unique_lock const lock(lock_, std::try_to_lock);
	if (!lock.owns_lock() || !changed_) {
		return false;
	}
	state = state_;
	changed_ = false;
	return true;
}

void ExportJob::change(std::function<void(State&)> const& how) {
	std::lock_guard const lock(lock_);
	State before = state_;
	how(state_);
	changed_ = changed_ || state_ != before;
}

void ExportJob::readRoom() {
	bool const share = canWrite(places_.exports);
	bool const running = export_files::unfinishedIn(places_.exports, false).running;
	auto const free = limits_.freeBytes(places_.exports);
	// The card's copy is on that disk too for as long as an export runs, unless it has one of its own
	std::error_code none;
	auto const card = onOneDisk(places_.temp, places_.exports) ? fs::file_size(places_.card, none) : 0;
	uint64_t const kept = limits_.reserve + (none ? 0 : card);
	change([&](State& state) {
		state.shareFailed = !share || !free;
		state.another = running;
		state.spare = free ? std::optional<uint64_t>(*free > kept ? *free - kept : 0) : std::nullopt;
	});
}

void ExportJob::work() {
	lowestPriority();
	int const copies = export_files::clearCopies(places_.temp);
	if (export_files::unfinishedIn(places_.exports, true).cleared + copies > 0) {
		change([](State& state) { state.cleared = true; });
	}
	while (!quit_) {
		if (busy_.load(std::memory_order_acquire)) {
			auto const [phase, why] = run();
			if (limits_.ended) {
				limits_.ended();
			}
			busy_.store(false, std::memory_order_release); // before it is said, so that whoever sees it can start the next
			change([&](State& state) {
				state.phase = phase;
				state.why = why;
				state.still = false;
				state.secondsLeft.reset();
			});
		}
		if (watch_) {
			readRoom();
			(void)wake_.try_acquire_for(limits_.roomEvery);
		}
		else {
			wake_.acquire();
		}
	}
}

std::pair<Phase, Why> ExportJob::run() {
	change([&](State& state) {
		State fresh;
		fresh.phase = Phase::working;
		fresh.run = state.run + 1;
		fresh.song = order_.song;
		fresh.cleared = state.cleared;
		fresh.spare = state.spare;
		state = fresh;
	});
	using End = std::pair<Phase, Why>;
	std::string const exports = places_.exports;
	auto const roomLeft = [&] {
		auto const free = limits_.freeBytes(exports);
		return !free || *free > limits_.reserve; // a disk that can't be told of fails by itself
	};
	std::error_code error;
	if (!canWrite(exports)) {
		return End{Phase::failed, Why::share};
	}
	if (!roomLeft()) {
		return End{Phase::failed, Why::full};
	}
	auto const cardBytes = fs::file_size(places_.card, error);
	if (error || !fs::exists(order_.songFile, error)) {
		return End{Phase::failed, Why::card};
	}
	if (auto const free = limits_.freeBytes(exports); free && *free <= limits_.reserve + cardBytes && onOneDisk(places_.temp, exports)) {
		return End{Phase::failed, Why::full}; // the card's copy alone would take the reserve
	}
	TempFolder const temp(places_.temp);
	if (auto const free = limits_.freeBytes(places_.temp); !temp.there() || (free && *free < cardBytes)) {
		return End{Phase::failed, Why::memory};
	}
	// A folder that is there, by the same date and time, is never written into.
	std::string const name = export_files::inAFileName(order_.song).substr(0, 80) + "-" + order_.stamp; // a long name leaves the time whole
	std::string folder = name;
	for (int n = 2; fs::exists(fs::path(exports) / folder, error) || fs::exists(fs::path(exports) / (folder + kIncomplete), error); n++) {
		folder = name + "-" + std::to_string(n);
	}
	std::string whole = (fs::path(exports) / folder).string();

	Child child;
	if (!child.start({places_.exporter, "--card", places_.card, "--song-file", order_.songFile, "--tracks", whole, "--clips", "--of", kOf[size_t(order_.tracksOf)], "--progress", "--temp", temp.path()},
	                 limits_.cores)) {
		return End{Phase::failed, errno == ENOMEM || errno == EAGAIN ? Why::memory : Why::ended};
	}
	Done done(order_);
	TimeLeft timeLeft;
	std::vector<Thing> check;
	std::optional<export_lines::Why> told;
	export_lines::Progress last;
	auto moved = Clock::now();
	std::optional<Clock::time_point> rendering, asked;
	Why why = Why::none; // that it was asked to end; none: canceled
	auto const hear = [&](std::string_view line) {
		if (auto const at = export_lines::progressIn(line)) {
			moved = *at != last ? Clock::now() : moved;
			last = *at;
			done.take(*at);
			if (!rendering && at->step != Step::song) {
				rendering = Clock::now();
			}
		}
		else if (auto thing = export_lines::thingIn(line)) {
			check.push_back(std::move(*thing));
		}
		else if (auto const reason = export_lines::whyIn(line)) {
			told = reason;
		}
	};
	auto const askToEnd = [&](Why reason) {
		why = reason;
		asked = Clock::now();
		child.signal(SIGTERM);
	};
	std::optional<int> status;
	while (!(status = child.ended())) {
		child.read(limits_.look, hear);
		if (asked) {
			if (Clock::now() - *asked > limits_.grace) {
				child.signal(SIGKILL);
			}
			continue;
		}
		auto const idle = Clock::now() - moved;
		if (cancel_) {
			askToEnd(Why::none);
			change([](State& state) { state.phase = Phase::canceling; });
			continue;
		}
		if (!roomLeft()) {
			askToEnd(Why::full);
		}
		else if (idle > limits_.dead) {
			askToEnd(Why::ended);
		}
		change([&](State& state) {
			state.at = last;
			state.done = done.part();
			state.still = idle > limits_.still;
			state.secondsLeft = rendering ? timeLeft.after(secondsSince(*rendering), done.frames(), done.total()) : std::nullopt;
		});
	}
	child.read(std::chrono::milliseconds(0), hear); // what it said last

	bool incomplete = false;
	if (!fs::is_directory(whole, error) && fs::is_directory(whole + kIncomplete, error)) {
		whole += kIncomplete;
		folder += kIncomplete;
		incomplete = true;
		if (std::ranges::find(check, Kind::missing, &Thing::kind) == check.end()) {
			check.push_back({Kind::missing, "THE LISTS OR THE SET"}); // it ended before it could say what
		}
	}
	// It gives the folder its name last. If it was asked to end just after that, the export is whole, and stays.
	if (fs::is_directory(whole, error)) {
		fs::remove(fs::path(whole) / export_files::kMark, error); // killed before it could
		std::stable_sort(check.begin(), check.end(), [](Thing const& a, Thing const& b) { return a.kind < b.kind; });
		change([&](State& state) {
			state.folder = folder;
			state.check = check;
			state.incomplete = incomplete;
			state.done = 1;
			count(whole, state);
		});
		return End{Phase::done, Why::none};
	}
	// Killed, or crashed: it couldn't remove the hidden folder itself.
	export_files::unfinishedIn(exports, true);
	if (asked) {
		return why == Why::none ? End{Phase::canceled, why} : End{Phase::failed, why};
	}
	if (told && WIFEXITED(*status)) {
		return End{Phase::failed, *told == export_lines::Why::card ? Why::card : *told == export_lines::Why::share ? Why::share : Why::ended};
	}
	return End{Phase::failed, Why::ended};
}

} // namespace export_job
