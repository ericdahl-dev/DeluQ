#include "export_command_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "export_command.h"
#include "export_files.h"
#include "extern.h"
#include "io/midi/midi_engine.h"
#include "load_question.h"
#include "model/clip/clip.h"
#include "model/clip/clip_instance.h"
#include "model/clip/instrument_clip.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "processing/stem_export/stem_export.h"
#include "song_changes.h"
#include "util/misc.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numeric>
#include <optional>
#include <semaphore>
#include <thread>

extern ::Song* currentSong;

namespace export_command {
namespace {
using command_path::ExportPage;

constexpr double kRate = 44100;
/// How long a full-length file is reckoned to go on dying away, for the room, and at most, for the time (bounce::kMaxTracksTail).
constexpr double kTailReckoned = 10;
constexpr double kTailAtMost = 60;
/// The longest the song view is for its full-length files, in bars (bounce::kMostBarsToMeet).
constexpr int64_t kMostBarsToMeet = 64;

/// The song's file, written on a thread of its own: the firmware's thread hands it the text and looks whether it is there.
class SongFiles {
public:
	explicit SongFiles(std::string folder) : folder_(std::move(folder)), thread_([this] { work(); }) {}
	~SongFiles() {
		quit_ = true;
		wake_.release();
		thread_.join();
		forget();
	}
	enum class Is : uint8_t { none, writing, there, failed };
	/// Never waits. The text is this one's from here on.
	void write(std::string name, std::string text) {
		path_ = (std::filesystem::path(folder_) / name).string();
		text_ = std::move(text);
		is_.store(Is::writing, std::memory_order_release);
		wake_.release();
	}
	[[nodiscard]] Is is() const { return is_.load(std::memory_order_acquire); }
	[[nodiscard]] std::string const& path() const { return path_; } ///< Once it is there
	/// The export has ended: the file goes, on its own thread.
	void done() {
		if (is() != Is::writing) {
			is_.store(Is::none, std::memory_order_release);
			wake_.release();
		}
	}

private:
	void forget() {
		std::error_code ignored;
		if (!written_.empty()) {
			std::filesystem::remove(std::exchange(written_, {}), ignored);
		}
	}
	void work() {
		export_files::clearSongs(folder_); // what a power cut left, before the first one is written
		for (;;) {
			wake_.acquire();
			if (quit_) {
				return;
			}
			if (is() == Is::none) {
				forget();
			}
			if (is() != Is::writing) {
				continue;
			}
			forget();
			std::error_code error;
			std::filesystem::create_directories(folder_, error);
			std::ofstream file(path_, std::ios::binary | std::ios::trunc);
			file.write(text_.data(), std::streamsize(text_.size()));
			file.close();
			written_ = path_;
			std::string().swap(text_);
			is_.store(file ? Is::there : Is::failed, std::memory_order_release);
		}
	}

	std::string const folder_;
	std::string path_, text_; ///< The firmware's thread's until is_ says writing, then the writer's until it says otherwise
	std::string written_;     ///< The writer's
	std::atomic<Is> is_{Is::none};
	std::atomic<bool> quit_{false};
	std::counting_semaphore<> wake_{0};
	std::thread thread_;
};

Setup setup;
std::unique_ptr<export_job::ExportJob> job;
std::unique_ptr<SongFiles> files;
Said now;         ///< As it is
Said told;        ///< As it was last said
bool untold = true;
std::optional<export_job::Order> waiting; ///< An export whose song's file is being written
bool cancelWaiting = false;
uint32_t handedOver = 0; ///< Exports the job was given: the last one's export_job::State::run
bool fileInUse = false;  ///< The last one's song file, until that run is over
double choicesAt = -1; ///< When the choices were last reckoned, by the host's clock; -1: they are to be

/// From the start asked for until its run is over: also while the job hasn't said yet that it has begun, and over even if it
/// ended before anybody saw it work.
bool underWay() {
	export_job::Phase const phase = now.job.phase;
	return waiting || now.job.run != handedOver || phase == export_job::Phase::working || phase == export_job::Phase::canceling;
}

double seconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double secondsOf(int64_t ticks) {
	uint64_t const perTick = currentSong->timePerTimerTickBig; // samples a tick, 32 bits of fraction
	return double(ticks) * (double(perTick) / 4294967296.0) / kRate;
}

int64_t barTicks() {
	return std::max<int64_t>(currentSong->timeSignature.barLength(currentSong->getBarLength()), 1);
}

int32_t arrangementEnd() {
	int32_t end = 0;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		for (int32_t i = 0; i < output->clipInstances.getNumElements(); i++) {
			ClipInstance const* instance = output->clipInstances.getElement(i);
			end = std::max(end, instance->pos + instance->length);
		}
	}
	return end;
}

/// The song's choices, reckoned from the song as it is. A reckoning: the exporter finds the true lengths, where a row has a length of
/// its own or notes play every so many rounds, and which files come out; what it then takes is watched as it goes (export_job.h).
std::vector<Choice> choices(int& clips) {
	std::vector<Choice> found;
	int tracks = 0;
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		tracks++;
	}
	double loops = 0; // seconds of all the loops' files
	int64_t meet = 0; // ticks until the clips that are on start together again
	clips = currentSong->sessionClips.getNumElements();
	for (int32_t i = 0; i < clips; i++) {
		Clip* const clip = currentSong->sessionClips.getClipAtIndex(i);
		int64_t const loop = std::max<int64_t>(clip->loopLength, 1);
		int files = 1;
		if (clip->type == ClipType::INSTRUMENT && clip->output != nullptr && clip->output->type == OutputType::KIT) {
			files = std::max<int>(static_cast<InstrumentClip*>(clip)->noteRows.getNumElements(), 1); // a loop for each drum
		}
		loops += files * secondsOf(std::max(loop, barTicks() / 4));
		if (currentSong->isClipActive(clip)) {
			int64_t const together = meet == 0 ? loop : std::lcm(meet, loop);
			meet = std::min(together, kMostBarsToMeet * barTicks());
		}
	}
	auto const add = [&](Tracks of, int64_t ticks) {
		double const length = of == Tracks::none ? 0 : secondsOf(ticks);
		found.push_back({.tracks = of,
		                 .bars = double(ticks) / double(barTicks()),
		                 .seconds = int(length + 0.5),
		                 .fileSeconds = (of == Tracks::none ? 0 : tracks * (length + kTailReckoned)) + loops,
		                 .rendered = (of == Tracks::none ? 0 : length + kTailAtMost) + loops});
	};
	if (int32_t const end = arrangementEnd(); end > 0) {
		add(Tracks::arrangement, end);
	}
	if (meet > 0) {
		add(Tracks::songView, meet);
	}
	if (clips > 0) {
		add(Tracks::none, 0);
	}
	return found;
}

void look() {
	Song& song = now.song;
	song.loaded = currentSong != nullptr;
	if (!song.loaded) {
		song = {};
		return;
	}
	if (song.name != currentSong->name.get()) {
		song.name = currentSong->name.get();
	}
	song.playing = playbackHandler.isEitherClockActive();
	song.recording = playbackHandler.recording != RecordingMode::OFF || AudioEngine::firstRecorder != nullptr;
	song.take = setup.take && setup.take();
	song.engineExports = stemExport.processStarted;
	load_question::Phase const load = load_question::said().phase;
	song.loading = load == load_question::Phase::loading || load == load_question::Phase::armed
	               || load == load_question::Phase::saving;
	// The choices cost a walk through the song: only while the page is open and nothing is exported, a few times a second
	if (now.open && !underWay() && (choicesAt < 0 || seconds() - choicesAt > 0.25)) {
		choicesAt = seconds();
		if (auto found = choices(song.clips); found != song.choices) {
			song.choices = std::move(found);
		}
	}
}

/// Why nothing may start now, or null.
char const* inTheWay(ExportPage const& command) {
	Song const& song = now.song;
	if (!job || currentSong == nullptr) {
		return "there is no exporter, or no song";
	}
	if (underWay()) {
		return "an export is under way";
	}
	if (song.recording) {
		return "recording is on";
	}
	if (song.take) {
		return "a WAV take runs";
	}
	if (song.engineExports || now.job.another) {
		return "another export is running";
	}
	if (now.job.shareFailed) {
		return "the shared folder can't be written";
	}
	if (song.loading) {
		return "a song loads";
	}
	if (song.playing && !command.stopsTheSong) {
		return "the song plays, and the key didn't say that it stops";
	}
	if (std::ranges::none_of(song.choices, [&](Choice const& choice) { return uint8_t(choice.tracks) == command.tracks; })) {
		return "the song has no such choice";
	}
	return nullptr;
}

std::string stamp() {
	std::time_t const at = std::time(nullptr);
	std::tm parts{};
	localtime_r(&at, &parts);
	char text[32];
	std::strftime(text, sizeof text, "%Y%m%d-%H%M%S", &parts);
	return text;
}

void refuse(char const* why) {
	now.refused++;
	if (setup.log) {
		setup.log(std::string("export: nothing started, ") + why);
	}
}

void start(ExportPage const& command) {
	look();
	if (now.open) {
		choicesAt = seconds();
		now.song.choices = choices(now.song.clips); // as the song is at this very moment
	}
	if (char const* const why = inTheWay(command); why != nullptr) {
		refuse(why);
		return;
	}
	if (now.song.playing) {
		playbackHandler.endPlayback(); // as Play
	}
	Choice const& choice =
	    *std::ranges::find_if(now.song.choices, [&](Choice const& c) { return uint8_t(c.tracks) == command.tracks; });
	std::string const name = now.song.name.empty() ? "UNNAMED" : now.song.name;
	export_job::Order order{.song = name, .stamp = stamp()};
	order.tracksOf = export_job::Of(uint8_t(choice.tracks)); // the same three, in the same order
	double const loops = choice.rendered - (choice.tracks == Tracks::none ? 0 : choice.seconds + kTailAtMost);
	order.tracksSeconds = choice.tracks == Tracks::none ? 0 : choice.rendered - std::max(loops, 0.0);
	order.loopsSeconds = std::max(loops, 0.0);
	std::string text = song_changes::asAFile();
	if (text.empty()) {
		refuse("the song couldn't be written aside");
		return;
	}
	holdsTheSong.store(true, std::memory_order_release);
	cancelWaiting = false;
	waiting = std::move(order);
	files->write(export_files::inAFileName(name).substr(0, 60) + "-" + waiting->stamp + ".XML", std::move(text));
}

/// The song's file is there: the job has it from here. Or it isn't: nothing started.
void startWaiting() {
	if (!waiting || files->is() == SongFiles::Is::writing) {
		return;
	}
	export_job::Order order = std::move(*waiting);
	waiting.reset();
	order.songFile = files->path();
	char const* why = nullptr;
	if (files->is() != SongFiles::Is::there) {
		why = "the song couldn't be written aside";
	}
	else if (cancelWaiting) {
		why = "canceled before it began";
	}
	else if (!job->start(order)) {
		why = "the job has one under way";
	}
	else {
		handedOver++;
		fileInUse = true;
	}
	if (why != nullptr) {
		files->done();
		refuse(why);
	}
}

} // namespace

void configure(Setup with) {
	shutDown();
	setup = std::move(with);
	now = {};
	untold = true;
	choicesAt = -1;
	if (!setup.places.exporter.empty()) {
		files = std::make_unique<SongFiles>(setup.songs);
		job = std::make_unique<export_job::ExportJob>(setup.places, setup.limits);
		now.can = true;
	}
	tend();
}

void shutDown() {
	job.reset(); // cancels, and waits until the folder is gone
	files.reset();
	waiting.reset();
	handedOver = 0;
	fileInUse = false;
	holdsTheSong.store(false, std::memory_order_release);
	now = {};
	untold = true;
	(void)say(now);
}

void tend() {
	if (job) {
		startWaiting();
		job->look(now.job);
		if (fileInUse && !underWay()) {
			fileInUse = false;
			files->done();
			choicesAt = -1;
		}
		holdsTheSong.store(underWay(), std::memory_order_release);
		look();
	}
	if (untold || now != told) {
		untold = !say(now);
		if (!untold) {
			told = now;
		}
	}
}

std::string songAsItIs() {
	return song_changes::asAFile();
}

} // namespace export_command

namespace command_path {

bool act(ExportPage const& command, bool songIsGone) {
	using namespace export_command;
	if (!job) {
		if (command.what == ExportPage::What::start) {
			refuse("there is no exporter");
			tend();
		}
		return false;
	}
	switch (command.what) {
	case ExportPage::What::open:
		now.open = true;
		choicesAt = -1;
		job->watchRoom(true);
		break;
	case ExportPage::What::choose:
		break; // the page keeps the choice, and a start names it
	case ExportPage::What::start:
		if (songIsGone) {
			refuse("the song it was asked for has gone");
		}
		else {
			start(command);
		}
		break;
	case ExportPage::What::cancel:
		cancelWaiting = waiting.has_value();
		job->cancel();
		break;
	case ExportPage::What::close:
		now.open = false;
		job->watchRoom(false);
		break;
	}
	tend();
	return false;
}

} // namespace command_path

// MIDI Start and Continue, and what a player has learned to a note, a CC or a program change, which would start the song under an
// export that stopped it (docs/ux/push-export-page.md section 3): wrapped at link time (CMakeLists.txt), by the compiler's names for
// them. Keys on a MIDI keyboard play as ever.
// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
void realStart(PlaybackHandler* handler) asm("__real__ZN15PlaybackHandler20startMessageReceivedEv");
void wrappedStart(PlaybackHandler* handler) asm("__wrap__ZN15PlaybackHandler20startMessageReceivedEv");
void wrappedStart(PlaybackHandler* handler) {
	if (!export_command::holdsTheSong.load(std::memory_order_acquire)) {
		realStart(handler);
	}
}
void realContinue(PlaybackHandler* handler) asm("__real__ZN15PlaybackHandler23continueMessageReceivedEv");
void wrappedContinue(PlaybackHandler* handler) asm("__wrap__ZN15PlaybackHandler23continueMessageReceivedEv");
void wrappedContinue(PlaybackHandler* handler) {
	if (!export_command::holdsTheSong.load(std::memory_order_acquire)) {
		realContinue(handler);
	}
}
namespace {
/// Whether this command starts the song, records, or makes it another song. Undo and Redo do: they bring a start of playback back too
/// (ConsequenceBeginPlayback).
bool isHeld(GlobalMIDICommand command) {
	switch (command) {
	case GlobalMIDICommand::PLAYBACK_RESTART:
	case GlobalMIDICommand::PLAY:
	case GlobalMIDICommand::RECORD:
	case GlobalMIDICommand::LOOP:
	case GlobalMIDICommand::LOOP_CONTINUOUS_LAYERING:
	case GlobalMIDICommand::UNDO:
	case GlobalMIDICommand::REDO:
	case GlobalMIDICommand::NEXT_SONG: return true;
	default: return false;
	}
}
} // namespace
bool realOffer(PlaybackHandler* handler, MIDICable& cable, bool on, int32_t channel,
               int32_t note) asm("__real__ZN15PlaybackHandler24offerNoteToLearnedThingsER9MIDICablebii");
bool wrappedOffer(PlaybackHandler* handler, MIDICable& cable, bool on, int32_t channel,
                  int32_t note) asm("__wrap__ZN15PlaybackHandler24offerNoteToLearnedThingsER9MIDICablebii");
bool wrappedOffer(PlaybackHandler* handler, MIDICable& cable, bool on, int32_t channel, int32_t note) {
	if (on && export_command::holdsTheSong.load(std::memory_order_acquire)) {
		for (int32_t c = 0; c < kNumGlobalMIDICommands; c++) {
			if (isHeld(static_cast<GlobalMIDICommand>(c)) && midiEngine.globalMIDICommands[c].equalsNoteOrCC(&cable, channel, note)) {
				return true; // used up, and nothing is done
			}
		}
	}
	return realOffer(handler, cable, on, channel, note);
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
