/*
 * Copyright © 2018-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#include "storage/audio/audio_file_vector.h"
#include "storage/audio/audio_file.h"
#include <string.h> // DeluQ patch 0122

#pragma GCC diagnostic push
// This is supported by GCC and other compilers should error (not warn), so turn off for this file
#pragma GCC diagnostic ignored "-Winvalid-offsetof"

AudioFileVector::AudioFileVector() : NamedThingVector(__builtin_offsetof(AudioFile, filePath)) {
}

// Returns -1 if not found. All times this is called, it actually should get found - but some bugs remain, and the
// caller must deal with these.
int32_t AudioFileVector::searchForExactObject(AudioFile* audioFile) {
	bool foundExactName;
	int32_t i = search(audioFile->filePath.get(), GREATER_OR_EQUAL, &foundExactName);
	if (!foundExactName) {
		return -1;
	}

	// DeluQ patch 0122 begin: if object doesn't match, it's another of that name: a Wavetable for a Sample, or the Sample of a
	// recording since deleted, of which there can be any number. They stand together, in any order. Only one neighbor on each side
	// was looked at, and a file whose memory was taken stayed in the list
	auto const hasTheName = [&](int32_t index) { // by the vector's own copy, which its order is of
		auto const* const element = static_cast<NamedThingVectorElement*>(getElementAddress(index));
		return strcasecmp(element->name.get(), audioFile->filePath.get()) == 0;
	};
	while (i > 0 && hasTheName(i - 1)) {
		i--;
	}
	for (; i < getNumElements() && hasTheName(i); i++) {
		if (getElement(i) == audioFile) {
			return i;
		}
	}
	return -1; // It's gotta be there... Except, some bugs?
	// DeluQ patch 0122 end
}
#pragma GCC diagnostic pop