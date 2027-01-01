#include "command_path_engine.h"
#include "load_question.h"
#include "command_path.h"
#include "command_times.h"
#include "definitions_cxx.hpp"
#include "drum_command_engine.h"
#include "engine_status.h"
#include "export_command_engine.h"
#include "extern.h"
#include "hid/buttons.h"
#include "haze_command_engine.h"
#include "host_time.h"
#include "hosted_command_engine.h"
#include "master_command_engine.h"
#include "mix_command_engine.h"
#include "model/song/song.h"
#include "scheduler_api.h"
#include "scroll_command.h"
#include "scroll_command_engine.h"
#include "serial_ports.h"
#include "song_compressor_engine.h"
#include "timers_interrupts/clock_type.h"
#include "touch_strip_engine.h"
#include "track_outputs.h"
#include "turns_in_order.h"

namespace command_path {
namespace {

int8_t task = -1;

/// The song as the task last saw it. Commands asked for on it are dropped once another has its place.
Song const* songSeen = nullptr;
/// Whether that song has been deleted since. With nothing playing the firmware deletes the old song before it makes the new
/// one, which then is often at the very same address: comparing the two wouldn't tell.
bool songGone = false;

/// What a command takes, on the host clock, which no test simulates.
double seconds() {
	return double(host_time::now()) / DELUGE_CLOCKS_PERf;
}

command_times::What whatIs(TurnParam const& command) {
	return command.param == Param::pan    ? command_times::What::pan
	       : command.param == Param::haze ? command_times::What::haze
	                                      : command_times::What::volume;
}
command_times::What whatIs(SelectTrack const& /*command*/) {
	return command_times::What::select;
}
command_times::What whatIs(SwitchTrack const& /*command*/) {
	return command_times::What::mute;
}
command_times::What whatIs(ShiftUsed const& /*command*/) {
	return command_times::What::shift;
}
command_times::What whatIs(TurnHosted const& /*command*/) {
	return command_times::What::hosted;
}
command_times::What whatIs(ResetHosted const& /*command*/) {
	return command_times::What::reset;
}
command_times::What whatIs(NewEdit const& /*command*/) {
	return command_times::What::touch;
}
command_times::What whatIs(Quantize const& /*command*/) {
	return command_times::What::quantize;
}
command_times::What whatIs(BrowseTrack const& /*command*/) {
	return command_times::What::browse;
}
command_times::What whatIs(AnswerLoad const& /*command*/) {
	return command_times::What::answer;
}
command_times::What whatIs(ExportPage const& /*command*/) {
	return command_times::What::answer;
}
command_times::What whatIs(DeleteClip const& /*command*/) {
	return command_times::What::clip;
}
command_times::What whatIs(DuplicateClip const& /*command*/) {
	return command_times::What::clip;
}
command_times::What whatIs(ResetDrum const& /*command*/) {
	return command_times::What::reset;
}
command_times::What whatIs(SelectDrum const& /*command*/) {
	return command_times::What::drum;
}
command_times::What whatIs(LetGoDrum const& /*command*/) {
	return command_times::What::drum;
}
command_times::What whatIs(TurnSong const& /*command*/) {
	return command_times::What::song;
}
command_times::What whatIs(ResetSong const& /*command*/) {
	return command_times::What::song;
}
command_times::What whatIs(TurnHaze const& /*command*/) {
	return command_times::What::haze;
}
command_times::What whatIs(ResetHaze const& /*command*/) {
	return command_times::What::haze;
}
command_times::What whatIs(ChooseHaze const& /*command*/) {
	return command_times::What::haze;
}
command_times::What whatIs(FreezeHaze const& /*command*/) {
	return command_times::What::haze;
}
command_times::What whatIs(TurnShare const& /*command*/) {
	return command_times::What::haze;
}
command_times::What whatIs(ResetShare const& /*command*/) {
	return command_times::What::haze;
}
command_times::What whatIs(ScrollBy const& /*command*/) {
	return command_times::What::scroll;
}
command_times::What whatIs(TurnMaster const& /*command*/) {
	return command_times::What::master;
}
command_times::What whatIs(Bend const& /*command*/) {
	return command_times::What::bend;
}

std::optional<bool> doIt(auto const& command, bool /*songIsGone*/) {
	return act(command);
}
std::optional<bool> doIt(Bend const& command, bool songIsGone) {
	return act(command, songIsGone);
}
std::optional<bool> doIt(TurnMaster const& command, bool songIsGone) {
	return act(command, songIsGone);
}
std::optional<bool> doIt(ExportPage const& command, bool songIsGone) {
	return act(command, songIsGone);
}
std::optional<bool> doIt(ScrollBy const& command, bool songIsGone) {
	return act(command, songIsGone);
}

bool unpublished = false; ///< Whether a command has changed the status since it was last published
double publishedAt = 0;

void publishWhenDue() {
	if (unpublished && getSystemTime() - publishedAt >= kPublishEvery) {
		engine_status::publishNow();
		unpublished = false;
		publishedAt = getSystemTime();
	}
}

/// Whether a track can be selected, for the buttons' lights: as mix_command::canSelect(), but a hold shorter than
/// kBrieflyBusy isn't told, so the lights don't blink at every pad played.
bool selects() {
	static double couldAt = 0;
	if (mix_command::canSelect()) {
		couldAt = getSystemTime();
		return true;
	}
	return !mix_command::menuOpen() && getSystemTime() - couldAt < kBrieflyBusy;
}

/// What the commands keep from one to the next is the last song's.
void forgetSong() {
	mix_command::forgetSong();
	master_command::forgetSong();
	hosted_command::forgetSong();
	drum_command::forgetSong();
	song_compressor::newSong();
	haze_command::newSong();
	touch_strip_command::forgetSong();
	forgetClipToCopy();
}

void newSong() {
	songSeen = currentSong;
	songGone = false;
	queue().newSong();
	forgetSong();
}

void run() {
	auto taken = queue().next(serial_ports::picBytesRead());
	if (!taken) { // Nearly always: no clock is read for it
		publishWhenDue();
		return;
	}
	double const started = seconds();
	double before = started;
	while (taken) {
		auto const changed = std::visit([&taken](auto const& c) { return doIt(c, taken->songIsGone); }, taken->command);
		if (!changed) {
			queue().notNow();
			break;
		}
		unpublished |= *changed;
		queue().done();
		double const after = seconds();
		command_times::add(std::visit([](auto const& c) { return whatIs(c); }, taken->command), after - before);
		before = after;
		taken = after - started < kLongestRun ? queue().next(serial_ports::picBytesRead()) : std::nullopt;
	}
	publishWhenDue();
	command_times::add(command_times::What::run, seconds() - started);
}

} // namespace

void poll() {
	song_compressor::sample(); // Whatever else waits
	static bool polling = false; // What a command does can reach the scheduler again, and so this
	if (polling || sdRoutineLock) {
		return;
	}
	polling = true;
	if (songGone || currentSong != songSeen) {
		newSong();
	}
	Says said;
	if (currentSong != nullptr) {
		unpublished |= master_command::changed();
		run();
		haze_command::tend();
		said.rows = touch_strip_command::rowPlace();
		said.selects = selects();
	}
	say(said);
	scroll_command::say();
	load_question::state(); // says it to the surface
	export_command::tend();
	polling = false;
}

bool act(ShiftUsed const& /*command*/) {
	Buttons::ignoreCurrentShiftForSticky(); // As the firmware does for a pad pressed with it (sendPadOrButton(), deluge.cpp)
	return false;
}

void songIsUp() {
	if (task >= 0) {
		newSong();
	}
}

void songDestroyed(Song const* song) {
	songGone |= song == songSeen;
}

void install() {
	songSeen = currentSong;
	songGone = false;
	unpublished = false;
	publishedAt = getSystemTime() - kPublishEvery; // The first is published at once
	forgetSong();
	load_question::install();
	touch_strip_command::reset();
	if (task < 0) {
		// Often enough for a turn to feel immediate, and for a command to run between a pad's press and its release, which
		// the firmware reads 5 ms after it at the earliest. Not while the card is busy.
		task = addRepeatingTask(&poll, 20, 0.002, 0.004, 0.01, "command path", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	}
	turns_in_order::install();
	queue().open();
}

void uninstall() {
	queue().close();
	turns_in_order::uninstall();
	if (task >= 0) {
		removeTask(task);
		task = -1;
	}
	load_question::uninstall();
	forgetSong();
	touch_strip_command::reset();
	say({});
	scroll_command::publish({});
}

} // namespace command_path

// The first thing a song's destructor does (Song::~Song(), song.cpp), wrapped at link time (CMakeLists.txt): the one call
// that says a song has gone. NoteClipboard::songDestroyed(Song const*), by the compiler's name for it. Were it to change,
// CommandPath's AVolumeTurnedWhileASongLoadsIsForgotten would fail.
// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
void __real__ZN6deluge3gui13NoteClipboard13songDestroyedEPK4Song(void* clipboard, Song const* song);
void __wrap__ZN6deluge3gui13NoteClipboard13songDestroyedEPK4Song(void* clipboard, Song const* song);
void __wrap__ZN6deluge3gui13NoteClipboard13songDestroyedEPK4Song(void* clipboard, Song const* song) {
	command_path::songDestroyed(song);
	track_outputs::songGone();
	__real__ZN6deluge3gui13NoteClipboard13songDestroyedEPK4Song(clipboard, song);
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
