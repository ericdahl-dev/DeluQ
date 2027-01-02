// USB MIDI out (Dex exz8vwb8): the USB MIDI ports plugged into the board other than the Push 2's, such as a Blokas
// Midihub's four ports, which the engine sends to as a Deluge sends to the devices on its USB host port. Pure: the
// ports are listed and opened by functions it is given (usb_midi_alsa.cpp: ALSA rawmidi, by name), so the tests give
// their own.
//
// Three sides, three threads, nothing shared but lock-free queues (and, to wake a sleeping thread, a condition):
// - The engine's side, the firmware thread only: send() copies one MIDI message into its port's ring and returns at
//   once (or drops it, if the ring is full); it never touches a port. nextEvent() takes what the writer found or lost,
//   for the engine to attach or detach the port as a hosted USB device.
// - The MIDI writer, on a thread of its own (start()), real-time where allowed: every pumpEverySeconds, on absolute
//   deadlines, it writes what the rings hold to the ports it has, as much as each takes, and gives back a port that has
//   gone. It never waits on anything but its own sleep: no listing, no opening, no closing, no logging. With no port,
//   it sleeps until it is handed one.
// - The port finder, an ordinary thread of its own: every lookEverySeconds it lists the ports, by name, opens the new
//   ones non-blocking and hands them to the writer, asks it for the ones gone from the list (or listed at another
//   address than they were opened at), closes what the writer gives back, and says it all in the log.
// pump() is one turn of both, on the caller's thread, for the tests. At the end, drain() writes out what waits.
//
// Slots: as many as the engine has hosted USB devices. A port plugged back gets its old slot; a new port gets one never
// used, else the slot of the port that went longest ago. Two ports of one name: only the first is used. Of the ports found
// at once, those with an output come first; one with an input alone (a keyboard that only sends) is a port all the same.
//
// Notes left sounding, as far as all notes off (CC123) can stop them (a synth that ignores CC123 keeps them):
// - A port found (at the start, or plugged back) gets CC123 on all 16 channels before anything else.
// - A port that goes forgets which notes were held on it: nothing more is sent to it.
// - A note off (or CC123, CC120) dropped for a full ring leaves its channel owed CC123, sent before anything else as
//   soon as there is room (sendOwed(), and send()).
// - allNotesOff() (playback stopped) sends CC123 on each channel of each port with a note still held.
// The engine's side keeps which notes are held, from what it sends.
//
// Shared with USB MIDI in (Dex v6gzc943): the port list, the names, the slots and the found/gone events. The writer
// also reads each port it has (in and out are one port) into the slot's input ring, for the engine's side to take
// (takeInput()). The writer is the input rings' only producer: it reads each port that has something on
// each pass, and once more just before it gives the port back, so what a port sent before it went comes ahead of its
// gone event. Nothing from an earlier connection follows a found one, and a full input ring leaves the rest in the
// port, unread. The finder never reads.
#pragma once
#include "midi_port.h"
#include <array>
#include <atomic>
#include <bitset>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace usb_midi {

/// One rawmidi port, as the system lists it.
struct PortInfo {
	std::string address; ///< Where to open it, e.g. "hw:1,0,2". Changes when the card's number does: not a name.
	std::string name;    ///< Its subdevice's name, e.g. "Midihub MH-24V00BD C": stable across replugs and renumbering
	std::string usbId;   ///< The card's USB "vendor:product", e.g. "16d0:0c9c"; empty if it isn't a USB device
	int subdevice = 0;   ///< Its number on the card's rawmidi device
	bool hasOutput = true; ///< False for a device that only sends (some keyboards, pedals): read, and played to in vain
};

/// Whether a port is one of the Push 2's (its Live Port or its User Port), which the surface runner has, not this.
bool isPush2(std::string_view name);
/// Whether a listed port is one for USB MIDI out: a USB device's, not the Push 2's.
bool wanted(PortInfo const& port);
/// The vendor and product IDs the engine knows a port by, with its name (MIDIDeviceManager: a hosted device is looked
/// up by name, then by these, and renamed if found by these). Each port needs IDs of its own, or the engine would take
/// port B for port A renamed, and a device's own product ID doesn't tell its ports apart (nor does its subdevice
/// number, as each of a card's rawmidi devices numbers its own from 0). So: the device's own vendor ID (0 for a port of
/// no USB device known), and a product ID from the port's name, so that only the name ever matches.
std::pair<uint16_t, uint16_t> engineIds(PortInfo const& port);
/// The device's real USB product ID, by which the engine recognizes the few controllers it has code for (a Launch
/// Control XL, a LUMI Keys), for the device's first port; 0 for its other ports and for a port of no USB device known.
/// host_usb_midi::attach() says when the engine gets it in place of the one from the name.
uint16_t usbProductId(PortInfo const& port);

/// As many ports as the engine has hosted USB device slots (MAX_NUM_USB_MIDI_DEVICES).
constexpr int kSlots = 6;
/// Bytes waiting for one port, between the engine and the writer.
constexpr size_t kRingBytes = 4096;

/// What the writer tells the engine's side.
struct Event {
	enum class Kind : uint8_t {
		found, ///< A port opened in this slot: attach it
		gone,  ///< The port in this slot went: detach it
	};
	Kind kind = Kind::found;
	int slot = 0;
	char name[64] = {};
	uint16_t vendorId = 0;
	uint16_t productId = 0;    ///< From the port's name (engineIds())
	uint16_t usbProductId = 0; ///< The device's own (usbProductId())
};

/// A ring of bytes with one writer thread and one reader thread, lock-free.
template <typename T, size_t N>
class Spsc {
	static_assert((N & (N - 1)) == 0, "N must be a power of 2");

public:
	/// The writer's: whether all of these fit, then they are put in, all of them; else none.
	bool push(std::span<T const> items) {
		uint32_t const w = write_.load(std::memory_order_relaxed);
		uint32_t const r = read_.load(std::memory_order_acquire);
		if (N - (w - r) < items.size()) {
			return false;
		}
		for (size_t i = 0; i < items.size(); i++) {
			buffer_[(w + i) & (N - 1)] = items[i];
		}
		write_.store(w + uint32_t(items.size()), std::memory_order_release);
		return true;
	}
	/// The writer's: one item, then these, all of them if they fit, else none.
	bool push(T head, std::span<T const> items) {
		uint32_t const w = write_.load(std::memory_order_relaxed);
		uint32_t const r = read_.load(std::memory_order_acquire);
		if (N - (w - r) < 1 + items.size()) {
			return false;
		}
		buffer_[w & (N - 1)] = head;
		for (size_t i = 0; i < items.size(); i++) {
			buffer_[(w + 1 + i) & (N - 1)] = items[i];
		}
		write_.store(w + 1 + uint32_t(items.size()), std::memory_order_release);
		return true;
	}
	/// The reader's: how many items wait.
	size_t size() const {
		return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_relaxed);
	}
	/// The reader's: the item n places in. n < size().
	T const& peek(size_t n) const { return buffer_[(read_.load(std::memory_order_relaxed) + n) & (N - 1)]; }
	/// The reader's: n items taken out.
	void drop(size_t n) { read_.store(read_.load(std::memory_order_relaxed) + uint32_t(n), std::memory_order_release); }
	/// The reader's: everything waiting taken out.
	void clear() { read_.store(write_.load(std::memory_order_acquire), std::memory_order_release); }

private:
	std::array<T, N> buffer_{};
	std::atomic<uint32_t> write_{0};
	std::atomic<uint32_t> read_{0};
};

class Out {
public:
	struct Options {
		/// Every rawmidi port there now. Called on the finder's thread.
		std::function<std::vector<PortInfo>()> list;
		/// The port opened non-blocking, or null if it won't open (said once in the log). Called on the finder's
		/// thread, which also closes it (destroys it) once the writer gives it back.
		std::function<std::unique_ptr<surface::MidiPort>(PortInfo const&)> open;
		/// Where its log lines go (none: stdout).
		std::function<void(std::string const&)> log;
		/// How often the ports are listed again: new ones are opened, and open ones not listed any more are let go.
		double lookEverySeconds = 1.0;
		/// Called on the writer's thread as it starts and about every lookEverySeconds after, to make it real-time or
		/// ordinary as the host has it now: whether it is real-time; how says what it got, or why not. Each change is
		/// logged once. None: the thread stays as it started.
		std::function<bool(std::string& how)> realtime;
		/// How often the writer's thread pumps: on deadlines this far apart, kept to whatever a pass takes. Half a
		/// millisecond, as often as the engine's MIDI/gate timer sends.
		double pumpEverySeconds = 0.0005;
	};
	explicit Out(Options options);
	~Out(); ///< As stop()
	Out(Out const&) = delete;
	Out& operator=(Out const&) = delete;

	// The engine's side: the firmware thread only. Never waits, never calls a port.

	/// Copies one MIDI message (or a piece of sysex) for the port in this slot: whether there was room. A slot with no
	/// port attached on the engine's side takes nothing.
	bool send(int slot, std::span<uint8_t const> message);
	/// The writer's next event, if any. A port found is attached from here on: what is sent to it after this call
	/// reaches it. A port gone forgets its held notes.
	bool nextEvent(Event& event);
	/// What a full ring made each attached port owed, sent if there is room now: all notes off (CC123) on each channel
	/// whose note off (or all notes off) was dropped. send() sends it first too.
	void sendOwed();
	/// CC123 on each channel with a note held, on each attached port; those notes are then forgotten.
	void allNotesOff();
	/// Whether a note is held on this port's channel, from what was sent (for the tests).
	bool held(int slot, uint8_t channel, uint8_t note) const;
	/// USB MIDI in: bytes the port in this slot sent, in order, at most into.size(): how many, 0 if none wait. From the
	/// found event taken by nextEvent() on, the port's bytes since it opened; after its gone event, those it sent
	/// before it went; none before the slot's first found event.
	size_t takeInput(int slot, std::span<uint8_t> into);

	// The writer's and the finder's sides: their threads only (start()), or a test's (pump()).

	/// One turn of both, on this thread: the ports looked for if it is time (now, in seconds), then what waits written,
	/// as much as each port takes, and a port that has gone closed; looked for again at once if one was found stale.
	void pump(double now);
	/// The writer and the finder on threads of their own, until stop().
	void start();
	void stop();
	/// After stop(), at the end: what waits written out, the ports not looked for again, until every port has taken it
	/// all and sent it (outputEmpty()), or boundSeconds have gone. On the thread that stopped the writer.
	void drain(double boundSeconds);
	/// What the writer's thread was last, "real-time (...)" or "ordinary (...)" (empty: never asked). After stop().
	std::string writerPolicy() const { return writerPolicy_; }

	struct Stats {
		std::atomic<uint64_t> dropped{0};   ///< Messages the engine's side dropped, a ring being full
		std::atomic<uint64_t> found{0};     ///< Ports opened
		std::atomic<uint64_t> gone{0};      ///< Ports that went
		std::atomic<uint64_t> passes{0};    ///< The writer's passes
		std::atomic<uint64_t> inBytes{0};   ///< Bytes read from the ports (USB MIDI in)
	};
	static_assert(std::atomic<uint64_t>::is_always_lock_free, "the engine's side counts without a lock");
	Stats const& stats() const { return stats_; }

private:
	/// A record in a port's ring: a header byte, then that many bytes; header 0 marks where the engine attached the
	/// port (bytes before it were for an earlier connection, and are dropped).
	static constexpr uint8_t kAttached = 0;

	struct Writer { ///< The writer's own, per slot
		surface::MidiPort* port = nullptr; ///< Its own while it has it; the finder made it and destroys it
		char name[64] = {};
		uint16_t vendorId = 0;
		uint16_t productId = 0;
		uint16_t usbProductId = 0;
		bool attached = false;        ///< The engine's attach marker read since the port opened
		std::vector<uint8_t> pending; ///< Bytes taken from the ring (or the CC123s) the port hasn't taken yet; reserved
		bool inMarkerWaiting = false;  ///< The input ring had no room for this connection's start yet
	};
	struct Finder { ///< The finder's own, per slot
		std::string name;      ///< The port's name, or the last one's: the slot is its while no other needs it
		std::string address;   ///< Where it was opened: listed at another, the port open here is stale
		bool open = false;     ///< Handed to the writer, not given back yet
		bool closing = false;  ///< The writer asked for it back
		uint64_t closedAt = 0; ///< When it was given back, in closes counted: the oldest is the first to be given away
	};
	/// Finder to writer: a port to take (port set), or one to give back (port null).
	struct Handoff {
		int slot = 0;
		surface::MidiPort* port = nullptr;
		char name[64] = {};
		uint16_t vendorId = 0;
		uint16_t productId = 0;
		uint16_t usbProductId = 0;
	};
	/// Writer to finder: a port given back, to close.
	struct Returned {
		int slot = 0;
		surface::MidiPort* port = nullptr;
	};
	/// Writer to finder: a line for the log.
	struct Notice {
		char text[160] = {};
	};
	struct Engine { ///< The engine's side's own, per slot
		bool attached = false;
		bool markerWaiting = false; ///< The attach marker found no room in the ring yet
		std::array<std::bitset<128>, 16> held{};
		std::bitset<16> owed; ///< Channels owed CC123: a message letting notes go was dropped, the ring being full
		/// The input ring as the engine's side reads it: nothing (no found event yet), a found connection's start being
		/// looked for (what comes before it is an earlier connection's), or a connection's bytes, up to the next start.
		enum class In : uint8_t { none, seeking, reading } in = In::none;
		size_t inOffset = 0; ///< Bytes of the input ring's first record already taken
	};

	// The finder's.
	void look();
	bool takeBack(); ///< The ports the writer gave back closed, and its notices said: whether one was asked for
	void say(std::string const& line) const;
	void finderLoop();
	// The writer's.
	void writerPass();
	void takeHandoffs();
	void writeOut(int slot);
	/// The slots whose port to read in this pass: those with something to read, asked with one poll() that doesn't wait, as
	/// reading each idle port at each pass is a system call a port, thousands a second.
	std::bitset<kSlots> portsToRead() const;
	void readIn(int slot); ///< USB MIDI in: what the port sent, into its input ring, as much as there is room for now
	void giveBack(int slot);
	void notice(std::string const& line);
	void tell(Event const& event);
	void checkRealtime();
	bool idle() const;
	void writerLoop();
	void wakeFinder();
	bool pushRecord(int slot, uint8_t header, std::span<uint8_t const> bytes);
	bool sendOwed(int slot); ///< Whether nothing is owed now (the attach marker included)

	Options options_;
	std::array<Spsc<uint8_t, kRingBytes>, kSlots> rings_;
	/// USB MIDI in, per slot, the writer to the engine's side: records of a length byte and that many bytes; length 0
	/// marks where a connection starts.
	std::array<Spsc<uint8_t, kRingBytes>, kSlots> inRings_;
	Spsc<Event, 32> events_;
	static constexpr size_t kQueue = 16;
	static_assert(kQueue >= 2 * kSlots, "a port's handoff and give-back always fit");
	Spsc<Handoff, kQueue> handoffs_;
	Spsc<Returned, kQueue> returned_;
	Spsc<Notice, kQueue> notices_;
	std::array<Writer, kSlots> writers_;
	std::array<Finder, kSlots> finders_;
	std::array<Engine, kSlots> engine_;
	std::vector<Event> backlog_;      ///< The writer's: events the engine's side had no room for yet; reserved
	std::set<std::string> unslotted_; ///< Ports left out for want of a slot, said once
	std::set<std::string> unopened_;  ///< Ports that wouldn't open, said once until they do
	std::set<std::string> twins_;     ///< Second ports of a name in use ("name address"), said once
	uint64_t closes_ = 0;
	double lookAt_ = 0;
	bool looked_ = false;
	int realtime_ = -1;         ///< The writer's: what Options::realtime last said (-1: not asked yet)
	std::string writerPolicy_;  ///< The writer's
	Stats stats_;
	std::thread writer_;
	std::thread finder_;
	std::atomic<bool> stopping_{false};
	std::mutex wake_; ///< Only for a thread to sleep on until woken: the writer takes it only to sleep, with no port
	std::atomic<bool> writerAsked_{false}; ///< The writer's first real-time ask done: start() waits for it
	std::condition_variable wakeWriter_;
	std::condition_variable wakeFinder_;
};

} // namespace usb_midi
