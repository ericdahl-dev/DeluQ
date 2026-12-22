// The firmware's display in the headless profile: its own OLED, which also keeps its current popup's text for the
// drawing threads to read (popup_text.h). No engine patch: the host makes the display (host_main::boot()), and the
// firmware shows its popups through it.
//
// Some of the firmware calls the OLED's static functions instead, which no subclass sees: it takes popups away
// (OLED::removePopup()) and starts the loading animation (OLED::displayWorkingAnimation()) that way. So what shows is
// always asked of the OLED itself, and only the text is kept from the calls; a task (update()) asks again every few
// milliseconds, for what went past the display.
//
// Not here, since the firmware doesn't show them as popups: the console's messages (consoleText()), and the boxes it
// draws into a view's own picture (OLED::drawPermanentPopupLookingText(), such as "Resampling will end...").
#pragma once

namespace popup_display {

/// Points the firmware's display at a new one of these. Deletes nothing: at start-up there's no display yet.
void install();

/// The firmware's thread, from its scheduler: brings the snapshot up to date with what shows. The seven-segment
/// emulation shows its popups in its own letters, so while it's on there is no popup; the OLED the firmware makes when
/// it's turned off again is replaced with one of these.
void update();

/// While one lives, popups and notifications the firmware asks the display for are dropped, and what shows stays as it
/// is: for a change the host makes that the firmware would pop up about, which the surface shows its own way (the Mix
/// page's volumes, mix_command_engine.h). The firmware's thread only. Not with the seven-segment emulation on, whose
/// display isn't this host's.
class Quiet {
public:
	Quiet();
	~Quiet();
	Quiet(Quiet const&) = delete;
	Quiet& operator=(Quiet const&) = delete;
};

/// How often update() runs, in seconds.
constexpr double kUpdateEvery = 0.015;

} // namespace popup_display
