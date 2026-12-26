// The firmware under a random hand (scripts/stress.sh, which this is for): a song of streamed samples plays while songs,
// synths and kits are loaded, songs and files saved and audio recorded, again and again; meanwhile pads, buttons,
// encoders and a MIDI keyboard go on, and the card is as slow as asked. Between two such steps, and at every audio
// routine, the song's clips are looked at; every file saved is read back, at once and at the end. The firmware's own
// checks (its freezes) end the run too.
//
// STRESS_ROUNDS: how many steps; without it, nothing runs. STRESS_SEED seeds what is done, 1 by default; when it lands is
// the machine's, so a seed that fails may need a few tries to fail again. STRESS_SLOW: how long each of the firmware's
// own card accesses takes at most, in microseconds (default 0: as fast as the disk). STRESS_HANDS: what goes on
// meanwhile, a sum of kPads and the others below (default all). STRESS_CULL: the firmware ends voices as if a render
// were far too late, after one audio routine in this many (default 0: only when one is). STRESS_SAVES: a recording under
// way is saved each time this many milliseconds of it are written (default 300; DeluQ's own is 5000, engine patch 0044).
#include "sampled_song.h"
#include "extern.h"
#include "engine_late.h"
#include "command_path_engine.h"
#include "command_times.h"
#include "engine_status.h"
#include "gui/ui/audio_recorder.h"
#include "gui/ui/browser/sample_browser.h"
#include "gui/ui/load/load_instrument_preset_ui.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/keyboard/keyboard_screen.h"
#include "gui/views/arranger_view.h"
#include "gui/views/audio_clip_view.h"
#include "gui/views/automation_view.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "hid/button.h"
#include "host_audio.h"
#include "host_card.h"
#include "host_encoder_pins.h"
#include "host_failure.h"
#include "host_usb_midi.h"
#include "io/midi/midi_engine.h"
#include "model/clip/audio_clip.h"
#include "model/clip/clip.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/instrument.h"
#include "model/note/note_row.h"
#include "processing/sound/sound_drum.h"
#include "model/output.h"
#include "model/sample/sample_recorder.h"
#include "model/voice/voice.h"
#include "note_repeat_engine.h"
#include "playback/mode/session.h"
#include "scheduler_api.h"
#include "serial_ports.h"
#include "surface_link.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstring>
#include <deque>
#include <execinfo.h>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <thread>
#include <ucontext.h>
#include <utility>
#include <unistd.h>
#include <variant>

using namespace sampled_song;

extern "C" char __executable_start; // the linker's: where the program's code begins and ends
extern "C" char etext;

namespace AudioEngine {
void cullVoices(size_t numSamples, int32_t numAudio, int32_t numVoice); // its own, which its header doesn't declare
} // namespace AudioEngine

namespace {
enum Hands : int {
	kPads = 1,
	kButtons = 2,
	kScroll = 4,
	kKnobs = 8,
	kMidi = 16,
	kCommands = 32,
	kKits = 64,
	kOverdubs = 128,
	kAll = 255
};

int fromEnvironment(char const* name, int otherwise) {
	char const* const value = std::getenv(name);
	return value != nullptr && *value != '\0' ? std::atoi(value) : otherwise;
}

void printDoings();
/// Ends the run here, with the last doings and who was running.
[[noreturn]] void bad(char const* what, int index, void const* pointer) {
	printDoings();
	std::array<void*, 64> frames{};
	int const depth = backtrace(frames.data(), frames.size());
	std::fflush(stdout);
	std::fprintf(stderr, "STRESS: %s %d is %p (UI mode %u, in a card access %d)\n", what, index, pointer,
	             (unsigned)currentUIMode, currentlyAccessingCard);
	backtrace_symbols_fd(frames.data(), depth, STDERR_FILENO);
	_exit(3);
}

/// A crash says who was running too. On a stack of its own: the crash may be the firmware's running out.
void sayCrashes() {
	static std::array<std::byte, 1 << 16> stack;
	stack_t const ours{.ss_sp = stack.data(), .ss_flags = 0, .ss_size = stack.size()};
	sigaltstack(&ours, nullptr);
	struct sigaction action {};
	action.sa_flags = SA_SIGINFO | SA_ONSTACK;
	action.sa_sigaction = [](int signal, siginfo_t* what, void* context) {
		// Where, first: a trace may not lead past the signal's own frame.
#if defined(__arm__)
		auto const& at = static_cast<ucontext_t*>(context)->uc_mcontext;
		std::array<void*, 2> where{reinterpret_cast<void*>(at.arm_pc + 1), reinterpret_cast<void*>(at.arm_lr)};
		std::fflush(stdout);
		backtrace_symbols_fd(where.data(), where.size(), STDERR_FILENO);
#else
		// A call through a pointer to nowhere: whatever on the stack is an address of the program's code may be a caller.
		auto const& registers = static_cast<ucontext_t*>(context)->uc_mcontext.gregs;
		auto const code = [](uintptr_t at) {
			return at >= reinterpret_cast<uintptr_t>(&__executable_start) && at < reinterpret_cast<uintptr_t>(&etext);
		};
		if (!code(uintptr_t(registers[REG_EIP]))) {
			std::array<void*, 24> callers{};
			int found = 0;
			auto const* const stack = reinterpret_cast<uintptr_t const*>(registers[REG_ESP]);
			for (int i = 0; i < 512 && found < int(callers.size()); i++) {
				if (code(stack[i])) {
					callers[found++] = reinterpret_cast<void*>(stack[i]);
				}
			}
			std::fflush(stdout);
			std::fprintf(stderr, "a jump to %p; code addresses on the stack, not all of them callers:\n",
			             reinterpret_cast<void*>(registers[REG_EIP]));
			backtrace_symbols_fd(callers.data(), found, STDERR_FILENO);
		}
#endif
		bad("a crash at an address: signal", signal, what->si_addr);
	};
	for (int const signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) {
		sigaction(signal, &action, nullptr);
	}
}

int cullOneIn = 0; // STRESS_CULL

/// After each audio routine.
void cullNowAndThen(double /*tookSeconds*/) {
	static std::mt19937 random(5);
	if (cullOneIn > 0 && random() % cullOneIn == 0) {
		AudioEngine::cullVoices(1000, 0, 8 + AudioEngine::getNumVoices()); // past its minimum, whatever plays
	}
}

/// Every clip of the song's list is one. From inside anything the audio routine runs in.
void checkClips() {
	if (currentSong == nullptr) {
		return;
	}
	auto& clips = currentSong->sessionClips;
	for (int i = 0; i < clips.getNumElements(); i++) {
		Clip* const clip = clips.getClipAtIndex(i);
		auto const at = reinterpret_cast<uintptr_t>(clip);
		if (at < 0x10000 || at % alignof(Clip) != 0
		    || (clip->type != ClipType::INSTRUMENT && clip->type != ClipType::AUDIO)) {
			bad("clip", i, clip);
		}
	}
}
/// A recording that goes on is the sampler's or the resampling's (audioRecorder), or a clip's of the song: another's
/// nothing ends (engine patch 0073). At rest only.
void checkRecordings() {
	for (SampleRecorder* one = AudioEngine::firstRecorder; one != nullptr; one = one->next) {
		bool owned = !one->pointerHeldElsewhere || one == audioRecorder.recorder; // let go of: it ends by itself
		for (ClipArray* const clips : {&currentSong->sessionClips, &currentSong->arrangementOnlyClips}) {
			for (int i = 0; i < clips->getNumElements(); i++) {
				Clip* const clip = clips->getClipAtIndex(i);
				owned = owned || (clip->type == ClipType::AUDIO && static_cast<AudioClip*>(clip)->recorder == one);
			}
		}
		if (!owned) {
			bad("a recording that no clip has", 0, one);
		}
	}
}
/// An audio clip that sounds is its track's active clip: another's voice nothing stops, and the next load freezes, E078
/// (engine patch 0078). At rest only.
void checkVoices() {
	for (ClipArray* const clips : {&currentSong->sessionClips, &currentSong->arrangementOnlyClips}) {
		for (int i = 0; i < clips->getNumElements(); i++) {
			Clip* const clip = clips->getClipAtIndex(i);
			if (clip->type == ClipType::AUDIO && static_cast<AudioClip*>(clip)->voiceSample != nullptr
			    && clip->output->getActiveClip() != clip) {
				bad("a voice that nothing stops, of clip", i, clip);
			}
		}
	}
}
/// Every row of the arranger is empty or one of the song's tracks, while it is up: a pad there uses it. But in a load.
bool loading = false;
void checkRows() {
	if (loading || currentSong == nullptr
	    || !(getRootUI() == &arrangerView || (getRootUI() == &automationView && automationView.onArrangerView))) {
		return;
	}
	for (int row = 0; row < kDisplayHeight; row++) {
		Output* const track = arrangerView.outputsOnScreen[row];
		Output* one = currentSong->firstOutput;
		while (one != nullptr && one != track) {
			one = one->next;
		}
		if (track != nullptr && one == nullptr) {
			bad("the arranger's row", row, track);
		}
	}
}
/// No UI is open twice, one over the other: closed, it would go on as one that is still open.
void checkUIs() {
	for (int one = 0; getUIUpOneLevel(one) != nullptr; one++) {
		for (int other = one + 1; getUIUpOneLevel(other) != nullptr; other++) {
			if (getUIUpOneLevel(one) == getUIUpOneLevel(other)) {
				bad("a UI open twice: over it", other - one - 1, getUIUpOneLevel(one));
			}
		}
	}
}
/// The last things the hands did, to say when the panel is found stuck.
class Doings {
public:
	void add(std::string what) {
		std::lock_guard const lock(mutex_);
		last_.push_back(std::to_string(AudioEngine::audioSampleTimer / 441) + " " + std::move(what));
		if (last_.size() > 4000) {
			last_.pop_front();
		}
	}
	void print() {
		std::lock_guard const lock(mutex_);
		// From just before the firmware last had no row held: what came next is what stayed.
		size_t from = last_.size();
		while (from > 0 && !last_[from - 1].contains("rows held <>")) {
			from--;
		}
		size_t const first = from > 12 ? from - 12 : 0;
		for (size_t i = first; i < std::min(last_.size(), first + 45); i++) {
			printf("    %s\n", last_[i].c_str());
		}
		last_.clear();
	}

private:
	std::mutex mutex_;
	std::deque<std::string> last_; ///< Each with when, in hundredths of a second of the audio
};
Doings doings;
std::string nameOf(front_panel::Button const& button) {
	return "button " + std::to_string(button.x) + "," + std::to_string(button.y);
}
std::string nameOf(front_panel::Pad const& pad) {
	return "pad " + std::to_string(pad.x) + "," + std::to_string(pad.y);
}

/// What is up, for a hand that changes a kit's sounds: it goes on only once it is there. The firmware's thread says it.
enum class Up : uint8_t { other, kitsRows, presets, samples, recorder };
std::atomic<Up> up{Up::other};
void sayWhatIsUp() {
	UI const* const ui = getCurrentUI();
	Clip const* const clip = currentSong != nullptr ? currentSong->getCurrentClip() : nullptr;
	up = ui == &loadInstrumentPresetUI ? Up::presets
	     : ui == &sampleBrowser        ? Up::samples
	     : ui == &audioRecorder        ? Up::recorder
	     : ui == &instrumentClipView && currentUIMode == UI_MODE_NONE && clip != nullptr
	             && clip->output->type == OutputType::KIT
	         ? Up::kitsRows
	         : Up::other;
}
/// What the firmware made of the hands' doings, among them: rows held and let go, its mode, the views and the clip.
void sayWhatChanged() {
	struct State {
		std::array<bool, kDisplayHeight> rows{};
		uint32_t mode = 0;
		UI const* current = nullptr;
		UI const* root = nullptr;
		Clip const* clip = nullptr;
		bool operator==(State const&) const = default;
	};
	static State last;
	State now{.mode = currentUIMode, .current = getCurrentUI(), .root = getRootUI(),
	          .clip = currentSong != nullptr ? currentSong->getCurrentClip() : nullptr};
	std::string held;
	for (int row = 0; row < kDisplayHeight; row++) {
		now.rows[row] = instrumentClipView.auditionPadIsPressed[row] != 0;
		held += now.rows[row] ? std::to_string(row) : "";
	}
	if (now == last) {
		return;
	}
	last = now;
	char where[100];
	snprintf(where, sizeof where, " mode %u, current UI %p, root %p, clip %p%s", (unsigned)now.mode, now.current, now.root,
	         now.clip, sdRoutineLock ? ", in the card routine" : "");
	doings.add("  firmware: rows held <" + held + ">," + where);
}
void checkSong() {
	sayWhatIsUp();
	sayWhatChanged();
	checkClips();
	checkUIs();
	checkRows();
}
/// And every clip's track is one of the song's. Only between two steps: a load takes them apart.
void checkTracks() {
	checkClips();
	auto& clips = currentSong->sessionClips;
	for (int i = 0; i < clips.getNumElements(); i++) {
		Output* const track = clips.getClipAtIndex(i)->output;
		Output* one = currentSong->firstOutput;
		while (one != nullptr && one != track) {
			one = one->next;
		}
		if (one == nullptr) {
			bad("the track of clip", i, track);
		}
	}
}

/// Runs this in a task of the scheduler, as the firmware's own loads and saves run, the main loop going on.
void inATask(std::function<void()> what) {
	static std::function<void()> job;
	static bool done;
	job = std::move(what);
	done = false;
	addOnceTask(
	    [] {
		    job();
		    done = true;
	    },
	    100, 0, "stress", RESOURCE_SD | RESOURCE_SD_ROUTINE);
	auto const from = std::chrono::steady_clock::now();
	while (!done) {
		host_main::run(0.01);
		if (std::chrono::steady_clock::now() - from > std::chrono::seconds(60)) {
			bad("a step that never ended: UI", (int)currentUIMode, getCurrentUI());
		}
	}
}

/// The start of a preset of the card's, up to its sound: the hosted engine (engine patch 0019) and its record.
std::string hostedEngineOf(std::string const& path) {
	std::string const text = readCardFile(path);
	size_t const from = text.find("hostedEngine=");
	size_t const to = text.find("lpfMode=");
	CHECK_TEXT(from != std::string::npos && to != std::string::npos && from < to, path.c_str());
	return text.substr(from, to - from);
}

/// Six streamed samples, a sampled synth, an FM1-8P, a 303, a MINI, and a kit of a MINI and an FM1-8P drum or, every other
/// variant, of sixteen of the drum engine, in a loop of a bar;
/// with recording, an empty audio clip too, armed to record the mix.
std::string songText(int variant, bool recording = false) {
	SongFile song(200);
	auto const sample = [](int i) { return std::string(kSamples) + "/LONG" + std::to_string(i % 8) + ".WAV"; };
	for (int i = 0; i < 6; i++) {
		song.audioClip(sample(i + variant), 0, 44100 * 5, 384);
	}
	song.synth("type=\"sample\" loopMode=\"0\" fileName=\"" + sample(variant) + "\"",
	           "<zone startSamplePos=\"0\" endSamplePos=\"220000\" />\n",
	           SongFile::row(60, {{0, 90}, {96, 90}, {192, 90}, {288, 90}})
	               + SongFile::row(64 + variant, {{0, 180}, {192, 180}}));
	static std::string const keys = hostedEngineOf("SYNTHS/FM1-8P/T17 SOUNDTRACK.XML");
	static std::string const bass = hostedEngineOf("SYNTHS/303/A01 SAW LINE.XML");
	static std::string const mini = hostedEngineOf("SYNTHS/MINI/A01 FAT BASS.XML");
	song.hosted(mini, SongFile::row(43, {{0, 90}, {96, 40}}) + SongFile::row(50 + variant, {{48, 200}}));
	song.hosted(keys, SongFile::row(55, {{0, 300}}) + SongFile::row(59 + variant, {{96, 200}}));
	song.hosted(bass, SongFile::row(36, {{0, 40}, {96, 40}, {192, 90}}) + SongFile::row(39 + variant, {{48, 40}}));
	auto const withKit = [&](std::string text) {
		std::string const params = "oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" "
		                           "lpfFrequency=\"0x7FFFFFFF\">\n<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" "
		                           "sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n";
		std::string drums;
		std::string rows;
		int drum = 0;
		for (std::string const& engine : {mini, keys}) {
			drums += "<sound name=\"DRUM" + std::to_string(drum) + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"fm\" "
			         + engine + "modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
			rows += "<noteRow drumIndex=\"" + std::to_string(drum) + "\" noteData=\"0x000000" + (drum == 0 ? "18" : "78")
			        + "000000306414\">\n<soundParams " + params + "</soundParams>\n</noteRow>\n";
			drum++;
		}
		if (variant % 2 != 0) { // DeluQ's own kit: sixteen drums of the drum engine
			static std::string const sixteen = readCardFile("KITS/DRUM KIT.XML");
			size_t const from = sixteen.find("<soundSources>") + std::strlen("<soundSources>");
			drums = sixteen.substr(from, sixteen.find("</soundSources>") - from);
			rows.clear();
			for (drum = 0; drum < 16; drum++) {
				char notes[64];
				snprintf(notes, sizeof notes, "0x%08X%08X6414%08X%08X6414", 12 * drum, 12, 192 + 12 * drum, 12);
				rows += "<noteRow drumIndex=\"" + std::to_string(drum) + "\" noteData=\"" + notes + "\">\n<soundParams " + params
				        + "</soundParams>\n</noteRow>\n";
			}
		}
		std::string const kit = "<kit presetName=\"HOSTED\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
		                        + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n";
		std::string const clip =
		    "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"HOSTED\" instrumentPresetFolder=\"KITS\" "
		    "isPlaying=\"1\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n<kitParams "
		    "volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
		    + rows + "</noteRows>\n</instrumentClip>\n";
		text.insert(text.find("</instruments>"), kit);
		text.insert(text.find("</sessionClips>"), clip);
		return text;
	};
	if (recording) {
		song.audioClip("", 0, 0, 384, "isArmedForRecording=\"1\"",
		               "mode=\"Sampler\" inputChannel=\"mix\" outputRecordingIndex=\"0\"");
	}
	return withKit(song.text());
}
/// A synth's preset that plays a sample, and a kit's of two of them.
std::string soundText() {
	return "<sound name=\"A\" firmwareVersion=\"c1.4.0\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" "
	       "lpfMode=\"24dB\" modFXType=\"none\">\n<osc1 type=\"sample\" loopMode=\"0\" fileName=\""
	       + std::string(kSamples)
	       + "/LONG3.WAV\">\n<zone startSamplePos=\"0\" endSamplePos=\"100000\" />\n</osc1>\n<osc2 type=\"sine\" />\n"
	         "<defaultParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" "
	         "lpfFrequency=\"0x7FFFFFFF\">\n<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" "
	         "sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n</defaultParams>\n</sound>\n";
}
std::string kitText() {
	return "<kit firmwareVersion=\"c1.4.0\" earliestCompatibleFirmware=\"4.1.0-alpha\">\n"
	       "<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n</defaultParams>\n<soundSources>\n"
	       + soundText() + soundText() + "</soundSources>\n</kit>\n";
}

/// Presets of kits whose drums are hosted engines, each another mix of them.
std::string hostedKitText(int variant) {
	static std::array const engines{hostedEngineOf("SYNTHS/MINI/A03 PLUCK BASS.XML"),
	                                hostedEngineOf("SYNTHS/FM1-8P/T17 SOUNDTRACK.XML"),
	                                hostedEngineOf("SYNTHS/303/A02 ACID.XML")};
	std::string drums;
	for (int i = 0; i < 2 + variant; i++) {
		drums += "<sound name=\"H" + std::to_string(i) + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"fm\" "
		         + engines[(i + variant) % engines.size()]
		         + "modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n<defaultParams "
		           "oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" lpfFrequency=\"0x7FFFFFFF\">\n"
		           "<envelope1 attack=\"0x80000000\" decay=\"0xE6666654\" sustain=\"0x7FFFFFFF\" release=\"0x80000000\" />\n"
		           "</defaultParams>\n</sound>\n";
	}
	return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<kit firmwareVersion=\"c1.4.0\" "
	       "earliestCompatibleFirmware=\"4.1.0-alpha\">\n<defaultParams volume=\"0x00000000\" pan=\"0x00000000\">\n"
	       "</defaultParams>\n<soundSources>\n"
	       + drums + "</soundSources>\n</kit>\n";
}

void printDoings() { doings.print(); }

/// Somebody at the Push 2, on a thread of their own: random pads, buttons, encoders and commands, played on the front
/// panel, through the link that carries the Push 2's.
class Someone {
public:
	Someone(int does, unsigned seed) : does_(does), thread_([this, seed] { play(seed); }) {}
	~Someone() {
		stop_ = true;
		thread_.join();
	}
	Someone(Someone const&) = delete;
	Someone& operator=(Someone const&) = delete;
	/// Lets everything go and stops, until goOn(). Returns once it has.
	void pause() {
		still_ = false;
		paused_ = true;
		while (!still_) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}
	void goOn() { paused_ = false; }
	/// Whether the front panel has sent on all that was asked of it.
	[[nodiscard]] bool allSent() const { return allSent_; }
	std::atomic<uint64_t> events{0};
	/// Hosted controls asked for on the current track, by its engine (hosted::Kind).
	std::array<std::atomic<int>, 6> forEngine{};
	std::atomic<int> forDrums{0}; ///< Of those, on a kit's drum
	std::atomic<int> recordingsEnded{0}; ///< Of the sampler's, that were on as the hands were paused
	std::array<std::atomic<int>, 3> newSounds{}; ///< Asked for: a preset for a kit's row, a sample for one, another kit

private:
	void play(unsigned seed) {
		using namespace deluge::hid::button;
		using front_panel::Button;
		using front_panel::Pad;
		// Not Play, the tempo or the select encoder, nor the encoders' buttons: they stop the song, or put off its end,
		// which a load waits for, for as long as they like.
		std::array const buttons{SCALE_MODE, CROSS_SCREEN_EDIT, AFFECT_ENTIRE, SHIFT, RECORD, CLIP_VIEW, SESSION_VIEW, BACK};
		using front_panel::Encoder;
		std::mt19937 random(seed);
		surface::Link link;
		front_panel::FrontPanel& panel = link.panel();
		auto const wait = [&random](int milliseconds) {
			std::this_thread::sleep_for(std::chrono::milliseconds(random() % milliseconds));
		};
		// What the panel can't send yet goes later, in order: allSent_ once a call behind all of it was made.
		int asked = 0;
		int sent = 0;
		auto const pump = [&](bool more) {
			if (more) {
				allSent_ = false;
				panel.inTurn([&sent, now = ++asked] { sent = now; });
			}
			link.pump();
			allSent_ = sent == asked;
		};
		using Control = std::variant<Button, Pad>;
		std::vector<Control> held;
		auto const release = [&](Control const& what) {
			doings.add("let go " + std::visit([](auto const& control) { return nameOf(control); }, what));
			std::visit([&panel](auto const& control) { panel.release(control); }, what);
			pump(true);
		};
		auto const press = [&](Control const& what) {
			if (std::ranges::find(held, what) != held.end()) {
				return;
			}
			doings.add("press " + std::visit([](auto const& control) { return nameOf(control); }, what));
			std::visit([&panel](auto const& control) { panel.press(control); }, what);
			pump(true);
			wait(8);
			if (random() % 4 == 0 && held.size() < 3) {
				held.push_back(what); // for a while, others meanwhile
			}
			else {
				release(what);
			}
		};
		auto const letGo = [&] {
			for (Control const& what : held) {
				release(what);
			}
			if (!held.empty()) {
				panel.nothingHeld();
				pump(true);
			}
			held.clear();
		};
		auto const button = [](deluge::hid::Button which) {
			int const led = int(which) - 2 * front_panel::kLedColumns * front_panel::kRows;
			return Button{led % front_panel::kLedColumns, led / front_panel::kLedColumns};
		};
		// Waits for that to be up, or no more, at most this long; not once asked to pause.
		auto const until = [&](Up what, bool there, int milliseconds) {
			for (int i = 0; i < milliseconds / 5 && !paused_ && !stop_; i++) {
				if ((up == what) == there && allSent_) {
					return true;
				}
				pump(false);
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			return false;
		};
		auto const tap = [&](auto const which) {
			doings.add("tap " + nameOf(which));
			panel.press(which);
			pump(true);
			wait(20);
			release(which);
		};
		// A kit's row gets another preset (its audition pad and Synth) or sample (and Kit), or its track another kit (Load and
		// Kit): the browser, a few turns of the select knob, Load. The pad may stay held till it is done. Or Back.
		auto const changeAKitsSound = [&] {
			letGo();
			if (!until(Up::kitsRows, true, 100)) {
				return;
			}
			int const what = int(random() % 3);
			Control const first = what == 2 ? Control{button(LOAD)} : Control{Pad{front_panel::kColumns - 1, int(random() % 3)}};
			Button const second = button(what == 0 ? SYNTH : KIT);
			doings.add("another sound: press " + std::visit([](auto const& control) { return nameOf(control); }, first) + ", then "
			           + nameOf(second));
			std::visit([&panel](auto const& control) { panel.press(control); }, first);
			pump(true);
			wait(60);
			panel.press(second);
			pump(true);
			Up const browser = what == 1 ? Up::samples : Up::presets;
			bool const there = until(browser, true, 600);
			release(second);
			bool const heldOn = there && what != 2 && random() % 2 != 0;
			if (!heldOn) {
				release(first);
			}
			if (there) {
				newSounds[what]++;
				for (int i = 1 + int(random() % 3); i > 0 && up == browser && !paused_; i--) {
					panel.turn(Encoder::SELECT, random() % 3 == 0 ? -1 : 1);
					pump(true);
					wait(150);
				}
				if (up == browser) {
					tap(button(random() % 4 != 0 ? LOAD : BACK));
				}
				for (int i = 0; i < 3 && !until(browser, false, 400) && !paused_; i++) {
					tap(button(BACK));
				}
			}
			if (heldOn) {
				release(first);
			}
		};
		while (!stop_) {
			pump(false);
			if (paused_) {
				letGo();
				// The sampler's own recording ends by a press only, and the main loop waits in there for it. Paused with no
				// hand left to press, it recorded until the card was full (seed 55, 2026-12-25).
				if (up == Up::recorder && allSent_) {
					recordingsEnded++;
					tap(button(BACK));
				}
				still_ = true;
				wait(3);
				continue;
			}
			if (!held.empty() && random() % 6 == 0) {
				release(held.back());
				held.pop_back();
			}
			if (!allSent_) { // the firmware reads a byte every 5 ms, and none while it loads
				wait(6);
				continue;
			}
			constexpr std::array kinds{kPads, kButtons, kScroll, kKnobs, kCommands, kKits, kOverdubs};
			int kind = kinds[random() % kinds.size()];
			while ((does_ & kind) == 0 && (does_ & ~kMidi) != 0) {
				kind = kinds[random() % kinds.size()];
			}
			if ((does_ & kind) != 0) {
				events++;
				int const turned = int(random() % 7) - 3;
				bool const one = random() % 2 != 0;
				switch (kind) {
				case kPads:
					press(Pad{int(random() % front_panel::kColumns), int(random() % front_panel::kRows)});
					break;
				case kButtons: {
					int const led = int(buttons[random() % buttons.size()]) - 2 * front_panel::kLedColumns * front_panel::kRows;
					press(Button{led % front_panel::kLedColumns, led / front_panel::kLedColumns});
				}
					break;
				case kScroll:
					panel.turn(one ? Encoder::SCROLL_X : Encoder::SCROLL_Y, turned);
					break;
				case kCommands:
					{
						auto const command = someCommand(random);
						doings.add("command " + std::to_string(command.index()));
						panel.command(command);
					}
					break;
				case kKits:
					if (up == Up::kitsRows) {
						changeAKitsSound();
					}
					else if (random() % 4 == 0) { // to the kit's clip, if a clip's view is up
						static thread_local engine_status::Status status;
						if (auto const kit = engine_status::read(status) ? someSynthTrack(status, random, true) : std::nullopt) {
							panel.command(*kit);
						}
					}
					break;
				case kOverdubs: { // Record held and a clip's row: another take below it, or with a side pad one after another
					letGo();
					Button const record = button(RECORD);
					doings.add("press " + nameOf(record));
					panel.press(record);
					pump(true);
					wait(20);
					tap(Pad{one ? int(random() % 16) : 16 + int(random() % 2), int(random() % front_panel::kRows)});
					release(record);
				}
					break;
				default:
					panel.turn(one ? Encoder::MOD_0 : Encoder::MOD_1, turned);
					break;
				}
				pump(true);
			}
			wait(6);
		}
		letGo();
	}
	/// Any but the touch strip's bend, as the Mix and Device pages and the arrows ask for them. A hosted engine's control is
	/// mostly the current track's, as the status says it, so that it is turned.
	command_path::Command someCommand(std::mt19937& random) {
		using namespace command_path;
		int const window = random() % 4 == 0 ? 8 : 0;
		int const strip = int(random() % 8);
		int const steps = int(random() % 41) - 20;
		static thread_local engine_status::Status status;
		bool const known = engine_status::read(status) && random() % 8 != 0;
		int const track = known ? status.currentTrack : int(random() % 12);
		auto const engine = uint8_t(known ? status.device.engine : random() % 6);
		int which = int(random() % 10);
		int const least = std::min({forEngine[1].load(), forEngine[2].load(), forEngine[3].load(), forEngine[4].load()});
		bool const itsTurn = known && engine != 0 && engine <= 4 && forEngine[engine] <= least + 10;
		if (itsTurn && random() % 4 != 0) { // most of what is asked while an engine has its turn is for its knobs
			which = random() % 4 == 0 ? 5 : 8;
		}
		if (known && (which == 5 || which > 7)) {
			// Each engine its share: with none on the current track, or one turned more than another, another synth track first
			if (!itsTurn) {
				if (auto const other = someSynthTrack(status, random)) {
					return *other;
				}
			}
			forEngine[std::min<size_t>(engine, forEngine.size() - 1)]++;
			forDrums += status.device.kit ? 1 : 0;
		}
		switch (which) {
		case 0:
			return TurnParam{window, strip, Param::volume, steps};
		case 1:
			return TurnParam{window, strip, Param::pan, steps};
		case 2:
			return SelectTrack{window, strip};
		case 3:
			return SwitchTrack{window, strip, random() % 2 != 0 ? SwitchTrack::What::mute : SwitchTrack::What::solo};
		case 4:
			return ScrollBy{random() % 2 != 0 ? Scroll::bar : Scroll::screen, random() % 2 != 0 ? 1 : -1};
		case 5:
			return ResetHosted{.track = track, .engine = engine, .control = strip};
		case 6:
			return NewEdit{};
		case 7:
			return ShiftUsed{};
		default:
			return TurnHosted{.track = track, .engine = engine, .control = strip, .steps = steps};
		}
	}
	/// Selects one of the synth and kit tracks in the Push's reach, if there is any, or only of the kits.
	static std::optional<command_path::SelectTrack> someSynthTrack(engine_status::Status const& status,
	                                                               std::mt19937& random, bool kitsOnly = false) {
		std::vector<int> places;
		for (int column = 0; column < std::min<int>(status.gridCount, engine_status::kMaxTracks); column++) {
			int const place = column - status.gridScroll;
			uint8_t const track = status.grid[column];
			if (place >= 0 && place < 16 && track != engine_status::kNotListed
			    && ((!kitsOnly && status.tracks[track].kind == engine_status::Kind::synth) || status.tracks[track].kind == engine_status::Kind::kit)) {
				places.push_back(place);
			}
		}
		if (places.empty()) {
			return std::nullopt;
		}
		int const place = places[random() % places.size()];
		return command_path::SelectTrack{place / 8 * 8, place % 8};
	}
	int const does_;
	std::atomic<bool> stop_{false};
	std::atomic<bool> paused_{false};
	std::atomic<bool> still_{false};
	std::atomic<bool> allSent_{true};
	std::thread thread_; // last: it uses the others
};

/// A keyboard on the engine's USB port, by MIDI Follow (its channel A): random notes, bends, pressure and knobs, up to 16 messages a
/// read, about 400 a second. On the firmware's thread, which asks for them.
class Keyboard {
public:
	explicit Keyboard(unsigned seed) : random_(seed), followWas_(midiEngine.midiFollowChannelType[0]) {
		midiEngine.midiFollowChannelType[0].channelOrZone = 0;
		midiEngine.midiFollowChannelType[0].cable = nullptr;
		host_usb_midi::attach(0, "Stress keyboard", 0x1234, 0x5678);
		host_usb_midi::setSource(&more, this);
	}
	~Keyboard() {
		host_usb_midi::setSource(nullptr, nullptr);
		host_usb_midi::detach(0);
		midiEngine.midiFollowChannelType[0] = followWas_;
	}
	Keyboard(Keyboard const&) = delete;
	Keyboard& operator=(Keyboard const&) = delete;
	uint64_t messages = 0;

private:
	static size_t more(void* context, int slot, uint8_t* packets, size_t max) {
		auto& self = *static_cast<Keyboard*>(context);
		auto const now = std::chrono::steady_clock::now();
		if (slot != 0 || now < self.next_) {
			return 0;
		}
		self.next_ = now + std::chrono::milliseconds(self.random_() % 40);
		size_t const count = std::min<size_t>(1 + self.random_() % 16, max / 4);
		for (size_t i = 0; i < count; i++) {
			uint8_t const a = self.random_() % 128;
			uint8_t const b = self.random_() % 128;
			std::array<uint8_t, 4> packet{};
			switch (self.random_() % 8) {
			case 0:
			case 1:
			case 2:
				packet = {0x09, 0x90, uint8_t(36 + a % 48), uint8_t(1 + b % 127)};
				break;
			case 3:
			case 4:
				packet = {0x08, 0x80, uint8_t(36 + a % 48), b};
				break;
			case 5:
				packet = {0x0E, 0xE0, a, b};
				break;
			case 6:
				packet = {0x0D, 0xD0, a, 0};
				break;
			default:
				packet = {0x0B, 0xB0, uint8_t(a % 120), b}; // not the channel mode messages
				break;
			}
			std::ranges::copy(packet, packets + 4 * i);
		}
		self.messages += count;
		return 4 * count;
	}
	std::mt19937 random_;
	std::chrono::steady_clock::time_point next_{};
	LearnedMIDI const followWas_;
};

char const* viewName() {
	UI* const view = getRootUI();
	return view == &sessionView             ? "song"
	       : view == &arrangerView          ? "arranger"
	       : view == &instrumentClipView    ? "clip"
	       : view == &audioClipView         ? "audio clip"
	       : view == &automationView        ? "automation"
	       : view == &keyboardScreen        ? "keyboard"
	       : view == nullptr                ? "none"
	                                        : "another";
}
int freeClusters() {
	DWORD clusters = 0;
	FATFS* card = nullptr;
	return f_getfree("", &clusters, &card) == FR_OK ? int(clusters) : -1;
}
int filesIn(char const* folder) {
	DIR directory{};
	FILINFO file{};
	int count = 0;
	if (f_opendir(&directory, folder) == FR_OK) {
		while (f_readdir(&directory, &file) == FR_OK && file.fname[0] != '\0') {
			count++;
		}
		f_closedir(&directory);
	}
	return count;
}
} // namespace

TEST_GROUP(Stress) {
	void teardown() override { host_card::setBeforeOwnTransfer(nullptr); }
};

TEST(Stress, LoadsSavesAndRecordingsUnderARandomHand) {
	int const rounds = fromEnvironment("STRESS_ROUNDS", 0);
	if (rounds == 0 || noRealCard()) {
		return;
	}
	unsigned const seed = fromEnvironment("STRESS_SEED", 1);
	int const slow = fromEnvironment("STRESS_SLOW", 0);
	int const hands = fromEnvironment("STRESS_HANDS", kAll);
	std::mt19937 random(seed);
	sayCrashes();
	// And a freeze of the firmware's, or a failure of the host's.
	auto const failureHook = std::exchange(firmware_host::failureHook, [](char const* message) { bad(message, 0, nullptr); });
	for (char const* folder : {"SYNTHS", "KITS"}) {
		f_mkdir(folder);
	}
	for (int i = 0; i < 3; i++) {
		std::string const text = hostedKitText(i);
		writeCardFile("KITS/HOSTED" + std::to_string(i) + ".XML", text.data(), text.size());
	}
	for (int i = 0; i < 8; i++) {
		putWav("LONG" + std::to_string(i), 5, sine(200 + 40 * i), {.rate = 44100, .bits = 24, .channels = 2});
	}
	for (int v = 0; v < 4; v++) { // the last one records
		std::string const text = songText(v, v == 3);
		writeCardFile("SONGS/ST" + std::to_string(v) + ".XML", text.data(), text.size());
	}
	loadSong("SONGS/ST0.XML");
	printf("the views: song %p, clip %p, automation %p, keyboard %p, audio clip %p, arranger %p, sample browser %p, presets %p, "
	       "sound editor %p\n",
	       (void*)&sessionView, (void*)&instrumentClipView, (void*)&automationView, (void*)&keyboardScreen, (void*)&audioClipView,
	       (void*)&arrangerView, (void*)&sampleBrowser, (void*)&loadInstrumentPresetUI, (void*)&soundEditor);
	bool kitThere = false;
	for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* const clip = currentSong->sessionClips.getClipAtIndex(i);
		if (clip->output->type == OutputType::KIT) {
			auto& rows = static_cast<InstrumentClip*>(clip)->noteRows;
			kitThere = rows.getNumElements() == 2;
			for (int row = 0; row < rows.getNumElements(); row++) {
				Drum* const drum = rows.getElement(row)->drum;
				CHECK(drum != nullptr && drum->type == DrumType::SOUND);
				CHECK(static_cast<SoundDrum*>(drum)->hosted_.kind() != hosted::Kind::NONE);
			}
		}
	}
	CHECK_TEXT(kitThere, "the song's kit of hosted drums");
	cullOneIn = fromEnvironment("STRESS_CULL", 0);
	host_main::setAudioRoutineHooks(&checkSong, &cullNowAndThen);
	SampleRecorder::millisecondsBetweenSaves = fromEnvironment("STRESS_SAVES", 300);
	bool const soundedAtOnce = std::exchange(Voice::soundsAtOnce, true); // as deluq has it by default
	engine_status::install(); // as deluq has them: note repeat's task reads pads too (pic_pads.h)
	note_repeat::install();
	command_path::install();
	auto const culledBefore = AudioEngine::cullCounts;
	CHECK(host_audio::start("null"));
	playbackHandler.setupPlaybackUsingInternalClock();
	host_main::run(0.3);
	static std::atomic<uint64_t> accesses;
	accesses = 0;
	if (slow > 0) {
		host_card::setBeforeOwnTransfer([slow] {
			static thread_local std::mt19937 mine(7);
			accesses++;
			std::this_thread::sleep_for(std::chrono::microseconds(mine() % slow));
		});
	}

	std::map<std::string, std::string> files; // what each file held when it had just been saved
	auto const readBack = [](std::string const& path) {
		std::string text;
		inATask([&] { text = readCardFile(path); });
		return text;
	};
	auto const writeAFile = [&] {
		std::string const path = "SAMPLES/PLAIN" + std::to_string(random() % 5) + ".BIN";
		std::string bytes(1 + random() % 150000, '\0');
		for (char& byte : bytes) {
			byte = char(random());
		}
		inATask([&] { writeCardFile(path, bytes.data(), bytes.size()); });
		CHECK_TEXT(readBack(path) == bytes, path.c_str());
		files[path] = bytes;
	};
	int saves = 0;
	int refused = 0;
	auto const saveTheSong = [&](auto const& fromAView) {
		std::string const name = "SAVE" + std::to_string(random() % 4);
		std::string const path = "SONGS/" + name + ".XML";
		bool saved = false;
		bool overdubs = false;
		if (!fromAView([&] {
			overdubs = currentSong->hasAnyPendingNextOverdubs(); // it won't save then, and says so
			CHECK(openUI(&saveSongUI));
			saveSongUI.enteredText.set(name.c_str());
			saved = saveSongUI.performSave(true);
			if (!saved) {
				saveSongUI.close();
			}
		})) {
			return;
		}
		CHECK_TEXT(saved || overdubs, "a save failed");
		if (!saved) {
			refused++;
			return;
		}
		std::string const text = readBack(path);
		CHECK_TEXT(text.starts_with("<?xml") && text.ends_with("\n</song>\n"), path.c_str());
		files[path] = text;
		saves++;
	};

	int loads = 0;
	int presets = 0;
	int recordings = 0;
	int putOff = 0;
	int stuck = 0;
	uint64_t events = 0;
	std::array<int, 6> forEngine{};
	int forDrums = 0;
	std::array<int, 3> newSounds{};
	int samplersEnded = 0;
	auto const commandsBefore = command_times::times;
	uint64_t messages = 0;
	auto const from = std::chrono::steady_clock::now();
	auto const seconds = [from] {
		return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
	};
	{
		Someone someone(hands, seed + 1);
		auto const keyboard = (hands & kMidi) != 0 ? std::make_unique<Keyboard>(seed + 2) : nullptr;
		// Lets everything go and goes back to a view. What the firmware is in the middle of (an animation, a recording's
		// count-in) ends by itself: it isn't cut short, which nobody at a Deluge could do either.
		auto const rest = [&someone, &stuck] {
			someone.pause();
			do { // until the firmware has read all of it
				host_main::run(0.03);
			} while (!someone.allSent() || serial_ports::picBytesWaiting() > 0);
			// A second of the audio's time, which the firmware's animations go by: in an emulator it is slower than ours.
			uint32_t const since = AudioEngine::audioSampleTimer;
			for (int i = 0; i < 1000 && currentUIMode != UI_MODE_NONE && AudioEngine::audioSampleTimer - since < kSampleRate; i++) {
				host_main::run(0.01);
			}
			if (currentUIMode != UI_MODE_NONE && AudioEngine::audioSampleTimer - since >= kSampleRate) {
				stuck++; // with nothing held for a second: worth a look
				printf("STUCK in UI mode %u, the view under all %s, rows auditioned %d, the last doings before %u:\n",
				       (unsigned)currentUIMode, viewName(), (int)instrumentClipView.getNumNoteRowsAuditioning(),
				       (unsigned)(AudioEngine::audioSampleTimer / 441));
				doings.print();
				std::fflush(stdout);
			}
			while (getCurrentUI() != getRootUI()) {
				getCurrentUI()->close();
			}
		};
		// As at a Deluge, a load or a save begins from a view with nothing held and nothing moving; the hands go on during
		// it. False if they never leave it be.
		auto const fromAView = [&](std::function<void()> const& what) {
			for (int i = 0; i < 100; i++) {
				if (i == 50) {
					rest();
				}
				bool done = false;
				inATask([&] {
					if (currentUIMode == UI_MODE_NONE && getCurrentUI() == getRootUI()) {
						someone.goOn();
						what();
						done = true;
					}
				});
				if (done) {
					return true;
				}
				host_main::run(0.01);
			}
			someone.goOn();
			putOff++;
			return false;
		};
		for (int round = 0; round < rounds; round++) {
			rest();
			checkTracks();
			checkRecordings();
			checkVoices();
			someone.goOn();

			int const step = random() % 8;
			printf("round %d: %d at %.1f s, %d clusters of the card free\n", round, step, seconds(), freeClusters());
			std::fflush(stdout);
			switch (step) {
			case 0:
			case 1: { // a song loaded while this one plays: one of the first ones, or one saved
				std::string path = "SONGS/ST" + std::to_string(random() % 3) + ".XML";
				std::string const saved = "SONGS/SAVE" + std::to_string(random() % 4) + ".XML";
				if (files.contains(saved) && random() % 2 != 0) {
					path = saved;
				}
				loads += fromAView([path] {
					loading = true;
					loadSong(path);
					loading = false;
				}) ? 1 : 0;
				break;
			}
			case 2:
			case 3:
				saveTheSong(fromAView);
				break;
			case 4: { // a synth or a kit read, as the preset browser does, then let go
				bool const kit = random() % 2 != 0;
				inATask([kit] {
					std::string const folder = kit ? "KITS" : "SYNTHS";
					std::string const text =
					    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" + (kit ? kitText() : soundText());
					writeCardFile(folder + "/STRESS.XML", text.data(), text.size());
					FilePointer pointer{};
					CHECK(StorageManager::fileExists((folder + "/STRESS.XML").c_str(), &pointer));
					String name;
					String path;
					name.set("STRESS");
					path.set(folder.c_str());
					Instrument* loaded = nullptr;
					Error const error = StorageManager::loadInstrumentFromFile(
					    currentSong, nullptr, kit ? OutputType::KIT : OutputType::SYNTH, false, &loaded, &pointer, &name,
					    &path);
					CHECK_EQUAL(0, (int)error);
					loaded->loadAllAudioFiles(true);
					currentSong->deleteOutput(loaded);
				});
				presets++;
				break;
			}
			case 5: { // a recording of the mix into an audio clip, and a save and a file written meanwhile
				rest(); // until it records: the clip that does could be moved or gone by then
				playbackHandler.endPlayback();
				playbackHandler.recording = RecordingMode::OFF;
				if (!fromAView([] {
					    loading = true;
					    loadSong("SONGS/ST3.XML");
					    loading = false;
				    })) {
					break;
				}
				rest();
				STRCMP_EQUAL_TEXT("ST3", currentSong->name.get(), "another song was loaded than the one asked for");
				Clip* clip = nullptr; // the empty audio clip
				for (int i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
					Clip* const one = currentSong->sessionClips.getClipAtIndex(i);
					if (one->type == ClipType::AUDIO && static_cast<AudioClip*>(one)->isEmpty()) {
						clip = one;
					}
				}
				CHECK_TEXT(clip != nullptr, "the song loaded has no empty audio clip");
				playbackHandler.recording = RecordingMode::NORMAL;
				playbackHandler.playButtonPressed(0);
				host_main::run(0.1);
				bool const began = AudioEngine::firstRecorder != nullptr;
				someone.goOn();
				writeAFile();
				saveTheSong(fromAView);
				host_main::run(0.5);
				if (currentSong->sessionClips.getIndexForClip(clip) >= 0 && clip->getCurrentlyRecordingLinearly()) {
					session.toggleClipStatus(clip, nullptr, false, 0); // its pad: the recording ends with the bar
				}
				host_main::run(1.5);
				recordings += began ? 1 : 0;
				break;
			}
			default:
				writeAFile();
				break;
			}
			host_main::run(0.02);
			if (!playbackHandler.isEitherClockActive()) {
				playbackHandler.setupPlaybackUsingInternalClock();
			}
		}
		events = someone.events;
		std::ranges::copy(someone.forEngine, forEngine.begin());
		forDrums = someone.forDrums;
		std::ranges::copy(someone.newSounds, newSounds.begin());
		samplersEnded = someone.recordingsEnded;
		messages = keyboard != nullptr ? keyboard->messages : 0;
	}
	host_main::run(0.1);
	int wrong = 0;
	for (auto const& [path, text] : files) {
		std::string const back = readBack(path);
		if (back != text) {
			wrong++;
			printf("%s differs: %zu bytes, was %zu\n", path.c_str(), back.size(), text.size());
		}
	}
	engine_late::Counts late{};
	engine_late::read(late);
	printf("%d rounds in %.1f s: %d songs loaded, %d saved (%d refused, an overdub pending), %d presets, %d recordings (%d "
	       "files in SAMPLES/CLIPS), %d put off (never at rest), %d times stuck in a mode, %llu presses, turns and commands, %llu MIDI messages, %llu slow card accesses, %llu late "
	       "periods, voices culled: %u killed, %u terminated, %u released\n",
	       rounds, seconds(), loads, saves, refused, presets, recordings, filesIn("SAMPLES/CLIPS"), putOff, stuck,
	       (unsigned long long)events, (unsigned long long)messages, (unsigned long long)accesses,
	       (unsigned long long)late.latePeriods, AudioEngine::cullCounts.killed - culledBefore.killed,
	       AudioEngine::cullCounts.terminated - culledBefore.terminated,
	       AudioEngine::cullCounts.released - culledBefore.released);
	printf("commands done:");
	for (size_t i = 0; i < command_times::kWhats; i++) {
		printf(" %s %u,", command_times::nameOf(static_cast<command_times::What>(i)),
		       (unsigned)(command_times::times[i].count - commandsBefore[i].count));
	}
	printf(" hosted controls asked of the current track, by its engine:");
	for (int const count : forEngine) {
		printf(" %d", count);
	}
	printf(", on a drum %d; a kit's row given a preset %d, a sample %d, another kit %d; the sampler's recording ended %d times\n",
	       forDrums, newSounds[0], newSounds[1], newSounds[2], samplersEnded);
	command_path::uninstall();
	note_repeat::uninstall();
	engine_status::uninstall();
	Voice::soundsAtOnce = soundedAtOnce;
	SampleRecorder::millisecondsBetweenSaves = 5000;
	firmware_host::failureHook = failureHook;
	host_main::setAudioRoutineHooks(nullptr, nullptr);
	if (playbackHandler.isEitherClockActive()) {
		playbackHandler.endPlayback();
	}
	playbackHandler.recording = RecordingMode::OFF;
	// A recording under way has no size on the card until it ends: ended here, so the card is checked with every file whole.
	audioRecorder.endRecordingSoon();
	for (int i = 0; i < 1000 && AudioEngine::firstRecorder != nullptr; i++) {
		host_main::run(0.01);
	}
	CHECK_TEXT(AudioEngine::firstRecorder == nullptr, "a recording that never ends");
	host_audio::stop();
	CHECK_EQUAL(0, wrong);
	CHECK_EQUAL(0, currentlyAccessingCard);
	CHECK_FALSE(sdRoutineLock);
}
