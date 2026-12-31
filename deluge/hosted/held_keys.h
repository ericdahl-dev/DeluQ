/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <cstdint>

namespace hosted {

// Last-key priority. Two sources can play the same key, but a note-off names only the key.
template <int32_t Capacity>
class HeldKeys {
public:
	[[nodiscard]] bool empty() const { return count_ == 0; }
	[[nodiscard]] int32_t latest() const { return keys_[count_ - 1]; }
	void clear() { count_ = 0; }

	void remove(int32_t key) {
		int32_t kept = 0;
		for (int32_t i = 0; i < count_; i++) {
			if (keys_[i] != key) {
				keys_[kept++] = keys_[i];
			}
		}
		count_ = kept;
	}

	void press(int32_t key) {
		remove(key);
		if (count_ == Capacity) {
			remove(keys_[0]); // only a new key can displace the oldest
		}
		keys_[count_++] = static_cast<uint8_t>(key);
	}

private:
	uint8_t keys_[Capacity];
	int32_t count_ = 0;
};

} // namespace hosted
