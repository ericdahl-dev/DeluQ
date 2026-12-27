// HAZE (deluge/hosted/haze, engine patches 0082 and 0083) in the running firmware: what a song without it renders and saves,
// what a song with it does, its send of a track and its drums' shares, its commands (haze_command_engine.h) with their undo,
// and its freeze. Its sound itself is tested without the firmware (deluge/hosted/haze/haze_tests.cpp). Needs the card image
// (HEADLESS_CARD).
#include "sampled_song.h"
#include "command_path.h"
#include "command_path_engine.h"
#include "engine_status.h"
#include "haze/haze_song.h"
#include "haze_command_engine.h"
#include "hid/display/display.h"
#include "model/clip/instrument_clip.h"
#include "popup_text.h"
#include "model/action/action_logger.h"
#include "serial_ports.h"
#include "song_changes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

using namespace sampled_song;
using hosted::haze::Control;
using hosted::haze::Mode;
using hosted::haze::Settings;

namespace {
bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}

/// Two synths, each a short note in every beat, an octave and a half apart; and with a kit, two drums with long notes.
std::string songText(bool kit = false) {
	std::vector<std::pair<int, int>> const beats{{0, 24}, {96, 24}, {192, 24}, {288, 24}};
	std::string text = SongFile(120)
	                       .synth("type=\"sine\"", "", SongFile::row(60, beats))
	                       .synth("type=\"sine\"", "", SongFile::row(78, beats))
	                       .text();
	if (!kit) {
		return text;
	}
	std::string drums;
	std::string rows;
	for (int i = 0; i < 2; i++) {
		std::string const n = std::to_string(i);
		drums += "<sound name=\"DRUM" + n + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" "
		         "modFXType=\"none\">\n<osc1 type=\"sine\" transpose=\"" + std::to_string(12 * i)
		         + "\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		rows += "<noteRow drumIndex=\"" + n + "\" noteData=\"0x00000000000000C06414\">\n<soundParams "
		        "oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\" "
		        "reverbAmount=\"0x80000000\">\n<envelope1 attack=\"0x80000000\" decay=\"0x90000000\" sustain=\"0x7FFFFFFF\" "
		        "release=\"0x80000000\" />\n</soundParams>\n</noteRow>\n";
	}
	text.insert(text.find("</instruments>"),
	            "<kit presetName=\"TWO\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n");
	text.insert(text.find("</sessionClips>"),
	            "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"TWO\" instrumentPresetFolder=\"KITS\" "
	            "isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n<kitParams "
	            "volume=\"0x00000000\" pan=\"0x00000000\" reverbAmount=\"0x80000000\" />\n<noteRows>\n"
	                + rows + "</noteRows>\n</instrumentClip>\n");
	return text;
}
/// The song in the file, with these elements more at its end.
void load(std::string text, std::string const& more = "") {
	mountTheCard();
	text.insert(text.rfind("</song>"), more);
	writeCardFile("SONGS/HAZETST.XML", text.data(), text.size());
	loadSong("SONGS/HAZETST.XML");
}

Output* track(int place) {
	Output* output = currentSong->firstOutput;
	for (; place > 0; place--) {
		output = output->next;
	}
	CHECK(output != nullptr);
	return output;
}
Kit* theKit() {
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output->type == OutputType::KIT) {
			return static_cast<Kit*>(output);
		}
	}
	FAIL("no kit");
	return nullptr;
}
int placeOf(Output* wanted) {
	int place = 0;
	for (Output* output = currentSong->firstOutput; output != wanted; output = output->next) {
		place++;
	}
	return place;
}
SoundDrum* drum(int place) {
	return static_cast<SoundDrum*>(theKit()->getDrumFromIndex(place));
}

std::string send(int track, int amount) {
	return "<deluqHazeSends>\n<send track=\"" + std::to_string(track) + "\" amount=\"" + std::to_string(amount)
	       + "\" />\n</deluqHazeSends>\n";
}
/// Only echoes, a beat later than what is sent: 1/8. of a second song's tempo, no feedback, no reverb.
std::string const kBareDelay = "<deluqHaze mode=\"1\" position1=\"8\" size1=\"5\" feedback1=\"0\" reverb1=\"0\" />\n";

/// What two renders of the same song differ by.
Heard difference(Heard const& a, Heard const& b) {
	Heard d;
	for (size_t i = 0; i < std::min(a.left.size(), b.left.size()); i++) {
		d.left.push_back(a.left[i] - b.left[i]);
		d.right.push_back(a.right[i] - b.right[i]);
	}
	return d;
}
Heard played(double seconds) {
	Playing playing;
	playing.render(seconds);
	return playing.heard;
}
Heard playedSong(std::string const& text, std::string const& more, double seconds) {
	// The HAZE of the song before goes out in the first 40 ms of the next
	load(text);
	played(0.1);
	load(text, more);
	return played(seconds);
}
/// How much of this pitch there is.
double partial(Heard const& heard, double hz, double from, double to) {
	double s = 0;
	double c = 0;
	size_t const first = Heard::at(from);
	size_t const last = Heard::at(to);
	for (size_t i = first; i < last; i++) {
		s += heard.left[i] * std::sin(2 * M_PI * hz * double(i) / 44100);
		c += heard.left[i] * std::cos(2 * M_PI * hz * double(i) / 44100);
	}
	return 2 * std::sqrt(s * s + c * c) / double(last - first);
}
constexpr double kC3 = 261.6256; ///< Note 60, the kit's first drum too
constexpr double kFSharp4 = 739.9888;
} // namespace

TEST_GROUP(Haze) {
	void setup() override {
		if (!noCard()) {
			bootOnce();
		}
	}
	/// Leaves a song without it.
	void teardown() override {
		if (!noCard()) {
			currentSong->haze.freeze(false);
			load(songText());
			currentSong->haze.prepare(false);
		}
	}
};

// Nothing is sent: nothing of HAZE is made or run, the file has nothing of it, and it reads as it did.
TEST(Haze, ASongWithoutItHasNoneOfIt) {
	if (noCard()) {
		return;
	}
	load(songText(true));
	CHECK_FALSE(currentSong->haze.made());
	Heard const heard = played(1);
	CHECK(heard.rms(0, 1) > 0.001);
	CHECK_FALSE(hosted::haze::listening());
	CHECK_FALSE(currentSong->haze.made());
	std::string const saved = saveAndLoadAgain();
	CHECK(saved.find("aze") == std::string::npos);
	// Back at a new song's values after a turn, it is as if there had been none
	CHECK_TRUE(command_path::act(command_path::TurnHaze{.control = 2, .steps = 40}));
	CHECK(saveAndLoadAgain().find("deluqHaze") != std::string::npos);
	currentSong->haze.settings = Settings{};
	CHECK(saveAndLoadAgain() == saved);
}

// With the return off, what is sent changes not a sample of the song.
TEST(Haze, OffItChangesNotASample) {
	if (noCard()) {
		return;
	}
	Heard const plain = playedSong(songText(true), "", 1.5);
	std::string const off = "<deluqHaze mode=\"0\" return0=\"0\" />\n" + send(0, 128) + send(2, 128);
	Heard const with = playedSong(songText(true), off, 1.5);
	CHECK_FALSE(currentSong->haze.made());
	CHECK(plain.left == with.left);
	CHECK(plain.right == with.right);
}

TEST(Haze, IsSavedWithTheSongAndLoaded) {
	if (noCard()) {
		return;
	}
	load(songText(true));
	Settings settings;
	settings.mode = Mode::delay;
	settings.set(Mode::granular, Control::pitch, -7);
	settings.set(Mode::delay, Control::position, 3);
	settings.set(Mode::delay, Control::level, 55);
	settings.spread = 40;
	currentSong->haze.settings = settings;
	track(1)->hazeSend.amount = 77;
	int const kitsPlace = placeOf(theKit());
	theKit()->hazeSend.amount = 128;
	drum(1)->hazeShare.percent = 25;
	std::string const saved = saveAndLoadAgain();
	CHECK(currentSong->haze.settings == settings);
	CHECK_EQUAL(77, int(track(1)->hazeSend.amount));
	CHECK_EQUAL(0, int(track(0)->hazeSend.amount));
	CHECK_EQUAL(kitsPlace, placeOf(theKit()));
	CHECK_EQUAL(128, int(theKit()->hazeSend.amount));
	CHECK_TRUE(theKit()->hazeSend.byDrum);
	CHECK_EQUAL(100, int(drum(0)->hazeShare.percent));
	CHECK_EQUAL(25, int(drum(1)->hazeShare.percent));
	DOUBLES_EQUAL(0.25, drum(1)->hazeShare.now, 1e-6);
	CHECK_TRUE(currentSong->haze.made()); // before the first note
	CHECK(saveAndLoadAgain() == saved);
	// The kit's own element has none of it, so a preset hasn't
	size_t const kit = saved.find("<kit");
	CHECK(saved.substr(kit, saved.find("</kit>") - kit).find("aze") == std::string::npos);
}

// As a real Deluge or an older DeluQ reads it: each deluq name becomes one that no loader knows, so the loader takes the way
// it takes for any unknown name (as more_sections_tests.cpp does it). The song loads, whole, and plays without HAZE.
TEST(Haze, ALoaderThatDoesntKnowItPlaysTheSongWithoutIt) {
	if (noCard()) {
		return;
	}
	std::string const all = kBareDelay + send(2, 128)
	                        + "<deluqHazeShares>\n<share track=\"2\" drum=\"0\" percent=\"0\" />\n</deluqHazeShares>\n";
	std::string unknown = all;
	for (size_t at; (at = unknown.find("deluq")) != std::string::npos;) {
		unknown.replace(at, 5, "zqulx");
	}
	Heard const plain = playedSong(songText(true), "", 1);
	// Ahead of the scales, where it is written, with more to read after it
	Heard const heard = playedSong(songText(true), unknown + "<scales>\n<userScale>5</userScale>\n</scales>\n", 1);
	CHECK_FALSE(currentSong->haze.made());
	CHECK(plain.left == heard.left);
	std::string const saved = saveAndLoadAgain();
	CHECK(saved.find("aze") == std::string::npos);
	CHECK(saved.find("<userScale>5</userScale>") != std::string::npos);
	CHECK_EQUAL(3, currentSong->getNumOutputs());
	CHECK_EQUAL(3, currentSong->sessionClips.getNumElements());
}

// A file somebody has been at, or a later DeluQ's: what is out of range is the nearest there is, and what isn't there is left.
TEST(Haze, AnOddFileIsReadAsWellAsItCanBe) {
	if (noCard()) {
		return;
	}
	load(songText(), "<deluqHaze mode=\"2\" spread=\"900\" pitch0=\"99\" size1=\"-4\" knob9=\"3\" />\n" + send(0, 5000)
	                     + send(40, 5) + send(-1, 5)
	                     + "<deluqHazeShares>\n<share track=\"0\" drum=\"0\" percent=\"9\" />\n<other a=\"1\" />\n"
	                       "</deluqHazeShares>\n");
	CHECK(currentSong->haze.settings.mode == Mode::granular);
	CHECK_EQUAL(100, int(currentSong->haze.settings.spread));
	CHECK_EQUAL(24, int(currentSong->haze.settings.get(Mode::granular, Control::pitch)));
	CHECK_EQUAL(0, int(currentSong->haze.settings.get(Mode::delay, Control::size)));
	CHECK_EQUAL(128, int(track(0)->hazeSend.amount));
	CHECK_EQUAL(0, int(track(1)->hazeSend.amount));
}

// One track sends and the other doesn't: its echo alone is heard, a beat later, with the dry song as it was.
TEST(Haze, ATracksSendIsHeardAndNoOthers) {
	if (noCard()) {
		return;
	}
	Heard const plain = playedSong(songText(), "", 2);
	Heard const with = playedSong(songText(), kBareDelay + send(0, 128), 2);
	Heard const haze = difference(with, plain);
	CHECK(haze.rms(0, 0.49) < 1e-6);
	CHECK(haze.rms(0.52, 0.6) > 0.001);
	bool const firstIsLow = partial(plain, kC3, 0.01, 0.1) > 0 && track(0)->type == OutputType::SYNTH
	                        && std::strcmp(track(0)->name.get(), "0") == 0;
	double const sent = firstIsLow ? kC3 : kFSharp4;
	double const other = firstIsLow ? kFSharp4 : kC3;
	CHECK(partial(haze, sent, 0.52, 0.61) > 20 * partial(haze, other, 0.52, 0.61));
	// Half the knob is a quarter of the level
	Heard const half = difference(playedSong(songText(), kBareDelay + send(0, 64), 2), plain);
	DOUBLES_EQUAL(0.25, half.rms(0.52, 0.6) / haze.rms(0.52, 0.6), 0.02);
}

// After the track's volume, and before the song's.
TEST(Haze, FollowsTheTracksVolumeAndTheSongs) {
	if (noCard()) {
		return;
	}
	auto const quieter = [](std::string text, char const* near, char const* from, char const* to) {
		size_t const at = text.find(from, text.find(near));
		CHECK(at != std::string::npos);
		return text.replace(at, std::strlen(from), to);
	};
	std::string const all = kBareDelay + send(0, 128) + send(1, 128);
	std::string const text = songText();
	auto const haze = [&](std::string const& song) {
		return difference(playedSong(song, all, 1.2), playedSong(song, "", 1.2)).rms(0.52, 0.6);
	};
	double const full = haze(text);
	CHECK(full > 0.001);
	std::string tracksOff = text;
	for (int i = 0; i < 2; i++) {
		tracksOff = quieter(tracksOff, "<soundParams", " volume=\"0x4CCCCCA8\"", " volume=\"0x80000000\"");
	}
	CHECK(haze(tracksOff) < full / 1000);
	std::string const songDown = quieter(text, "<songParams", " volume=\"0x00000000\"", " volume=\"0xC0000000\"");
	double const dry = playedSong(songDown, "", 0.2).rms(0.01, 0.1) / playedSong(text, "", 0.2).rms(0.01, 0.1);
	CHECK(dry < 0.8);
	DOUBLES_EQUAL(dry, haze(songDown) / full, 0.02);
}

// Only edited kits are kept in hibernation when another preset is previewed.
TEST(Haze, AShareEditsTheKitButASendDoesnt) {
	if (noCard()) {
		return;
	}
	using namespace command_path;
	load(songText(true));
	Kit* const kit = theKit();
	kit->editedByUser = false;
	CHECK_TRUE(haze_command::turnSend(*kit, 30));
	CHECK_FALSE(kit->editedByUser);
	CHECK_TRUE(act(TurnShare{placeOf(kit), 0, -192}));
	CHECK_TRUE(kit->editedByUser);
	kit->editedByUser = false;
	CHECK_TRUE(act(ResetShare{placeOf(kit), 0}));
	CHECK_TRUE(kit->editedByUser);
}

TEST(Haze, RemovingTheLastReducedShareRestoresTheWholeKit) {
	if (noCard()) {
		return;
	}
	load(songText(true), send(0, 128)); // A send before the kit mustn't end the search
	Kit* const kit = theKit();
	CHECK_TRUE(haze_command::turnSend(*kit, 128));
	CHECK_TRUE(command_path::act(command_path::TurnShare{placeOf(kit), 1, -192}));
	CHECK_TRUE(kit->hazeSend.byDrum);
	SoundDrum* const last = drum(1);
	kit->removeDrum(last);
	currentSong->haze.prepare(hosted::haze::anySends(*currentSong));
	kit->addDrum(last); // Leave the song whole for teardown
	CHECK_FALSE(kit->hazeSend.byDrum);
}

// A kit's drums: with every share whole, what is sent is the kit; a drum that is out isn't in it, and the dry kit is the same.
TEST(Haze, ADrumThatIsOutIsntSent) {
	if (noCard()) {
		return;
	}
	load(songText(true));
	std::string const kitSends = kBareDelay + send(placeOf(theKit()), 128);
	auto const shares = [&](int first, int second) {
		std::string const kit = std::to_string(placeOf(theKit()));
		return kitSends + "<deluqHazeShares>\n<share track=\"" + kit + "\" drum=\"0\" percent=\"" + std::to_string(first)
		       + "\" />\n<share track=\"" + kit + "\" drum=\"1\" percent=\"" + std::to_string(second)
		       + "\" />\n</deluqHazeShares>\n";
	};
	Heard const plain = played(1);
	Heard const whole = difference(playedSong(songText(true), kitSends, 1), plain);
	double const low = partial(whole, kC3, 0.55, 0.95);
	double const high = partial(whole, 2 * kC3, 0.55, 0.95);
	CHECK(low > 0.001 && high > 0.001);
	std::string const noFirst = shares(0, 100);
	Heard const without = difference(playedSong(songText(true), noFirst, 1), plain);
	CHECK(partial(without, kC3, 0.55, 0.95) < low / 100);
	DOUBLES_EQUAL(1, partial(without, 2 * kC3, 0.55, 0.95) / high, 0.03); // at the kit's volume all the same
	std::string const none = shares(0, 0);
	Heard const again = playedSong(songText(true), "", 1);
	CHECK(again.left == playedSong(songText(true), none, 1).left);
	CHECK_FALSE(hosted::haze::anySends(*currentSong));
}

// With no PIC bytes between them, a mode change still separates two turns of the same encoder.
TEST(Haze, QueuedTurnsKeepTheirModeAndUndoStep) {
	if (noCard()) {
		return;
	}
	using namespace command_path;
	load(songText());
	install();
	auto& commands = command_path::queue();
	auto const turn = TurnHaze{0, 12};
	for (Command const& command : {Command{turn}, Command{ChooseHaze{1}}, Command{turn}}) {
		CHECK(commands.post(command, commands.song(), serial_ports::picBytesRead()));
	}
	for (int i = 0; i < 3; i++) {
		command_path::poll();
	}
	uninstall();
	Settings const& settings = currentSong->haze.settings;
	CHECK_EQUAL(8, int(settings.get(Mode::delay, Control::position)));
	actionLogger.undo();
	CHECK(settings.mode == Mode::delay);
	CHECK_EQUAL(7, int(settings.get(Control::position)));
	actionLogger.undo();
	CHECK(settings.mode == Mode::granular);
	CHECK_EQUAL(21, int(settings.get(Control::position)));
	actionLogger.undo();
	CHECK(settings == Settings{});
}

TEST(Haze, QueuedTurnsMergeOnlyWithinAnEdit) {
	using namespace command_path;
	auto const separated = [](Command turn, Command between) {
		Queue commands;
		commands.open();
		for (Command const& command : {turn, between, turn}) {
			CHECK(commands.post(command, commands.song(), 0));
		}
		for (Command const& command : {turn, between, turn}) {
			auto const taken = commands.take(0);
			CHECK(taken && taken->command == command);
		}
	};
	separated(TurnHaze{0, 12}, FreezeHaze{true});
	separated(TurnHaze{2, 4}, ResetHaze{2});
	separated(TurnHaze{2, 4}, NewEdit{});
	separated(TurnShare{0, 1, -4}, ResetShare{0, 1});
	separated(TurnShare{0, 1, -4}, NewEdit{});
	separated(TurnParam{0, 1, Param::haze, 4}, NewEdit{});

	Queue commands;
	commands.open();
	for (int i = 0; i < 100; i++) {
		CHECK(commands.post(TurnHaze{i % 2, 1}, commands.song(), 0));
	}
	for (int i = 0; i < 2; i++) {
		auto const taken = commands.take(0);
		CHECK((taken && taken->command == Command{TurnHaze{i, 50}}));
	}
}

// Its eight controls as the Push turns them: the design's speeds, each a step to undo, and the song's unsaved work.
TEST(Haze, ItsCommandsTurnUndoAndPutBack) {
	if (noCard()) {
		return;
	}
	using namespace command_path;
	load(songText(true), kBareDelay);
	haze_command::newSong();
	Settings const loaded = currentSong->haze.settings;
	uint64_t const work = song_changes::now().work;
	auto const get = [](Control control) { return int(currentSong->haze.settings.get(control)); };

	CHECK_TRUE(act(ChooseHaze{0}));
	CHECK_TRUE(currentSong->haze.settings.mode == Mode::granular);
	CHECK(song_changes::now().work != work);
	actionLogger.undo();
	CHECK_TRUE(currentSong->haze.settings == loaded);
	CHECK(song_changes::now().work == work);
	CHECK_TRUE(act(ChooseHaze{0}));

	// The whole range in 192 steps
	CHECK_TRUE(act(TurnHaze{.control = int(Control::density), .steps = -500}));
	CHECK_EQUAL(0, get(Control::density));
	act(NewEdit{});
	CHECK_TRUE(act(TurnHaze{.control = int(Control::density), .steps = 96}));
	CHECK_TRUE(act(TurnHaze{.control = int(Control::density), .steps = 96}));
	CHECK_EQUAL(100, get(Control::density));
	actionLogger.undo(); // both turns of that touch
	CHECK_EQUAL(0, get(Control::density));
	actionLogger.redo();
	CHECK_EQUAL(100, get(Control::density));
	CHECK_TRUE(act(ResetHaze{int(Control::density)}));
	CHECK_EQUAL(50, get(Control::density));

	// PITCH rests at 0 for 12 steps
	act(NewEdit{});
	CHECK_TRUE(act(TurnHaze{.control = int(Control::pitch), .steps = -8}));
	CHECK_EQUAL(-2, get(Control::pitch));
	CHECK_TRUE(act(TurnHaze{.control = int(Control::pitch), .steps = 8 + 12}));
	CHECK_EQUAL(0, get(Control::pitch));
	CHECK_TRUE(act(TurnHaze{.control = int(Control::pitch), .steps = 4}));
	CHECK_EQUAL(1, get(Control::pitch));

	// TIME goes from what sounds, one value every 12 steps, and never past what fits
	CHECK_TRUE(act(ChooseHaze{1}));
	currentSong->haze.settings.set(Mode::delay, Control::position, 11); // 1/2 at 120 BPM: a second, which fits
	CHECK_EQUAL(11, haze_command::state().timePlays);
	currentSong->setBPM(100, false);
	CHECK_EQUAL(8, haze_command::state().timePlays); // half of it
	CHECK_FALSE(act(TurnHaze{.control = int(Control::position), .steps = 11}));
	CHECK_TRUE(act(TurnHaze{.control = int(Control::position), .steps = 1}));
	CHECK_EQUAL(9, get(Control::position));
	act(TurnHaze{.control = int(Control::position), .steps = 500});
	CHECK_EQUAL(10, get(Control::position));

	// Off, only RETURN turns
	act(TurnHaze{.control = int(Control::level), .steps = -500});
	CHECK_TRUE(currentSong->haze.settings.off());
	CHECK_FALSE(act(TurnHaze{.control = int(Control::reverb), .steps = 50}));
	CHECK_TRUE(act(TurnHaze{.control = int(Control::level), .steps = 4}));
	CHECK_EQUAL(1, get(Control::level));

	// A send, as a volume's knob, and a drum's share
	Output* const synth = track(0);
	CHECK_FALSE(currentSong->haze.made());
	act(NewEdit{});
	CHECK_TRUE(haze_command::turnSend(*synth, 30));
	CHECK_TRUE(haze_command::turnSend(*synth, 500));
	CHECK_EQUAL(128, int(synth->hazeSend.amount));
	CHECK_TRUE(currentSong->haze.made());
	actionLogger.undo();
	CHECK_EQUAL(0, int(synth->hazeSend.amount));
	int const kit = placeOf(theKit());
	CHECK_TRUE(act(TurnShare{.track = kit, .drum = 1, .steps = -96}));
	CHECK_EQUAL(50, int(drum(1)->hazeShare.percent));
	CHECK_TRUE(theKit()->hazeSend.byDrum);
	CHECK_TRUE(act(ResetShare{.track = kit, .drum = 1}));
	CHECK_EQUAL(100, int(drum(1)->hazeShare.percent));
	CHECK_FALSE(theKit()->hazeSend.byDrum);
	actionLogger.undo();
	CHECK_EQUAL(50, int(drum(1)->hazeShare.percent));
	CHECK_FALSE(act(TurnShare{.track = kit, .drum = 7, .steps = 9}));
	CHECK_FALSE(act(TurnShare{.track = 0, .drum = 0, .steps = 9}));
	actionLogger.deleteAllLogs();
}

TEST(Haze, FastTimesTurnFromWhatPlaysAndKeepTheChoice) {
	if (noCard()) {
		return;
	}
	using namespace command_path;
	load(songText(), "<deluqHaze mode=\"1\" position1=\"0\" size1=\"0\" />\n");
	haze_command::newSong();
	currentSong->setBPM(600, false);
	CHECK_EQUAL(2, haze_command::state().timePlays);
	CHECK_EQUAL(0, haze_command::state().loopPlays);
	CHECK_FALSE(act(TurnHaze{0, -12}));
	CHECK_EQUAL(0, int(currentSong->haze.settings.get(Control::position)));
	CHECK_TRUE(act(TurnHaze{0, 12}));
	CHECK_EQUAL(3, int(currentSong->haze.settings.get(Control::position)));
	currentSong->setBPM(2000, false);
	CHECK_EQUAL(1, haze_command::state().loopPlays);
	CHECK_FALSE(act(TurnHaze{1, -12}));
	currentSong->setBPM(120, false);
	CHECK_EQUAL(0, haze_command::state().loopPlays);
}

// FREEZE by its command, on the Command path: at once; the song stopped, it plays on; it is no work and no undo step; the frozen
// delay's POSITION neither; and another song has none of it.
TEST(Haze, AFreezeIsPerformanceAndOutlastsTheSong) {
	if (noCard()) {
		return;
	}
	using namespace command_path;
	load(songText());
	install();
	auto const ask = [](Command const& command) {
		auto& commands = command_path::queue();
		CHECK(commands.post(command, commands.song(), serial_ports::picBytesRead()));
		command_path::poll();
	};
	command_path::poll();
	ask(FreezeHaze{true}); // nothing is sent
	CHECK_FALSE(currentSong->haze.frozen());

	load(songText(), kBareDelay + send(0, 128) + send(1, 128));
	command_path::poll();
	uint64_t const work = song_changes::now().work;
	{
		Playing playing;
		playing.render(1.2);
		ask(FreezeHaze{true});
		CHECK_TRUE(currentSong->haze.frozen());
		CHECK_EQUAL(0, haze_command::state().stepsBack);
		ask(TurnHaze{.control = 0, .steps = -48});
		CHECK_EQUAL(4, haze_command::state().stepsBack);
		CHECK(song_changes::now().work == work);
		CHECK_TRUE(actionLogger.firstAction[BEFORE] == nullptr);
		playing.stop();
		playing.render(3);
		CHECK(playing.heard.rms(3.2, 4.2) > 0.001);
		ask(TurnHaze{.control = 5, .steps = 40}); // FEEDBACK does nothing while it is frozen
		CHECK(song_changes::now().work == work);
		ask(FreezeHaze{false});
		CHECK_FALSE(currentSong->haze.frozen());
		playing.render(3);
		CHECK(playing.heard.rms(6.2, 7.2) < 1e-5);
		// And again, from the newest
		playbackHandler.setupPlaybackUsingInternalClock(0, false, false, true);
		playing.render(1.2);
		ask(FreezeHaze{true});
		CHECK_EQUAL(0, haze_command::state().stepsBack);
	}
	load(songText());
	CHECK_FALSE(currentSong->haze.frozen());
	Heard const next = played(0.4);
	command_path::uninstall();
	load(songText());
	Heard const plain = played(0.4);
	CHECK(difference(next, plain).rms(0.06, 0.4) == 0); // gone within 50 ms
}

// With nothing to hold the display says why, in words the Push's pages and the HDMI screen can show (docs/ux/push-haze.md
// section 5): nothing sent first, the return at OFF only where something is.
TEST(Haze, AFreezeOfNothingSaysWhy) {
	if (noCard()) {
		return;
	}
	using command_path::act;
	using command_path::FreezeHaze;
	std::string const off = "<deluqHaze return0=\"0\" />\n";
	struct Row {
		std::string song;
		char const* says;
	};
	for (Row const& row : {Row{"", "Nothing to freeze:\nNo track sends"}, Row{off, "Nothing to freeze:\nNo track sends"},
	                       Row{off + send(1, 64), "HAZE's return is off"}}) {
		load(songText(), row.song);
		display->cancelPopup();
		CHECK_FALSE(act(FreezeHaze{true}));
		CHECK_FALSE(currentSong->haze.frozen());
		popup_text::State const popup = popup_text::slot().read();
		CHECK(popup.kind == popup_text::Kind::popup);
		CHECK_FALSE(popup.persistent);
		STRCMP_EQUAL(row.says, popup.text.data());
	}
	display->cancelPopup();
}

// Another sound in the same track: it goes on sending.
TEST(Haze, ATrackKeepsItsSendWithAnotherSound) {
	if (noCard()) {
		return;
	}
	load(songText(), send(0, 90));
	Output* const before = track(0);
	Instrument* const other = currentSong->changeOutputType(static_cast<Instrument*>(before), OutputType::KIT);
	CHECK(other != nullptr);
	CHECK(track(0) == other);
	CHECK_EQUAL(90, int(track(0)->hazeSend.amount));
}

// With the engine short of time, at the first sign of it, HAZE plays fewer grains.
TEST(Haze, GivesItsGrainsUpFirst) {
	if (noCard()) {
		return;
	}
	load(songText(), "<deluqHaze mode=\"0\" density0=\"100\" />\n" + send(0, 128));
	Playing playing;
	// Nothing measures the time in an offline render, so this stays what a test before left it at
	AudioEngine::cpuDireness = 0;
	playing.render(1.5);
	CHECK_FALSE(haze_command::state().limited);
	AudioEngine::cpuDireness = 1;
	playing.render(0.2);
	AudioEngine::cpuDireness = 0;
	CHECK_TRUE(haze_command::state().limited);
	playing.render(1.7);
	CHECK_FALSE(haze_command::state().limited);
}

// What the screens are told: the settings with the loaded ones, what they sound as, each track's send, and the kit's shares
// in the order of the keys under the page, with Affect Entire on too.
TEST(Haze, TheScreensAreToldOfIt) {
	if (noCard()) {
		return;
	}
	auto const told = [] {
		static engine_status::Status status;
		engine_status::collect(status);
		return status;
	};
	load(songText(true), send(1, 64));
	haze_command::newSong();
	int const kit = placeOf(theKit());
	currentSong->setCurrentClip(theKit()->getActiveClip());
	engine_status::Haze haze = told().haze;
	CHECK_EQUAL(0, int(haze.mode));
	CHECK_TRUE(haze.sends);
	CHECK_FALSE(haze.frozen);
	CHECK_FALSE(haze.limited);
	CHECK_FALSE(haze.stepHeld);
	// The design's: 102 ms back, grains of 171 ms
	CHECK_EQUAL(102, int(haze.positionMs));
	CHECK_EQUAL(171, int(haze.sizeMs));
	CHECK_EQUAL(16000, int(haze.toneHz));
	CHECK_EQUAL(0, int(haze.timeLeast));
	CHECK_EQUAL(11, int(haze.timeMost)); // 1/2 is a second at 120 BPM
	CHECK_EQUAL(0, int(haze.loopLeast));
	CHECK_EQUAL(11, int(haze.loopMost));
	CHECK_EQUAL(7, int(haze.timePlays)); // 1/8.
	CHECK_EQUAL(8, int(haze.loopPlays)); // 1/4
	CHECK_EQUAL(4, int(haze.mostStepsBack));
	CHECK_EQUAL(0, int(haze.trackSends[0]));
	CHECK_EQUAL(64, int(haze.trackSends[1]));
	CHECK_EQUAL(0, int(haze.trackSends[kit]));
	CHECK_EQUAL(100, int(haze.shares[0]));

	using namespace command_path;
	CHECK_TRUE(act(ChooseHaze{1}));
	CHECK_TRUE(act(TurnHaze{.control = int(Control::smooth), .steps = -27})); // TONE: 36
	CHECK_TRUE(act(TurnShare{.track = kit, .drum = 1, .steps = -96}));
	haze = told().haze;
	CHECK_EQUAL(1, int(haze.mode));
	CHECK_EQUAL(2789, int(haze.toneHz));
	CHECK_EQUAL(36, int(haze.values[1][4]));
	CHECK_EQUAL(50, int(haze.loaded[1][4]));
	for (bool const entire : {false, true}) {
		static_cast<InstrumentClip*>(theKit()->getActiveClip())->affectEntire = entire;
		engine_status::Status const status = told();
		CHECK_EQUAL(2, int(status.drums.listed));
		CHECK_EQUAL(entire ? 0 : 2, int(status.drums.count));
		for (int row = 0; row < 2; row++) {
			int const its = status.haze.drums[row];
			STRCMP_EQUAL(("DRUM" + std::to_string(its)).c_str(), status.drums.names[row]);
			CHECK_EQUAL(its == 1 ? 50 : 100, int(status.haze.shares[row]));
			CHECK_EQUAL(100, int(status.haze.loadedShares[row]));
		}
	}
	actionLogger.deleteAllLogs();
	currentSong->setCurrentClip(track(0)->getActiveClip());
	CHECK_EQUAL(0, int(told().drums.listed));

	// At 600 BPM 1/32 is shorter than the echo path, and LOOP still plays it
	currentSong->setBPM(600, false);
	haze = told().haze;
	CHECK_EQUAL(2, int(haze.timeLeast));
	CHECK_EQUAL(0, int(haze.loopLeast));

	// Another song has another number
	install();
	poll();
	int const number = told().haze.songNumber;
	load(songText());
	poll();
	CHECK(number != told().haze.songNumber);
	uninstall();
}
