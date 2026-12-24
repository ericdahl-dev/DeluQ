/* SPDX-License-Identifier: GPL-3.0-or-later */
// A hosted engine's record as a song's text, and names made safe (hosted_engine.h): for every engine.
#include "hosted_engine.h"
#include <cstring>

namespace hosted {

namespace {
int32_t hexDigit(char c) {
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F') {
		return c - 'A' + 10;
	}
	return -1;
}
} // namespace

size_t recordToHex(std::span<const uint8_t> record, std::span<char> text) {
	if (text.size() < 2 * record.size() + 1) {
		return 0;
	}
	static const char digits[] = "0123456789abcdef";
	size_t n = 0;
	for (uint8_t byte : record) {
		text[n++] = digits[byte >> 4];
		text[n++] = digits[byte & 15];
	}
	text[n] = 0;
	return n;
}

size_t hexToRecord(const char* text, std::span<uint8_t> record) {
	size_t n = 0;
	for (; text[0] != 0; text += 2) {
		int32_t high = hexDigit(text[0]);
		int32_t low = high < 0 ? -1 : hexDigit(text[1]);
		if (low < 0 || n == record.size()) {
			return 0;
		}
		record[n++] = static_cast<uint8_t>(high * 16 + low);
	}
	return n;
}

void sanitizeName(const char* from, std::span<char> to, const char* fallback) {
	if (to.empty()) {
		return;
	}
	while (*from == ' ') {
		from++;
	}
	size_t n = 0;
	for (; *from != 0 && n + 1 < to.size(); from++) {
		char c = *from;
		bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-'
		            || c == '_';
		to[n++] = safe ? c : '_';
	}
	while (n > 0 && to[n - 1] == ' ') {
		n--;
	}
	to[n] = 0;
	if (n == 0) {
		std::strncpy(to.data(), fallback, to.size() - 1);
		to[to.size() - 1] = 0;
	}
}

} // namespace hosted
