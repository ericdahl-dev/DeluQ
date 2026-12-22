#include "usb_midi_out.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace usb_midi {
namespace {
/// Sleeps until then, on the monotonic clock, by its absolute time (Linux: clock_nanosleep TIMER_ABSTIME on
/// CLOCK_MONOTONIC, steady_clock's own clock).
void sleepUntil(std::chrono::steady_clock::time_point then) {
#ifdef __linux__
	auto const ns = std::chrono::duration_cast<std::chrono::nanoseconds>(then.time_since_epoch()).count();
	timespec const at{.tv_sec = time_t(ns / 1'000'000'000), .tv_nsec = long(ns % 1'000'000'000)};
	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, nullptr) == EINTR) {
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

Out::Out(Options options) : options_(std::move(options)) {
}

Out::~Out() {
	stop();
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

// The writer's side.

void Out::pump(double now) {
	if (!looked_ || now >= lookAt_) {
		looked_ = true;
		lookAt_ = now + options_.lookEverySeconds;
		look();
	}
	for (int slot = 0; slot < kSlots; slot++) {
		if (writers_[slot].port) {
			readIn(slot);
			writeOut(slot);
			if (writers_[slot].port->gone()) {
				closeGone(slot);
			}
		}
	}
	// Events the engine's side had no room for yet.
	while (!backlog_.empty() && events_.push(std::span<Event const>(backlog_.data(), 1))) {
		backlog_.erase(backlog_.begin());
	}
}

void Out::tell(Event const& event) {
	if (!backlog_.empty() || !events_.push(std::span<Event const>(&event, 1))) {
		backlog_.push_back(event);
	}
}

void Out::closeGone(int slot) {
	Writer& writer = writers_[slot];
	writer.port.reset();
	writer.closedAt = ++closes_;
	writer.pending.clear();
	writer.attached = false;
	stats_.gone.fetch_add(1, std::memory_order_relaxed);
	say(writer.name + ": gone");
	Event event{.kind = Event::Kind::gone, .slot = slot};
	std::snprintf(event.name, sizeof(event.name), "%s", writer.name.c_str());
	tell(event);
}

void Out::look() {
	std::vector<PortInfo> const there = options_.list ? options_.list() : std::vector<PortInfo>{};
	// An open port no longer listed at its address has gone, written to or not: unplugged, or plugged back between two
	// looks at another address (the card renumbered), which leaves the handle open on the old one stale.
	std::set<std::string> taken; ///< Names with a port open, or opened in this look
	for (int slot = 0; slot < kSlots; slot++) {
		Writer const& writer = writers_[slot];
		if (!writer.port) {
			continue;
		}
		if (std::none_of(there.begin(), there.end(), [&](PortInfo const& p) {
			    return p.name == writer.name && p.address == writer.address;
		    })) {
			readIn(slot); // what it sent before it went, ahead of its gone event
			closeGone(slot);
		}
		else {
			taken.insert(writer.name);
		}
	}
	for (PortInfo const& port : there) {
		if (!wanted(port)) {
			continue;
		}
		bool const open = std::any_of(writers_.begin(), writers_.end(), [&](Writer const& w) {
			return w.port && w.name == port.name && w.address == port.address;
		});
		if (open) {
			continue;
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
			slot = writers_[s].name == port.name && !writers_[s].port ? s : -1;
		}
		for (int s = 0; s < kSlots && slot < 0; s++) {
			slot = writers_[s].name.empty() ? s : -1;
		}
		bool const fresh = slot >= 0;
		for (int s = 0; s < kSlots && !fresh; s++) {
			if (!writers_[s].port && (slot < 0 || writers_[s].closedAt < writers_[slot].closedAt)) {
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
		unopened_.erase(port.name);
		unslotted_.erase(port.name);
		Writer& writer = writers_[slot];
		writer.port = std::move(opened);
		writer.name = port.name;
		writer.address = port.address;
		taken.insert(port.name);
		writer.attached = false;
		rings_[slot].clear(); // bytes for an earlier connection
		// USB MIDI in: this connection's start, ahead of anything read from it; if an earlier connection's bytes fill
		// the ring, the port isn't read until there's room for it.
		uint8_t const start = kAttached;
		writer.inMarkerWaiting = !inRings_[slot].push(std::span<uint8_t const>(&start, 1));
		// All notes off on every channel, before anything else: what was held when it went, or before DeluQ started.
		writer.pending.clear();
		for (uint8_t channel = 0; channel < 16; channel++) {
			writer.pending.insert(writer.pending.end(), {uint8_t(0xB0 | channel), 123, 0});
		}
		stats_.found.fetch_add(1, std::memory_order_relaxed);
		say(port.name + ": found");
		auto const [vendor, product] = engineIds(port);
		Event event{.kind = Event::Kind::found, .slot = slot, .vendorId = vendor, .productId = product};
		std::snprintf(event.name, sizeof(event.name), "%s", port.name.c_str());
		tell(event);
	}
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
	// What waits now, no more: a sender that keeps the ring busy doesn't keep the writer here, from the other ports
	// and from looking for ports.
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
			if (!writer.port || writer.port->gone()) {
				continue;
			}
			writeOut(slot);
			done = done && writer.pending.empty() && rings_[slot].size() == 0 && writer.port->outputEmpty();
		}
		if (done || std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count() >= boundSeconds) {
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}

void Out::start() {
	if (thread_.joinable()) {
		return;
	}
	stopping_.store(false);
	thread_ = std::thread([this] {
		if (options_.realtime) {
			std::string how;
			if (options_.realtime(how)) {
				say("MIDI writer: real-time (" + how + ")");
			}
			else {
				say("MIDI writer: not real-time (" + how + "); an ordinary thread");
			}
		}
		// Each pass on a deadline of its own, absolute, so how long a pass takes (or the sleep's own lateness) doesn't
		// add up: what the engine sends waits at most a period, the same every time. A pass that ran past its next
		// deadline starts the count again from now, rather than catching up with passes back to back. (Woken by the
		// engine's side instead, each send would be a system call on the firmware thread.)
		auto const period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
		    std::chrono::duration<double>(options_.pumpEverySeconds));
		auto const started = std::chrono::steady_clock::now();
		auto deadline = started;
		while (!stopping_.load(std::memory_order_acquire)) {
			pump(std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
			deadline += period;
			auto const now = std::chrono::steady_clock::now();
			if (deadline < now) {
				deadline = now;
			}
			sleepUntil(deadline);
		}
	});
}

void Out::stop() {
	if (thread_.joinable()) {
		stopping_.store(true, std::memory_order_release);
		thread_.join();
	}
}

} // namespace usb_midi
