// The firmware's ResizeableArray on the host's allocator (../parameters/mocks/memory.cpp), which never shortens a block
// in place. Loading a song shrinks each clip's note rows to fit (Song::readFromFile, upstream #5467); a row added after
// that, as playing a pad in a recording clip does, must not lose the rows already there.
#include "CppUTest/TestHarness.h"
#include "util/container/array/resizeable_array.h"
#include <cstdint>

TEST_GROUP(ResizeableArrayOnTheHost){};

TEST(ResizeableArrayOnTheHost, ShrinkingToFitWhereTheAllocatorCantShortenKeepsEveryElement) {
	ResizeableArray array(sizeof(int32_t));
	for (int32_t i = 0; i < 4; i++) {
		CHECK(array.insertAtIndex(i) == Error::NONE);
		*static_cast<int32_t*>(array.getElementAddress(i)) = 10 * (i + 1);
	}
	array.shrinkAllocationToFit();
	CHECK(array.insertAtIndex(4) == Error::NONE);
	*static_cast<int32_t*>(array.getElementAddress(4)) = 50;

	CHECK_EQUAL(5, array.getNumElements());
	for (int32_t i = 0; i < 5; i++) {
		CHECK_EQUAL(10 * (i + 1), *static_cast<int32_t*>(array.getElementAddress(i)));
	}
}
