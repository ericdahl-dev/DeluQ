#include "popup_display.h"
#include "definitions_cxx.hpp"
#include "freeze_wait.h"
#include "hid/display/oled.h"
#include "host_failure.h"
#include "popup_text.h"
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

extern "C" {
#include "drivers/oled/oled.h"
}

namespace popup_display {
namespace {

using deluge::hid::display::OLED;
using popup_text::Kind;
using popup_text::State;

// What the last call through the display showed: its text and whether it stays, for as long as the OLED still shows a
// popup of its type (now()).
struct Told {
	Kind kind = Kind::none; // none: nothing, or it is gone
	PopupType type = PopupType::NONE;
	State state{};
};
// Not the display's own: the firmware deletes it to turn the seven-segment emulation on, and the OLED's popup, being
// static, outlives it. NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
constinit Told told{};

void tell(Kind kind, PopupType type, bool persistent, std::string_view text,
          std::optional<std::string_view> value = {}) {
	told = {.kind = kind, .type = type, .state = {.persistent = persistent}};
	told.state.append(text);
	if (value.has_value() && !value->empty()) {
		told.state.append(": ");
		told.state.append(*value);
	}
}

// The type of the OLED's popup. NONE for one past the last this host knows.
PopupType typeShowing() {
	for (int32_t type = 1; type <= static_cast<int32_t>(PopupType::NOTIFICATION); type++) {
		if (OLED::isPopupPresentOfType(static_cast<PopupType>(type))) {
			return static_cast<PopupType>(type);
		}
	}
	return PopupType::NONE;
}

// What shows, as the OLED says, with the text told if it's still that popup.
State now() {
	if (!display->haveOLED() || !OLED::isPopupPresent()) {
		told = {};
		return {};
	}
	PopupType const type = typeShowing();
	Kind kind = Kind::popup;
	if (type == PopupType::NOTIFICATION) {
		// The animation is a popup of this type too.
		kind = OLED::isWorkingAnimationPresent() ? Kind::working : Kind::notification;
	}
	if (told.kind != kind || told.type != type) {
		// Another popup took its place, past the display: no text is better than the wrong one. One of the same type
		// isn't noticed here.
		told = {};
	}
	State state = told.state;
	state.kind = kind;
	state.type = static_cast<int32_t>(type);
	state.persistent = state.persistent || kind == Kind::working;
	return state;
}

void publish() {
	popup_text::slot().put(now());
}

// The main image as OLED::freezeWithError() draws it, the same lines in the same places, sent as a frame at once: past
// any popup and the screensaver, as the Deluge sends it.
void showFreeze(char const* error) {
	OLED::clearMainImage();
	int32_t y = OLED_MAIN_TOPMOST_PIXEL;
	auto const draw = [&y](char const* text, int32_t x = 0) {
		OLED::main.drawString(text, x, y, kTextSpacingX, kTextSizeYUpdated, 0, OLED_MAIN_WIDTH_PIXELS);
	};
	draw("Error:");
	draw(error, kTextSpacingX * 7);
	for (char const* line : {"Press select knob to", "attempt resume. Then", "save to new file."}) {
		y += kTextSpacingY;
		draw(line);
	}
	enqueueOLEDFrame(OLED::main.hackGetImageStore()[0]);
}

// The firmware froze (FREEZE_WITH_ERROR). As on the Deluge: the error shows, a press of the select encoder (the Push 2's
// Master button) resumes, and a popup says to save to a new file. The slot has the same in the Push 2's words, short
// enough for the HDMI screen's banner (38 characters with a code of 4). Where nobody can press it (freeze_wait.h), the
// program ends through the host's failure path: a test fails there.
void freeze(char const* error) {
	State frozen{.kind = Kind::freeze, .persistent = true};
	frozen.append(error);
	if (!freeze_wait::enabled()) {
		popup_text::slot().put(frozen);
		std::string const message = std::string("firmware froze with error ") + error;
		firmware_host::fail(message.c_str());
	}
	std::fprintf(stderr, "firmware froze with error %s: waiting for the select encoder (the Push 2's Master button)\n",
	             error);
	frozen.append(": press Master, save to new file");
	showFreeze(error);
	popup_text::slot().put(frozen);
	bool const pressed = freeze_wait::untilSelectPress();
	std::fprintf(stderr, "firmware freeze %s: %s\n", error, pressed ? "resumed" : "ended by a stop");
	OLED::clearMainImage();
	if (display->haveOLED()) {
		OLED::popupText("Operation resumed. Save to new file then reboot.", false, PopupType::GENERAL);
		tell(Kind::popup, PopupType::GENERAL, false, "Resumed. Save to new file, then reboot");
	}
	else {
		display->displayPopup("OK"); // the seven-segment emulation's, as SevenSegment::freezeWithError()'s
	}
	publish();
}

class PopupDisplay final : public OLED {
public:
	// The overloads that take a number or a short and a long text, and displayError(), come through this one.
	void displayPopup(char const* newText, int8_t numFlashes, bool alignRight, uint8_t drawDot, int32_t blinkSpeed,
	                  PopupType type) override {
		OLED::displayPopup(newText, numFlashes, alignRight, drawDot, blinkSpeed, type);
		tell(Kind::popup, type, numFlashes == 0, newText);
		publish();
	}
	void popupText(char const* text, PopupType type) override {
		OLED::popupText(text, type);
		tell(Kind::popup, type, true, text);
		publish();
	}
	void popupTextTemporary(char const* text, PopupType type) override {
		OLED::popupTextTemporary(text, type);
		tell(Kind::popup, type, false, text);
		publish();
	}
	void displayNotification(std::string_view title, std::optional<std::string_view> value) override {
		OLED::displayNotification(title, value);
		tell(Kind::notification, PopupType::NOTIFICATION, false, title, value);
		publish();
	}
	void displayLoadingAnimationText(char const* text, bool delayed, bool transparent) override {
		OLED::displayLoadingAnimationText(text, delayed, transparent);
		// Another popup stays and no animation starts (OLED::displayWorkingAnimation()).
		if (OLED::isPopupPresentOfType(PopupType::NOTIFICATION)) {
			tell(Kind::working, PopupType::NOTIFICATION, true, text);
		}
		publish();
	}
	void removeWorkingAnimation() override {
		OLED::removeWorkingAnimation();
		publish();
	}
	void cancelPopup() override {
		OLED::cancelPopup();
		publish();
	}
	void timerRoutine() override {
		OLED::timerRoutine();
		publish();
	}
	// The firmware's own (oled.cpp) waits for the OLED's DMA, which the host hasn't got. Reached past the wrapped C entry
	// (below) only where the firmware calls the display itself (browser.cpp, B001).
	void freezeWithError(char const* text) override { freeze(text); }
};

} // namespace

void install() {
	display = new PopupDisplay;
}

void update() {
	// The seven-segment emulation's end: the firmware made its own OLED (deluge::hid::display::swapDisplayType()),
	// which has no state of its own, so one of these takes its place. No call into it is under way: none of the OLED's
	// functions runs the scheduler.
	if (display->haveOLED() && dynamic_cast<PopupDisplay*>(display) == nullptr) {
		delete display;
		install();
	}
	publish();
}

} // namespace popup_display

// The firmware's C entry (display.cpp), which FREEZE_WITH_ERROR calls, wrapped at link time (CMakeLists.txt): the
// seven-segment emulation's own freeze spins, and shows its code on a display the host hasn't got.
extern "C" void __wrap_freezeWithError(char const* error); // NOLINT(bugprone-reserved-identifier)
extern "C" void __wrap_freezeWithError(char const* error) { // NOLINT(bugprone-reserved-identifier)
	popup_display::freeze(error);
}
