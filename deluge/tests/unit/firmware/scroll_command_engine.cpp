#include "scroll_command_engine.h"
#include "command_times.h"
#include "definitions_cxx.hpp"
#include "extern.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/bar_page_layout.h"
#include "gui/views/clip_navigation_timeline_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/timeline_view.h"
#include "host_time.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/clip/clip.h"
#include "model/song/song.h"
#include "model/time_signature.h"
#include "scheduler_api.h"
#include "scroll_command.h"
#include "serial_ports.h"
#include "timers_interrupts/clock_type.h"
#include <algorithm>
#include <cstdlib>

namespace deluge::gui {
/// Set while a view's X encoder turn runs (timeline_view.cpp), which can pre-render waveforms for the new navigation:
/// no scroll then, as the view's own turn refuses one.
extern bool horizontalEncoderActionLock;
} // namespace deluge::gui

namespace scroll_command {
namespace {

using deluge::gui::BarPageLayout;

int8_t task = -1;

/// What a scroll by hand ends, as the X encoder's (ClipNavigationTimelineView::horizontalEncoderAction()): a clip view
/// following a linear recording as it extends stops following, and stays where it was scrolled to.
struct ByHand : ClipNavigationTimelineView {
	static void endFollowingRecording() { xScrollBeforeFollowingAutoExtendingLinearRecording = -1; }
};

/// Whether a pad, an audition pad or an encoder's push is held: an X encoder turn then edits, zooms or shifts, and a
/// Page press does the same (Eric, 2026-12-17).
bool somethingHeld() {
	return !isNoUIModeActive() || Buttons::isButtonPressed(deluge::hid::button::Y_ENC);
}

/// The view that is up, if it scrolls in time now with nothing held (TimelineView::horizontalEncoderAction()'s scroll):
/// the clip views, the automation editor on a clip, and Session's rows layout.
TimelineView* scrollingView(UI* ui) {
	if (somethingHeld()) {
		return nullptr;
	}
	if (ui == &sessionView) {
		if (currentSong->sessionLayout == SessionLayoutType::SessionLayoutTypeGrid) {
			return nullptr;
		}
		return ui->toTimelineView();
	}
	if (ui == &automationView) {
		// The overview doesn't scroll. With pads selected, the view's own turn moves the selection's values along
		// (updatePadSelectionAfterHorizontalTurn()), which nothing public does for another distance. The Arranger's
		// automation scrolls the arrangement, a column a detent: left to its X encoder.
		if (automationView.onArrangerView || automationView.onAutomationOverview() || automationView.padSelectionOn
		    || automationView.multiPadPressSelected) {
			return nullptr;
		}
	}
	else if (ui != &instrumentClipView && ui != &audioClipView) {
		return nullptr;
	}
	Clip* clip = getCurrentClip();
	if (clip == nullptr || !clip->currentlyScrollableAndZoomable()) {
		return nullptr;
	}
	return ui->toTimelineView();
}

/// Where a scroll of this unit goes from the view's position, as the view lays its pages out: later (1) or earlier (-1),
/// before any limit. A bar is the clip's time signature's (Clip::getEffectiveTimeSignature(), 4/4 where it has none),
/// or a column where that is longer. With a bar page layout (BarPageLayout: a time signature that isn't 4/4), a
/// position is a page start: a bar that starts mid-page (several bars on a page, zoomed out) goes to the next page. A
/// screen is the view's own X encoder detent: a page.
int32_t target(TimelineView* view, Scroll unit, int direction) {
	int const navSysId = view->getNavSysId();
	int32_t const zoom = currentSong->xZoom[navSysId];
	int32_t const from = currentSong->xScroll[navSysId];
	BarPageLayout const layout = view->getBarPageLayout(zoom);
	if (unit == Scroll::screen) {
		if (layout.active()) {
			return layout.pageStartAfter(layout.pageStartContaining(from), direction);
		}
		return from + direction * zoom * kDisplayWidth;
	}
	TimeSignature const* signature = view->getLayoutTimeSignature();
	int32_t const fourFour = int32_t(currentSong->getBarLength());
	int32_t const bar = std::max<int32_t>(signature ? int32_t(signature->barLength(fourFour)) : fourFour, zoom);
	// The bar line after from, or the one before it
	int32_t to = direction > 0 ? (from / bar + 1) * bar : std::max<int32_t>(from - 1, 0) / bar * bar;
	// A scroll position is a whole column: on past the bar line later, back before it earlier, so a bar that isn't a
	// whole number of columns (7/8 at 96 ticks a column) never lands back where it was
	to = direction > 0 ? (to + zoom - 1) / zoom * zoom : to / zoom * zoom;
	if (layout.active()) {
		int32_t const page = layout.pageStartContaining(from);
		if (layout.pageStartContaining(std::max<int32_t>(to, 0)) != std::max<int32_t>(to, 0)) {
			to = layout.pageStartAfter(page, direction); // Mid-page: the page that way
		}
	}
	return to;
}

/// Whether the view could scroll to this position, as TimelineView::horizontalEncoderAction() lets it.
bool within(TimelineView* view, int32_t from, int32_t to, int direction) {
	return to != from && to >= 0 && (direction < 0 || to < int32_t(view->getMaxLength()));
}

/// The Arranger's furthest position (ArrangerView::horizontalScrollOneSquare()): one column past the end.
int32_t arrangerFurthest() {
	int32_t const zoom = currentSong->xZoom[NAVIGATION_ARRANGEMENT];
	int32_t const furthest = std::clamp<int32_t>(int32_t(arrangerView.getMaxLength()) - 1 + zoom, 0,
	                                             kMaxSequenceLength - zoom * kDisplayWidth);
	return furthest / zoom * zoom;
}

/// The view's position, where a scroll would show: the arrangement's in the Arranger, else the clips'.
int32_t position(UI* ui) {
	return currentSong->xScroll[ui == &arrangerView ? NAVIGATION_ARRANGEMENT : NAVIGATION_CLIP];
}

/// One scroll of this unit in the view that is up: direction 1 later, -1 earlier.
ActionResult scroll(Scroll unit, int direction) {
	UI* ui = getCurrentUI();
	if (ui == &arrangerView && !somethingHeld()) {
		// Its X encoder scrolls a column a detent, within its own limits (ArrangerView::horizontalScrollOneSquare())
		int32_t const zoom = currentSong->xZoom[NAVIGATION_ARRANGEMENT];
		int32_t const columns =
		    unit == Scroll::bar ? std::max<int32_t>(int32_t(currentSong->getBarLength()) / zoom, 1) : kDisplayWidth;
		return ui->horizontalEncoderAction(direction * columns);
	}
	TimelineView* view = scrollingView(ui);
	if (view == nullptr) {
		// A held pad or push, Session's grid (tracks across, not time), a menu: a page is an X encoder detent, as the
		// view has it (stage 1's page). The arrows' screen has no meaning there.
		if (unit == Scroll::bar) {
			return ui->horizontalEncoderAction(direction);
		}
		return ActionResult::DEALT_WITH;
	}
	if (pendingUIRenderingLock || deluge::gui::horizontalEncoderActionLock) {
		return ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE; // As TimelineView::horizontalEncoderAction() has it
	}
	int const navSysId = view->getNavSysId();
	int32_t const from = currentSong->xScroll[navSysId];
	int32_t const to = std::max<int32_t>(target(view, unit, direction), 0);
	ByHand::endFollowingRecording();
	if (within(view, from, to, direction)) {
		int32_t const columns = std::abs(to - from) / int32_t(currentSong->xZoom[navSysId]);
		view->initiateXScroll(to, std::clamp<int32_t>(columns, 1, kDisplayWidth));
		view->displayScrollPos();
	}
	return ActionResult::DEALT_WITH;
}

/// Which ways the view that is up can scroll now, as scroll() would.
Possible possibleNow() {
	UI* ui = getCurrentUI();
	if (Buttons::isShiftButtonPressed()) {
		return {};
	}
	if (ui == &arrangerView && !somethingHeld()) {
		int32_t const from = currentSong->xScroll[NAVIGATION_ARRANGEMENT];
		int32_t const furthest = arrangerFurthest();
		return {from > 0, from < furthest, from > 0, from < furthest};
	}
	TimelineView* view = scrollingView(ui);
	if (view == nullptr) {
		return {};
	}
	int32_t const from = currentSong->xScroll[view->getNavSysId()];
	auto can = [&](Scroll unit, int direction) {
		return within(view, from, std::max<int32_t>(target(view, unit, direction), 0), direction);
	};
	return {can(Scroll::bar, -1), can(Scroll::bar, 1), can(Scroll::screen, -1), can(Scroll::screen, 1)};
}

/// Takes the scroll asked for, if one is and the firmware can take it now.
void takeOne() {
	// After the presses and releases asked for before it (takeable()), and the last scroll's or zoom's animation,
	// during which the views ignore the X encoder
	uint8_t const what = takeable(serial_ports::picBytesWaiting);
	if (what == 0 || isUIModeActive(UI_MODE_HORIZONTAL_SCROLL) || isUIModeActive(UI_MODE_HORIZONTAL_ZOOM)) {
		return;
	}
	if (Buttons::isShiftButtonPressed()) {
		// Held or sticky: Shift + Page does nothing (Shift + X turn would change the clip's length): dropped
		if (claim(what)) {
			publish(possibleNow());
			finish(false);
		}
		return;
	}
	if (!claim(what)) {
		return; // The surface gave up on it
	}
	auto const [unit, direction] = decode(what);
	UI* ui = getCurrentUI();
	int32_t const before = position(ui);
	uint64_t const started = host_time::now();
	ActionResult const result = scroll(unit, direction);
	command_times::add(command_times::What::scroll, double(host_time::now() - started) / DELUGE_CLOCKS_PERf);
	if (result == ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE) {
		// Unclaimed, for the next poll. Safe as a plain store: while the claim bit is set, cancel() can't change asked,
		// and the surface asks nothing new
		asked.store(what, std::memory_order_release);
		return;
	}
	publish(possibleNow());
	finish(position(getCurrentUI()) != before);
}

} // namespace

void forget() {
	uint8_t const what = waitingAsk();
	if (what != 0 && claim(what)) {
		publish({}); // The next poll says what the view can do
		finish(false);
	}
}

void poll() {
	static bool polling = false; // Rendering the view can reach the scheduler again, and so this
	if (polling || sdRoutineLock) {
		return;
	}
	if (currentSong == nullptr || getCurrentUI() == nullptr) {
		// Nothing to scroll: what was asked is dropped, so what waits behind it on the front panel goes on
		forget();
		return;
	}
	polling = true;
	takeOne();
	if (!isUIModeActive(UI_MODE_HORIZONTAL_SCROLL) && !isUIModeActive(UI_MODE_HORIZONTAL_ZOOM)) {
		publish(possibleNow());
	}
	polling = false;
}

void install() {
	if (task < 0) {
		// Often enough to feel at once; not while the card is busy, as the views can't scroll then
		task = addRepeatingTask(&poll, 20, 0.005, 0.01, 0.03, "scroll command", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	}
	installed.store(true, std::memory_order_release);
}

void uninstall() {
	installed.store(false, std::memory_order_release);
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	publish({});
	cancel(); // Dropped: what waits behind it on the front panel goes on
	// A scroll the surface asked for just as installed went false (between its check and its CAS) is dropped by the
	// store below without being counted refused: the front panel goes on at once (pending() is false), and only a
	// screen's window stays where the arrow moved it. Were the store missed, Link::kScrollGiveUpAfter would recover.
	asked.store(0, std::memory_order_release);
}

} // namespace scroll_command
