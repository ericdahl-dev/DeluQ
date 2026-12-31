// FILL and ONCE clips under the Push's Mute and Solo while a loaded song waits for the playing one's loop to end
// (switchInTheWait(), mix_command_engine.cpp; other clips: load_wait_tests.cpp). Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "launch_styles.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "deluq_instance.h"
#include "engine_status.h"
#include "gui/ui/load/load_song_ui.h"
#include "gui/ui/root_ui.h"
#include "host_audio.h"
#include "host_stop.h"
#include "model/clip/clip.h"
#include "playback/mode/session.h"
#include "scheduler_api.h"
#include "serial_ports.h"
#include "gui/views/view.h"
#include "simulated_song_wait.h"
#include <functional>
#include <optional>

using namespace sampled_song;
using launch_styles::Styled;

namespace {
char const* const kPlays = "SONGS/WAITA.XML";
char const* const kNext = "SONGS/WAITB.XML"; ///< The one after it in the folder

/// Steps done one after another on the firmware's thread while its task waits, 60 ms apart: long enough for a command.
struct Waiting {
	std::vector<std::function<void()>> steps;
	size_t next = 0;
	double last = 0;
} waiting;

void look() {
	double const now = getSystemTime();
	if (currentUIMode != UI_MODE_LOADING_SONG_UNESSENTIAL_SAMPLES_ARMED || waiting.next == waiting.steps.size()
	    || now - waiting.last < 0.06) {
		return;
	}
	waiting.last = now;
	waiting.steps[waiting.next++]();
}

using command_path::SwitchTrack;
using What = SwitchTrack::What;

/// The song's clips by their track, which stays theirs as a load deletes others.
Clip* clip(int which) {
	for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const found = currentSong->sessionClips.getClipAtIndex(i);
		if (std::string(found->output->name.get()) == std::to_string(which)) {
			return found;
		}
	}
	return nullptr;
}
std::string playing(int clips) {
	std::string all;
	for (int i = 0; i < clips; i++) {
		all += clip(i) == nullptr ? '-' : currentSong->isClipActive(clip(i)) ? '1' : '0';
	}
	return all;
}
/// As a key of the Push does.
void ask(int which, What what) {
	engine_status::Status status{};
	engine_status::collect(status);
	int strip = -1;
	for (int i = 0; i < status.gridCount; i++) {
		Output* output = currentSong->firstOutput;
		for (int k = 0; k < status.grid[i]; k++) {
			output = output->next;
		}
		strip = output == clip(which)->output ? i : strip;
	}
	CHECK(strip >= 0);
	auto& commands = command_path::queue();
	CHECK(commands.post(SwitchTrack{.window = 0, .strip = strip, .what = what}, commands.song(),
	                    serial_ports::picBytesRead()));
}
/// How far from the end of its loop a clip would be at the launch, in ticks.
int offAtTheLaunch(int which) {
	Clip* const c = clip(which);
	int const left = int(session.launchEventAtSwungTickCount - playbackHandler.getActualSwungTickCount());
	int const at = (int(c->getLivePos()) + left) % c->loopLength;
	return std::min(at, c->loopLength - at);
}
} // namespace

TEST_GROUP(LoadWaitFill) {
	bool const card = std::getenv("HEADLESS_CARD") != nullptr;
	std::optional<deluq::Instance> instance;
	std::optional<SongWaitLoop> player;

	void setup() override { waiting = {}; }
	void teardown() override {
		host_stop::reset();
		command_path::uninstall();
		if (card && playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
	}
	/// Plays a song of these clips, does this, and loads the same song from another file, with the steps done as that waits.
	void playIntoTheWait(std::vector<Styled> const& clips, std::function<void()> before,
	                     std::vector<std::function<void()>> steps) {
		deluq::Config config;
		config.soundCard = {.open = [](std::string&) { return host_audio::start("null"); },
		                    .lost = [] { return false; },
		                    .close = [] { host_audio::stop(); }};
		instance.emplace(config);
		mountTheCard();
		std::string const text = launch_styles::songText(clips);
		writeCardFile(kPlays, text.data(), text.size());
		writeCardFile(kNext, text.data(), text.size());
		loadSong(kPlays);
		command_path::install();
		instance->run(0.3);
		CHECK(playbackHandler.isEitherClockActive());
		// Keep the instance's normal startup and housekeeping. From here the test sets the card's pace.
		host_audio::stop();
		player.emplace();
		before();
		waiting.steps = std::move(steps);
		TaskID const looker = addRepeatingTask(&look, 45, 0.005, 0.01, 0.02, "look", RESOURCE_NONE);
		addOnceTask(
		    [] {
			    loadSongUI.queueLoadNextSongIfAvailable(1);
			    host_stop::request();
		    },
		    100, 0, "load next", RESOURCE_SD | RESOURCE_SD_ROUTINE);
		instance->run(20);
		removeTask(looker);
		player->checkWait();
		player.reset();
		CHECK(!waiting.steps.empty());
		CHECK_EQUAL(waiting.steps.size(), waiting.next);
		// The new song, as its file has it
		STRCMP_EQUAL("WAITB", currentSong->name.get());
		CHECK_FALSE(currentSong->getAnyClipsSoloing());
		LONGS_EQUAL(clips.size(), currentSong->sessionClips.getNumElements());
		for (size_t i = 0; i < clips.size(); i++) {
			CHECK_EQUAL(clips[i].on, clip(int(i))->activeIfNoSolo);
			CHECK(clip(int(i))->armState == ArmState::OFF);
			LONGS_EQUAL(0, clip(int(i))->fillEventAtTickCount);
		}
		instance->stop();
		instance.reset();
		host_stop::reset();
	}
	/// Plays on until this tick of the song.
	void until(int tick) {
		for (int i = 0; i < 500 && playbackHandler.getActualSwungTickCount() < tick; i++) {
			player->run(0.01);
		}
	}
};

// A FILL and a ONCE clip that play, each to end with a launch, which the new song then takes, are switched as any clip is: off,
// and on again where they would be, soloed, and back.
TEST(LoadWaitFill, FillAndOnceClipsThatPlayAreMutedAndSoloed) {
	if (!card) {
		return;
	}
	std::vector<std::string> seen;
	int off = 0;
	int64_t startsAt = 0;
	bool moved = false;
	auto const then = [&](int which, What what) {
		return [&, which, what] {
			seen.push_back(playing(3));
			startsAt = startsAt == 0 ? session.launchEventAtSwungTickCount : startsAt;
			moved = moved || session.launchEventAtSwungTickCount != startsAt;
			for (int i = 0; i < 3; i++) {
				off = currentSong->isClipActive(clip(i)) ? std::max(off, offAtTheLaunch(i)) : off;
			}
			if (which >= 0) {
				ask(which, what);
			}
		};
	};
	// Clips of two bars, with the FILL in the second bar
	playIntoTheWait({{.ticks = 768}, {.style = "fill", .on = false}, {.style = "once", .on = false, .ticks = 768}},
	                [&] {
		                session.toggleClipStatus(clip(2), nullptr, false, 0); // from the next loop, once
		                until(774);
		                session.toggleClipStatus(clip(1), nullptr, false, 0); // that loop's second half
		                until(1160);
		                STRCMP_EQUAL("111", playing(3).c_str());
	                },
	                {then(1, What::mute), then(1, What::mute), then(2, What::mute), then(2, What::mute),
	                 then(1, What::solo), then(2, What::solo), then(1, What::mute), then(2, What::solo), then(-1, What::mute)});
	std::vector<std::string> const expected{"111", "101", "111", "110", "111", "010", "011", "001", "111"};
	LONGS_EQUAL(expected.size(), seen.size());
	for (size_t i = 0; i < expected.size(); i++) {
		STRCMP_EQUAL(expected[i].c_str(), seen[i].c_str());
	}
	CHECK_COMPARE(off, <=, 1);
	CHECK_FALSE(moved);
}

// Only a FILL or a ONCE clip plays: muted, the wait goes on in silence, and it comes back in its place.
TEST(LoadWaitFill, TheOnlyClipThatPlaysIsMutedAndSoloed) {
	if (!card) {
		return;
	}
	for (char const* style : {"fill", "once"}) {
		waiting = {};
		std::string seen;
		int off = 0;
		auto const then = [&](What what) {
			return [&, what] {
				seen += playing(1);
				off = currentSong->isClipActive(clip(0)) ? std::max(off, offAtTheLaunch(0)) : off;
				ask(0, what);
			};
		};
		playIntoTheWait({{.style = style}}, [] {},
		                {then(What::mute), then(What::solo), then(What::solo), then(What::mute), then(What::solo),
		                 then(What::mute), then(What::mute)});
		STRCMP_EQUAL_TEXT("1010111", seen.c_str(), style);
		CHECK_COMPARE(off, <=, 1);
	}
}

// A FILL clip is due in the wait (its track is kept, being the selected one) and another clip has been soloed there: the
// solo stays.
TEST(LoadWaitFill, ASoloInTheWaitStaysWhenAFillIsDue) {
	if (!card) {
		return;
	}
	std::vector<std::string> seen;
	int64_t due = 0;
	int64_t last = 0;
	auto const see = [&] {
		seen.push_back(playing(3));
		last = playbackHandler.getActualSwungTickCount();
	};
	std::vector<std::function<void()>> steps{[&] { see(), ask(0, What::solo); }};
	for (int i = 0; i < 40; i++) {
		steps.push_back(see);
	}
	playIntoTheWait({{.ticks = 768}, {.style = "fill", .on = false}, {.ticks = 768}},
	                [&] {
		                currentSong->setCurrentClip(clip(1));
		                view.setActiveModControllableTimelineCounter(clip(1));
		                session.toggleClipStatus(clip(1), nullptr, false, 0);
		                due = clip(1)->fillEventAtTickCount; // 2 s before the loop's end
		                LONGS_EQUAL(384, due);
	                },
	                steps);
	CHECK(last > due);
	STRCMP_EQUAL("101", seen[0].c_str());
	for (size_t i = 1; i < seen.size(); i++) {
		STRCMP_EQUAL("100", seen[i].c_str());
	}
}
