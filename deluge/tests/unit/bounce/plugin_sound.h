// The sound of a synth track as a plugin loads it from a set (Dex 97qr2sfg): the state that the plugin saves itself, a preset's XML in a wrapper, here with
// what a clip plays: its own parameters and arpeggiator, not the preset's. DeluQ's own synths go to the DeluQ plugin (ericdahl-dev/DeluQ-Plugins), and the
// Deluge's own to another developer's, DelugeSynth (deluge-vst), from which the DeluQ plugin comes: the form is the same.
//
// The firmware's own preset writer makes the text, so the numbers that a preset counts otherwise than a clip (what an arpeggiator, an LFO and
// a delay follow in time) are a preset's. One thing differs from the preset: nothing is sent to the reverb, since what it adds is on a track of its own
// in the set, and the plugin has a reverb inside that would come on top. The plugin, with its trim at 0 dB, is as loud as a track's file.
//
// Both plugins have the engine of the Deluge's firmware 1.3. It reads a setting that it doesn't know without a word and plays
// something else. So what is known to play otherwise there is refused, by name in `unknown`. For DeluQ's synths, of which that engine has only the surroundings,
// that is a list of what has been found: a setting that nobody has compared yet is let through. For the Deluge's own it is the other way round: a setting that
// isn't known to play the same is refused (deluge_synth_rule.h).
//
// DelugeSynth's state can hold samples and wavetables. This doesn't put them in: `playsFiles` says that the sound has some.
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

enum class Plugin { DELUQ, DELUGE_SYNTH };
struct PluginInfo {
	char const* name;
	char const* version;  ///< The oldest to use
	char const* classId;  ///< Its VST3 class, by which Live finds it, in hexadecimal digits
	size_t knobs;         ///< How many of its parameters a set names: kPluginKnobs, or none for one with more than Live has places for
};
PluginInfo const& infoOf(Plugin plugin);

struct PluginSound {
	Plugin plugin = Plugin::DELUQ;
	std::string state;                         ///< What SynthProcessor::setStateInformation() takes
	std::array<float, kPluginKnobs> knobs{};   ///< Where the plugin's eight stand with it, 0 to 1 (numbered_values.h)
	std::vector<std::string> unknown;          ///< What the plugin doesn't play as DeluQ does, in a musician's words: "its chorus"
	bool playsFiles = false;                   ///< Samples or wavetables, which aren't in the state
};

/// Of a synth track, as this clip plays it.
PluginSound pluginSoundOf(SoundInstrument& synth, InstrumentClip& clip);

} // namespace bounce
