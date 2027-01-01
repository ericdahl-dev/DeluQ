// What the Push 2's display shows, as one picture: the OLED and what is round it (push_oled_view.h), the Mix page
// (push_mix_page.h) the Device page (push_device_page.h) or HAZE's (push_haze_page.h), and over any the WAV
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
#include "push_export_page.h"
#include "push_haze_page.h"
#include "push_load_question.h"
#include "push_mix_page.h"
#include "push_oled_view.h"
#include "reduction_hold.h"
#include "wav_take.h"
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace surface {

class PushPictures {
public:
	PushPictures() : drawing_(kPicturePixels), shown_(kPicturePixels) {}

	/// What came from the engine since the last time, for the Mix page: its model follows the engine all the time, so the
	/// page is right the moment it is shown. window: the leftmost Deluge column on the pads. turns: what its encoders turn.
	void read(hdmi::EngineReadings const& readings, popup_text::State const& popup, int window, command_path::Param turns,
	          double now);

	/// Whether the engine is still starting, as the pages have it: it has said nothing yet, or no song has come up and it
	/// hasn't been without one for mix::Model::kNoSongSeconds. As the HDMI screen's (hdmi_mix_page.h).
	bool starting() const { return !engine_ || model_.starting(); }

	struct In {
		bool mix = false;        ///< The Mix page, not the OLED
		bool device = false;     ///< The Device page; never with the Mix page
		device::Hand hand;       ///< With it: what the player's hands are on. HAZE frozen: with all
		bool newDisplay = false; ///< A display that shows nothing yet: it gets the picture as it is
		bool newOled = false;    ///< The firmware has shown a new OLED image since the last step
		take::Take const* take = nullptr;
		bool setupHeld = false; ///< For the take's tag: with a low disk it says what is left
		/// Round the OLED: the keys below the display that are bright, and what Master does (its shown aside: that is
		/// whether there is a song)
		std::array<bool, push_page::kColumns> keys{};
		MasterPanel master;
		SwitchHold hold; ///< Mute or Solo held, on any page
		/// The load question, or its saving or loading: the whole display is its, in place of the OLED and the pages
		std::optional<load_view::Page> load;
		std::optional<export_page::Page> exporting; ///< The export page, over every page but the start screen and the load question
		/// The start screen (start_screen.h), over everything but the take's: the build it names, or none
		std::optional<std::string> start;
		/// A banner over any page, as the take's and in its place while the take has none; empty for none
		std::string banner;
		std::string unsaved; ///< Round the OLED, the song browser's NOT SAVED line; empty for none
	};
	/// What is round the OLED changes at most this often, in seconds; its picture as often as it comes.
	static constexpr double kViewSeconds = 0.1;
	/// The picture to show from now on, or none if the last one still stands. Good until the next step.
	std::optional<Picture> step(In const& in, OledImage oled, double now);

private:
	mix::Model model_;
	bool read_ = false; ///< read() since the last step
	bool engine_ = false;  ///< The engine has said something: until then the OLED is shown alone
	oled_view::View seen_;  ///< What is round the OLED, but its keys and Master, from what the engine last said
	oled_view::View view_;  ///< As last drawn
	double viewAt_ = 0;     ///< When it last changed
	SwitchHold hold_;       ///< At the last step
	std::optional<load_view::Page> load_; ///< At the last step
	std::optional<export_page::Page> exporting_; ///< At the last step
	std::optional<std::string> start_;    ///< At the last step
	bool mix_ = false;  ///< What the last step showed
	bool device_ = false;
	device::Hand hand_;
	device::Input deviceInput_{}; ///< The Device page's, as the engine last said
	ReductionHold reduction_;     ///< The song's compressor's, for that page
	MasterBox box_; ///< What Master says on those pages
	std::string overlay_; ///< All that the take's tag and either banner show, empty for none
	std::vector<uint16_t> drawing_;
	std::vector<uint16_t> shown_; ///< The last picture given out
	bool given_ = false;          ///< Whether there has been one
};

} // namespace surface
