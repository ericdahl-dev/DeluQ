#include "hdmi_shm.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace surface::hdmi {
namespace {
// Maps an open file of SharedMirror's size; closes the descriptor either way (the mapping keeps the file).
SharedMirror* mapped(int fd) {
	void* memory = mmap(nullptr, sizeof(SharedMirror), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	return memory == MAP_FAILED ? nullptr : static_cast<SharedMirror*>(memory);
}
} // namespace

std::unique_ptr<MappedMirror> MappedMirror::create() {
	int const fd = shm_open(kName, O_RDWR | O_CREAT, 0600);
	if (fd < 0) {
		std::fprintf(stderr, "hdmi mirror: shm_open %s: %s\n", kName, std::strerror(errno));
		return nullptr;
	}
	struct stat st {};
	if (fstat(fd, &st) != 0 || (st.st_size != off_t(sizeof(SharedMirror)) && ftruncate(fd, sizeof(SharedMirror)) != 0)) {
		std::fprintf(stderr, "hdmi mirror: sizing %s: %s\n", kName, std::strerror(errno));
		close(fd);
		return nullptr;
	}
	SharedMirror* shared = mapped(fd);
	if (shared == nullptr) {
		std::fprintf(stderr, "hdmi mirror: mmap %s: %s\n", kName, std::strerror(errno));
		return nullptr;
	}
	return std::unique_ptr<MappedMirror>(new MappedMirror(shared));
}

std::unique_ptr<MappedMirror> MappedMirror::open() {
	int const fd = shm_open(kName, O_RDWR, 0);
	if (fd < 0) {
		return nullptr;
	}
	struct stat st {};
	if (fstat(fd, &st) != 0 || st.st_size != off_t(sizeof(SharedMirror))) {
		close(fd);
		return nullptr;
	}
	SharedMirror* shared = mapped(fd);
	return shared == nullptr ? nullptr : std::unique_ptr<MappedMirror>(new MappedMirror(shared));
}

MappedMirror::~MappedMirror() {
	munmap(shared_, sizeof(SharedMirror));
}

} // namespace surface::hdmi
