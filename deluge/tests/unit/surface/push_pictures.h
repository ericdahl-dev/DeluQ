// What the Push 2's display shows, as one picture: the OLED, the Mix page (push_mix_page.h) or the Device page
// (push_device_page.h), and over any the WAV
// take's tag and banner (wav_take.h). The part of the Push session (push_session.h) that draws; the HDMI mirror shows the
// same pictures. Drawn when something shown may have changed, and given out only when it has, or a display is new. Pure, no
// I/O. Used from one thread: it draws into buffers of its own.
#pragma once
#include "hdmi_shared.h"
#include "master_words.h"
#include "popup_text.h"
#include "push2_frame.h"
#include "push_device_input.h"
#include "push_device_page.h"
#include "push_mix_page.h"
#include "wav_take.h"
#include <optional>
#include <string>
#include <vector>

namespace surface {

class PushPictures {
public:
	PushPictures() : drawing_(kPicturePixels), shown_(kPicturePixels) {}

	/// What came from the engine since the last time, for the Mix page: its model follows the engine all the time, so the
	/// page is right the moment it is shown. window: the leftmost Deluge column on the pads. pans: the encoders turn the
	/// pans.
	void read(hdmi::EngineReadings const& readings, popup_text::State const& popup, int window, bool pans, double now);

	struct In {
		bool mix = false;        ///< The Mix page, not the OLED
		bool device = false;     ///< The Device page; never with the Mix page
		device::Hand hand;       ///< With it: what the player's hands are on
		bool newDisplay = false; ///< A display that shows nothing yet: it gets the picture as it is
		bool newOled = false;    ///< The firmware has shown a new OLED image since the last step
		MasterBox master{};      ///< On those pages: what the Master knob says
		take::Take const* take = nullptr;
	};
	/// The picture to show from now on, or none if the last one still stands. Good until the next step.
	std::optional<Picture> step(In const& in, OledImage oled, double now);

private:
	mix::Model model_;
	bool read_ = false; ///< read() since the last step
	bool mix_ = false;  ///< What the last step showed
	bool device_ = false;
	device::Hand hand_;
	device::Input deviceInput_{}; ///< The Device page's, as the engine last said
	MasterBox master_;
	std::string overlay_; ///< All that the take's tag and banner show, empty for neither
	std::vector<uint16_t> drawing_;
	std::vector<uint16_t> shown_; ///< The last picture given out
	bool given_ = false;          ///< Whether there has been one
};

} // namespace surface
