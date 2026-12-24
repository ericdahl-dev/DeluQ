// The lanes' overlap check (voice_lanes_check.cpp): proves, from what one thread's render reads and writes, that a sound's
// voices could have been rendered at the same time. Only in a DELUQ_LANES_CHECK build; otherwise nothing.
#pragma once
#include <cstddef>
#include <cstdint>

namespace voice_lanes::check {
enum class Kind : uint8_t {
	None,
	Voice,  ///< A voice's render: `index`
	Between ///< What the sound does after the call for voice `index`, until the next one's or the batch's end
};
#ifdef DELUQ_LANES_CHECK
void beginBatch();
/// What the thread does from here on is part of. sum: where a voice adds itself up, which any order of adds gives the same.
void segment(Kind kind, int index, void const* sum, size_t sumBytes);
void endBatch();
/// Overlaps found since the start, each place once; 0 is a pass. Says each on stderr as it's found.
uint64_t overlaps();
/// Accesses looked at: a check that saw none proves nothing.
uint64_t accesses();
#else
inline void beginBatch() {}
inline void segment(Kind, int, void const*, size_t) {}
inline void endBatch() {}
#endif
} // namespace voice_lanes::check
