#include "clip_rounds.h"
#include "definitions.h"
#include "fm18p_hosted.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/global_effectable/global_effectable.h"
#include "model/instrument/kit.h"
#include "model/note/note.h"
#include "model/note/note_row.h"
#include "model/song/song.h"
#include "modulation/params/param_set.h"
#include "modulation/patch/patch_cable_set.h"
#include "processing/audio_output.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include "processing/sound/synth_mode_traits.h"
#include "storage/multi_range/multisample_range.h"
#include <algorithm>
#include <bit>
#include <functional>
#include <map>
#include <numeric>
#include <utility>

extern Song* currentSong;

namespace bounce {
namespace {
namespace params = deluge::modulation::params;

/// Something that comes round after so many ticks, and what is to be said if the loop can't wait for it.
struct Cycle {
	int64_t ticks;
	std::string otherwise;
};

/// Samples of a zone that take turns, one to a note (round robin): they come round after a number of notes, whatever time that takes.
struct Turns {
	/// Notes that take a turn: so many each time after so many ticks.
	struct Notes {
		int64_t ticks;
		int64_t count;
	};
	int64_t samples;
	std::vector<Notes> notes;
	bool told = true;    ///< The loop's notes are about what plays them
	bool counted = true; ///< Else it isn't known how many the notes make: an arpeggio plays them, or one sounds on into the next

	/// How many times these ticks, in which all else comes round, until the samples do.
	[[nodiscard]] int64_t timesOf(int64_t ticks) const {
		int64_t played = 0;
		for (Notes const& some : notes) {
			if (!counted || ticks % some.ticks != 0) {
				return samples; // Right for any number
			}
			played += ticks / some.ticks * some.count;
		}
		return samples / std::gcd(samples, played);
	}
};

struct Listener {
	std::vector<Cycle> cycles;
	std::vector<Turns> turns;
	std::vector<std::string> notes;
	Drum const* only = nullptr; ///< Of a kit, the one that is told of; null: all
	bool heeds = true;
	/// What comes next is about this drum. Null: about the whole clip.
	void about(Drum const* drum) { heeds = only == nullptr || drum == nullptr || drum == only; }
	void tell(std::string const& note) {
		if (heeds && std::find(notes.begin(), notes.end(), note) == notes.end()) {
			notes.push_back(note);
		}
	}
};

int64_t thereAndBack(int64_t ticks, SequenceDirection direction) {
	return ticks * (direction == SequenceDirection::PINGPONG ? 2 : 1);
}

void forEachRow(Clip& clip, std::function<void(NoteRow&)> const& call) {
	if (clip.type != ClipType::INSTRUMENT) {
		return;
	}
	auto& rows = static_cast<InstrumentClip&>(clip).noteRows;
	for (int32_t i = 0; i < rows.getNumElements(); i++) {
		NoteRow& row = *rows.getElement(i);
		if (!row.hasNoNotes() && !row.muted && (clip.output->type != OutputType::KIT || row.drum != nullptr)) {
			call(row);
		}
	}
}

/// The clip's rows and notes: when they come round, and what they leave to chance or to the player.
void listenToNotes(Clip& clip, Listener& listener) {
	forEachRow(clip, [&](NoteRow& row) {
		listener.about(row.drum);
		int64_t const length = row.loopLengthIfIndependent != 0 ? row.loopLengthIfIndependent : clip.loopLength;
		listener.cycles.push_back({thereAndBack(length, row.sequenceDirectionMode == SequenceDirection::OBEY_PARENT
		                                                    ? clip.sequenceDirectionMode : row.sequenceDirectionMode),
		                           "its rows have lengths of their own that don't come round together within 64 bars: they jump where the "
		                           "loop starts again"});
		for (int32_t i = 0; i < row.notes.getNumElements(); i++) {
			Note& note = *row.notes.getElement(i);
			if ((note.getProbability() & 127) != kNumProbabilityValues) {
				listener.tell("some notes play by chance: the loop has them as they fell this once");
			}
			if (note.getFill() == FillMode::FILL) {
				listener.tell("notes that wait for Fill are left out");
			}
			Iterance const iterance = note.getIterance();
			if (iterance == kDefaultIteranceValue) {
				continue;
			}
			if (iterance.divisor == 0) {
				listener.tell(iterance == kFirstIteranceValue ? "notes for the first time round only are left out"
				                                              : "notes for the last time round only are left out");
			}
			else {
				listener.cycles.push_back({length * iterance.divisor, "notes that play only every so many times round don't come round "
				                                                      "within 64 bars: the loop has the first of the rounds"});
			}
		}
	});
	listener.about(nullptr);
}

/// Whether one note or another is held all the way round, so that nothing begins afresh with the loop.
bool heldAllRound(Clip& clip) {
	std::vector<std::pair<int64_t, int64_t>> held; // from, to
	bool drone = false;
	forEachRow(clip, [&](NoteRow& row) {
		int32_t const length = row.loopLengthIfIndependent != 0 ? row.loopLengthIfIndependent : clip.loopLength;
		for (int32_t i = 0; i < row.notes.getNumElements(); i++) {
			Note& note = *row.notes.getElement(i);
			drone |= note.isDrone(length);
			held.emplace_back(note.pos, int64_t(note.pos) + note.length);
		}
	});
	std::sort(held.begin(), held.end());
	int64_t until = 0;
	for (auto const& [from, to] : held) {
		until = std::max(until, to - clip.loopLength); // over the loop's end, into its start
	}
	for (auto const& [from, to] : held) {
		if (from >= until) {
			return drone;
		}
		until = std::max(until, to);
	}
	return drone || (!held.empty() && until >= clip.loopLength);
}

bool uses(ParamManager& params, PatchSource source) {
	PatchCableSet& cables = *params.getPatchCableSet();
	for (int32_t i = 0; i < cables.numPatchCables; i++) {
		if (cables.patchCables[i].from == source && cables.patchCables[i].param.containsSomething(0)) {
			return true;
		}
	}
	return false;
}

/// In ticks, a whole number of them: a dotted 256th note is four and a half.
int64_t periodOf(LFOConfig const& lfo) {
	int64_t const even = 3 << (SYNC_LEVEL_256TH - lfo.syncLevel);
	switch (lfo.syncType) {
	case SYNC_TYPE_TRIPLET:
		return even * 2 / 3;
	case SYNC_TYPE_DOTTED:
		return even % 2 == 0 ? even * 3 / 2 : even * 3;
	default:
		return even;
	}
}

/// The samples of a zone that this note can play, a bit each. More than one: they take turns.
uint32_t samplesFor(MultisampleRange& zone, Note const& note) {
	uint32_t loaded = 0;
	uint32_t inItsBand = 0;
	for (uint8_t slot = 0; slot <= zone.rrCount; slot++) {
		SampleHolderForVoice const* const holder = zone.getVariantHolder(slot);
		if (holder == nullptr || holder->audioFile == nullptr) {
			continue;
		}
		loaded |= 1U << slot;
		if (note.velocity >= zone.getVelocityRangeMin(slot) && note.velocity <= zone.getVelocityRangeMax(slot)) {
			inItsBand |= 1U << slot;
		}
	}
	return zone.rrMode != MultisampleRange::RRMode::Velocity ? loaded : inItsBand != 0 ? inItsBand : 1;
}

/// The samples that these rows play on this sound, where a zone has more than one. pitchOf: a row's note, as the sound gets it.
void listenToTurns(Sound& sound, std::vector<NoteRow*> const& rows, std::function<int32_t(NoteRow const&)> const& pitchOf, Clip const& clip, bool arpeggio,
                   Listener& listener) {
	for (Source& source : sound.sources) {
		if (source.oscType != OscType::SAMPLE || !source.hasMultisampleRanges() || !synth_mode::mayHaveResourceOscillators(sound.getSynthMode())) {
			continue;
		}
		std::map<std::pair<int32_t, uint32_t>, Turns> all; // by the zone, and by which of its samples
		for (NoteRow* const row : rows) {
			int32_t const which = source.getRangeIndex(pitchOf(*row) + sound.transpose);
			if (which >= source.ranges.getNumElements()) {
				continue;
			}
			auto& zone = static_cast<MultisampleRange&>(*source.ranges.getElement(which));
			int32_t const length = row->loopLengthIfIndependent != 0 ? row->loopLengthIfIndependent : clip.loopLength;
			for (int32_t i = 0; i < row->notes.getNumElements(); i++) {
				Note& note = *row->notes.getElement(i);
				Iterance const iterance = note.getIterance();
				uint32_t const samples = samplesFor(zone, note);
				if (std::popcount(samples) < 2 || note.isDrone(length) || note.getFill() == FillMode::FILL
				    || (iterance.divisor == 0 && iterance != kDefaultIteranceValue)) {
					continue; // One that is held all the way round keeps its sample. And what the loop leaves out
				}
				if (zone.rrMode == MultisampleRange::RRMode::Random || zone.rrMode == MultisampleRange::RRMode::NoRepeat) {
					listener.tell("its samples are picked by chance: the loop has them as they fell this once");
					continue;
				}
				Turns& turns = all.try_emplace({which, samples}, Turns{.samples = std::popcount(samples)}).first->second;
				turns.counted = !arpeggio && sound.polyphonic != PolyphonyMode::LEGATO;
				int32_t const rounds = std::max<int32_t>(iterance.divisor, 1);
				int64_t count = iterance.divisor == 0 ? 1 : 0;
				for (int32_t round = 0; round < iterance.divisor; round++) {
					count += iterance.passesCheck(round, false);
				}
				turns.notes.push_back({int64_t(length) * rounds, count});
			}
		}
		for (auto& [which, turns] : all) {
			turns.told = listener.heeds;
			listener.turns.push_back(std::move(turns));
		}
	}
}

void listenToArpeggio(ArpeggiatorSettings const* arp, UnpatchedParamSet& unpatched, bool held, Listener& listener) {
	auto const turnedUp = [&](std::initializer_list<int32_t> which) {
		return std::any_of(which.begin(), which.end(), [&](int32_t p) { return unpatched.params[p].containsSomething(-2147483648); });
	};
	if (unpatched.params[params::UNPATCHED_NOTE_PROBABILITY].containsSomething(2147483647)
	    || turnedUp({params::UNPATCHED_REVERSE_PROBABILITY, params::UNPATCHED_SPREAD_VELOCITY})) {
		listener.tell("some notes play by chance: the loop has them as they fell this once");
	}
	if (arp == nullptr || arp->mode == ArpMode::OFF) {
		return;
	}
	bool const walks = arp->noteMode == ArpNoteMode::WALK1 || arp->noteMode == ArpNoteMode::WALK2 || arp->noteMode == ArpNoteMode::WALK3;
	if (walks || arp->noteMode == ArpNoteMode::RANDOM || arp->octaveMode == ArpOctaveMode::RANDOM
	    || turnedUp({params::UNPATCHED_ARP_BASS_PROBABILITY, params::UNPATCHED_ARP_SWAP_PROBABILITY,
	                 params::UNPATCHED_ARP_GLIDE_PROBABILITY, params::UNPATCHED_ARP_CHORD_PROBABILITY,
	                 params::UNPATCHED_ARP_RATCHET_PROBABILITY, params::UNPATCHED_ARP_SPREAD_GATE, params::UNPATCHED_ARP_SPREAD_OCTAVE})) {
		listener.tell("its arpeggiator plays by chance: the loop has what it played this once");
	}
	if (held) {
		listener.tell("its arpeggio runs on over notes that are held all the way round: it may jump where the loop starts again");
	}
}

void listenToModFX(ModFXType type, bool deep, Listener& listener) {
	char const* name = "";
	switch (type) {
	case ModFXType::NONE:
		return;
	case ModFXType::GRAIN:
		listener.tell("its grains are strewn by chance: the loop has them as they fell this once");
		return;
	case ModFXType::FLANGER:
		name = "flanger";
		deep = true;
		break;
	case ModFXType::PHASER:
		name = "phaser";
		break;
	case ModFXType::WARBLE:
		name = "warble";
		break;
	case ModFXType::TRIO:
		name = "Trio";
		break;
	default:
		name = "chorus";
	}
	if (deep) {
		listener.tell(std::string("its ") + name + " turns at a speed of its own: it jumps a little where the loop starts again");
	}
}

/// A synth's or a drum's own engine.
void listenToSound(Sound& sound, ParamManager& params, bool held, Listener& listener) {
	constexpr char const* kFreeLfo = "an LFO runs at a speed of its own: it jumps where the loop starts again";
	constexpr char const* kRandomLfo = "an LFO moves by chance: the loop has what it did this once";
	struct Lfo {
		PatchSource source;
		LFO_ID id;
		bool ofANote; ///< It starts with each note
	};
	for (Lfo const& lfo : {Lfo{PatchSource::LFO_GLOBAL_1, LFO1_ID, false}, Lfo{PatchSource::LFO_LOCAL_1, LFO2_ID, true},
	                       Lfo{PatchSource::LFO_GLOBAL_2, LFO3_ID, false}, Lfo{PatchSource::LFO_LOCAL_2, LFO4_ID, true}}) {
		if (!uses(params, lfo.source)) {
			continue;
		}
		LFOConfig const& config = sound.lfoConfig[lfo.id];
		if (config.waveType == LFOType::SAMPLE_AND_HOLD || config.waveType == LFOType::RANDOM_WALK || config.waveType == LFOType::WARBLER) {
			listener.tell(kRandomLfo);
		}
		else if (lfo.ofANote && !held) {
			continue;
		}
		else if (config.syncLevel == SYNC_LEVEL_NONE) {
			listener.tell(kFreeLfo);
		}
		else {
			listener.cycles.push_back({periodOf(config), "an LFO doesn't come round with the clip within 64 bars: it jumps where the loop "
			                                             "starts again"});
		}
	}
	if (uses(params, PatchSource::RANDOM)) {
		listener.tell("chance changes the sound from note to note: the loop has it as it fell this once");
	}
	for (Source const& source : sound.sources) {
		if (source.oscType != OscType::DX7 || source.dxPatch == nullptr) {
			continue;
		}
		// The DX7's voice: 139 and 143 the LFO's way to the pitch, 140 to the level, 141 whether a note starts it, 142 its wave (5: random).
		uint8_t const* const dx = source.dxPatch->params;
		if ((dx[139] != 0 && dx[143] != 0) || dx[140] != 0) {
			if (dx[142] == 5) {
				listener.tell(kRandomLfo);
			}
			else if (dx[141] == 0 || held) {
				listener.tell(kFreeLfo);
			}
		}
	}
	if (sound.hosted_.kind() == hosted::Kind::FM1_8P) {
		auto const& engine = static_cast<hosted::Fm18p const&>(*sound.hosted_.get());
		if (engine.playing(FM_PARAM_LFO_PITCH_CENTS) != 0 || engine.playing(FM_PARAM_LFO_PITCH_OSC2_CENTS) > 0
		    || engine.playing(FM_PARAM_LFO_PW_PCT) != 0 || engine.playing(FM_PARAM_LFO_CUTOFF_CENTS) != 0) {
			listener.tell(kFreeLfo);
		}
		listenToModFX(engine.playing(FM_PARAM_CHORUS_MODE) != 0 ? ModFXType::CHORUS : ModFXType::NONE, true, listener);
	}
	listenToModFX(sound.getModFXType(), params.getPatchedParamSet()->params[params::GLOBAL_MOD_FX_DEPTH].containsSomething(-2147483648),
	              listener);
	listenToArpeggio(nullptr, *params.getUnpatchedParamSet(), held, listener);
}

void forEachDrum(Clip& clip, std::function<void(SoundDrum&, NoteRow&)> const& call) {
	forEachRow(clip, [&](NoteRow& row) {
		if (clip.output->type == OutputType::KIT && row.drum->type == DrumType::SOUND) {
			call(static_cast<SoundDrum&>(*row.drum), row);
		}
	});
}

void listenToSounds(Clip& clip, Listener& listener) {
	bool const held = heldAllRound(clip);
	if (clip.output->type == OutputType::SYNTH) {
		auto& instrumentClip = static_cast<InstrumentClip&>(clip);
		listenToSound(static_cast<SoundInstrument&>(*clip.output), clip.paramManager, held, listener);
		std::vector<NoteRow*> rows;
		forEachRow(clip, [&](NoteRow& row) { rows.push_back(&row); });
		listenToTurns(static_cast<SoundInstrument&>(*clip.output), rows, [](NoteRow const& row) { return int32_t(row.y); }, clip,
		              instrumentClip.arpSettings.mode != ArpMode::OFF, listener);
		listenToArpeggio(&instrumentClip.arpSettings, *clip.paramManager.getUnpatchedParamSet(), held, listener);
		return;
	}
	forEachDrum(clip, [&](SoundDrum& drum, NoteRow& row) {
		int32_t const length = row.loopLengthIfIndependent != 0 ? row.loopLengthIfIndependent : clip.loopLength;
		bool const drone = row.notes.getElement(0)->isDrone(length);
		listener.about(&drum);
		listenToSound(drum, row.paramManager, drone, listener);
		listenToTurns(drum, {&row}, [](NoteRow const&) { return int32_t(kNoteForDrum); }, clip,
		              drum.arpSettings.mode != ArpMode::OFF || static_cast<InstrumentClip&>(clip).arpSettings.mode != ArpMode::OFF, listener);
		listenToArpeggio(&drum.arpSettings, *row.paramManager.getUnpatchedParamSet(), drone, listener);
	});
	listener.about(nullptr);
	auto& unpatched = *clip.paramManager.getUnpatchedParamSet();
	if (clip.output->type == OutputType::KIT) {
		listenToArpeggio(&static_cast<InstrumentClip&>(clip).arpSettings, unpatched, held, listener);
	}
	if (listener.only != nullptr) {
		return; // The kit's own effects aren't on its drums
	}
	auto& effectable = clip.output->type == OutputType::KIT ? static_cast<GlobalEffectable&>(static_cast<Kit&>(*clip.output))
	                                                       : static_cast<GlobalEffectable&>(static_cast<AudioOutput&>(*clip.output));
	listenToModFX(effectable.getModFXType(), unpatched.params[params::UNPATCHED_MOD_FX_DEPTH].containsSomething(-2147483648), listener);
}

bool isDucked(Clip& clip, Drum const* only) {
	if (clip.output->type == OutputType::SYNTH) {
		return uses(clip.paramManager, PatchSource::SIDECHAIN);
	}
	bool ducked = clip.paramManager.getUnpatchedParamSet()->params[params::UNPATCHED_SIDECHAIN_VOLUME].containsSomething(-2147483648);
	forEachDrum(clip, [&](SoundDrum& drum, NoteRow& row) { ducked |= (only == nullptr || &drum == only) && uses(row.paramManager, PatchSource::SIDECHAIN); });
	return ducked;
}
bool ducksOthers(Clip& clip) {
	if (clip.output->type == OutputType::SYNTH) {
		return static_cast<SoundInstrument&>(*clip.output).sideChainSendLevel != 0;
	}
	bool ducks = false;
	forEachDrum(clip, [&](SoundDrum& drum, NoteRow&) { ducks |= drum.sideChainSendLevel != 0; });
	return ducks;
}

void listenToDucking(Clip& clip, std::vector<Clip*> const& others, Listener& listener) {
	if (!isDucked(clip, listener.only)) {
		return;
	}
	bool ducks = ducksOthers(clip);
	for (Clip* const other : others) {
		if (other == &clip || !ducksOthers(*other)) {
			continue;
		}
		ducks = true;
		Listener its;
		listenToNotes(*other, its);
		for (Cycle const& cycle : its.cycles) {
			listener.cycles.push_back({cycle.ticks, std::string("what ducks it (") + other->output->name.get()
			                                            + ") doesn't come round with it within 64 bars: the ducking jumps where the loop starts again"});
		}
		if (!its.notes.empty()) {
			listener.tell(std::string("what ducks it (") + other->output->name.get() + ") isn't the same every time round");
		}
	}
	if (ducks) {
		return;
	}
	// A track with a clip here that leaves the ducking notes out doesn't duck in the song either while the section plays.
	auto const playsHere = [&](Output const* output) {
		return output == clip.output || std::any_of(others.begin(), others.end(), [&](Clip const* other) { return other->output == output; });
	};
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip& other = *currentSong->sessionClips.getClipAtIndex(i);
		if (!playsHere(other.output) && ducksOthers(other)) {
			listener.tell(std::string("it isn't ducked: what ducks it (") + other.output->name.get() + ") has no clip in its section");
			return;
		}
	}
}
} // namespace

std::vector<int64_t> loopsOfNotes(Clip& clip) {
	Listener listener;
	listenToNotes(clip, listener);
	std::vector<int64_t> loops{thereAndBack(clip.loopLength, clip.sequenceDirectionMode)};
	for (Cycle const& cycle : listener.cycles) {
		loops.push_back(cycle.ticks);
	}
	return loops;
}

Rounds roundsOf(Clip& clip, std::vector<Clip*> const& others, SoundDrum const* drum) {
	Listener listener;
	listener.only = drum;
	listenToNotes(clip, listener);
	if (currentSong->hasAnySwing()) {
		listener.cycles.push_back({3 << std::max(10 - currentSong->swingInterval, 0), "swing doesn't come round with the clip within 64 "
		                                                                             "bars: its time shifts a little where the loop starts again"});
	}
	listenToSounds(clip, listener);
	listenToDucking(clip, others, listener);
	if (clip.launchStyle != LaunchStyle::DEFAULT) {
		listener.tell("in the song it plays once when it is launched: here it loops");
	}

	int64_t const own = thereAndBack(clip.loopLength, clip.sequenceDirectionMode);
	int64_t const bar = currentSong->timeSignature.barLength(currentSong->getBarLength());
	int64_t const most = std::max(own, kMostBarsToComeRound * bar);
	Rounds rounds{own, std::move(listener.notes), isDucked(clip, drum), ducksOthers(clip)};
	for (Cycle const& cycle : listener.cycles) {
		int64_t const together = std::lcm(rounds.ticks, std::max<int64_t>(cycle.ticks, 1));
		if (together <= most) {
			rounds.ticks = together;
		}
		else if (std::find(rounds.notes.begin(), rounds.notes.end(), cycle.otherwise) == rounds.notes.end()) {
			rounds.notes.push_back(cycle.otherwise);
		}
	}
	// Last, as they go by how much is played until all else has come round.
	for (Turns const& turns : listener.turns) {
		if (int64_t const together = rounds.ticks * turns.timesOf(rounds.ticks); together <= most) {
			rounds.ticks = together;
		}
		else if (std::string const note = "its samples that take turns don't come round within 64 bars: the loop has them as they fell this once";
		         turns.told && std::find(rounds.notes.begin(), rounds.notes.end(), note) == rounds.notes.end()) {
			rounds.notes.push_back(note);
		}
	}
	int64_t const beat = currentSong->getBarLength() / 4;
	rounds.ticks *= (beat + rounds.ticks - 1) / rounds.ticks;
	return rounds;
}

} // namespace bounce
