// The display the tests read, for the profiles that don't build the firmware's start-up (instrument, engine): it keeps
// an error, popup or console text the firmware shows, and how many notifications, for the test to read
// (firmware_host.h), and fails the test on anything else shown. The headless profile's display is the firmware's own, which start-up makes
// (host_main.cpp).
#include "firmware_host.h"
#include "host_failure.h"
#include "gui/l10n/l10n.h"
#include "gui/l10n/language.h"
#include "hid/display/display.h"
#include <cstdlib>
#include <optional>
#include <string>

// An error, popup or console text the firmware shows, and how many notifications, are kept for the test to read;
// anything else shown fails the test.
namespace {
[[noreturn]] void unexpectedDisplay(char const* what) {
	firmware_host::fail(what);
}
class TestDisplay final : public deluge::hid::Display {
public:
	// The firmware's OLED chooses English as it's made, so its strings, e.g. a knob's parameter name or a menu item's
	// name, can be read (hid/display/oled.h). The firmware points display at its OLED or seven-segment display as it
	// starts (deluge.cpp, which isn't built); the tests point it at theirs.
	TestDisplay() : Display(deluge::hid::DisplayType::OLED) {
		deluge::l10n::chosenLanguage = &deluge::l10n::built_in::english;
		display = this;
	}
	size_t getNumBrowserAndMenuLines() override { unexpectedDisplay("getNumBrowserAndMenuLines"); }
	void displayPopup(char const* newText, int8_t /*numFlashes*/, bool /*alignRight*/, uint8_t /*drawDot*/,
	                  int32_t /*blinkSpeed*/, PopupType type) override {
		show(newText, type);
	}
	void popupText(char const* text, PopupType type) override { show(text, type); }
	void popupTextTemporary(char const* text, PopupType type) override { show(text, type); }
	void cancelPopup() override { popup.reset(); }
	void freezeWithError(char const* text) override { unexpectedDisplay(text); }
	bool isLayerCurrentlyOnTop(NumericLayer* /*layer*/) override { unexpectedDisplay("isLayerCurrentlyOnTop"); }
	void displayError(Error error) override { shown = error; }
	// Changing a clip's output type removes the working animation it may have shown
	// (InstrumentClip::changeOutputType()).
	void removeWorkingAnimation() override {}
	void displayLoadingAnimationText(char const* /*text*/, bool /*delayed*/, bool /*transparent*/) override {
		unexpectedDisplay("displayLoadingAnimationText");
	}
	void removeLoadingAnimation() override { unexpectedDisplay("removeLoadingAnimation"); }
	bool hasPopup() override { return popup.has_value(); }
	bool hasPopupOfType(PopupType type) override { return popup == type; }
	void consoleText(char const* text) override { console = text; }
	void timerRoutine() override { unexpectedDisplay("timerRoutine"); }
	void displayNotification(std::string_view /*paramTitle*/, std::optional<std::string_view> /*paramValue*/) override {
		++notifications;
	}
	Error shown = Error::NONE;
	int32_t notifications = 0;
	std::string console;
	// The type of the popup showing, if any, and the last popup's text.
	std::optional<PopupType> popup;
	std::string popup_text;

private:
	void show(char const* text, PopupType type) {
		popup = type;
		popup_text = text != nullptr ? text : "";
	}
};
// NOLINTNEXTLINE(bugprone-throwing-static-initialization)
TestDisplay test_display;
} // namespace

Error& firmware_host::shownError() {
	return test_display.shown;
}
int32_t& firmware_host::notificationsShown() {
	return test_display.notifications;
}
std::string& firmware_host::consoleTextShown() {
	return test_display.console;
}
std::string& firmware_host::popupTextShown() {
	return test_display.popup_text;
}
