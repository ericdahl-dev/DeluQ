// For the tests that play the Push 2 on the running firmware from their own thread: a Push session on the surface link, as
// the surface runner has them, with no port, no queue and no thread. The Push 2 at its other end is a pretend one
// (../surface/pretend_push.h), started and set before the test's first message, so that what a test sees is only what
// came of it.
#pragma once
#include "note_repeat.h"
#include "pretend_push.h"
#include "push_session.h"
#include "surface_link.h"
#include <chrono>
#include <vector>

class PushOnLink {
public:
	PushOnLink() {
		carryOut(session_.fromPush(1, {}, now()));
		while (!session_.palette().set()) {
			carryOut(session_.step({.connection = 1}, now()));
		}
		messages.clear();
	}
	/// A channel message from the Push 2, played on the front panel: it goes to the firmware at the next pump() or
	/// sendToFirmware().
	void fromPush(surface::MidiMessage message) {
		uint8_t const bytes[] = {message.status, message.data1, message.data2};
		carryOut(session_.fromPush(1, bytes, now()));
	}
	/// Whether the firmware has shown a new OLED image since the last.
	bool pump() {
		auto const seen = link_.pump();
		said_ = seen.says;
		carryOut(session_.step({.connection = 1, .firmware = seen}, now()));
		return seen.changes.oled;
	}
	void sendToFirmware() { link_.sendToFirmware(); }
	/// The engine's state read, for the Mix page's keys.
	void engine(engine_status::Status const& status) {
		surface::hdmi::EngineReadings readings{.hasDashboard = true};
		readings.dashboard.statusRead = true;
		readings.dashboard.status = status;
		surface::FirmwareSeen seen;
		seen.says = said_;
		carryOut(session_.step({.connection = 1, .firmware = seen, .engine = &readings}, now()));
	}
	/// The clean stop.
	void goodbye() {
		session_.goodbye();
		link_.sendToFirmware();
	}
	bool mixShown() const { return session_.mixShown(); }
	surface::Core const& core() const { return session_.core(); }
	int windowLeft() const { return session_.windowLeft(); }
	uint64_t picBytesLost() const { return link_.picBytesLost(); }
	front_panel::Mirror const& mirror() const { return link_.mirror(); }
	/// What the session plays, for a test that plays it too: what follows by the clock, without the wait.
	front_panel::FrontPanel& panel() { return link_.panel(); }

	std::vector<surface::MidiMessage> messages; ///< The channel messages sent to the Push 2

private:
	static double now() {
		return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}
	void carryOut(surface::PushSession::Out const& out) {
		pretend::Bytes answers;
		for (size_t i = 0; i < out.toPush.size(); i++) {
			auto const message = out.toPush[i];
			if (message[0] != 0xF0) {
				messages.push_back({message[0], message[1], message[2]});
			}
			else if (auto const answer = push_.sysex(message); !answer.empty()) {
				answers.insert(answers.end(), answer.begin(), answer.end());
			}
		}
		if (!answers.empty()) {
			carryOut(session_.fromPush(1, answers, now()));
		}
	}

	command_path::Says said_; ///< What the firmware said at the last pump
	pretend::Push push_;
	surface::Link link_;
	surface::PushSession session_{link_.panel(), &note_repeat::surfaceRepeater(), std::nullopt, {}};
};
