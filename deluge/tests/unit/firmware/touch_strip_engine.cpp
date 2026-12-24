#include "touch_strip_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "gui/ui/ui.h"
#include "gui/views/instrument_clip_view.h"
#include "io/midi/midi_device.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/instrument/melodic_instrument.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include <algorithm>

namespace touch_strip_command {
namespace {

using command_path::Bend;

/// The instrument last bent off the center, until it is centered: the center goes to it, whatever clip is up by then.
Output* bent = nullptr;

bool offCenter = false; ///< Whether the strip was last heard of off the center: held, or on its way back
bool heldOver = false;  ///< Whether it has been held since the song before this one

/// Whether this output is still one of the song's (a clip change may have replaced or deleted the one bent).
bool inSong(Output const* output) {
	for (Output* o = currentSong->firstOutput; o != nullptr; o = o->next) {
		if (o == output) {
			return true;
		}
	}
	return false;
}

/// An instrument bent as a MIDI keyboard's pitch wheel on its channel bends it: a melodic instrument's X_PITCH_BEND in
/// its expression parameters (MelodicInstrument::receivedPitchBend(), MIDIMatchType::CHANNEL), which its voices scale
/// by the sound's main bend range, recorded when recording; a kit's every drum at the main bend range's level
/// (Kit::receivedPitchBendForKit()). Not the per-finger polyphonic expression
/// (polyphonicExpressionEventPossiblyToRecord()): its voices scale that by the MPE bend range, 48 semitones by default.
/// Through the output's active clip.
void bendOutput(Output* output, int value) {
	char modelStackMemory[MODEL_STACK_MAX_SIZE];
	ModelStackWithTimelineCounter* modelStack =
	    setupModelStackWithTimelineCounter(modelStackMemory, currentSong, output->getActiveClip());
	auto const lsb = uint8_t(value & 0x7F);
	auto const msb = uint8_t(value >> 7);
	if (output->type == OutputType::KIT) {
		Kit* kit = static_cast<Kit*>(output);
		for (Drum* drum = kit->firstDrum; drum != nullptr; drum = drum->next) {
			kit->receivedPitchBendForDrum(modelStack, drum, lsb, msb, MIDIMatchType::CHANNEL, 0, nullptr);
		}
	}
	else if (output->type == OutputType::SYNTH || output->type == OutputType::MIDI_OUT
	         || output->type == OutputType::CV) {
		int32_t const newValue = int32_t(uint32_t(value - Bend::kCenter) << 18); // As receivedPitchBend() makes it
		static_cast<MelodicInstrument*>(output)->processParamFromInputMIDIChannel(CC_NUMBER_PITCH_BEND, newValue,
		                                                                          modelStack);
	}
}

/// The instrument of the clip that is up bent to this; the center to the one bent, if another was.
void bend(int value) {
	if (bent != nullptr && !inSong(bent)) {
		bent = nullptr;
	}
	Clip* clip = getCurrentClip();
	Output* up = clip != nullptr && clip->type == ClipType::INSTRUMENT ? clip->output : nullptr;
	if (bent != nullptr && (value == Bend::kCenter || bent != up)) {
		bendOutput(bent, Bend::kCenter);
		bent = nullptr;
	}
	if (value != Bend::kCenter && up != nullptr) {
		bendOutput(up, value);
		bent = up;
	}
}

/// How far the surface's swipe reaches between two places: its clamp needs the rows exactly only this near.
constexpr int kReach = 8;

/// Rows the view could scroll from where it is this way (1 up, -1 down), as InstrumentClipView::scrollVertical_limit()
/// lets the Y encoder: a kit's rows from 1 - kDisplayHeight to its last row; a melodic clip's while its notes stay in
/// range (InstrumentClip::isScrollWithinRange()), counted exactly up to kReach, and past that taken from where notes 0
/// and 127 are (the LED's point only needs the proportion), so a poll costs at most kReach checks a way.
int rowsThatWay(InstrumentClip* clip, int direction) {
	if (clip->output->type == OutputType::KIT) {
		return direction > 0 ? std::max<int>(clip->getNumNoteRows() - 1 - clip->yScroll, 0)
		                     : std::max<int>(clip->yScroll - (1 - kDisplayHeight), 0);
	}
	for (int rows = 0; rows < kReach; rows++) {
		int32_t const amount = direction * (rows + 1);
		int32_t const yNote = clip->getYNoteFromYDisplay(direction > 0 ? kDisplayHeight - 1 + amount : amount, currentSong);
		if (!clip->isScrollWithinRange(amount, yNote)) {
			return rows;
		}
	}
	int32_t const far = direction > 0
	                        ? clip->getYVisualFromYNote(127, currentSong) - (clip->yScroll + kDisplayHeight - 1)
	                        : clip->yScroll - clip->getYVisualFromYNote(0, currentSong);
	return std::max<int>(far, kReach);
}

} // namespace

std::optional<RowPlace> rowPlace() {
	if (currentSong == nullptr || getCurrentUI() != &instrumentClipView) {
		return std::nullopt;
	}
	Clip* const current = getCurrentClip(); // None in a song just made (getCurrentInstrumentClip() takes it there is one)
	if (current == nullptr || current->type != ClipType::INSTRUMENT || current->output == nullptr) {
		return std::nullopt;
	}
	auto* const clip = static_cast<InstrumentClip*>(current);
	return RowPlace{rowsThatWay(clip, -1), rowsThatWay(clip, 1)};
}

void forgetSong() {
	heldOver = offCenter;
	bent = nullptr;
}

void reset() {
	heldOver = offCenter = false;
	bent = nullptr;
}

} // namespace touch_strip_command

namespace command_path {

bool act(Bend const& command, bool songIsGone) {
	using namespace touch_strip_command;
	offCenter = command.value != Bend::kCenter;
	if (songIsGone || heldOver) {
		heldOver = offCenter; // The center ends it, and has nothing to put back: what was bent went with its song
		return false;
	}
	bend(command.value);
	return false;
}

} // namespace command_path
