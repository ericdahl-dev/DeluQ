/* SPDX-License-Identifier: GPL-3.0-or-later */
// A file put in another's place on the card, so that a pulled plug at any moment leaves the old one or the new one, whole.
// For the firmware's saves (engine patches 0068 and 0069) and the share sync's copies to the card.
//
// FatFs can delete the old file and rename the new one. Between the two there is no file of that name; and f_rename()
// writes the new entry before it takes the old one away, so for a moment two names lead to the same clusters. Whoever then
// deletes the one that looks temporary frees the clusters of the other.
//
// Here the entries change hands instead. It rests on three things:
//   - An entry, with where the file starts and how long it is, is 32 bytes at a multiple of 32, so it lies in one sector,
//     which the card writes whole or not at all.
//   - What an entry leads to is on the card before the entry is. The new file was closed, so its contents and its chain in
//     the FAT are written; and each step below ends with f_sync(), which has everything so far on the disk (CTRL_SYNC;
//     on a card image, host_card.cpp flushes it) before the next step writes anything.
//   - The old clusters are freed last, by the deletion of the one entry that has them then.
// The steps, and what a cut leaves after each:
//   0. Nothing yet: `to` is the old file. `from` is the new one, whole, with clusters of its own.
//   1. The entry of `from` is emptied. `to` is the old file. The new clusters belong to no name: room lost on the card.
//   2. The entry of `to` gets the new clusters. This is the moment: `to` is the new file. The old clusters belong to no name.
//   3. The entry of `from` gets the old clusters. `to` is the new file, `from` the old one, whole.
//   4. `from` is deleted: FatFs takes its entry out of the folder first, and frees its chain after that. Cut in between, the
//      rest of the old clusters belong to no name.
// So at no point do two names lead to the same clusters, and none leads to clusters that are free. A temporary file left
// behind, empty or whole, has its own clusters or none: it is deleted or written over like any other, with no look at what
// else might use them. The room lost is found by fsck.fat. If `to` doesn't exist yet its entry is made in step 2, with the new
// clusters in it from the start (FatFs may write its long name's entries first, which mean nothing alone).
//
// FAT16 and FAT32 only, as FatFs is built here (no exFAT), on the firmware's thread.
#pragma once
#include <optional>
#include <string>
#include <vector>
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

/// Steps 1 to 3: the file `source`, open for writing with all of it written and synced, in the place of `to`, or if isNew as
/// `to`, which must not be there (FR_EXIST). `source` stays open, with the old contents, or none: to be closed and deleted.
/// With an error `to` is as it was, and stays so; `source` too, or if the card failed at that as well it is empty.
inline FRESULT takePlace(FIL& source, char const* to, bool isNew) {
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

	static FIL target; // half a kilobyte
	FRESULT result = isNew ? FR_OK : f_open(&target, to, FA_WRITE);
	if (result != FR_OK) { // a read-only one, say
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
		if (!isNew) {
			f_close(&target);
		}
		return result;
	}
	result = give(target, now);
	if (result != FR_OK) {
		// FatFs still has the new entry: marked in `target`, whose f_close() would write it after all, or in its window, which
		// goes to the card with whatever is read next. So the old one is put back in both. Only once that is on the card do
		// the new clusters go back to `source`: else both names might lead to them.
		bool const putBack = give(target, old) == FR_OK;
		f_close(&target);
		if (isNew) {
			f_unlink(to);
		}
		if (putBack) {
			give(source, now);
		}
		return result;
	}
	// From here on `to` is the new file, whatever fails
	give(source, old);
	f_close(&target);
	return FR_OK;
}

/// All four: puts the file `from`, written and closed, in the place of `to`. `from` is gone then.
inline FRESULT replaceFile(char const* from, char const* to) {
	static FIL source;
	FRESULT result = f_open(&source, from, FA_WRITE);
	if (result != FR_OK) {
		return result;
	}
	FILINFO info;
	result = f_stat(to, &info);
	if (result == FR_OK || result == FR_NO_FILE) {
		result = takePlace(source, to, result == FR_NO_FILE);
	}
	f_close(&source);
	if (result == FR_OK) {
		f_unlink(from); // left behind it does no harm
	}
	return result;
}

/// What a cut in the middle of a move left, put right: at the start, before anything else is written. How many files.
///
/// A recording is moved from `temporary` to the same place in `folder` with f_rename(), which writes the new entry, then takes
/// the old one away. A file that has no other copy can't be moved as one is replaced above: with the old entry emptied first,
/// a cut before the new one is written would lose it. So a cut can leave two names for the same clusters, and whoever deletes
/// one of them frees the other's. The new entry is whole by then, so the old one is what is left over: it is emptied, which
/// frees nothing, and deleted. Found by size first, since only an open file says where it starts; and by any name, since the
/// old one's long name may be gone already.
inline int finishMoves(std::string const& temporary, std::string const& folder) {
	struct File {
		std::string path;
		FSIZE_t size;
		std::optional<DWORD> start; // once asked for: takes of a bar are all of one size
	};
	using Files = std::vector<File>;
	auto const list = [](std::string const& path, Files& files, std::vector<std::string>* folders) {
		DIR dir;
		if (f_opendir(&dir, path.c_str()) != FR_OK) {
			return;
		}
		for (FILINFO info; f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0';) {
			if ((info.fattrib & AM_DIR) == 0) {
				files.push_back({path + "/" + info.fname, info.fsize, std::nullopt});
			}
			else if (folders != nullptr) {
				folders->emplace_back(info.fname);
			}
		}
		f_closedir(&dir);
	};
	static FIL file;
	auto const startOf = [](File& of) {
		if (!of.start) {
			of.start = 0;
			if (f_open(&file, of.path.c_str(), FA_READ) == FR_OK) {
				of.start = file.obj.sclust;
				f_close(&file);
			}
		}
		return *of.start;
	};

	Files left, moved;
	std::vector<std::string> folders;
	list(temporary, left, &folders);
	int finished = 0;
	if (!left.empty()) {
		list(folder, moved, nullptr);
	}
	for (File& old : left) {
		for (File& now : moved) {
			if (now.size != old.size || startOf(old) == 0 || startOf(now) != startOf(old)) {
				continue;
			}
			if (f_open(&file, old.path.c_str(), FA_WRITE) == FR_OK) {
				file.obj.sclust = 0;
				file.obj.objsize = 0;
				file.flag |= 0x40; // FA_MODIFIED, as in takePlace()
				if (f_close(&file) == FR_OK && f_unlink(old.path.c_str()) == FR_OK) {
					finished++;
				}
			}
			break;
		}
	}
	for (std::string const& name : folders) {
		finished += finishMoves(temporary + "/" + name, folder + "/" + name);
	}
	return finished;
}

/// f_rename() of a file that has no other copy, a recording that is moved: it writes the new entry before it takes the old one
/// away, and flushes both last. So where the card failed in between or at the flush the file has its new name already, and it is
/// moved. The old name goes too then, or at the next start if the card still fails.
inline FRESULT renameFile(std::string const& from, std::string const& to) {
	FRESULT const result = f_rename(from.c_str(), to.c_str());
	if (result != FR_DISK_ERR) { // done, or refused with nothing written
		return result;
	}
	static FIL file;
	auto const startOf = [](std::string const& path) {
		DWORD start = 0;
		if (f_open(&file, path.c_str(), FA_READ) == FR_OK) {
			start = file.obj.sclust;
			f_close(&file);
		}
		return start;
	};
	DWORD const start = startOf(to);
	FILINFO info;
	if (start == 0 || (f_stat(from.c_str(), &info) != FR_NO_FILE && startOf(from) != start)) {
		return result;
	}
	auto const folderOf = [](std::string const& path) { return path.substr(0, path.rfind('/')); };
	finishMoves(folderOf(from), folderOf(to));
	return FR_OK;
}

} // namespace hosted
