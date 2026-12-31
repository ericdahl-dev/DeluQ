// The free room for WAV takes (free_room.h).
#include "free_room.h"
#include <cerrno>
#include <chrono>
#include <pthread.h>
#include <sched.h>
#include <sys/statvfs.h>
#include <utility>

namespace free_room {

std::optional<uint64_t> freeBytes(std::string const& folder) {
	std::string path = folder.empty() ? "." : folder;
	for (;;) {
		struct statvfs64 disk{};
		int result;
		do {
			result = ::statvfs64(path.c_str(), &disk);
		} while (result != 0 && errno == EINTR);
		if (result == 0) {
			return (uint64_t)disk.f_bavail * disk.f_frsize;
		}
		if (errno != ENOENT || path == "/" || path == ".") {
			return std::nullopt;
		}
		// The folder is made with the first take: until then, the disk of what is there of its path.
		while (path.size() > 1 && path.back() == '/') {
			path.pop_back();
		}
		size_t const slash = path.rfind('/');
		path = slash == std::string::npos ? "." : slash == 0 ? "/" : path.substr(0, slash);
	}
}

Reader::Reader(Options options) : options_(std::move(options)), thread_([this] { run(); }) {
}

Reader::~Reader() {
	{
		std::lock_guard lock(mutex_);
		stop_ = true;
	}
	wake_.notify_one();
	thread_.join();
}

Reader::Reading Reader::last() const {
	std::lock_guard lock(mutex_);
	return last_;
}

void Reader::look() {
	{
		std::lock_guard lock(mutex_);
		look_ = true;
	}
	wake_.notify_one();
}

void Reader::run() {
	sched_param ordinary{}; // whatever thread made it
	pthread_setschedparam(pthread_self(), SCHED_OTHER, &ordinary);
	bool told = false;
	std::unique_lock lock(mutex_);
	while (!stop_) {
		look_ = false;
		lock.unlock();
		std::optional<uint64_t> const free = options_.read(options_.folder);
		if (!free && !told && options_.log) {
			options_.log("disk low: can't read the free room of " + options_.folder + ", so no warning");
		}
		told = !free;
		lock.lock();
		last_ = {.number = last_.number + 1, .freeBytes = free};
		wake_.wait_for(lock, std::chrono::duration<double>(options_.everySeconds), [this] { return look_ || stop_; });
	}
}

} // namespace free_room
