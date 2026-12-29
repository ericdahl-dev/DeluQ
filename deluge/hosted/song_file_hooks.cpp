/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "song_file_hooks.h"

namespace hosted::song_file {
bool (*asksBeforeLoad)() = nullptr;
void (*saved)() = nullptr;
std::span<Drum* const> (*drumsForALook)(Kit& kit, InstrumentClip* orderFrom, Song& song) = nullptr;
} // namespace hosted::song_file
