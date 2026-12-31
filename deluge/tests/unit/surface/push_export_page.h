// The export page on the Push 2 (the design: docs/ux/push-export-page.md): it asks once, shows how far the export is, and stays at
// the end until it is closed. Pure, no I/O: see() has what the engine says of the song and the export (export_job.h), the controls
// come in with the time, take() has what the engine is asked to do, and page() is the display, which render() draws.
// surface_core.h opens it and hands it the controls; push_session.h has what the engine says for it.
#pragma once
#include "export_job.h"
#include "push_page.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace surface::export_page {

/// Said once after a power cut in an export: on this page, and before that by a banner on the Push.
constexpr char const* kCutOff = "THE LAST EXPORT WAS CUT OFF AND CLEARED";

/// The full-length files: of what.
enum class Tracks : uint8_t { arrangement, songView, none };

struct Cost {
	export_job::Need need;
	double rendered = 0; ///< Seconds of sound to render for it, tails and the loops' rounds counted
	bool operator==(Cost const&) const = default;
};
struct Choice {
	Tracks tracks = Tracks::none;
	double bars = 0;
	int seconds = 0;
	std::optional<Cost> cost; ///< None while it is worked out
	bool operator==(Choice const&) const = default;
};

/// What the engine says of the song.
struct Song {
	bool loaded = false;
	std::string name;       ///< Empty: it has none yet
	bool playing = false;
	bool recording = false; ///< Record is on, or a clip is being recorded
	bool take = false;      ///< A WAV take runs
	bool engineExports = false; ///< The firmware's own export runs
	bool loading = false;   ///< A song loads, or waits for the loop's end
	int clips = 0;          ///< Of the song view, with a sound
	/// In the order they are turned through: those the song has. None: it has nothing to export.
	std::vector<Choice> choices;
	bool operator==(Song const&) const = default;
};

struct Command {
	enum class Kind : uint8_t { start, cancel, close } kind = Kind::close;
	Tracks tracks = Tracks::none; ///< start
	bool saidStop = false;        ///< start: the key said that it stops the song. Else nothing starts if the song plays: refused()
	bool operator==(Command const&) const = default;
};

// --- The display ---
struct Words {
	int x = 0, y = 0, w = 0; ///< w: centered in it; 0: from x
	int scale = 2;
	uint16_t color = 0;
	std::string text;
	bool operator==(Words const&) const = default;
};
struct Cell {
	std::string name, value, line;
	int choices = 0, at = 0; ///< With choices an encoder turns it
	bool touched = false;
	bool alarm = false;      ///< Black on red
	uint16_t valueColor = push_page::color::white;
	uint16_t lineColor = push_page::color::text;
	bool operator==(Cell const&) const = default;
};
struct Key {
	std::string words;
	std::string over; ///< What it does
	uint16_t overColor = push_page::color::text;
	bool chosen = false; ///< A press of Master presses it
	bool operator==(Key const&) const = default;
};
struct Step {
	std::string line;
	bool now = false;
	bool operator==(Step const&) const = default;
};
struct Page {
	std::string title;
	uint16_t titleColor = push_page::color::white;
	bool titleOnRed = false;
	std::string right; ///< At the title's right
	int rightScale = 2;
	std::vector<Cell> cells;
	std::vector<Words> words;
	std::vector<Step> steps;      ///< With the bar over them
	double done = 0;
	bool barDim = false;
	std::array<std::optional<Key>, 3> keys; ///< Each over two of the lower buttons: 1 and 2, 4 and 5, 7 and 8
	bool operator==(Page const&) const = default;
};
void render(Page const& page, push_page::Pixels pixels);

/// The page's state. One thread's.
class ExportPage {
public:
	/// Keys and Master's press do nothing for this long after what a key says has changed.
	static constexpr double kGuardSeconds = 0.4;
	/// Master doesn't turn after the page has opened until it is let go, or has rested this long.
	static constexpr double kRestSeconds = 0.3;
	/// A start after which no export has begun for this long has come to nothing, whoever should have said so with refused(): the
	/// Push is held while it works, and mustn't be for good. The song is written aside in that time.
	static constexpr double kBeginSeconds = 15;

	void open(double now);
	[[nodiscard]] bool isOpen() const { return open_; }
	void see(Song const& song, export_job::State const& job, double now);

	void lowerButton(int button, double now); ///< 0 to 7, pressed
	void master(double now);                  ///< Pressed
	void turnMaster(int steps, double now);   ///< In choices
	void letGoOfMaster() { rested_ = true; }
	void undo(double now);
	void turn(int encoder, int steps, double now);
	void touch(int encoder, bool touched);
	/// A button that leaves the page and does what it does (Session, Clip, Note, Mix, Device), or Play at the end. False: it does nothing here.
	bool leave();
	/// Nothing started: the song had begun meanwhile, or it was canceled before the export began.
	void refused(double now);

	/// What the engine is to do, once.
	std::optional<Command> take();
	[[nodiscard]] Page page() const;
	/// An export is under way: the Push is held, and all but cancel does nothing.
	[[nodiscard]] bool working() const { return open_ && at_ == At::working; }
	/// It shows how an export ended, until it is closed: Play closes it there.
	[[nodiscard]] bool atTheEnd() const { return open_ && (at_ == At::done || at_ == At::failed); }
	/// The lights of the lower buttons, as CC values.
	[[nodiscard]] std::array<uint8_t, 8> lights() const;

private:
	enum class At : uint8_t { ready, working, done, failed };
	enum class Notice : uint8_t { none, canceled, cutOff };

	[[nodiscard]] Choice const* choice(Tracks tracks) const;
	[[nodiscard]] bool fits(Choice const* choice) const;
	[[nodiscard]] char const* blocked() const;
	[[nodiscard]] Page ready() const;
	[[nodiscard]] Page atWork() const;
	[[nodiscard]] Page done() const;
	[[nodiscard]] Page failed() const;
	void press(int key, double now);
	void go(At at, double now);
	void changed(double now);
	void settle();

	bool open_ = false;
	At at_ = At::ready;
	Song song_;
	export_job::State job_;
	Tracks tracks_ = Tracks::none;
	Notice notice_ = Notice::none;
	bool cutOffTold_ = false;
	uint32_t runBefore_ = 0; ///< The export that was the last when this one was started
	int chosen_ = 2;         ///< The key that Master is on
	bool settled_ = false;   ///< The room has been known since the page opened, so Master's place is the player's
	bool rested_ = false;
	double turnedAt_ = 0;
	double startedAt_ = 0;   ///< When the start was given out
	double guardUntil_ = 0;
	bool touched_ = false;
	size_t first_ = 0;       ///< Of the list of things to check
	std::array<std::string, 3> said_; ///< The keys' words, to see that they changed
	std::optional<Command> command_;
};

} // namespace surface::export_page
