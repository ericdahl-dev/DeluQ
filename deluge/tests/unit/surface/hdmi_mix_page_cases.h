// The HDMI screen's design cases (docs/ux/hdmi-mix-page.md, section 10), with the same made-up tracks and readings as
// cases() in its reference renderer (docs/ux/hdmi_mix_page.py): for the pixel test (SurfaceTests) and HdmiPageShot.
// Each case two ways: the View straight from the reference's numbers, and the View the kiosk's Model makes of shared
// memory fed to it over made-up time (underrun-past 40 s after the count rose, clipping 1 s after the clip, no-song
// 1 s after the song went, engine-not-running 20 s after the engine went, stopped 2 s after the transport stopped).
#pragma once
#include "hdmi_mix_page.h"
#include <string>
#include <string_view>
#include <vector>

namespace surface::hdmi::mixpage::cases {

/// Section 10's states, by the reference pictures' names (needs-data, design only, isn't one).
std::vector<std::string> names();

/// A case: what shows, and the Push's picture for the panel (the Push's own order; empty but for menu).
struct Case {
	View view;
	std::vector<uint16_t> push;
};
/// The case as the reference draws it: the View made straight from its numbers. tracks: another count (64 for the
/// test that every strip fits), with select and trackCount (-1: as the case has them).
Case straight(std::string_view name, int tracks = -1, int select = -1, int trackCount = -1);
/// The case as the kiosk would show it: the Model fed shared memory over made-up time.
Case throughModel(std::string_view name);

} // namespace surface::hdmi::mixpage::cases
