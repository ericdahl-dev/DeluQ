// The sound of a synth track as the DeluQ plugin loads it from a set (Dex 97qr2sfg): the state that ericdahl-dev/DeluQ-Plugins saves
// itself, a preset's XML in a wrapper, here with what a clip plays: its own parameters and arpeggiator, not the preset's.
//
// The firmware's own preset writer makes the text, so the numbers that a preset counts otherwise than a clip (what an arpeggiator, an LFO and
// a delay follow in time) are a preset's. One thing differs from the preset: nothing is sent to the reverb, since what it adds is on a track of its own
// in the set, and the plugin has a reverb inside that would come on top. The plugin, with its trim at 0 dB, is as loud as a track's file.
//
// The plugin has the engine of the Deluge's firmware 1.3 around DeluQ's synths. It reads a setting that it doesn't know without a word and plays
// something else. So what is known to play otherwise there is refused, by name in `unknown`. That is a list of what has been found: a setting that nobody
// has compared yet is let through.
//
// On the firmware's thread only.
#pragma once
#include <array>
#include <string>
#include <vector>

class InstrumentClip;
class SoundInstrument;

namespace bounce {

constexpr size_t kPluginKnobs = 8;

struct PluginSound {
	std::string state;                         ///< What SynthProcessor::setStateInformation() takes
	std::array<float, kPluginKnobs> knobs{};   ///< Where the plugin's eight stand with it, 0 to 1 (numbered_values.h)
	std::vector<std::string> unknown;          ///< What the plugin doesn't play as DeluQ does, in a musician's words: "its chorus"
};

/// Of a synth track with one of DeluQ's own synths, as this clip plays it.
PluginSound pluginSoundOf(SoundInstrument& synth, InstrumentClip& clip);

} // namespace bounce
