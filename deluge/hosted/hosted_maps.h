/* SPDX-License-Identifier: GPL-3.0-or-later */
// The maps of the hosted engines (hosted_engine.h, Engine::places()) without an engine: what stands at each place, for a
// screen's side, which runs on another thread than the engines and in another program (the HDMI kiosk). The engine's state
// says which engine it is and how many places it has (engine_status::Device); the words are the engine's own table.
#pragma once

#include "hosted_slot.h"
#include "m24/m24_labels.h"

namespace hosted {

/// As Slot::placeInfo() has it for the first control of an engine of that kind; "" for a place there isn't.
constexpr PlaceInfo mapPlace(Kind kind, int32_t place) {
	const m24::Model* const model = kind == Kind::M24 && place >= 0 ? m24::atPlace(place) : nullptr;
	return model != nullptr ? PlaceInfo{model->group, model->name, model->line} : PlaceInfo{"", "", ""};
}

} // namespace hosted
