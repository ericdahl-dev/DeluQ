/* SPDX-License-Identifier: GPL-3.0-or-later */
// A file put in another's place on the card, so that a pulled plug at any moment leaves the old one or the new one, whole.
// For the firmware's saves (engine patches 0068 and 0069) and the share sync's copies to the card.
//
// FatFs can delete the old file and rename the new one. Between the two there is no file of that name; and f_rename()
// writes the new entry before it takes the old one away, so for a moment two names lead to the same clusters. Whoever then
// deletes the one that looks temporary frees the clusters of the other.
//
// Here the entries change hands instead. A file's entry in its folder, with where it starts and how long it is, lies in one
// sector, which the card writes whole or not at all. So:
//   1. the new file's entry is emptied: its clusters belong to no name, and are known only here;
//   2. the old file's entry says where the new clusters are: that is the moment;
//   3. the new file's entry gets the old clusters, and is deleted with them.
// A cut in between costs room on the card at most, the clusters no name leads to (fsck.fat finds them), and may leave the
// temporary file, empty or with the old contents: its own clusters or none, so it is deleted or written over like any other.
//
// FAT16 and FAT32 only, as FatFs is built here (no exFAT), on the firmware's thread.
#pragma once
#include <string>
extern "C" {
#if __has_include("fatfs/ff.h")
#include "fatfs/ff.h"
#else
#include "ff.h"
#endif
}

namespace hosted {

/// What a file is written as before it takes another's place, in the same folder. Hidden: no browser and no share shows it.
constexpr char const* kSavingName = ".deluq-saving.tmp";

/// That name beside this path.
inline std::string savingPath(char const* path) {
	std::string const whole = path;
	size_t const slash = whole.rfind('/');
	return (slash == std::string::npos ? "" : whole.substr(0, slash + 1)) + kSavingName;
}

/// Puts the file `from`, written and closed, in the place of `to`, or makes `to` if there is none: `from` is gone then. With
/// an error before the moment itself, `to` is as it was.
inline FRESULT replaceFile(char const* from, char const* to) {
	constexpr BYTE kModified = 0x40; // FatFs's FA_MODIFIED, which only ff.c knows: f_sync() writes the entry
	struct Contents {
		DWORD start;
		FSIZE_t size;
	};
	auto const of = [](FIL const& file) { return Contents{file.obj.sclust, file.obj.objsize}; };
	auto const give = [](FIL& file, Contents const& contents) {
		file.obj.sclust = contents.start;
		file.obj.objsize = contents.size;
		file.flag |= kModified;
		return f_sync(&file);
	};

	static FIL source, target; // half a kilobyte each
	FRESULT result = f_open(&source, from, FA_WRITE);
	if (result != FR_OK) {
		return result;
	}
	result = f_open(&target, to, FA_WRITE);
	bool const isNew = result == FR_NO_FILE;
	if (result != FR_OK && !isNew) { // a read-only one, say
		f_close(&source);
		return result;
	}
	Contents const now = of(source);
	Contents const none{0, 0};
	Contents const old = isNew ? none : of(target);
	result = give(source, none);
	if (result == FR_OK && isNew) {
		// Its entry goes to the card with its clusters in it: FatFs writes it no sooner than the f_sync() below
		result = f_open(&target, to, FA_WRITE | FA_CREATE_NEW);
	}
	if (result != FR_OK) {
		give(source, now);
		f_close(&source);
		if (!isNew) {
			f_close(&target);
		}
		return result;
	}
	result = give(target, now);
	if (result == FR_OK) {
		give(source, old);
	}
	FRESULT const closed = f_close(&target);
	f_close(&source);
	if (result != FR_OK || closed != FR_OK) {
		return result != FR_OK ? result : closed;
	}
	f_unlink(from); // left behind it does no harm
	return FR_OK;
}

} // namespace hosted
