/*
 * Copyright (c) 2024 Sean Ditny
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

#include "gui/context_menu/stem_export/done_stem_export.h"
#include "definitions_cxx.hpp"
#include "gui/l10n/l10n.h"
#include "hid/display/display.h"
#include "processing/stem_export/stem_export.h" // DeluQ patch 0109
#include "util/d_string.h"

extern "C" {
#include "fatfs/ff.h"
}

namespace deluge::gui::context_menu {

DoneStemExport doneStemExport{};

char const* DoneStemExport::getTitle() {
	using enum l10n::String;
	// DeluQ patch 0109: not done, if some stem isn't on the card, or not all of it
	int32_t const failed = stemExport.totalNumStemsToExport - stemExport.numStemsExported;
	if (failed > 0) {
		static char text[32];
		StringBuf title{text, sizeof(text)};
		title.appendInt(failed);
		title.append(" of ");
		title.appendInt(stemExport.totalNumStemsToExport);
		title.append(" failed");
		return text;
	}
	return l10n::get(STRING_FOR_DONE_EXPORT_STEMS);
}

std::span<char const*> DoneStemExport::getOptions() {
	using enum l10n::String;

	if (display->haveOLED()) {
		static char const* options[] = {l10n::get(STRING_FOR_OK)};
		return {options, 1};
	}
	else {
		static char const* options[1];
		bool const failed = stemExport.numStemsExported < stemExport.totalNumStemsToExport; // DeluQ patch 0109
		options[0] = l10n::get(failed ? STRING_FOR_ERROR_WRITE_FAIL : STRING_FOR_DONE_EXPORT_STEMS);
		return {options, 1};
	}
}

bool DoneStemExport::acceptCurrentOption() {
	return false; // return false so you exit out of the context menu
}
} // namespace deluge::gui::context_menu
