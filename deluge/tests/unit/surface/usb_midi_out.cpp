#include "usb_midi_out.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace usb_midi {

bool isPush2(std::string_view name) {
	return name.find("Push 2") != std::string_view::npos;
}

bool wanted(PortInfo const& port) {
	return !port.usbId.empty() && !isPush2(port.name);
}

std::pair<uint16_t, uint16_t> engineIds(PortInfo const& port) {
	unsigned vendor = 0;
	unsigned product = 0;
	if (std::sscanf(port.usbId.c_str(), "%x:%x", &vendor, &product) == 2) {
		return {uint16_t(vendor), uint16_t(product + unsigned(port.subdevice))};
	}
	uint16_t hash = 0x811C; // FNV-1a, folded to 16 bits; never 0
	for (char c : port.name) {
		hash = uint16_t((hash ^ uint8_t(c)) * 0x0193);
	}
	return {0, hash == 0 ? uint16_t(1) : hash};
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
	std::array<uint8_t, 1 + 255> record{};
	record[0] = header;
	std::copy(bytes.begin(), bytes.end(), record.begin() + 1);
	return rings_[slot].push(std::span<uint8_t const>(record.data(), 1 + bytes.size()));
}

bool Out::send(int slot, std::span<uint8_t const> message) {
	if (slot < 0 || slot >= kSlots || !engine_[slot].attached || message.empty() || message.size() > 255) {
		return false;
	}
	if (engine_[slot].markerWaiting) {
		if (!pushRecord(slot, kAttached, {})) {
			stats_.dropped.fetch_add(1, std::memory_order_relaxed);
			return false;
		}
		engine_[slot].markerWaiting = false;
	}
	if (!pushRecord(slot, uint8_t(message.size()), message)) {
		stats_.dropped.fetch_add(1, std::memory_order_relaxed);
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
	// An open port no longer listed has gone, written to or not.
	for (int slot = 0; slot < kSlots; slot++) {
		Writer const& writer = writers_[slot];
		if (writer.port
		    && std::none_of(there.begin(), there.end(), [&](PortInfo const& p) { return p.name == writer.name; })) {
			readIn(slot); // what it sent before it went, ahead of its gone event
			closeGone(slot);
		}
	}
	for (PortInfo const& port : there) {
		if (!wanted(port)) {
			continue;
		}
		// The slot this name had before, else a free one.
		int slot = -1;
		for (int s = 0; s < kSlots && slot < 0; s++) {
			slot = writers_[s].name == port.name ? s : -1;
		}
		if (slot >= 0 && writers_[slot].port) {
			continue; // open already
		}
		for (int s = 0; s < kSlots && slot < 0; s++) {
			slot = writers_[s].name.empty() ? s : -1;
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
		Writer& writer = writers_[slot];
		writer.port = std::move(opened);
		writer.name = port.name;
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
	// As much as the ring has room for, a record at a time: the rest stays in the port, read on a later pass.
	while (true) {
		size_t const free = kRingBytes - ring.size();
		if (free < 2) {
			return;
		}
		std::array<uint8_t, 1 + 255> record{};
		size_t const n = writer.port->read(std::span<uint8_t>(record.data() + 1, std::min<size_t>(255, free - 1)));
		if (n == 0) {
			return;
		}
		record[0] = uint8_t(n);
		ring.push(std::span<uint8_t const>(record.data(), 1 + n));
		stats_.inBytes.fetch_add(n, std::memory_order_relaxed);
	}
}

void Out::writeOut(int slot) {
	Writer& writer = writers_[slot];
	auto& ring = rings_[slot];
	while (true) {
		if (!writer.pending.empty()) {
			size_t const took = writer.port->write(writer.pending);
			writer.pending.erase(writer.pending.begin(), writer.pending.begin() + long(took));
			if (!writer.pending.empty()) {
				return; // the port's buffer is full, or it has gone: the rest next pass
			}
		}
		if (ring.size() == 0) {
			return;
		}
		uint8_t const header = ring.peek(0);
		if (header == kAttached) {
			writer.attached = true;
			ring.drop(1);
			continue;
		}
		if (writer.attached) {
			for (size_t i = 0; i < header; i++) {
				writer.pending.push_back(ring.peek(1 + i));
			}
		}
		ring.drop(1 + header);
	}
}

void Out::start() {
	if (thread_.joinable()) {
		return;
	}
	stopping_.store(false);
	thread_ = std::thread([this] {
		auto const started = std::chrono::steady_clock::now();
		while (!stopping_.load(std::memory_order_acquire)) {
			pump(std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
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
