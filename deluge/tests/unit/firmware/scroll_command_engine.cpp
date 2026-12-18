#include "scroll_command_engine.h"
#include "definitions_cxx.hpp"
#include "extern.h"
#include "gui/ui/ui.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "gui/views/timeline_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/clip/clip.h"
#include "model/song/song.h"
#include "scheduler_api.h"
#include "scroll_command.h"
#include "serial_ports.h"
#include <algorithm>

namespace scroll_command {
namespace {

int8_t task = -1;

/// A bar in ticks, or a column where that is longer: a scroll position is always a whole column.
int32_t barTicks(int navSysId) {
	return std::max<int32_t>(currentSong->getBarLength(), currentSong->xZoom[navSysId]);
}

/// The view that is up, if it scrolls in time now with nothing held (TimelineView::horizontalEncoderAction()'s scroll):
/// the clip views, the automation editor and Session's rows layout.
/// Whether a pad, an audition pad or an encoder's push is held: an X encoder turn then edits, zooms or shifts, and a
/// Page press does the same (Eric, 2026-12-17).
bool somethingHeld() {
	return !isNoUIModeActive() || Buttons::isButtonPressed(deluge::hid::button::Y_ENC);
}

TimelineView* scrollingView(UI* ui) {
	if (somethingHeld()) {
		return nullptr; // Something is held: a turn edits, zooms or shifts
	}
	if (ui == &sessionView) {
		if (currentSong->sessionLayout == SessionLayoutType::SessionLayoutTypeGrid) {
			return nullptr;
		}
		return ui->toTimelineView();
	}
	if (ui == &automationView) {
		// The overview doesn't scroll. With pads selected, the view's own turn moves the selection's values along
		// (updatePadSelectionAfterHorizontalTurn()), which nothing public does for another distance.
		if (automationView.onAutomationOverview() || automationView.padSelectionOn
		    || automationView.multiPadPressSelected) {
			return nullptr;
		}
	}
	else if (ui != &instrumentClipView && ui != &audioClipView) {
		return nullptr;
	}
	if (!getCurrentClip()->currentlyScrollableAndZoomable()) {
		return nullptr;
	}
	return ui->toTimelineView();
}

/// One scroll of this unit in the view that is up: direction 1 later, -1 earlier.
ActionResult scroll(Scroll unit, int direction) {
	UI* ui = getCurrentUI();
	if (ui == &arrangerView && !somethingHeld()) {
		// Its X encoder scrolls a column a detent, within its own limits (ArrangerView::horizontalScrollOneSquare())
		int32_t const columns = unit == Scroll::bar ? barTicks(NAVIGATION_ARRANGEMENT)
		                                                  / int32_t(currentSong->xZoom[NAVIGATION_ARRANGEMENT])
		                                            : kDisplayWidth;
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
	if (unit == Scroll::screen) {
		return ui->horizontalEncoderAction(direction); // The view's own detent: a screen, as far as it goes
	}
	// A turn of no detents: the view's own checks (the card, its locks) and what any scroll ends in it, without moving
	ActionResult const result = ui->horizontalEncoderAction(0);
	if (result == ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE) {
		return result;
	}
	int const navSysId = view->getNavSysId();
	int32_t const from = currentSong->xScroll[navSysId];
	int32_t const to = std::max<int32_t>(from + direction * barTicks(navSysId), 0);
	if (to != from && (direction < 0 || to < int32_t(view->getMaxLength()))) {
		int32_t const columns = std::abs(to - from) / int32_t(currentSong->xZoom[navSysId]);
		view->initiateXScroll(to, std::clamp<int32_t>(columns, 1, kDisplayWidth));
		view->displayScrollPos();
	}
	return result;
}

/// Which ways the view that is up can scroll now, as scroll() would.
Possible possibleNow() {
	UI* ui = getCurrentUI();
	if (Buttons::isShiftButtonPressed()) {
		return {};
	}
	if (ui == &arrangerView && !somethingHeld()) {
		// ArrangerView::horizontalScrollOneSquare()'s limits: from 0 to one column past the end
		int32_t const zoom = currentSong->xZoom[NAVIGATION_ARRANGEMENT];
		int32_t const from = currentSong->xScroll[NAVIGATION_ARRANGEMENT];
		int32_t const furthest =
		    std::clamp<int32_t>(int32_t(arrangerView.getMaxLength()) - 1 + zoom, 0, kMaxSequenceLength - zoom * kDisplayWidth)
		    / zoom * zoom;
		return {from > 0, from < furthest, from > 0, from < furthest};
	}
	TimelineView* view = scrollingView(ui);
	if (view == nullptr) {
		return {};
	}
	int const navSysId = view->getNavSysId();
	int32_t const from = currentSong->xScroll[navSysId];
	int32_t const end = int32_t(view->getMaxLength());
	return {from > 0, from + barTicks(navSysId) < end, from > 0,
	        from + int32_t(currentSong->xZoom[navSysId]) * kDisplayWidth < end};
}

/// Takes the first scroll that waits, if any.
void takeOne() {
	if (Buttons::isShiftButtonPressed()) {
		// Held or sticky: Shift + Page does nothing (Shift + X turn would change the clip's length), so what waits is
		// dropped, not kept for after
		publish(possibleNow());
		for (auto& w : waiting) {
			w.store(0, std::memory_order_release);
		}
		return;
	}
	for (Scroll const unit : {Scroll::bar, Scroll::screen}) {
		int const asked = waiting[int(unit)].load(std::memory_order_acquire);
		if (asked == 0) {
			continue;
		}
		int const direction = asked > 0 ? 1 : -1;
		if (scroll(unit, direction) != ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE) {
			publish(possibleNow()); // Before it is marked taken: settled() then means possible() is up to date
			waiting[int(unit)].fetch_sub(direction, std::memory_order_release);
		}
		return; // One at a time: the next after this one's animation
	}
}

} // namespace

void poll() {
	static bool polling = false; // Rendering the view can reach the scheduler again, and so this
	if (polling || sdRoutineLock || currentSong == nullptr || getCurrentUI() == nullptr) {
		return;
	}
	// After the presses and releases asked for before it, and the last scroll's or zoom's animation, during which the
	// views ignore the X encoder
	if (serial_ports::picBytesWaiting() > 0 || isUIModeActive(UI_MODE_HORIZONTAL_SCROLL)
	    || isUIModeActive(UI_MODE_HORIZONTAL_ZOOM)) {
		return;
	}
	polling = true;
	takeOne();
	publish(possibleNow());
	polling = false;
}


void install() {
	if (task < 0) {
		// Often enough to feel at once; not while the card is busy, as the views can't scroll then
		task = addRepeatingTask(&poll, 20, 0.005, 0.01, 0.03, "scroll command", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	}
}

void uninstall() {
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	for (auto& w : waiting) {
		w.store(0, std::memory_order_relaxed);
	}
	publish({});
}

} // namespace scroll_command
