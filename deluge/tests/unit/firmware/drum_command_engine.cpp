#include "drum_command_engine.h"
#include "command_path_engine.h"
#include "definitions_cxx.hpp"
#include "gui/views/instrument_clip_view.h"
#include "mix_command_engine.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/non_audio_drum.h"
#include "model/instrument/kit.h"
#include "model/model_stack.h"
#include "model/note/note_row.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "processing/sound/sound_drum.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <utility>

namespace drum_command {
namespace {

/// The drum each key sounds, from its press to its release.
std::array<Drum*, 8> sounding{};

/// The current clip, if it is a kit's with Affect Entire off: else the keys aren't drums.
InstrumentClip* kitClip() {
	Clip* const clip = currentSong != nullptr ? currentSong->getCurrentClip() : nullptr;
	if (clip == nullptr || clip->output == nullptr || clip->output->type != OutputType::KIT) {
		return nullptr;
	}
	auto* const its = static_cast<InstrumentClip*>(clip);
	return its->affectEntire ? nullptr : its;
}

/// Calls what(place, row) for each row with a drum, from the bottom up, until it returns false.
void eachDrum(InstrumentClip& clip, auto const& what) {
	int place = 0;
	for (int32_t i = 0; i < clip.noteRows.getNumElements(); i++) {
		NoteRow* const row = clip.noteRows.getElement(i);
		if (row->drum != nullptr && !what(place++, *row)) {
			return;
		}
	}
}

void name(Drum const& drum, char (&out)[15]) {
	if (drum.type != DrumType::SOUND) {
		snprintf(out, sizeof out, "%s %d", drum.type == DrumType::MIDI ? "MIDI" : "GATE",
		         static_cast<NonAudioDrum const&>(drum).channel + 1);
		return;
	}
	char const* const whole = static_cast<SoundDrum const&>(drum).drumName.c_str();
	size_t const length = std::strlen(whole);
	constexpr size_t kRoom = sizeof out - 1;
	size_t digits = 0;
	while (length > kRoom && digits < length && std::isdigit(static_cast<unsigned char>(whole[length - 1 - digits])) != 0) {
		digits++;
	}
	digits = digits < kRoom ? digits : 0;
	snprintf(out, sizeof out, "%.*s%s", int(kRoom - digits), whole, whole + length - digits);
}

/// The kit of the song that has that drum still, or null: it may have been deleted while its key was held.
Kit* kitOf(Drum const* drum) {
	for (Output* output = currentSong != nullptr ? currentSong->firstOutput : nullptr; output != nullptr;
	     output = output->next) {
		if (output->type != OutputType::KIT) {
			continue;
		}
		for (Drum const* its = static_cast<Kit*>(output)->firstDrum; its != nullptr; its = its->next) {
			if (its == drum) {
				return static_cast<Kit*>(output);
			}
		}
	}
	return nullptr;
}

/// Starts or ends a drum's sound, as a scene button's audition does (InstrumentClipView::sendAuditionNote()), with the
/// parameters it has in the kit's active clip. Only the sound: what records an audition is the view's
/// (potentiallyRecordAuditionPadAction()), and isn't called. True if it could.
bool sound(Kit& kit, Drum& drum, bool on) {
	auto* const active = static_cast<InstrumentClip*>(kit.getActiveClip());
	if (active == nullptr) {
		return false;
	}
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStackWithNoteRow* const row =
	    active->getNoteRowForDrum(setupModelStackWithTimelineCounter(memory, currentSong, active), &drum);
	NoteRow* const its = row->getNoteRowAllowNull();
	if (!on) {
		kit.endAuditioningForDrum(row, &drum);
		return true;
	}
	if (its == nullptr || (drum.type == DrumType::SOUND && !its->paramManager.containsAnyMainParamCollections())) {
		return false;
	}
	// Not marked as auditioned: the end of a recording would lengthen the row's last note for as long as the mark is there
	// (InstrumentClip::finishLinearRecording()), and nothing of this is to be recorded
	bool const marked = drum.auditioned;
	kit.beginAuditioningforDrum(row, &drum, kit.defaultVelocity, zeroMPEValues);
	drum.auditioned = marked;
	return true;
}

void letGo(int key) {
	Drum* const drum = std::exchange(sounding[size_t(key)], nullptr);
	if (drum == nullptr || std::ranges::find(sounding, drum) != sounding.end()) {
		return; // It didn't sound, or another key holds the same drum
	}
	if (Kit* const kit = kitOf(drum); kit != nullptr) {
		sound(*kit, *drum, false);
	}
}
} // namespace

void describe(engine_status::KitDrums& drums) {
	std::memset(&drums, 0, sizeof drums);
	drums.selected = -1;
	InstrumentClip* const clip = kitClip();
	if (clip == nullptr) {
		return;
	}
	Drum const* const selected = static_cast<Kit*>(clip->output)->selectedDrum;
	eachDrum(*clip, [&](int place, NoteRow const& row) {
		if (place == engine_status::KitDrums::kMost) {
			return false;
		}
		name(*row.drum, drums.names[place]);
		if (row.drum == selected) {
			drums.selected = static_cast<int8_t>(place);
		}
		drums.count++;
		return true;
	});
}

void forgetSong() {
	sounding.fill(nullptr);
}

} // namespace drum_command

namespace command_path {

bool act(SelectDrum const& command) {
	using namespace drum_command;
	InstrumentClip* const clip = kitClip();
	if (clip == nullptr || command.key < 0 || command.key >= int(sounding.size()) || !mix_command::canSelect()) {
		return false;
	}
	int track = 0;
	for (Output const* o = currentSong->firstOutput; o != nullptr && o != clip->output; o = o->next) {
		track++;
	}
	NoteRow* pressed = nullptr;
	eachDrum(*clip, [&](int place, NoteRow& row) {
		if (place == command.drum) {
			pressed = &row;
		}
		return pressed == nullptr;
	});
	if (track != command.track || pressed == nullptr) {
		return false; // Another track by now, or the kit has fewer drums
	}
	auto& kit = *static_cast<Kit*>(clip->output);
	Drum& drum = *pressed->drum;
	letGo(command.key);
	instrumentClipView.setSelectedDrum(&drum);
	// In a playing song it is heard in the beat, and an extra hit would be in the way
	if (playbackHandler.playbackState == 0 || pressed->muted || pressed->hasNoNotes()) {
		bool const already = std::ranges::find(sounding, &drum) != sounding.end();
		if (already || sound(kit, drum, true)) {
			sounding[size_t(command.key)] = &drum;
		}
	}
	return true;
}

bool act(LetGoDrum const& command) {
	if (command.key >= 0 && command.key < int(drum_command::sounding.size())) {
		drum_command::letGo(command.key);
	}
	return false;
}

} // namespace command_path
