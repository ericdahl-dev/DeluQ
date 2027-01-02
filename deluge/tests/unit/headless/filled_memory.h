// The memory the firmware is given, filled first: what a constructor doesn't set then has a value of the test's choice, where
// otherwise it has whatever the block's last owner left, or zeros if there was none. What differs between two fills was
// never set (unset_song_values_tests.cpp).
#pragma once

#include <cstdint>

namespace filled_memory {
/// What each new block of the firmware's allocator is filled with, but for the blocks it may steal back (the sample
/// clusters): nothing, and they are as they come; zeros; or noise, the same from one With to the next.
enum class Fill { nothing, zeros, noise };

/// Fills the blocks given out while it lives.
class With {
public:
	explicit With(Fill fill);
	~With();
	With(With const&) = delete;
	With& operator=(With const&) = delete;
};

/// While it lives, the firmware's requests for memory are counted, and refused from the one after this many on; those for sample
/// clusters aside.
class RefusedAfter {
public:
	explicit RefusedAfter(uint32_t given);
	~RefusedAfter();
	RefusedAfter(RefusedAfter const&) = delete;
	RefusedAfter& operator=(RefusedAfter const&) = delete;
	[[nodiscard]] static uint32_t requests();
};

/// While it lives, memory the firmware gives back is filled with noise first, but for the sample clusters and the like: what still
/// reads it, by an address it kept, doesn't find what was there.
class NoiseInWhatIsFreed {
public:
	NoiseInWhatIsFreed();
	~NoiseInWhatIsFreed();
	NoiseInWhatIsFreed(NoiseInWhatIsFreed const&) = delete;
	NoiseInWhatIsFreed& operator=(NoiseInWhatIsFreed const&) = delete;
};
} // namespace filled_memory
