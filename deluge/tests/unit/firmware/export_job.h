// An export started from the instrument (Dex 6fqh5r4o; the page: surface/push_export_page.h): it runs the exporter
// (deluq-bounce --tracks --clips --progress) as a process of its own, on a thread of its own, and says how far it is.
//
// - The exports folder never holds half an export under a name: the exporter writes a hidden folder (export_files.h). What a
//   power cut left of one, and of its copy of the card, is cleared when the job is made, which is when the engine starts.
// - Room: Limits::reserve bytes of the disk always stay free. An export that would take them is ended, and nothing is kept.
// - Any end but a finished one leaves nothing: canceled, failed, killed.
//
// start(), cancel(), watchRoom() and look() never wait, for the firmware's thread; one thread calls them. All else is on the
// job's thread, at the lowest priority, and the exporter inherits that. No firmware: tests give it a stand-in exporter.
#pragma once
#include "export_lines.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <semaphore>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace export_job {
using export_lines::Kind;
using export_lines::Step;
using export_lines::Thing;

struct Places {
	std::string exporter; ///< deluq-bounce
	std::string card;     ///< The card's image, which is only read
	std::string exports;  ///< Where the finished folders go; made if it isn't there, in a folder that is
	std::string temp;     ///< For the exporter's copy of the card
};

struct Limits {
	uint64_t reserve = 200'000'000; ///< Bytes that stay free
	std::chrono::milliseconds still{30'000};  ///< Nothing has moved for so long: State::still
	std::chrono::milliseconds dead{300'000};  ///< And then it has failed
	std::chrono::milliseconds grace{10'000};  ///< From being asked to end to being killed
	std::chrono::milliseconds look{100};      ///< How often it looks after the exporter and cancel()
	std::chrono::milliseconds roomEvery{5'000}; ///< How often free room is read while it is watched
	/// The processors the exporter's process may run on. Empty: those of whoever made the job, where the job's own thread always
	/// stays: board-tuning.sh has Wi-Fi's on a processor of its own only while no thread of the engine's process may go there.
	std::vector<int> cores;
	/// Free bytes on the disk of this folder, or none if it can't be told. Null: the file system's.
	std::function<std::optional<uint64_t>(std::string const& folder)> freeBytes;
	/// Told on the job's thread that an export has ended, however it did: the disk's free room is another. Null: nobody is.
	std::function<void()> ended;
};

/// What the full-length files are of. What the song doesn't have fails the export.
enum class Of : uint8_t { arrangement, songView, nothing };

struct Order {
	std::string song;     ///< Its name, for the folder's
	std::string songFile; ///< The song as it is now, a file that stays until the export has ended
	std::string stamp;    ///< The date and time in the folder's name
	Of tracksOf = Of::arrangement;
	double tracksSeconds = 0; ///< Reckoned beforehand, tails counted: sound rendered for the full-length files
	double loopsSeconds = 0;  ///< And for the loops
};

enum class Phase : uint8_t { idle, working, canceling, canceled, done, failed };
enum class Why : uint8_t {
	none,
	full,   ///< The reserve would be touched
	card,   ///< The card's image, or the song in it, can't be read
	share,  ///< The exports folder isn't there, or can't be written
	memory, ///< None for the copy of the card, or for a second engine
	ended,  ///< It ended by itself, or gave no sign of life
};

struct State {
	Phase phase = Phase::idle;
	uint32_t run = 0;          ///< How many have been started
	// Of the export under way, and the last one
	std::string song;
	export_lines::Progress at; ///< The step, and which bar or section
	double done = 0;           ///< 0 to 1: of the sound that will be rendered. It never falls
	std::optional<int> secondsLeft;
	bool still = false;        ///< Nothing has moved for a while
	Why why = Why::none;       ///< It failed
	std::string folder;        ///< Done: its name
	int trackFiles = 0;        ///< Done: as counted in the folder
	int loopFiles = 0;
	uint64_t bytes = 0;
	std::vector<Thing> check;  ///< Done, but these aren't right, in the order of Kind
	/// Done, but the lists or the set couldn't be written: the finished WAVs are there, in a folder whose name ends in INCOMPLETE. Then
	/// check has what is missing.
	bool incomplete = false;
	// At any time
	bool cleared = false;      ///< When the engine started, a half-made export was there, and it is gone
	bool another = false;      ///< While the room is watched: an export that isn't this job's is running
	bool shareFailed = false;  ///< While the room is watched: the exports folder can't be written
	std::optional<uint64_t> spare; ///< While the room is watched: bytes free, less the reserve and, on the same disk, the card's copy
	bool operator==(State const&) const = default;
};

/// The bytes that so many seconds of files take, all of them in one channel, and all in two: which it will be, nobody knows before.
struct Need {
	uint64_t low = 0;
	uint64_t high = 0;
	bool operator==(Need const&) const = default;
};
Need need(double fileSeconds);

/// Time left, from the speed so far: none until 5 s into the rendering, renewed once a second, and never more minutes than it said
/// before, unless it stays more for 10 s.
class TimeLeft {
public:
	std::optional<int> after(double seconds, double doneFrames, double totalFrames);

private:
	std::optional<int> said_;
	double saidAt_ = 0;
	double moreSince_ = -1;
};

class ExportJob {
public:
	explicit ExportJob(Places places, Limits limits = {});
	/// Ends an export under way first, as cancel() does.
	~ExportJob();
	ExportJob(ExportJob const&) = delete;
	ExportJob& operator=(ExportJob const&) = delete;

	/// False while one is under way.
	bool start(Order const& order);
	void cancel();
	/// The room and other exports are looked after as long as this is on.
	void watchRoom(bool on);
	/// Copies the state if it has changed. False: nothing new, or it is being written just now.
	bool look(State& state);

private:
	void work();
	std::pair<Phase, Why> run(); ///< The export in order_, from start to end
	void readRoom();
	void change(std::function<void(State&)> const& how);

	Places const places_;
	Limits const limits_;
	std::counting_semaphore<> wake_{0};
	std::atomic<bool> quit_{false};
	std::atomic<bool> busy_{false}; ///< order_ is the job's thread's
	std::atomic<bool> cancel_{false};
	std::atomic<bool> watch_{false};
	Order order_;
	std::mutex lock_; ///< Of state_ and changed_; look() only tries it
	State state_;
	bool changed_ = true;
	std::thread thread_;
};

} // namespace export_job
