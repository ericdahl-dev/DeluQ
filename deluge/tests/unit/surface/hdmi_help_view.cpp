// Which help page shows (hdmi_help.h): the engine's side, apart from the pages' words, so that the kiosk, which has those,
// needn't link the Push's core.
#include "hdmi_help.h"
#include "surface_core.h"

namespace surface::hdmi::help {

View viewOf(Core const& core, engine_status::Status const& status) {
	using Root = engine_status::RootView;
	if (!core.helpShown()) {
		return View::none;
	}
	if (status.menu) {
		return View::menu;
	}
	if (core.mixShown()) {
		return View::mix;
	}
	if (core.deviceShown()) {
		return core.hazeShown() ? View::haze : core.songShown() ? View::songPage : View::device;
	}
	if (core.inNoteView()) {
		return View::note;
	}
	switch (status.rootView) {
	case Root::song: return View::song;
	case Root::arranger: return View::arranger;
	case Root::clip: return View::clip;
	case Root::automation: return View::automation;
	case Root::other: break;
	}
	return View::any;
}

} // namespace surface::hdmi::help
