// What the engine frees goes back to the heap a block at a time (Dex 1uctup8s). glibc would set small blocks aside and
// join them all in one go at some later call, for as long as there are blocks: after a share sync of a big card, longer
// than the sound card's ring lasts. Counted in blocks set aside, which no machine's speed changes.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include <cstdlib>
#include <malloc.h>
#include <vector>

TEST_GROUP(FreedMemory){};

TEST(FreedMemory, NoSmallBlocksAreSetAsideToBeJoinedAllAtOnce) {
	bootOnce();
	size_t const before = mallinfo2().smblks;
	std::vector<void*> blocks(10000);
	for (void*& block : blocks) {
		block = std::malloc(40); // a list's or a map's entry
	}
	for (void* const block : blocks) {
		std::free(block);
	}
	size_t const after = mallinfo2().smblks;
	CHECK_EQUAL(before, after);
	CHECK(after < 100);
}
