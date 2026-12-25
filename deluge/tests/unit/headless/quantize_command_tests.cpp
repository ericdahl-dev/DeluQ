// The Push's Quantize (command_path::Quantize), from the Push 2 through to the running firmware: held, the tempo encoder
// quantizes the clip that is up as the Deluge does with a row auditioned, with no row sounding, and one undo takes the
// whole turn back. Needs the card's song (HEADLESS_CARD), which opens in clip view, at 24 ticks a column.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "headless_song.h"
#include "hid/led/pad_leds.h"
#include "host_main.h"
#include "model/action/action_logger.h"
#include "model/clip/instrument_clip.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/settings/runtime_feature_settings.h"
#include "popup_text.h"
#include "processing/engines/audio_engine.h"
#include "push_on_link.h"
#include "simulated_time.h"
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace AudioEngine {
extern volatile int voices_started_this_render; // audio_engine.cpp's own, which its header doesn't declare
} // namespace AudioEngine

namespace {
constexpr uint8_t kQuantize = 116;
constexpr uint8_t kTempo = 14;
constexpr uint8_t kFirstScene = 36;
constexpr int kOff = 8; ///< Ticks each note is moved off the grid
} // namespace

TEST_GROUP(QuantizeCommand) {
	std::unique_ptr<PushOnLink> link;
	std::optional<SimulatedTime> time;
	bool ready = false;

	void setup() override {
		if (std::getenv("HEADLESS_CARD") == nullptr) {
			return;
		}
		bootOnce();
		host_main::run(0); // The scheduler's tasks, which simulated time needs there
		time.emplace([] {});
		link = std::make_unique<PushOnLink>();
		command_path::install();
		loadHeadlessSong();
		PadLEDs::skipGreyoutFade();
		runFirmware();
		CHECK(getRootUI() == &instrumentClipView);
		ready = true;
		for (int row = 0; row < rows(); row++) {
			auto& notes = getCurrentInstrumentClip()->noteRows.getElement(row)->notes;
			for (int i = 0; i < notes.getNumElements(); i++) {
				notes.getElement(i)->pos += kOff;
			}
		}
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		command_path::uninstall();
		link.reset();
		time.reset();
		AudioEngine::killAllVoices();
		AudioEngine::voices_started_this_render = 0;
	}
	void runFirmware(int slices = 5) {
		for (int i = 0; i < slices; i++) {
			link->pump();
			time->run(0.01);
			AudioEngine::audioSampleTimer += 441 * 2;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	static int rows() { return getCurrentInstrumentClip()->noteRows.getNumElements(); }
	/// How far each note is off the grid, row after row.
	static std::vector<int> off() {
		std::vector<int> ticks;
		for (int row = 0; row < rows(); row++) {
			auto& notes = getCurrentInstrumentClip()->noteRows.getElement(row)->notes;
			for (int i = 0; i < notes.getNumElements(); i++) {
				ticks.push_back(notes.getElement(i)->pos % 24);
			}
		}
		return ticks;
	}
	static bool all(int ticks) {
		auto const now = off();
		return !now.empty() && std::ranges::all_of(now, [ticks](int t) { return t == ticks; });
	}
	void press(uint8_t cc, bool down) {
		link->fromPush({0xB0, cc, uint8_t(down ? 127 : 0)});
		runFirmware(2);
	}
	void tempo(int steps) {
		for (int i = 0; i < std::abs(steps); i++) {
			link->fromPush({0xB0, kTempo, uint8_t(steps > 0 ? 1 : 127)});
		}
		runFirmware(2);
	}
	static std::string popup() {
		return popup_text::slot().read().text.data();
	}
};

TEST(QuantizeCommand, HeldAndTempoTurnedItQuantizesTheClipAndOneUndoTakesItBack) {
	if (!ready) {
		return;
	}
	double const bpm = currentSong->calculateBPM();
	CHECK(all(kOff));
	press(kQuantize, true);
	tempo(5); // half the way
	CHECK(all(kOff / 2));
	tempo(5);
	CHECK(all(0));
	CHECK_FALSE(isUIModeActive(UI_MODE_AUDITIONING)); // no row sounds
	press(kQuantize, false);
	CHECK(isNoUIModeActive());
	DOUBLES_EQUAL(bpm, currentSong->calculateBPM(), 0.001);
	actionLogger.undo();
	runFirmware();
	CHECK(all(kOff));
	press(kQuantize, true); // afresh
	tempo(10);
	press(kQuantize, false);
	CHECK(all(0));
}

// With a scene button held only its row is quantized.
TEST(QuantizeCommand, WithARowHeldItQuantizesOnlyThatRow) {
	if (!ready) {
		return;
	}
	int held = -1;
	for (int y = 0; y < 8 && held < 0; y++) {
		auto* const row = getCurrentInstrumentClip()->getNoteRowOnScreen(y, currentSong);
		held = row != nullptr && row->notes.getNumElements() > 0 ? y : -1;
	}
	CHECK(held >= 0);
	auto* const row = getCurrentInstrumentClip()->getNoteRowOnScreen(held, currentSong);
	press(kFirstScene + held, true);
	press(kQuantize, true);
	tempo(11);
	press(kQuantize, false);
	press(kFirstScene + held, false);
	CHECK(isNoUIModeActive());
	CHECK_EQUAL(0, row->notes.getElement(0)->pos % 24);
	auto const now = off();
	CHECK(std::ranges::count(now, kOff) > 0);
	CHECK(std::ranges::count(now, 0) > 0);
}

TEST(QuantizeCommand, ATapAndWhereItCantBeDoneSaySo) {
	if (!ready) {
		return;
	}
	press(kQuantize, true);
	press(kQuantize, false);
	STRCMP_EQUAL("Hold and turn Tempo", popup().c_str());
	auto const was = runtimeFeatureSettings.get(RuntimeFeatureSettingType::Quantize);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::Quantize, RuntimeFeatureStateToggle::Off);
	press(kQuantize, true);
	tempo(1);
	press(kQuantize, false);
	runtimeFeatureSettings.set(RuntimeFeatureSettingType::Quantize, was);
	STRCMP_EQUAL("Quantize is off in Community Features", popup().c_str());
	CHECK(all(kOff));
	changeRootUI(&sessionView);
	press(kQuantize, true);
	tempo(1);
	press(kQuantize, false);
	STRCMP_EQUAL("Quantize works in a clip", popup().c_str());
}
