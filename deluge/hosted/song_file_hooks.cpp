/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "song_file_hooks.h"

namespace hosted::song_file {
bool (*asksBeforeLoad)() = nullptr;
void (*saved)() = nullptr;
} // namespace hosted::song_file
