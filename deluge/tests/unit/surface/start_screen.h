// The start screen, on the Push 2's display and the HDMI screen (docs/ux/push-everyday.md, section 8;
// docs/ux/hdmi-mix-page.md, section 10): DeluQ, its build, and that it is the Deluge firmware, modified. It is there for the
// one who starts it, and because the terms RXL's source comes with ask for it (deluge/hosted/rxl/NOTICE.md, additional
// term 2): the start-up screen must show that the firmware is modified.
#pragma once
#include "push_page.h"
#include <optional>
#include <string>
#include <string_view>

namespace surface::start_screen {

constexpr std::string_view kName = "DELUQ";
constexpr std::string_view kModified = "THE DELUGE FIRMWARE, MODIFIED";
constexpr std::string_view kVoices = "RXL: MODIFIED DRUM VOICES, SEE THE MANUAL";
std::string buildLine(std::string_view build); ///< "BUILD 1A2B3C4D"; empty for a build not known

/// Whether it shows: from begin() until the engine's song is up, and for kSeconds at least; and no longer than until
/// something else needs the screen.
class Watch {
public:
	static constexpr double kSeconds = 3;
	void begin(double now) { since_ = now; }
	/// starting: the song isn't up. needed: a press, or something the player has to see.
	bool step(double now, bool starting, bool needed) {
		if (since_ && (needed || (!starting && now - *since_ >= kSeconds))) {
			since_.reset();
		}
		return since_.has_value();
	}

private:
	std::optional<double> since_;
};

/// The Push 2's picture, with no BUILD line for an empty build.
void render(std::string_view build, push_page::Pixels pixels);

} // namespace surface::start_screen
