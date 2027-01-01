// Edits in a clip's view, all undone, leave the song as it was: found by the wild session (wild_session_tests.cpp), here
// each alone. The song is compared as a save would write it, value by value, without the view's values (song_changes.h).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "simulated_main_loop.h"
#include "song_changes.h"
#include "gui/ui/root_ui.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "hid/buttons.h"
#include "model/action/action_logger.h"

using namespace sampled_song;
using namespace deluge::hid::button;

namespace {
using Values = std::vector<std::pair<std::string, std::string>>;
Values theSongNow() {
	Values values;
	song_changes::now([&](song_changes::Kind kind, std::string const& where, std::string const& value) {
		if (kind != song_changes::Kind::view) {
			values.emplace_back(where, value);
		}
	});
	return values;
}
/// The first value that differs, for a failure's text; empty if none does.
std::string difference(Values const& was, Values const& is) {
	size_t at = 0;
	while (at < was.size() && at < is.size() && was[at] == is[at]) {
		at++;
	}
	if (at == was.size() && at == is.size()) {
		return "";
	}
	auto const one = [at](Values const& values) {
		return at < values.size() ? values[at].first + " = " + values[at].second : std::string("(no more)");
	};
	return "was " + one(was) + ", is " + one(is);
}

class Player {
public:
	/// A song of one synth, two notes on one row in a bar; into its clip's view.
	Player() {
		loadSong(SongFile(120).synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}, {288, 75}}), 384));
		loop.run(0.1);
		while (getCurrentUI() != getRootUI()) {
			getCurrentUI()->close(); // the song browser
		}
		if (getRootUI() != &sessionView) {
			changeRootUI(&sessionView);
		}
		loop.run(0.1);
		was = theSongNow();
		pad(0, -currentSong->songViewYScroll); // the one clip's row
		for (int i = 0; i < 100 && (getRootUI() == &sessionView || currentUIMode != UI_MODE_NONE); i++) {
			loop.run(0.02); // the view's way in
		}
		CHECK(getRootUI() != &sessionView);
	}
	void pad(int x, int y) {
		getCurrentUI()->padAction(x, y, 127);
		loop.run(0.02);
		getCurrentUI()->padAction(x, y, 0);
		loop.run(0.02);
	}
	void tap(deluge::hid::Button button) {
		Buttons::buttonAction(button, true, false);
		loop.run(0.02);
		Buttons::buttonAction(button, false, false);
		loop.run(0.02);
	}
	/// Back in the song view, Back until there is nothing left to undo: what differs from the song as loaded.
	std::string undone() {
		changeRootUI(&sessionView);
		loop.run(0.1);
		for (int i = 0; i < 100 && actionLogger.firstAction[BEFORE] != nullptr; i++) {
			tap(BACK);
		}
		return difference(was, theSongNow());
	}
	MainLoop loop;
	Values was;
};
} // namespace

TEST_GROUP(UndoneEdits){};

TEST(UndoneEdits, AClipMadeLongerAndUndoneKeepsItsNotes) {
	if (noRealCard() && std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	Player player;
	int32_t const length = currentSong->getCurrentClip()->loopLength;
	for (int i = 0; i < 4 && currentSong->getCurrentClip()->loopLength == length; i++) {
		Buttons::buttonAction(SHIFT, true, false);
		getCurrentUI()->horizontalEncoderAction(1);
		Buttons::buttonAction(SHIFT, false, false);
		player.loop.run(0.05);
	}
	CHECK(currentSong->getCurrentClip()->loopLength > length);
	STRCMP_EQUAL("", player.undone().c_str());
}

TEST(UndoneEdits, AClipMadeShorterAndUndoneKeepsItsNotes) {
	if (noRealCard() && std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	Player player;
	int32_t const length = currentSong->getCurrentClip()->loopLength;
	for (int i = 0; i < 12 && currentSong->getCurrentClip()->loopLength > length / 2; i++) {
		Buttons::buttonAction(SHIFT, true, false);
		getCurrentUI()->horizontalEncoderAction(-1);
		Buttons::buttonAction(SHIFT, false, false);
		player.loop.run(0.05);
	}
	CHECK(currentSong->getCurrentClip()->loopLength < length);
	STRCMP_EQUAL("", player.undone().c_str());
}

TEST(UndoneEdits, AGoldKnobTurnedAndUndoneIsWhereItWas) {
	if (noRealCard() && std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	Player player;
	getCurrentUI()->modEncoderAction(0, 5);
	player.loop.run(0.05);
	getCurrentUI()->modEncoderAction(1, -4);
	player.loop.run(0.05);
	CHECK(difference(player.was, theSongNow()) != "");
	STRCMP_EQUAL("", player.undone().c_str());
}
