// A DeluQ instance (Dex drxaap06, cv0q37ef): the firmware booted, the card's song loaded, the surface runner started
// (the Push 2 and the HDMI mirror) and the sound card opened; then run(), which plays until its time is up or a clean
// stop is asked for (host_stop.h); then stop(), which ends everything in order (the Push 2's palette put back, the
// Push 2 handed to Live) and reports what happened. It is the composition that used to live in a test body
// (HeadlessTests' HeadlessPlayback, which the engine service ran 300 s at a time). Now the engine service's program
// (deluq, deluq_main.cpp) runs one until SIGTERM, and HeadlessPlayback is a test of one on the board. No test
// framework here: what went wrong is in the report, for the caller to check or to log.
//
// While it runs:
// - A sound card that isn't there is waited for (sound_card_keeper.h): the firmware runs on without sound, the Push 2
//   and the HDMI screen work, their timers by the host's clock (no_card_timer.h), and the song starts playing once the card
//   is found; the same if the card goes away. An
//   instance that must have its card (HeadlessPlayback's) doesn't run without one.
// - The Push 2 is looked for again every second while it isn't there (surface_runner.h, lookAgainSeconds).
// - Every logEverySeconds one status line goes to the log: the underruns, the worst audio routine call and the audio
//   load, which HeadlessPlayback printed once at the end of its run, then the engine-late counters (engine_late.h).
// - The song stopped (the Push 2's Play button) is nothing wrong: the instance runs on.
// One at a time, on one thread, the firmware's: the sound card is looked for and the status line logged between two
// slices of the main loop (host_main::run()'s betweenSlices), never from the audio thread. Also while a loaded song waits
// to start, or a stem export for its stem (inAWait), but for the share sync, whose work on the card has no place there.
#pragma once
#include "command_times.h"
#include "engine_late.h"
#include "host_divide.h"
#include "host_audio.h"
#include "host_main.h"
#include "free_room.h"
#include "master_record.h"
#include "pad_latency_run.h"
#include "read_times.h"
#include "sound_card_keeper.h"
#include "surface_runner.h"
#include "usb_midi_out.h"
#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace deluq {

/// Starts the firmware (host_main::boot()), the first time it is called in the process.
void bootOnce();

/// Loads the card's song SONGS/HEADLESS.XML as a song chosen in the load-song UI is: whether it could (the card
/// initialized and the load-song UI opened).
bool loadCardSong();
/// The song at this path on the card, which must be there.
bool loadCardSong(char const* path);

/// What an instance is made with. fromEnvironment() is the one place the HEADLESS_* variables it uses are read.
struct Config {
	/// The ALSA device the song plays through ("hw:EVO4"), or any USB interface that can.
	std::string audioDevice = host_audio::kAnyInterface;
	/// How long run() plays; infinity: until a stop is asked for.
	double seconds = std::numeric_limits<double>::infinity();
	/// Whether a sound card that isn't there is waited for. If not, the instance doesn't run without one.
	bool waitForSoundCard = true;
	/// How long after a try for the sound card that failed the next one is.
	double soundCardRetrySeconds = 5;
	/// How often the status line is logged.
	double logEverySeconds = 300;
	/// The Push 2's display, its MIDI, and the HDMI mirror: as surface::Runner::Options has them.
	bool push2Display = false;
	bool push2Midi = false;
	bool hdmiMirror = false;
	bool logPush2Midi = false;
	/// USB MIDI out (usb_midi_out.h): the board's USB MIDI ports other than the Push 2's, as the engine's USB host
	/// port's devices, looked for every second.
	bool usbMidi = false;
	/// The Push 2 display's steady refresh rate, or 0 for once a second.
	double push2RefreshFps = 0;
	/// How often a Push 2 that isn't there is looked for again; 0: it is looked for once, at the start.
	double push2LookAgainSeconds = 1;
	/// The sound card (none: host_audio's, on audioDevice). The tests give a fake.
	SoundCardKeeper::Card soundCard;
	/// Where the instance's own lines go (none: stdout, a line each).
	std::function<void(std::string const&)> log;
	/// The share folder kept in step with the card (share_sync_engine.h): empty, none.
	std::string share;
	/// The file the Deluge's settings (its flash) are kept in over a restart (host_flash.h). Empty: they are the
	/// defaults at every start. Read as the firmware boots, so by the process's first instance.
	std::string settingsFile;
	/// The file the Push 2's factory colors are kept in, for the clean stop to put back (push_palette.h). Empty: they
	/// are known only once a run has read them itself.
	std::string pushPaletteFile;
	/// The build the start screen names on the Push 2's display (surface/start_screen.h), empty if it isn't known: the
	/// engine service's program gives its own (deluq_main.cpp). None: no start screen.
	std::optional<std::string> startBuild;
	/// The WAV take's folder (master_record.h; docs/ux/master-record.md): with the Push 2's MIDI on, Setup held +
	/// Record records what the sound card plays to a WAV file there. Empty: no take. fromEnvironment(): DELUQ_RECORDINGS,
	/// or $HOME/deluq-share/RECORDINGS.
	std::string recordingsFolder;
	/// The export from the Push (docs/ux/push-export-page.md; export_command_engine.h): the exporter's program, deluq-bounce.
	/// Empty: no export, and the page has no way in. It needs the Push 2's MIDI and the share, where the finished folders go, in
	/// EXPORTS. fromEnvironment(): DELUQ_BOUNCE, or the deluq-bounce beside this program if there is one.
	std::string exporter;
	/// Where the exporter has its copy of the card, and the song as it is now its file. fromEnvironment(): DELUQ_EXPORT_TEMP.
	/// Empty: deluq-export-temp beside the shared folder, on a disk, for the copy is as big as the card and /tmp may be memory.
	std::string exportTemp;
	/// The processors the exporter may run on. fromEnvironment(): DELUQ_EXPORT_CORES, numbers with commas, or 3: the one that
	/// isn't the engine's on the UNO Q. Empty: those of this program.
	std::vector<int> exportCores;
	/// A firmware freeze waits for the Push 2's Master button and resumes, silent meanwhile (freeze_wait.h); it needs the
	/// Push 2's MIDI. Else it ends the program. deluq_main.cpp turns it on; a test's freeze it doesn't expect fails it.
	bool resumeFreezes = false;
	/// For a developer, to try the freeze: the firmware freezes once, with error TEST, this long after the engine is
	/// up. 0: never.
	double freezeAfterSeconds = 0;
	/// A voice sounds from the render its note starts in, not from the next one (engine patch 0018): up to 2.9 ms
	/// sooner, for more work in that render. Off is upstream's way. The engine is put back as it was when the instance ends.
	bool notesSoundAtOnce = true;

	/// The sound card's ALSA buffer in frames, and why a setting for it was refused (host_audio::cardFramesFrom()).
	unsigned cardFrames = host_audio::kCardFrames;
	std::string cardFramesRefused;
	/// Time each read of a sample cluster, for the status line (read_times.h): a measurement.
	bool timeCardReads = false;

	/// For a developer: how many pretend pad hits to time from the Push 2's MIDI port to the sound card (pad_latency_run.h,
	/// docs/benchmarks/pad-latency.md), and the instance then stops. It plays the measurement's own song, from a card that has
	/// it (any other is refused), and touches no share, settings file or recordings folder. 0: none, an engine as usual.
	unsigned padLatencyHits = 0;
	/// The file each hit's times go to. Empty: only the report's table.
	std::string padLatencyCsv;

	/// HEADLESS_AUDIO (default auto, any USB interface; hw:EVO4 names one), HEADLESS_PLAY_SECONDS (default: until stopped), HEADLESS_LOG_SECONDS (default
	/// 300), HEADLESS_PUSH2_DISPLAY, HEADLESS_PUSH2_MIDI, HEADLESS_PUSH2_LOG, HEADLESS_PUSH2_REFRESH_FPS,
	/// HEADLESS_HDMI_MIRROR and HEADLESS_USB_MIDI (on unless 0) (headless_env.h), and DELUQ_SHARE (the share folder;
	/// unset: no share sync), DELUQ_SETTINGS (the settings' file; unset: not kept), DELUQ_PUSH_PALETTE
	/// (pushPaletteFile; unset: not kept), HEADLESS_FREEZE_AFTER (freezeAfterSeconds; unset: never),
	/// DELUQ_NOTES_AT_ONCE (notesSoundAtOnce; on unless 0), DELUQ_CARD_FRAMES (cardFrames; 128, or 96 or 64 for a test), DELUQ_CARD_READS (timeCardReads; off unless 1), and DELUQ_PAD_LATENCY and DELUQ_PAD_LATENCY_CSV (padLatencyHits, padLatencyCsv). HEADLESS_CARD (the card image) and HEADLESS_REALTIME are the host layer's own
	/// (host_card.cpp, host_realtime.cpp).
	static Config fromEnvironment();
};

/// What an instance did, when it stopped.
struct Report {
	Config config;                     ///< What it was made with
	bool songLoaded = false;           ///< Whether the card's song loaded; if not, nothing below but maybe the next
	bool stoppedBeforePlaying = false; ///< A stop was asked for before the song loaded, or while it did
	bool soundCardStarted = false;     ///< Whether the sound card ever played
	bool playing = false;              ///< Whether the song was playing when the main loop ended
	double ran = 0;                    ///< How long the main loop ran, in seconds
	uint64_t rendered = 0;             ///< Samples the engine rendered since the song started
	host_main::AudioRoutineTiming timing{}; ///< The audio routine's calls over the whole run
	engine_late::Counts late{};        ///< The engine-late counters at the stop (engine_late.h), since the program started
	host_divide::ByZero dividedByZero{}; ///< Integer divisions by zero, since the program started (host_divide.h)
	host_audio::Stats audio{};         ///< The sound card's figures since it was last opened
	uint64_t underruns = 0;            ///< The card's underruns over the whole run
	unsigned soundCardOpens = 0;       ///< How many times the card was opened (more than once: it went away)
	unsigned statusLines = 0;          ///< Status lines logged
	surface::Runner::Stats shown{};    ///< The surface runner's figures
	uint64_t usbMidiFound = 0;         ///< USB MIDI out: ports found (each time one is plugged back too)
	uint64_t usbMidiGone = 0;          ///< USB MIDI out: ports that went
	uint64_t usbMidiDropped = 0;       ///< USB MIDI out: messages dropped, a port's ring being full
	std::string usbMidiWriter;         ///< USB MIDI out: what its writer's thread last was ("real-time (...)", ...)
	uint32_t usbMidiWriterGivenUp = 0; ///< USB MIDI out: times the spin guard made its writer ordinary
	uint64_t usbMidiIn = 0;            ///< USB MIDI in: bytes read from the ports
	std::string padLatency;            ///< The pad latency measurement's table, if it was one
	int stopSignal = 0;                ///< The signal that asked for the stop, or 0

	/// The report as text, a few lines (what HeadlessPlayback printed at the end of a run).
	std::string text() const;
	/// The program's exit status: 0 unless the song couldn't be loaded or, for an instance that doesn't wait for the
	/// sound card, the card didn't start. A stopped song, or underruns, are not failures of the program.
	int exitStatus() const;
};

/// The first late moment since the start: the audio call to blame, and what was going on as it was noticed.
struct FirstLate {
	late_moment::Moment moment{};
	double upSeconds = 0;               ///< From the main loop's start to the call's
	std::optional<double> cardSeconds{}; ///< And from the sound card's opening, the last one
	std::optional<double> songSeconds{}; ///< And from the song's start
	bool songPlaying = false;
	int voices = 0;
	bool syncing = false;     ///< The share sync has work (share_sync_engine.h)
	bool songLoading = false; ///< A song's samples are loaded, chosen on the Push
	bool cardInUse = false;   ///< The firmware reads or writes the card
	uint32_t timesSpun = 0;   ///< Times the guard has made the engine's thread ordinary (host_realtime.h)
};
/// Its line in the log.
std::string lateLine(FirstLate const& late);

class Instance {
public:
	/// Boots the firmware (once in the process) with the settings its file holds, starts the surface runner, loads the card's song and tries the sound
	/// card. What didn't work is in the report; run() then returns at once.
	explicit Instance(Config config);
	/// As stop().
	~Instance();
	Instance(Instance const&) = delete;
	Instance& operator=(Instance const&) = delete;

	/// Runs the firmware's main loop on this thread for the config's time, or this one, or until a stop is asked for
	/// (SIGTERM from systemctl stop, Ctrl-C). The song starts playing by itself once the sound card is there. Returns
	/// how long it ran, in seconds.
	double run();
	double run(double seconds);

	/// Ends the song, closes the sound card and stops the surface runner, which puts the Push 2's palette back and
	/// hands it to Live. Returns the report; a second call only returns it again.
	Report const& stop();

private:
	bool exportConfigured_ = false;
	enum class When : uint8_t { betweenSlices, inAWait }; ///< host_main::run()'s two calls
	void housekeeping(When when);
	void showWrongRate(bool cardPlaying);
	void count();
	host_main::AudioRoutineTiming addTiming();
	void log(std::string const& line) const;

	Report report_;
	Config const& config_ = report_.config;
	surface::Runner surfaceRunner_;
	SoundCardKeeper::Card card_;
	SoundCardKeeper keeper_;
	bool cardFilled_ = false;    ///< The ring filled again since the sound card opened
	unsigned filledAtOpen_ = 0;  ///< The keeper's opens then
	bool ready_ = false;         ///< The song is loaded and nothing stops run() from running
	bool stopped_ = false;
	bool runnerStarted_ = false;
	bool cardOpen_ = false;      ///< A card opened without the keeper (an instance that doesn't wait for it)
	std::unique_ptr<usb_midi::Out> usbMidi_; ///< USB MIDI out, while it runs
	std::unique_ptr<free_room::Reader> freeRoom_; ///< The room on the takes' disk, for the recorder; it outlives it
	/// The WAV take's recorder, fed by the sound card's player (host_audio::setSink()), and the surface's handle on it.
	std::unique_ptr<master_record::Recorder> recorder_;
	std::unique_ptr<surface::take::Control> wavControl_;
	std::unique_ptr<pad_latency::Run> padLatency_; ///< The pad latency measurement, if this is one
	bool noteRepeat_ = false;    ///< Note repeat's and the scroll command's tasks installed: the Push 2's MIDI is on
	bool testFroze_ = false;     ///< freezeAfterSeconds' freeze has been
	std::string wrongRate_;      ///< The words now shown about an interface at the wrong rate (host_audio::wrongRate())
	bool playStarted_ = false;
	double playStartedAt_ = 0;
	uint32_t lastSample_ = 0;
	unsigned lastOpens_ = 0;     ///< The keeper's opens when last counted: a new one starts host_audio's count again
	uint64_t lastUnderruns_ = 0; ///< host_audio's count when last read: it starts again each time the card is opened
	uint64_t periodUnderruns_ = 0;
	bool soundedAtOnce_ = false; ///< Voice::soundsAtOnce before this instance
	engine_late::Counts lateAtPeriodStart_{}; ///< The engine-late counters when the status line's period started
	/// song_clock::latency() over the status line's period, read between the main loop's slices.
	struct {
		double seconds = 0, most = 0;
		unsigned count = 0;
	} latency_;
	double startedAt_ = 0;       ///< When run() first ran
	double periodStartedAt_ = 0;
	void sayFirstLate();
	/// The first late moment since the start (host_main::watchForLate()), as it was noticed inside the audio routine: said
	/// with the next status line, or at the stop.
	std::optional<FirstLate> firstLate_;
	bool saidFirstLate_ = false;
	double cardOpenedAt_ = 0;    ///< When the ring was first filled for the sound card; 0: not yet
	std::array<uint32_t, 9> rendersAtPeriodStart_{}; ///< AudioEngine::renderLengths when the status line's period started
};

/// The figures of one status line.
struct Figures {
	double upSeconds;        ///< Since the main loop started
	double periodSeconds;    ///< What the two figures below are over
	bool songPlaying;
	bool soundCardPlaying;
	uint64_t underruns;      ///< Since the main loop started
	uint64_t newUnderruns;   ///< In this period
	double worstCallSeconds; ///< The longest audio routine call in this period
	double audioSeconds;     ///< The time the audio routine took in this period
	double longestGapSeconds;    ///< The longest gap between two audio routine calls in this period (host_main.h)
	double longestGapCpuSeconds; ///< The firmware thread's CPU time in that gap
	engine_late::Counts late{};       ///< The engine-late counters now (engine_late.h)
	engine_late::Counts lateBefore{}; ///< And at the period's start: the period's new ones are the difference
	/// The period's renders by length: under 16 frames, under 32 and so on, 128 (AudioEngine::renderLengths)
	std::array<uint32_t, 9> renders{};
	std::optional<double> latencySeconds{};     ///< From a render to the sound card's output, the period's mean (song_clock.h)
	double longestLatencySeconds = 0;           ///< And the longest
	std::optional<double> cardPpm{};            ///< The sound card's crystal against the host's clock (card_clock.h)
	std::string wrongRate{};                    ///< What is wrong with the card's rate (host_audio::wrongRate()), if anything
	unsigned cardFrames = 0;                    ///< The sound card's buffer (host_audio::cardFrames()); 0: nothing said of it
	host_audio::CardWatch::Figures cardWatch{}; ///< How near the card came to running dry in this period (card_watch.h)
	std::optional<host_card::ReadTimes::Figures> cardReads{}; ///< The card's reads of sample clusters in this period, if timed
	command_times::Times commands{};     ///< Since the program started (command_times.h)
	host_divide::ByZero dividedByZero{}; ///< Since the program started (host_divide.h)
};
/// The status line: "engine up 300 s: song playing, 0 underruns (0 new), worst audio call 312 us, audio load 5.0 %;
/// engine late 0 (0 new), late periods 0 (0 new), fewest queued 96, near misses 0, direness max 0, culls 0 (0 new: 0
/// hard, 0 soft, 0 under min), voices culled 0; longest gap between audio calls 230 us (12 us on CPU)"; with no sound
/// card, "no sound card" after the song's state. The direness max is the period's (late.direnessMaxSinceMark), the
/// culls by path the period's new ones; fewest queued, near misses and voices culled run from the start; the longest
/// gap is the period's (host_main.h). Then the period's renders by length, if there were any: "; renders of 0-15 frames
/// 20655, 48-63 20655". Then the way
/// to the sound card's output, once it is known: "; output latency 6.1 ms (7.0 at most), sound card clock +12.3 ppm". Then, if
/// the card plays at the wrong rate, the words the HDMI screen has: "; SOUND CARD: EVO4 plays 9.8 % slow: replug it". Then how near the
/// card came to running dry in the period: "; card buffer 128 frames, longest wait 0.98 ms (0 over 1.45 ms, 0 over 2.18),
/// at least 205 frames left". Then, only if they are timed (DELUQ_CARD_READS=1), how long the card took over the sample clusters
/// it read in the period: "; 412 card reads, mean 0.31 ms, longest 4.20 ms (12 up to 0.1 ms, 399 up to 0.5, 1 up to 5), 2 waited
/// for". Then how long the Push 2's commands held the engine's thread since the start, if there were any:
/// "; the longest a command held the engine's thread: volume 90 us (1234, mean 41 us), scroll 800 us (12, mean 500 us), a
/// run 130 us (1200, mean 60 us)", a run being all those done in one go (command_path_engine.h). Then, only if there were any, "; 12 integer divisions by zero, the first at
/// 0x1a2b3c": a slip in the firmware's code that a Deluge lives with (host_divide.h).
std::string statusLine(Figures const& figures);

} // namespace deluq
