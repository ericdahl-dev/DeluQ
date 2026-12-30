/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "unplayable_samples.h"

#include <cstdio>
#include <cstring>

namespace hosted::unplayable {
namespace {
/// Files told apart in one load. A load with more unplayable files than this counts the rest by number only, which
/// can count one twice: it is a count for a popup, not a list.
constexpr size_t kMaxFiles = 256;
/// The longest file name the popup holds: the OLED's lines are 19 characters, and four of them show.
constexpr size_t kMaxName = 24;

uint32_t seen[kMaxFiles];
int32_t numSeen = 0;
int32_t total = 0;
Why firstWhy = Why::MISSING;
char firstPath[256];

// FNV-1a: only to tell paths apart.
uint32_t hashOf(char const* text) {
	uint32_t hash = 2166136261u;
	for (; *text != '\0'; text++) {
		hash = (hash ^ static_cast<uint8_t>(*text)) * 16777619u;
	}
	return hash;
}
} // namespace

void begin() {
	numSeen = 0;
	total = 0;
	firstPath[0] = '\0';
}

void note(char const* path, Why why) {
	if (path == nullptr || path[0] == '\0') {
		return;
	}
	uint32_t const hash = hashOf(path);
	for (int32_t i = 0; i < numSeen; i++) {
		if (seen[i] == hash) {
			return;
		}
	}
	if (static_cast<size_t>(numSeen) < kMaxFiles) {
		seen[numSeen++] = hash;
	}
	if (total == 0) {
		firstWhy = why;
		std::strncpy(firstPath, path, sizeof firstPath - 1);
		firstPath[sizeof firstPath - 1] = '\0';
	}
	total++;
}

int32_t count() {
	return total;
}

bool take(char* text, size_t size) {
	if (total == 0 || text == nullptr || size == 0) {
		return false;
	}
	char const* name = std::strrchr(firstPath, '/');
	name = (name != nullptr) ? name + 1 : firstPath;
	char shown[kMaxName + 1];
	size_t const length = std::strlen(name);
	if (length <= kMaxName) {
		std::memcpy(shown, name, length + 1);
	}
	else {
		std::memcpy(shown, name, kMaxName - 3);
		std::strcpy(shown + kMaxName - 3, "...");
	}
	char const* const label = firstWhy == Why::MISSING      ? "MISSING"
	                          : firstWhy == Why::UNFINISHED ? "NOT FINISHED"
	                                                        : "CAN'T PLAY";
	if (total > 1) {
		std::snprintf(text, size, "%s: %s +%d", label, shown, static_cast<int>(total - 1));
	}
	else {
		std::snprintf(text, size, "%s: %s", label, shown);
	}
	begin();
	return true;
}

} // namespace hosted::unplayable
