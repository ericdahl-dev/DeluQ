// The HDMI screen's help page (Dex n8a3drey; docs/ux/hdmi-help-page.md): the Push's controls for the view or page that is
// open now, in the tracks' place. Shift + Setup on the Push shows and closes it (Core::helpShown()); the runner says which
// view is open (DashboardData::help), and the kiosk draws it. Its words are docs/manual.md's tables: hdmi_help_text.inc is
// made from them by docs/ux/hdmi_help.py, and hdmi_help_test.py there checks that the two are the same.
#pragma once
#include "engine_status.h"
#include <cstdint>
#include <span>

namespace surface {
class Core;
}

namespace surface::hdmi::help {

/// What is open. The order is hdmi_help_text.inc's.
enum class View : uint8_t { none, any, song, arranger, clip, note, automation, mix, device, songPage, haze, menu };

struct Row {
	char const* control;
	char const* does;
};
struct Page {
	static constexpr int kMostRows = 13;
	char const* title;
	int count;
	Row rows[kMostRows];
	std::span<Row const> shown() const { return {rows, size_t(count)}; }
};
/// The page of a view; null for none, or a number that is no view.
Page const* pageOf(View view);

/// What the help page shows now: none while it is closed. A menu comes before the Push's pages, as its knob is then the
/// menu's, and those before the Deluge's view.
View viewOf(Core const& core, engine_status::Status const& status);

} // namespace surface::hdmi::help
