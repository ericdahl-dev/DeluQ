// The pad latency probe (pad_latency.h) put into a running engine: its pretend pad in front of the Push 2's MIDI port,
// its ears on the PIC link, the audio routine and the sound card's player. deluq makes one when DELUQ_PAD_LATENCY says how many
// hits (deluq_instance.h); without one, nothing here runs. docs/benchmarks/pad-latency.md says how to use it.
#pragma once
#include "host_main.h"
#include "midi_port.h"
#include "pad_latency.h"
#include <memory>
#include <string>

namespace pad_latency {

/// The song it is measured with, which no card but the measurement's has (headless/pad_latency).
constexpr char kSong[] = "SONGS/PADTEST.XML";

/// One at a time, on the firmware's thread, with the surface runner and the sound card stopped as it comes and goes.
class Run {
public:
	/// csv: a file for each hit's times, written by report(); empty: none. now: the clock, or null for the monotonic one.
	explicit Run(unsigned hits, std::string csv = {}, Nanos (*now)() = nullptr);
	~Run();
	Run(Run const&) = delete;
	Run& operator=(Run const&) = delete;

	/// The port for the surface runner to open: the Push 2's, if it is there, with the pretend pad's bytes among its own.
	std::unique_ptr<surface::MidiPort> port(std::unique_ptr<surface::MidiPort> push);
	Probe& probe() { return probe_; }
	/// The figures, as text, and the csv file. Once the surface runner has stopped.
	std::string report();

private:
	Probe probe_;
	std::string csv_;
	host_main::AudioRoutineHooks hooksBefore_;
};

} // namespace pad_latency
