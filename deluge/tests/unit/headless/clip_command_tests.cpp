// The Push's Delete and Duplicate on Session's clips (command_path::DeleteClip, DuplicateClip), from the Push 2 through to
// the running firmware: Delete held and a clip's pad deletes it, Duplicate held and two pads copy one, and an undo takes
// either back, which on a Deluge it doesn't. Needs the card's song (HEADLESS_CARD): two synth clips.
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "command_path_engine.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "headless_song.h"
#include "hid/led/pad_leds.h"
#include "host_main.h"
#include "hid/matrix/matrix_driver.h"
#include "model/action/action.h"
#include "model/action/action_logger.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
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
constexpr uint8_t kDelete = 118;
constexpr uint8_t kDuplicate = 88;
} // namespace

TEST_GROUP(ClipCommands) {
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
		currentSong->sessionLayout = SessionLayoutType::SessionLayoutTypeRows;
		currentSong->songViewYScroll = 0;
		changeRootUI(&sessionView);
		runFirmware();
		ready = true;
		CHECK_EQUAL(2, clips().size());
	}
	void teardown() override {
		if (!ready) {
			return;
		}
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		actionLogger.deleteAllLogs();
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
			AudioEngine::audioSampleTimer += 441;
			AudioEngine::voices_started_this_render = 0;
		}
		link->pump();
	}
	void press(uint8_t cc, bool down) {
		link->fromPush({0xB0, cc, uint8_t(down ? 127 : 0)});
		runFirmware(2);
	}
	/// A pad of this row pressed and let go.
	void tapRow(int row) {
		link->fromPush({0x90, uint8_t(36 + 8 * row + 3), 100});
		link->fromPush({0x80, uint8_t(36 + 8 * row + 3), 0});
		runFirmware();
	}
	static std::vector<Clip*> clips() {
		std::vector<Clip*> all;
		for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
			all.push_back(currentSong->sessionClips.getClipAtIndex(i));
		}
		return all;
	}
	static std::string popup() { return popup_text::slot().read().text.data(); }
	void deleteRow(int row) {
		press(kDelete, true);
		tapRow(row);
		press(kDelete, false);
	}
};

TEST(ClipCommands, DeleteHeldAndAClipsPadDeletesItAndUndoBringsItBack) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	Output* const track = before[1]->output;
	deleteRow(1);
	CHECK((clips() == std::vector<Clip*>{before[0]}));
	CHECK(isNoUIModeActive());
	POINTERS_EQUAL(&sessionView, getCurrentUI());
	CHECK_TRUE(actionLogger.undo());
	runFirmware();
	CHECK((clips() == before)); // the very clip, in its place
	POINTERS_EQUAL(track, before[1]->output);
	CHECK_TRUE(actionLogger.redo());
	runFirmware();
	CHECK_EQUAL(1, clips().size());
	CHECK_TRUE(actionLogger.undo());
	runFirmware();
	CHECK((clips() == before));
}

// While the song plays, the clip among those that sound: deleted, brought back sounding, and the song goes on.
TEST(ClipCommands, WhilePlayingToo) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	playbackHandler.playButtonPressed(0);
	runFirmware(10);
	int row = before[1]->activeIfNoSolo ? 1 : 0;
	CHECK(before[size_t(row)]->activeIfNoSolo);
	deleteRow(row);
	CHECK_EQUAL(1, clips().size());
	runFirmware(20);
	CHECK_TRUE(actionLogger.undo());
	runFirmware(20);
	CHECK((clips() == before));
	CHECK_TRUE(before[size_t(row)]->activeIfNoSolo);
	CHECK_TRUE(playbackHandler.isEitherClockActive());
}

// An empty row makes no track, which a press there does without Delete; and the last clip stays, as on the Deluge.
TEST(ClipCommands, DeleteMakesNoTrackAndLeavesTheLastClip) {
	if (!ready) {
		return;
	}
	deleteRow(5);
	CHECK_EQUAL(2, clips().size());
	CHECK_FALSE(matrixDriver.isPadPressed(3, 5));
	deleteRow(1);
	deleteRow(0);
	CHECK_EQUAL(1, clips().size());
	STRCMP_EQUAL("Can't remove final clip", popup().c_str());
	press(kDelete, true);
	press(kDelete, false);
	STRCMP_EQUAL("Hold and press a clip", popup().c_str());
}

// A clip the arrangement plays stays there, as the Deluge has it, and that can't be undone: it says so.
TEST(ClipCommands, AClipInTheArrangementIsKeptThere) {
	if (!ready) {
		return;
	}
	Clip* const clip = clips()[1];
	int32_t const index = clip->output->clipInstances.insertAtKey(0);
	ClipInstance* const instance = clip->output->clipInstances.getElement(index);
	instance->clip = clip;
	instance->length = clip->loopLength;
	deleteRow(1);
	CHECK_EQUAL(1, clips().size());
	CHECK_EQUAL(1, currentSong->arrangementOnlyClips.getNumElements());
	STRCMP_EQUAL("Kept in arranger. No undo", popup().c_str());
}

TEST(ClipCommands, DuplicateHeldAClipThenARowCopiesItAndUndoTakesTheCopyAway) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	for (auto const [from, to] : {std::pair{0, 1}, std::pair{1, 0}, std::pair{1, 6}}) {
		press(kDuplicate, true);
		tapRow(from);
		CHECK((clips() == before));
		tapRow(to);
		press(kDuplicate, false);
		auto const after = clips();
		CHECK_EQUAL(3, after.size());
		int copies = 0;
		for (Clip* const clip : after) {
			if (clip != before[0] && clip != before[1]) {
				copies++;
				POINTERS_EQUAL(before[size_t(from)]->output, clip->output);
			}
		}
		CHECK_EQUAL(1, copies);
		CHECK_TRUE(actionLogger.undo());
		runFirmware();
		CHECK((clips() == before));
		currentSong->songViewYScroll = 0;
	}
}

// Wherever the copy goes, the view scrolled or not: undo takes away the copy, never one of the player's own clips. Twelve
// clips, more than the eight rows show.
TEST(ClipCommands, UndoOfACopyNeverTakesTheWrongClip) {
	if (!ready) {
		return;
	}
	while (clips().size() < 12) {
		sessionView.cloneClip(0, 1);
		currentSong->songViewYScroll = 0;
	}
	actionLogger.deleteAllLogs();
	auto const before = clips();
	for (int const scroll : {0, 2, 4, -3, 7}) { // 4: the last clip in the top row; -3 and 7: empty rows below and above
		for (int const from : {0, 3, 4, 7}) {
			for (int const to : {0, 1, 4, 6, 7}) {
				currentSong->songViewYScroll = scroll;
				int const index = from + scroll;
				if (from == to || index < 0 || index >= int(before.size())) {
					continue;
				}
				press(kDuplicate, true);
				tapRow(from);
				tapRow(to);
				press(kDuplicate, false);
				auto after = clips();
				CHECK_EQUAL(13, after.size());
				std::erase_if(after, [&before](Clip* clip) { return std::ranges::find(before, clip) == before.end(); });
				CHECK((after == before)); // the player's own, in their order, and one more
				CHECK_TRUE(actionLogger.undo());
				runFirmware();
				CHECK((clips() == before));
			}
		}
	}
}

// A pending overdub on the clip's track: the firmware deletes it when playback stops, and the track with it if no clip is
// left there, but not the undo history. So that delete is no step of it, and what was in it is gone, as on the Deluge.
TEST(ClipCommands, AClipWithAPendingOverdubOnItsTrackIsDeletedForGood) {
	if (!ready) {
		return;
	}
	Clip* const clip = clips()[1];
	Output* const track = clip->output;
	sessionView.cloneClip(1, 2);
	currentSong->songViewYScroll = 0;
	for (Clip* const other : clips()) {
		if (other != clip && other->output == track) {
			other->isPendingOverdub = true;
		}
	}
	actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	auto const all = clips();
	deleteRow(int(std::ranges::find(all, clip) - all.begin()));
	CHECK_EQUAL(2, clips().size());
	STRCMP_EQUAL("Clip deleted. No undo", popup().c_str());
	POINTERS_EQUAL(nullptr, actionLogger.firstAction[BEFORE]);
	currentSong->deletePendingOverdubs(); // as playback's stop does
	runFirmware();
	CHECK_FALSE(actionLogger.undo());
	CHECK_EQUAL(1, clips().size());
}

// Where the firmware only says why it won't, the undo history is left alone: the last clip, and the one the tempo is tied to.
TEST(ClipCommands, ARefusedDeleteKeepsTheUndoHistory) {
	if (!ready) {
		return;
	}
	auto const before = clips();
	currentSong->setInputTickScaleClip(before[1]);
	Action* const earlier = actionLogger.getNewAction(ActionType::MISC, ActionAddition::NOT_ALLOWED);
	deleteRow(1);
	CHECK((clips() == before));
	POINTERS_EQUAL(earlier, actionLogger.firstAction[BEFORE]);
	currentSong->setInputTickScaleClip(nullptr);
	deleteRow(1);
	Action* const deletion = actionLogger.firstAction[BEFORE];
	CHECK(deletion != nullptr && deletion != earlier);
	deleteRow(0);
	CHECK_EQUAL(1, clips().size());
	POINTERS_EQUAL(deletion, actionLogger.firstAction[BEFORE]);
	CHECK_TRUE(actionLogger.undo());
	runFirmware();
	CHECK((clips() == before));
}
