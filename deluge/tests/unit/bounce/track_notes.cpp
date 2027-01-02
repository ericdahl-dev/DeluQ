#include "track_notes.h"
#include "clip_loops.h"
#include "clip_rounds.h"
#include "definitions.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/song/song.h"
#include "modulation/params/param_set.h"
#include "modulation/patch/patch_cable_set.h"
#include "plugin_sound.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include <algorithm>
#include <initializer_list>
#include <numeric>
#include <optional>
#include <string_view>

extern Song* currentSong;

namespace bounce {
namespace {
namespace params = deluge::modulation::params;

class Reasons {
public:
	explicit Reasons(std::vector<std::string>& all) : all_(all) {}
	void add(std::string const& why) {
		if (std::find(all_.begin(), all_.end(), why) == all_.end()) {
			all_.push_back(why);
		}
	}

private:
	std::vector<std::string>& all_;
};

std::string listed(std::vector<std::string> const& names) {
	std::string all;
	for (size_t i = 0; i < names.size(); i++) {
		all += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
	}
	return all;
}

bool isTheReverbs(ParamDescriptor const& destination) {
	return destination.getJustTheParam() == params::GLOBAL_REVERB_AMOUNT;
}

void moves(SoundInstrument& synth, InstrumentClip& clip, Reasons& why) {
	std::vector<std::string> moved;
	auto const look = [&](ParamSet& set, params::Kind kind) {
		for (int32_t p = 0; p < set.getNumParams(); p++) {
			if (set.params[p].isAutomated() && !(kind == params::Kind::PATCHED && p == params::GLOBAL_REVERB_AMOUNT)) {
				moved.emplace_back(params::getParamDisplayName(kind, p, &synth));
			}
		}
	};
	look(*clip.paramManager.getPatchedParamSet(), params::Kind::PATCHED);
	look(*clip.paramManager.getUnpatchedParamSet(), params::Kind::UNPATCHED_SOUND);
	PatchCableSet& cables = *clip.paramManager.getPatchCableSet();
	for (int32_t i = 0; i < cables.numPatchCables; i++) {
		if (cables.patchCables[i].param.isAutomated() && !isTheReverbs(cables.patchCables[i].destinationParamDescriptor)) {
			moved.emplace_back("a modulation's depth");
			break;
		}
	}
	if (!moved.empty()) {
		why.add(listed(moved) + (moved.size() == 1 ? " moves" : " move") + " in the clip, and the plugin takes a knob's place only now and then");
	}
}

bool expresses(ParamManager& manager) {
	ExpressionParamSet* const set = manager.getExpressionParamSet();
	if (set == nullptr) {
		return false;
	}
	for (int32_t p = 0; p < kNumExpressionDimensions; p++) {
		if (set->params[p].isAutomated() || set->params[p].getCurrentValue() != 0) {
			return true;
		}
	}
	return false;
}

/// Any track of the song whose notes duck others.
bool anythingDucks() {
	for (Output* output = currentSong->firstOutput; output != nullptr; output = output->next) {
		if (output->type == OutputType::SYNTH && static_cast<SoundInstrument*>(output)->sideChainSendLevel != 0) {
			return true;
		}
		for (Drum* drum = output->type == OutputType::KIT ? static_cast<Kit*>(output)->firstDrum : nullptr; drum != nullptr; drum = drum->next) {
			if (drum->type == DrumType::SOUND && static_cast<SoundDrum*>(drum)->sideChainSendLevel != 0) {
				return true;
			}
		}
	}
	return false;
}

bool isDucked(ParamManager& manager) {
	PatchCableSet& cables = *manager.getPatchCableSet();
	return std::any_of(cables.patchCables, cables.patchCables + cables.numPatchCables,
	                   [](PatchCable& cable) { return cable.from == PatchSource::SIDECHAIN && cable.param.containsSomething(0); });
}

/// Chance in the arpeggiator, or its place in time.
void arpeggiates(InstrumentClip& clip, Reasons& why) {
	UnpatchedParamSet& unpatched = *clip.paramManager.getUnpatchedParamSet();
	auto const turnedUp = [&](std::initializer_list<int32_t> which) {
		return std::any_of(which.begin(), which.end(), [&](int32_t p) { return unpatched.params[p].containsSomething(-2147483648); });
	};
	// These two go for notes without an arpeggio too.
	if (unpatched.params[params::UNPATCHED_NOTE_PROBABILITY].containsSomething(2147483647)
	    || turnedUp({params::UNPATCHED_REVERSE_PROBABILITY, params::UNPATCHED_SPREAD_VELOCITY})) {
		why.add("some of its notes play by chance");
	}
	ArpeggiatorSettings const& arp = clip.arpSettings;
	if (arp.mode == ArpMode::OFF) {
		return;
	}
	bool const walks = arp.noteMode == ArpNoteMode::WALK1 || arp.noteMode == ArpNoteMode::WALK2 || arp.noteMode == ArpNoteMode::WALK3;
	if (walks || arp.noteMode == ArpNoteMode::RANDOM || arp.octaveMode == ArpOctaveMode::RANDOM
	    || turnedUp({params::UNPATCHED_ARP_BASS_PROBABILITY, params::UNPATCHED_ARP_SWAP_PROBABILITY, params::UNPATCHED_ARP_GLIDE_PROBABILITY,
	                 params::UNPATCHED_ARP_CHORD_PROBABILITY, params::UNPATCHED_ARP_RATCHET_PROBABILITY, params::UNPATCHED_ARP_SPREAD_GATE,
	                 params::UNPATCHED_ARP_SPREAD_OCTAVE})) {
		why.add("its arpeggiator plays by chance");
	}
	if (currentSong->hasAnySwing()) {
		why.add("its arpeggiator swings, and the plugin's doesn't");
	}
}

/// When a tick sounds, in ticks: swing puts the ones between further from the start of its pair of steps, or nearer
/// (PlaybackHandler::scheduleSwungTickFromInternalClock()).
double sounding(int64_t tick) {
	if (!currentSong->hasAnySwing()) {
		return double(tick);
	}
	int64_t const pair = 3LL << std::max(10 - currentSong->swingInterval, 0);
	int64_t const into = tick % pair;
	double const amount = currentSong->swingAmount;
	return double(tick - into) + (into <= pair / 2 ? into * (50 + amount) / 50 : double(pair) - (pair - into) * (50 - amount) / 50);
}

/// All that the clip plays until it comes round, in the order of its rows.
void writeOut(InstrumentClip& clip, ClipNotes& all, Reasons& why) {
	struct Round {
		NoteRow* row;
		int64_t ticks;
	};
	std::vector<Round> rows;
	int64_t together = clip.loopLength;
	bool forward = clip.sequenceDirectionMode == SequenceDirection::FORWARD;
	int64_t const most = std::max<int64_t>(clip.loopLength, kMostBarsToComeRound * int64_t(currentSong->timeSignature.barLength(currentSong->getBarLength())));
	bool meets = true;
	auto const with = [&](int64_t ticks) {
		int64_t const all = std::lcm(together, ticks);
		meets &= all <= most;
		together = all <= most ? all : together;
	};
	for (int32_t i = 0; i < clip.noteRows.getNumElements(); i++) {
		NoteRow& row = *clip.noteRows.getElement(i);
		if (row.hasNoNotes() || row.muted) {
			continue;
		}
		forward &= row.sequenceDirectionMode == SequenceDirection::OBEY_PARENT || row.sequenceDirectionMode == SequenceDirection::FORWARD;
		int64_t const length = row.loopLengthIfIndependent != 0 ? row.loopLengthIfIndependent : clip.loopLength;
		rows.push_back({&row, length});
		with(length);
		if (row.y < 0 || row.y > 127) {
			why.add("it has notes outside of MIDI's");
		}
		if (expresses(row.paramManager)) {
			why.add("its notes have bends or pressure of their own");
		}
		int32_t const count = row.notes.getNumElements();
		for (int32_t n = 0; n < count; n++) {
			Note& note = *row.notes.getElement(n);
			if ((note.getProbability() & 127) != kNumProbabilityValues) {
				why.add("some of its notes play by chance");
			}
			if (note.getFill() != FillMode::OFF) {
				why.add("some of its notes heed Fill");
			}
			if (note.getLockSet() != 0) {
				why.add("some of its notes have sounds of their own locked to them");
			}
			Iterance const iterance = note.getIterance();
			if (iterance != kDefaultIteranceValue) {
				if (iterance.divisor == 0) {
					why.add("some of its notes play the first or the last time round only");
				}
				else {
					with(length * iterance.divisor);
				}
			}
			if (note.pos + note.length > length + (n + 1 == count ? row.notes.getElement(0)->pos : 0)) {
				why.add("some of its notes run into each other over the end of the loop");
			}
			if (note.isDrone(int32_t(length))) {
				why.add("it has a note that is held all the way round");
			}
		}
	}
	if (!forward) {
		why.add("it plays backwards, or there and back");
	}
	if (currentSong->hasAnySwing()) {
		with(3LL << std::max(10 - currentSong->swingInterval, 0));
	}
	if (!meets) {
		why.add("it doesn't come round within 64 bars");
	}
	int64_t const beat = currentSong->getBarLength() / 4;
	together *= (beat + together - 1) / together;
	all.beats = double(together) / double(beat);
	for (Round const& its : rows) {
		for (int64_t round = 0; round * its.ticks < together; round++) {
			for (int32_t n = 0; n < its.row->notes.getNumElements(); n++) {
				Note& note = *its.row->notes.getElement(n);
				Iterance const iterance = note.getIterance();
				if (iterance != kDefaultIteranceValue && !iterance.passesCheck(int32_t(round), false)) {
					continue;
				}
				int64_t const from = round * its.ticks + note.pos;
				int64_t const to = from + note.length;
				if (to > together) {
					why.add("it has a note that sounds on over the end of the loop, where Live would end it");
				}
				double const at = sounding(from) / double(beat);
				all.notes.push_back({its.row->y, note.getVelocity(), at, sounding(to) / double(beat) - at});
			}
		}
	}
	std::stable_sort(all.notes.begin(), all.notes.end(), [](PlayedNote const& a, PlayedNote const& b) { return a.at != b.at ? a.at < b.at : a.key < b.key; });
}
} // namespace

ClipNotes notesOf(Clip& clip) {
	ClipNotes all;
	Reasons why(all.why);
	if (clip.output->type != OutputType::SYNTH) {
		why.add(clip.output->type == OutputType::KIT ? "it is a kit" : "it is a recording");
		return all;
	}
	auto& synth = static_cast<SoundInstrument&>(*clip.output);
	auto& instrumentClip = static_cast<InstrumentClip&>(clip);
	PluginSound sound = pluginSoundOf(synth, instrumentClip);
	all.plugin = sound.plugin;
	all.synth = sound.plugin == Plugin::DELUQ ? hosted::infoOf(synth.hosted_.kind())->menuName
	            : synth.synthMode == SynthMode::FM      ? "FM"
	            : synth.synthMode == SynthMode::RINGMOD ? "ring modulation"
	                                                    : "subtractive";
	all.state = std::move(sound.state);
	all.knobs = sound.knobs;
	if (!sound.unknown.empty()) {
		why.add((sound.plugin == Plugin::DELUQ ? "the plugin doesn't play " : "DelugeSynth may not play ") + listed(sound.unknown) + " as DeluQ does");
	}
	if (sound.playsFiles) {
		why.add("it plays samples or wavetables from files, which this export can't put into DelugeSynth");
	}
	if (isDucked(instrumentClip.paramManager) && anythingDucks()) {
		why.add("another track ducks it");
	}
	arpeggiates(instrumentClip, why);
	moves(synth, instrumentClip, why);
	if (expresses(clip.paramManager)) {
		why.add("it has bends or pressure");
	}
	writeOut(instrumentClip, all, why);
	if (clip.launchStyle != LaunchStyle::DEFAULT) {
		why.add("in the song it plays once when it is launched");
	}
	return all;
}

AsNotes asNotes(ClipLoops const& loops, TrackOfClips const& track) {
	AsNotes decided;
	Reasons why(decided.why);
	ClipNotes const* first = nullptr;
	for (ClipLoop const& clip : loops.clips) {
		if (clip.column != track.column || clip.file.empty() || clip.asNotes == nullptr) {
			continue;
		}
		for (std::string const& against : clip.asNotes->why) {
			why.add(against);
		}
		if (first == nullptr) {
			first = clip.asNotes.get();
		}
		else if (first->state != clip.asNotes->state) {
			why.add("its clips have different sounds, and the one plugin on the track holds one");
		}
	}
	if (decided.why.empty()) {
		decided.sound = first;
	}
	return decided;
}

} // namespace bounce
