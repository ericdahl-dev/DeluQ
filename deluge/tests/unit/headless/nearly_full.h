// A card with next to no room left, for the tests of what is lost and what is told then.
#pragma once
#include "CppUTest/TestHarness.h"
#include "fatfs/ff.h"
#include "hid/display/display.h"
#include "storage/cluster/cluster.h"

namespace sampled_song {
/// The card with so many clusters free, while one lives.
class NearlyFull {
public:
	explicit NearlyFull(DWORD left) {
		DWORD free = 0;
		FATFS* fs = nullptr;
		CHECK_EQUAL(FR_OK, f_getfree("", &free, &fs));
		FIL filler{};
		CHECK_EQUAL(FR_OK, f_open(&filler, "FILLER.BIN", FA_WRITE | FA_CREATE_ALWAYS));
		CHECK_EQUAL(FR_OK, f_lseek(&filler, (FSIZE_t)(free - left) * Cluster::size));
		CHECK_EQUAL(FR_OK, f_close(&filler));
	}
	~NearlyFull() {
		f_unlink("FILLER.BIN");
		display->cancelPopup();
	}
};
} // namespace sampled_song
