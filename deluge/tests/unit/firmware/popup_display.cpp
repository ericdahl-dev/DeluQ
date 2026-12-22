#include "popup_display.h"
#include "definitions_cxx.hpp"
#include "hid/display/oled.h"
#include "host_failure.h"
#include "popup_text.h"
#include <optional>
#include <string>
#include <string_view>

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

// Quiet scopes open (Quiet): popups asked for meanwhile are dropped. The firmware's thread only.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
constinit int quiet = 0;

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
		// isn't noticed here: only freezeWithError() shows one so (below).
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

class PopupDisplay final : public OLED {
public:
	// The overloads that take a number or a short and a long text, and displayError(), come through this one.
	void displayPopup(char const* newText, int8_t numFlashes, bool alignRight, uint8_t drawDot, int32_t blinkSpeed,
	                  PopupType type) override {
		if (quiet > 0) {
			return;
		}
		OLED::displayPopup(newText, numFlashes, alignRight, drawDot, blinkSpeed, type);
		tell(Kind::popup, type, numFlashes == 0, newText);
		publish();
	}
	void popupText(char const* text, PopupType type) override {
		if (quiet > 0) {
			return;
		}
		OLED::popupText(text, type);
		tell(Kind::popup, type, true, text);
		publish();
	}
	void popupTextTemporary(char const* text, PopupType type) override {
		if (quiet > 0) {
			return;
		}
		OLED::popupTextTemporary(text, type);
		tell(Kind::popup, type, false, text);
		publish();
	}
	void displayNotification(std::string_view title, std::optional<std::string_view> value) override {
		if (quiet > 0) {
			return;
		}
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
	// The Deluge shows the code and waits for the select knob, writing the OLED's SPI and DMA registers meanwhile
	// (oled.cpp) and reading the knob from the PIC (display.cpp). The host has neither, so it puts the code in the
	// snapshot as a freeze, says it on stderr (the engine service's journal), and stops through the host's failure path
	// at once (ticket 1xh6b3ca): a test fails there, deluq ends and the service starts it again. The Push and HDMI
	// readers poll the snapshot, so they show the freeze only if one happens to read it before the process ends: in
	// practice the screens go blank, and the journal has the code.
	void freezeWithError(char const* text) override {
		State frozen{.kind = Kind::freeze, .persistent = true};
		frozen.append(text);
		popup_text::slot().put(frozen);
		std::string const message = std::string("firmware froze with error ") + text;
		firmware_host::fail(message.c_str());
	}
};

} // namespace

Quiet::Quiet() {
	quiet++;
}

Quiet::~Quiet() {
	quiet--;
}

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
