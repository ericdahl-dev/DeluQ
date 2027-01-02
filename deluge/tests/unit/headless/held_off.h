// How long the machine held a thread off: the time that it was ready to run and had no CPU, as the kernel counts it
// (/proc/<pid>/task/<tid>/schedstat, its second number). A test of how long a thread of ours took can take this off what
// its clock says. What is left is what the thread did, or waited for, by itself, however busy the machine is. What a
// virtual machine's own host takes from it isn't in the count.
#pragma once
#include <cstdio>
#include <optional>
#include <string>
#include <unistd.h>

namespace held_off {
/// The calling thread's, in seconds since it started; nothing if the kernel doesn't count it.
inline std::optional<double> seconds() {
	std::string const path = "/proc/self/task/" + std::to_string(gettid()) + "/schedstat";
	std::FILE* const file = std::fopen(path.c_str(), "re");
	if (file == nullptr) {
		return std::nullopt;
	}
	unsigned long long ran = 0;
	unsigned long long waited = 0;
	int const read = std::fscanf(file, "%llu %llu", &ran, &waited);
	std::fclose(file);
	if (read != 2 || ran == 0) { // all zeros: a kernel that doesn't count
		return std::nullopt;
	}
	return double(waited) * 1e-9;
}
} // namespace held_off
