#include "usb_midi_out.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <poll.h>

namespace usb_midi {
namespace {
/// Sleeps until then, on the monotonic clock, by its absolute time (Linux: clock_nanosleep TIMER_ABSTIME on
/// CLOCK_MONOTONIC, steady_clock's own clock).
void sleepUntil(std::chrono::steady_clock::time_point then) {
#ifdef __linux__
	auto const ns = std::chrono::duration_cast<std::chrono::nanoseconds>(then.time_since_epoch()).count();
	timespec const at{.tv_sec = time_t(ns / 1'000'000'000), .tv_nsec = long(ns % 1'000'000'000)};
	int error = 0;
	while ((error = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, nullptr)) == EINTR) {
	}
	if (error != 0) { // never expected: sleep as the library does, rather than not at all
		std::this_thread::sleep_until(then);
	}
#else
	std::this_thread::sleep_until(then);
#endif
}
} // namespace

bool isPush2(std::string_view name) {
	return name.find("Push 2") != std::string_view::npos;
}

bool wanted(PortInfo const& port) {
	return !port.usbId.empty() && !isPush2(port.name);
}

std::pair<uint16_t, uint16_t> engineIds(PortInfo const& port) {
	unsigned vendor = 0;
	unsigned product = 0;
	if (std::sscanf(port.usbId.c_str(), "%x:%x", &vendor, &product) != 2) {
		vendor = 0;
	}
	uint16_t hash = 0x811C; // FNV-1a, folded to 16 bits; never 0
	for (char c : port.name) {
		hash = uint16_t((hash ^ uint8_t(c)) * 0x0193);
	}
	return {uint16_t(vendor), hash == 0 ? uint16_t(1) : hash};
}

uint16_t usbProductId(PortInfo const& port) {
	unsigned vendor = 0;
	unsigned product = 0;
	int card = 0;
	int device = 0;
	int subdevice = 0;
	if (std::sscanf(port.usbId.c_str(), "%x:%x", &vendor, &product) != 2
	    || std::sscanf(port.address.c_str(), "hw:%d,%d,%d", &card, &device, &subdevice) != 3) {
		return 0;
	}
	return device == 0 && subdevice == 0 ? uint16_t(product) : uint16_t(0);
}

Out::Out(Options options) : options_(std::move(options)) {
	// Reserved here, so the writer's thread doesn't allocate as it writes: a port's pending bytes are at most its
	// ring's and the CC123s.
	for (Writer& writer : writers_) {
		writer.pending.reserve(kRingBytes + 16 * 3);
	}
	backlog_.reserve(64);
}

Out::~Out() {
	stop();
	takeBack();
	while (handoffs_.size() > 0) { // handed over and never taken
		delete handoffs_.peek(0).port;
		handoffs_.drop(1);
	}
	for (Writer& writer : writers_) {
		delete writer.port;
		writer.port = nullptr;
	}
}

void Out::say(std::string const& line) const {
	if (options_.log) {
		options_.log(line);
	}
	else {
		std::printf("%s\n", line.c_str());
		std::fflush(stdout);
	}
}

// The engine's side.

bool Out::pushRecord(int slot, uint8_t header, std::span<uint8_t const> bytes) {
	return rings_[slot].push(header, bytes);
}

namespace {
/// Whether a message lets a note go (note off, note on at velocity 0) or all of a channel's (CC123, CC120).
bool letsGo(std::span<uint8_t const> message) {
	if (message.size() != 3) {
		return false;
	}
	uint8_t const status = message[0] & 0xF0;
	return status == 0x80 || (status == 0x90 && message[2] == 0)
	       || (status == 0xB0 && (message[1] == 123 || message[1] == 120));
}
} // namespace

bool Out::sendOwed(int slot) {
	Engine& engine = engine_[slot];
	if (engine.markerWaiting) {
		if (!pushRecord(slot, kAttached, {})) {
			return false;
		}
		engine.markerWaiting = false;
	}
	for (uint8_t channel = 0; channel < 16 && engine.owed.any(); channel++) {
		if (engine.owed.test(channel)) {
			uint8_t const cc[] = {uint8_t(0xB0 | channel), 123, 0};
			if (!pushRecord(slot, sizeof(cc), cc)) {
				return false;
			}
			engine.owed.reset(channel);
			engine.held[channel].reset();
		}
	}
	return true;
}

void Out::sendOwed() {
	for (int slot = 0; slot < kSlots; slot++) {
		if (engine_[slot].attached) {
			sendOwed(slot);
		}
	}
}

bool Out::send(int slot, std::span<uint8_t const> message) {
	if (slot < 0 || slot >= kSlots || !engine_[slot].attached || message.empty() || message.size() > 255) {
		return false;
	}
	// What is owed goes first; until it has gone, nothing goes after it.
	if (!sendOwed(slot) || !pushRecord(slot, uint8_t(message.size()), message)) {
		stats_.dropped.fetch_add(1, std::memory_order_relaxed);
		if (letsGo(message)) {
			engine_[slot].owed.set(message[0] & 0x0F); // its notes let go by all notes off, when there is room
		}
		return false;
	}
	// Which notes are held: note on (velocity above 0) holds one, note off or velocity 0 lets it go, all notes off
	// (CC123) or all sound off (CC120) lets the channel's go.
	if (message.size() == 3) {
		uint8_t const status = message[0] & 0xF0;
		auto& held = engine_[slot].held[message[0] & 0x0F];
		if (status == 0x90 && message[2] > 0) {
			held.set(message[1] & 0x7F);
		}
		else if (status == 0x80 || status == 0x90) {
			held.reset(message[1] & 0x7F);
		}
		else if (status == 0xB0 && (message[1] == 123 || message[1] == 120)) {
			held.reset();
		}
	}
	return true;
}

bool Out::nextEvent(Event& event) {
	if (events_.size() == 0) {
		return false;
	}
	event = events_.peek(0);
	events_.drop(1);
	Engine& engine = engine_[event.slot];
	for (auto& channel : engine.held) {
		channel.reset();
	}
	engine.owed.reset(); // a port found gets all notes off on every channel anyway; one gone gets nothing
	engine.in = event.kind == Event::Kind::found ? Engine::In::seeking : engine.in;
	if (event.kind == Event::Kind::found) {
		// Marks where this connection starts in the ring: the writer drops whatever came before. If bytes for the old
		// connection still fill it, the marker goes ahead of the next message instead.
		engine.markerWaiting = !pushRecord(event.slot, kAttached, {});
		engine.attached = true;
	}
	else {
		engine.attached = false;
	}
	return true;
}

void Out::allNotesOff() {
	for (int slot = 0; slot < kSlots; slot++) {
		if (!engine_[slot].attached) {
			continue;
		}
		for (uint8_t channel = 0; channel < 16; channel++) {
			if (engine_[slot].held[channel].any()) {
				uint8_t const cc[] = {uint8_t(0xB0 | channel), 123, 0};
				send(slot, cc);
			}
		}
	}
}

size_t Out::takeInput(int slot, std::span<uint8_t> into) {
	if (slot < 0 || slot >= kSlots) {
		return 0;
	}
	Engine& engine = engine_[slot];
	auto& ring = inRings_[slot];
	size_t taken = 0;
	while (engine.in != Engine::In::none && ring.size() > 0 && taken < into.size()) {
		uint8_t const length = ring.peek(0);
		if (length == kAttached) { // a connection's start
			if (engine.in == Engine::In::reading) {
				break; // the next connection's: it waits for its found event
			}
			engine.in = Engine::In::reading;
			ring.drop(1);
			continue;
		}
		if (engine.in == Engine::In::seeking) { // an earlier connection's: dropped
			ring.drop(1 + length);
			engine.inOffset = 0;
			continue;
		}
		size_t const n = std::min<size_t>(length - engine.inOffset, into.size() - taken);
		for (size_t i = 0; i < n; i++) {
			into[taken + i] = ring.peek(1 + engine.inOffset + i);
		}
		taken += n;
		engine.inOffset += n;
		if (engine.inOffset == length) {
			ring.drop(1 + length);
			engine.inOffset = 0;
		}
	}
	return taken;
}

bool Out::held(int slot, uint8_t channel, uint8_t note) const {
	return engine_[slot].held[channel & 0x0F].test(note & 0x7F);
}

// The finder's side.

void Out::look() {
	std::vector<PortInfo> there = options_.list ? options_.list() : std::vector<PortInfo>{};
	// Those that can be played to first: they get the slots, and the name where two ports share one.
	std::stable_partition(there.begin(), there.end(), [](PortInfo const& p) { return p.hasOutput; });
	// An open port no longer listed at its address has gone, written to or not: unplugged, or plugged back between two
	// looks at another address (the card renumbered), which leaves the handle open on the old one stale. The writer is
	// asked for it back.
	std::set<std::string> taken; ///< Names with a port open, or opened in this look
	for (int slot = 0; slot < kSlots; slot++) {
		Finder& finder = finders_[slot];
		if (!finder.open || finder.closing) {
			continue;
		}
		if (std::none_of(there.begin(), there.end(), [&](PortInfo const& p) {
			    return p.name == finder.name && p.address == finder.address;
		    })) {
			Handoff const back{.slot = slot};
			finder.closing = handoffs_.push(std::span<Handoff const>(&back, 1)); // else asked again next look
		}
		else {
			taken.insert(finder.name);
		}
	}
	for (PortInfo const& port : there) {
		if (!wanted(port)) {
			continue;
		}
		bool const open = std::any_of(finders_.begin(), finders_.end(), [&](Finder const& f) {
			return f.open && f.name == port.name && (f.closing || f.address == port.address);
		});
		if (open) {
			continue; // open already, or its slot not given back yet
		}
		if (taken.count(port.name) > 0) {
			// Two ports of one name (two devices of one model): the engine knows a port by its name, so only one.
			if (twins_.insert(port.name + " " + port.address).second) {
				say(port.name + ": another port of this name, at " + port.address + ", not used");
			}
			continue;
		}
		// The slot this name had before, else one never used, else the one whose port went longest ago.
		int slot = -1;
		for (int s = 0; s < kSlots && slot < 0; s++) {
			slot = finders_[s].name == port.name && !finders_[s].open ? s : -1;
		}
		for (int s = 0; s < kSlots && slot < 0; s++) {
			slot = finders_[s].name.empty() ? s : -1;
		}
		bool const fresh = slot >= 0;
		for (int s = 0; s < kSlots && !fresh; s++) {
			if (!finders_[s].open && (slot < 0 || finders_[s].closedAt < finders_[slot].closedAt)) {
				slot = s;
			}
		}
		if (slot < 0) {
			if (unslotted_.insert(port.name).second) {
				say(port.name + ": not used (USB MIDI out takes " + std::to_string(kSlots) + " ports)");
			}
			continue;
		}
		std::unique_ptr<surface::MidiPort> opened = options_.open ? options_.open(port) : nullptr;
		if (!opened) {
			// Busy (another program has it) or not allowed: said once, until it opens.
			if (unopened_.insert(port.name).second) {
				char every[32];
				std::snprintf(every, sizeof(every), "%g", options_.lookEverySeconds);
				say(port.name + ": can't open; tried again every " + every + " s");
			}
			continue;
		}
		auto const [vendor, product] = engineIds(port);
		Handoff handoff{.slot = slot, .port = opened.get(), .vendorId = vendor, .productId = product,
		                .usbProductId = usbProductId(port)};
		std::snprintf(handoff.name, sizeof(handoff.name), "%s", port.name.c_str());
		if (!handoffs_.push(std::span<Handoff const>(&handoff, 1))) {
			continue; // the writer has yet to take what it was handed: next look
		}
		opened.release(); // the writer's now, until it gives it back
		unopened_.erase(port.name);
		unslotted_.erase(port.name);
		Finder& finder = finders_[slot];
		finder.open = true;
		finder.closing = false;
		finder.name = port.name;
		finder.address = port.address;
		taken.insert(port.name);
		say(port.name + ": found");
	}
	{
		std::lock_guard const lock(wake_);
	}
	wakeWriter_.notify_one();
}

bool Out::takeBack() {
	bool askedFor = false;
	while (returned_.size() > 0) {
		Returned const back = returned_.peek(0);
		returned_.drop(1);
		Finder& finder = finders_[back.slot];
		askedFor = askedFor || finder.closing;
		finder.open = false;
		finder.closing = false;
		finder.closedAt = ++closes_;
		std::string const why = back.port->whyGone();
		delete back.port; // closed here, not on the writer's thread: closing can wait
		say(finder.name + ": gone" + (why.empty() ? "" : " (" + why + ")"));
	}
	while (notices_.size() > 0) {
		std::string const line = notices_.peek(0).text;
		notices_.drop(1);
		say(line);
	}
	return askedFor;
}

void Out::finderLoop() {
	auto const started = std::chrono::steady_clock::now();
	auto nextLook = started;
	while (!stopping_.load(std::memory_order_acquire)) {
		bool const again = takeBack(); // a stale port given back: its port looked for again at once
		if (again || std::chrono::steady_clock::now() >= nextLook) {
			look();
			nextLook = std::chrono::steady_clock::now()
			           + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
			               std::chrono::duration<double>(options_.lookEverySeconds));
		}
		std::unique_lock lock(wake_);
		wakeFinder_.wait_until(lock, nextLook, [this] {
			return stopping_.load(std::memory_order_acquire) || returned_.size() > 0 || notices_.size() > 0;
		});
	}
}

// The writer's side.

void Out::tell(Event const& event) {
	if (!backlog_.empty() || !events_.push(std::span<Event const>(&event, 1))) {
		backlog_.push_back(event);
	}
}

// Without the lock: this is the writer's thread, which never waits on one in a pass. A wake that comes as the finder
// is about to wait is missed; it then wakes at its next look, a second or less later, to the same effect.
void Out::wakeFinder() {
	wakeFinder_.notify_one();
}

void Out::notice(std::string const& line) {
	Notice note;
	std::snprintf(note.text, sizeof(note.text), "%s", line.c_str());
	notices_.push(std::span<Notice const>(&note, 1)); // full: not said
	wakeFinder();
}

void Out::takeHandoffs() {
	while (handoffs_.size() > 0) {
		Handoff const handoff = handoffs_.peek(0);
		handoffs_.drop(1);
		Writer& writer = writers_[handoff.slot];
		if (handoff.port == nullptr) {
			if (writer.port != nullptr) {
				giveBack(handoff.slot); // asked for back; one already given back (gone) leaves nothing to do
			}
			continue;
		}
		writer.port = handoff.port;
		std::memcpy(writer.name, handoff.name, sizeof(writer.name));
		writer.vendorId = handoff.vendorId;
		writer.productId = handoff.productId;
		writer.usbProductId = handoff.usbProductId;
		writer.attached = false;
		rings_[handoff.slot].clear(); // bytes for an earlier connection: the engine attaches only after the event below
		// USB MIDI in: this connection's start, ahead of anything read from it; if an earlier connection's bytes fill
		// the ring, the port isn't read until there's room for it.
		uint8_t const start = kAttached;
		writer.inMarkerWaiting = !inRings_[handoff.slot].push(std::span<uint8_t const>(&start, 1));
		// All notes off on every channel, before anything else: what was held when it went, or before DeluQ started.
		writer.pending.clear();
		for (uint8_t channel = 0; channel < 16; channel++) {
			writer.pending.insert(writer.pending.end(), {uint8_t(0xB0 | channel), 123, 0});
		}
		stats_.found.fetch_add(1, std::memory_order_relaxed);
		Event event{.kind = Event::Kind::found, .slot = handoff.slot, .vendorId = writer.vendorId,
		            .productId = writer.productId, .usbProductId = writer.usbProductId};
		std::memcpy(event.name, writer.name, sizeof(event.name));
		tell(event);
	}
}

void Out::giveBack(int slot) {
	Writer& writer = writers_[slot];
	// USB MIDI in: what it sent before it went, ahead of its gone event (here, the writer's thread). Nothing is read if this
	// connection's start still waits for room in the input ring (inMarkerWaiting), full of an earlier connection's bytes:
	// the engine's side couldn't tell the two apart, and it has played nothing of this one, so no note of it is held.
	readIn(slot);
	Returned const back{.slot = slot, .port = writer.port};
	returned_.push(std::span<Returned const>(&back, 1)); // always fits: one per slot at most
	writer.port = nullptr;
	writer.pending.clear();
	writer.attached = false;
	stats_.gone.fetch_add(1, std::memory_order_relaxed);
	Event event{.kind = Event::Kind::gone, .slot = slot};
	std::memcpy(event.name, writer.name, sizeof(event.name));
	tell(event);
	wakeFinder();
}

void Out::writerPass() {
	stats_.passes.fetch_add(1, std::memory_order_relaxed);
	takeHandoffs();
	std::bitset<kSlots> const toRead = portsToRead();
	for (int slot = 0; slot < kSlots; slot++) {
		if (writers_[slot].port != nullptr) {
			if (toRead.test(size_t(slot))) {
				readIn(slot);
			}
			writeOut(slot);
			if (writers_[slot].port->gone()) {
				giveBack(slot);
			}
		}
	}
	// Events the engine's side had no room for yet.
	while (!backlog_.empty() && events_.push(std::span<Event const>(backlog_.data(), 1))) {
		backlog_.erase(backlog_.begin());
	}
}

void Out::pump(double now) {
	takeBack();
	if (!looked_ || now >= lookAt_) {
		looked_ = true;
		lookAt_ = now + options_.lookEverySeconds;
		look();
	}
	writerPass();
	if (takeBack()) { // a stale port given back: its port looked for again at once, as the finder's thread does
		look();
		writerPass();
		takeBack();
	}
}

std::bitset<kSlots> Out::portsToRead() const {
	std::bitset<kSlots> toRead;
	std::array<pollfd, kSlots> files{};
	std::array<size_t, kSlots> slots{};
	nfds_t count = 0;
	for (size_t slot = 0; slot < kSlots; slot++) {
		surface::MidiPort const* const port = writers_[slot].port;
		int const file = port != nullptr ? port->inputFile() : -1;
		if (file < 0) {
			toRead.set(slot, port != nullptr);
			continue;
		}
		files[count] = {.fd = file, .events = POLLIN, .revents = 0};
		slots[count++] = slot;
	}
	// One port alone is read: asking first would cost as much. Nor is anything lost if poll() fails: all are read.
	bool const asked = count > 1 && ::poll(files.data(), count, 0) >= 0;
	for (nfds_t i = 0; i < count; i++) {
		toRead.set(slots[i], !asked || files[i].revents != 0); // also hung up: the read finds that out
	}
	return toRead;
}

void Out::readIn(int slot) {
	Writer& writer = writers_[slot];
	auto& ring = inRings_[slot];
	if (writer.inMarkerWaiting) {
		uint8_t const start = kAttached;
		if (!ring.push(std::span<uint8_t const>(&start, 1))) {
			return;
		}
		writer.inMarkerWaiting = false;
	}
	// As much as the ring has room for now, no more, a record at a time: the rest stays in the port, read on a later
	// pass. The reads never wait (the port is non-blocking), and the room is counted once, so a port that keeps sending
	// while the engine keeps taking doesn't keep the writer here, from the other ports and from its deadline.
	size_t room = kRingBytes - ring.size();
	while (room >= 2) {
		std::array<uint8_t, 255> bytes{};
		size_t const n = writer.port->read(std::span<uint8_t>(bytes.data(), std::min<size_t>(bytes.size(), room - 1)));
		if (n == 0) {
			return;
		}
		ring.push(uint8_t(n), std::span<uint8_t const>(bytes.data(), n));
		room -= 1 + n;
		stats_.inBytes.fetch_add(n, std::memory_order_relaxed);
	}
}

void Out::writeOut(int slot) {
	Writer& writer = writers_[slot];
	auto& ring = rings_[slot];
	// What waits now, no more: a sender that keeps the ring busy doesn't keep the writer here, from the other ports.
	size_t left = ring.size();
	while (true) {
		if (!writer.pending.empty()) {
			size_t const took = writer.port->write(writer.pending);
			writer.pending.erase(writer.pending.begin(), writer.pending.begin() + long(took));
			if (!writer.pending.empty()) {
				return; // the port's buffer is full, or it has gone: the rest next pass
			}
		}
		if (left == 0) {
			return;
		}
		uint8_t const header = ring.peek(0);
		if (header == kAttached) {
			writer.attached = true;
			ring.drop(1);
			left -= 1;
			continue;
		}
		if (writer.attached) {
			for (size_t i = 0; i < header; i++) {
				writer.pending.push_back(ring.peek(1 + i));
			}
		}
		ring.drop(1 + header);
		left -= 1 + header;
	}
}

void Out::drain(double boundSeconds) {
	auto const started = std::chrono::steady_clock::now();
	while (true) {
		bool done = true;
		for (int slot = 0; slot < kSlots; slot++) {
			Writer& writer = writers_[slot];
			if (writer.port == nullptr || writer.port->gone()) {
				continue;
			}
			// All notes off for the note offs that found the ring full: this thread is the engine's too, now the writer has stopped.
			bool const paid = !engine_[slot].attached || sendOwed(slot);
			writeOut(slot);
			done = done && paid && writer.pending.empty() && rings_[slot].size() == 0 && writer.port->outputEmpty();
		}
		if (done || std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() >= boundSeconds) {
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}

void Out::checkRealtime() {
	if (!options_.realtime) {
		return;
	}
	std::string how;
	bool const realtime = options_.realtime(how);
	if (int(realtime) == realtime_) {
		return;
	}
	realtime_ = int(realtime);
	writerPolicy_ = (realtime ? "real-time (" : "ordinary (") + how + ")";
	notice(realtime ? "MIDI writer: real-time (" + how + ")"
	                : "MIDI writer: not real-time (" + how + "); an ordinary thread");
}

bool Out::idle() const {
	return backlog_.empty() && handoffs_.size() == 0
	       && std::all_of(writers_.begin(), writers_.end(), [](Writer const& w) { return w.port == nullptr; });
}

void Out::writerLoop() {
	using Clock = std::chrono::steady_clock;
	auto const period =
	    std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(options_.pumpEverySeconds));
	auto const checkEvery =
	    std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(options_.lookEverySeconds));
	auto nextCheck = Clock::now() + checkEvery;
	auto deadline = Clock::now();
	while (!stopping_.load(std::memory_order_acquire)) {
		if (idle()) {
			// No port: nothing to write until the finder hands one over (or it is time to ask about real-time again).
			std::unique_lock lock(wake_);
			wakeWriter_.wait_until(lock, nextCheck, [this] {
				return stopping_.load(std::memory_order_acquire) || handoffs_.size() > 0;
			});
			deadline = Clock::now();
		}
		writerPass();
		if (Clock::now() >= nextCheck) {
			checkRealtime();
			nextCheck = Clock::now() + checkEvery;
		}
		// The next pass on a deadline a period after this one's, absolute, so how long a pass takes (or the sleep's own
		// lateness) doesn't add up: what the engine sends waits at most a period. A pass that ran past its next
		// deadline isn't made up for with passes back to back: the next is a period from now. (Woken by the engine's
		// side instead, each send would be a system call on the firmware thread.)
		deadline += period;
		auto const now = Clock::now();
		if (deadline < now) {
			deadline = now + period;
		}
		sleepUntil(deadline);
	}
}

void Out::start() {
	if (writer_.joinable()) {
		return;
	}
	stopping_.store(false);
	writerAsked_.store(false);
	writer_ = std::thread([this] {
		checkRealtime(); // first, so the log says it before any port
		writerAsked_.store(true, std::memory_order_release);
		writerAsked_.notify_one();
		writerLoop();
	});
	writerAsked_.wait(false, std::memory_order_acquire);
	finder_ = std::thread([this] { finderLoop(); });
}

void Out::stop() {
	if (!writer_.joinable()) {
		return;
	}
	stopping_.store(true, std::memory_order_release);
	{
		std::lock_guard const lock(wake_);
	}
	wakeWriter_.notify_all();
	wakeFinder_.notify_all();
	writer_.join();
	finder_.join();
	takeBack(); // what the writer gave back last, closed, and said
}

} // namespace usb_midi
