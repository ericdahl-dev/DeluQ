#include "pad_latency_run.h"
#include "definitions.h"
#include "host_audio.h"
#include "master_record.h"
#include "note_repeat_engine.h"
#include "serial_ports.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <utility>
extern "C" {
#include "drivers/ssi/ssi.h"
}
// The firmware's headers rename these to its own (lib/printf.h)
#undef printf
#undef fprintf
#undef snprintf

namespace pad_latency {
namespace {
Probe* active = nullptr; // set before the threads that use it run, and cleared after

Nanos monotonic() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
	    .count();
}

/// Whether the right channel sounds anywhere in the Codec ring. A sample's low byte is 0; what isn't so is the player's
/// mark for a place it has emptied (codec_ring.cpp).
bool rightSoundsInRing() {
	for (int32_t const* at = getTxBufferStart() + 1; at < getTxBufferEnd(); at += NUM_MONO_OUTPUT_CHANNELS) {
		int32_t const sample = __atomic_load_n(at, __ATOMIC_RELAXED);
		if ((sample & 0xFF) == 0 && Probe::isSound(sample)) {
			return true;
		}
	}
	return false;
}

void afterAudioRoutine(double /*tookSeconds*/) {
	if (active->lookInRing() && rightSoundsInRing()) {
		active->inRing();
	}
}

class Ears : public master_record::PeriodSink {
	void period(int32_t const* frames, size_t count) noexcept override {
		active->period(frames, count, host_audio::Period::kChannels, host_audio::framesInCard());
	}
} ears;

class Port : public surface::MidiPort {
public:
	Port(Probe& probe, std::unique_ptr<surface::MidiPort> push) : probe_(probe), push_(std::move(push)) {}
	size_t read(std::span<uint8_t> into) override {
		// The Push's own first. A message of its own may be cut between two reads, and the pad's come in the middle, only
		// for the replies at its start, long before the first hit.
		size_t const n = push_ ? push_->read(into) : 0;
		return n > 0 ? n : probe_.read(into);
	}
	/// As a real port's: until the pad's bytes, or the Push's own if it is there.
	bool wait(std::chrono::nanoseconds atMost) override {
		std::chrono::nanoseconds const pad(probe_.untilBytes());
		if (pad == pad.zero()) {
			return true;
		}
		bool const push = push_ ? push_->wait(std::min(pad, atMost)) : MidiPort::wait(std::min(pad, atMost));
		return push || probe_.untilBytes() == 0;
	}
	size_t write(std::span<uint8_t const> bytes) override { return push_ ? push_->write(bytes) : bytes.size(); }
	bool outputEmpty() override { return !push_ || push_->outputEmpty(); }
	bool gone() override { return push_ && push_->gone(); }
	std::string whyGone() const override { return push_ ? push_->whyGone() : std::string(); }

private:
	Probe& probe_;
	std::unique_ptr<surface::MidiPort> push_;
};
} // namespace

Run::Run(unsigned hits, std::string csv, Nanos (*now)())
    : probe_(hits, now != nullptr ? now : &monotonic), csv_(std::move(csv)),
      hooksBefore_(host_main::audioRoutineHooks()) {
	active = &probe_;
	serial_ports::setPicByteHook([](uint8_t byte) { active->picByte(byte); });
	note_repeat::setPressHook([] { active->press(); });
	host_main::setAudioRoutineHooks(hooksBefore_.before, &afterAudioRoutine);
	host_audio::setSink(&ears);
}

Run::~Run() {
	host_audio::setSink(nullptr);
	host_main::setAudioRoutineHooks(hooksBefore_.before, hooksBefore_.after);
	note_repeat::setPressHook(nullptr);
	serial_ports::setPicByteHook(nullptr);
	active = nullptr;
}

std::unique_ptr<surface::MidiPort> Run::port(std::unique_ptr<surface::MidiPort> push) {
	return std::make_unique<Port>(probe_, std::move(push));
}

std::string Run::report() {
	std::string text = probe_.result().text();
	if (!csv_.empty()) {
		std::string const lines = probe_.result().csv();
		std::FILE* const file = std::fopen(csv_.c_str(), "w");
		bool const written = file != nullptr && std::fwrite(lines.data(), 1, lines.size(), file) == lines.size();
		bool const closed = file != nullptr && std::fclose(file) == 0;
		text += written && closed ? "each hit: " + csv_ + "\n" : "each hit: NOT written to " + csv_ + "\n";
	}
	return text;
}

} // namespace pad_latency
