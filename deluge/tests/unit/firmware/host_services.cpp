// What every host profile gives the firmware of its own (the common host library): the C entry to the parameter tests'
// allocator, the firmware's printf's output, what start-up sets before anything runs, and the failure a stand-in for
// unbuilt firmware reports (unbuilt.h), and whether a USB host has started a multitrack session (firmware_host.h). The
// display the tests read is test_display.cpp's.
#include "firmware_host.h"
#include "host_failure.h"
#include "memory/general_memory_allocator.h"
#include "model/settings/runtime_feature_settings.h"
#include "storage/flash_storage.h"
#include "unbuilt.h"
#include "util/functions.h"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace firmware_host {
void startAsTheFirmwareDoes(); // leak_checks.h declares it for the runners

FailureHook failureHook = nullptr;

void fail(char const* message) {
	std::fputs(message, stderr);
	std::fputc('\n', stderr);
	std::fflush(stderr);
	if (failureHook != nullptr) {
		failureHook(message);
	}
	std::abort();
}
} // namespace firmware_host

// A firmware function which isn't built was called (unbuilt.h): the test, or the program, reached code that isn't
// there.
void unbuiltFirmware(std::source_location caller) {
	std::string const message = std::string("Unbuilt firmware function called: ") + caller.function_name();
	firmware_host::fail(message.c_str());
}

// The firmware's allocator isn't built: the parameter tests' one stands in for it (../parameters/mocks/memory.cpp),
// and this is the C entry to it.
extern "C" void* delugeAlloc(unsigned int requiredSize, bool mayUseOnChipRam) {
	return GeneralMemoryAllocator::get().alloc(requiredSize, mayUseOnChipRam, false, nullptr);
}

<<<<<<< harness
=======
// An error, popup or console text the firmware shows, and how many notifications, are kept for the test to read;
// anything else shown fails the test.
namespace {
[[noreturn]] void unexpectedDisplay(char const* what) {
	FAIL(what);
	std::abort();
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

>>>>>>> upstream ea67ca5a78ecbf060f439cd9e9e4bbf20bfc767c
void firmware_host::startAsTheFirmwareDoes() {
	functionsInit();
	FlashStorage::resetSettings();
	runtimeFeatureSettings.init();
}

// The firmware's printf (lib/printf.c) writes each character through putchar_; the host's is its standard output.
extern "C" void putchar_(char c) {
	std::putchar(c);
}
// No USB host is connected, so none has started a multitrack session, unless a test says so.
bool& firmware_host::usbMultitrackSession() {
	static bool multitrack = false;
	return multitrack;
}
