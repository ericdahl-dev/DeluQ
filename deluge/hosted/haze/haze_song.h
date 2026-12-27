/* SPDX-License-Identifier: GPL-3.0-or-later */
// HAZE in a song's file, and over a song's tracks (engine patch 0083). For the firmware's own code: it needs its classes.
//
// Three elements of the song itself, each written only if it says something a new song doesn't, so a song without HAZE is
// saved as it always was:
//   <deluqHaze mode="0" spread="90" position0="15" ... return1="49" />     every setting, both modes', by haze_values.h's numbers
//   <deluqHazeSends> <send track="3" amount="64" /> ...                    track: its place among the song's instruments
//   <deluqHazeShares> <share track="3" drum="0" percent="0" /> ...         drum: its place in that kit
// A real Deluge's song loader skips an element of the song it doesn't know, whole, as an older DeluQ's does
// (Song::readFromFile(), reader.exitTag()), so either loads the song and plays it without HAZE. Saved there, it has lost it.
// Nothing is in a track's or a drum's own element, so no preset ever has any of it.
#pragma once
#include "haze/haze.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/output.h"
#include "processing/sound/sound_drum.h"
#include "storage/storage_manager.h"
#include <cstring>

namespace hosted::haze {

/// Whether a track has a sound that can be sent.
inline bool canSend(Output const& output) {
	return output.type == OutputType::SYNTH || output.type == OutputType::KIT || output.type == OutputType::AUDIO;
}

/// Calls each(drum's place, its share) for the kit's drums that have a sound of their own.
template <typename Each>
void forEachShare(Kit& kit, Each each) {
	int32_t place = 0;
	for (Drum* drum = kit.firstDrum; drum != nullptr; drum = drum->next, place++) {
		if (drum->type == DrumType::SOUND) {
			each(place, static_cast<SoundDrum*>(drum)->hazeShare);
		}
	}
}

/// Refresh the kit's routing. A whole kit sends its mix, otherwise at least one drum must take a share.
inline bool refreshShares(Kit& kit) {
	bool byDrum = false;
	bool any = false;
	forEachShare(kit, [&](int32_t, Share& share) {
		byDrum |= share.percent != kFullShare;
		any |= share.percent != 0;
	});
	kit.hazeSend.byDrum = byDrum;
	return !byDrum || any;
}

/// Whether a track sends: a kit whose drums are all out doesn't, a muted one does.
inline bool doesSend(Output& output) {
	if (output.type == OutputType::KIT && (output.hazeSend.amount != 0 || output.hazeSend.byDrum)) {
		bool const any = refreshShares(static_cast<Kit&>(output));
		return output.hazeSend.amount != 0 && any;
	}
	return output.hazeSend.amount != 0 && canSend(output);
}
template <typename Song>
bool anySends(Song& song) {
	// A drum may have been removed since the last edit. Visit even kits after the first send.
	bool any = false;
	for (Output* output = song.firstOutput; output != nullptr; output = output->next) {
		any |= doesSend(*output);
	}
	return any;
}

namespace song_file {
inline constexpr char const* kControlNames[kControls] = {"position", "size",     "pitch",  "density",
                                                         "smooth",   "feedback", "reverb", "return"};

/// A setting's name: the control's, and the mode's number.
struct Name {
	char text[16];
	Name(int32_t mode, int32_t control) {
		size_t const length = strlen(kControlNames[control]);
		memcpy(text, kControlNames[control], length);
		text[length] = char('0' + mode);
		text[length + 1] = 0;
	}
};
} // namespace song_file

template <typename Song>
void writeToFile(Serializer& writer, Song& song) {
	using namespace song_file;
	Settings const& settings = song.haze.settings;
	if (settings != Settings{}) {
		writer.writeOpeningTagBeginning("deluqHaze");
		writer.writeAttribute("mode", int32_t(settings.mode));
		writer.writeAttribute("spread", settings.spread);
		for (int32_t mode = 0; mode < kModes; mode++) {
			for (int32_t control = 0; control < kControls; control++) {
				writer.writeAttribute(Name(mode, control).text, settings.get(Mode(mode), Control(control)));
			}
		}
		writer.closeTag();
	}

	bool sends = false;
	bool shares = false;
	int32_t track = 0;
	for (Output* output = song.firstOutput; output != nullptr; output = output->next, track++) {
		if (output->hazeSend.amount == 0) {
			continue;
		}
		if (!sends) {
			writer.writeArrayStart("deluqHazeSends");
			sends = true;
		}
		writer.writeOpeningTagBeginning("send", true);
		writer.writeAttribute("track", track, false);
		writer.writeAttribute("amount", output->hazeSend.amount, false);
		writer.closeTag(true);
	}
	if (sends) {
		writer.writeArrayEnding("deluqHazeSends");
	}

	track = 0;
	for (Output* output = song.firstOutput; output != nullptr; output = output->next, track++) {
		if (output->type != OutputType::KIT) {
			continue;
		}
		forEachShare(static_cast<Kit&>(*output), [&](int32_t place, Share& share) {
			if (share.percent == kFullShare) {
				return;
			}
			if (!shares) {
				writer.writeArrayStart("deluqHazeShares");
				shares = true;
			}
			writer.writeOpeningTagBeginning("share", true);
			writer.writeAttribute("track", track, false);
			writer.writeAttribute("drum", place, false);
			writer.writeAttribute("percent", share.percent, false);
			writer.closeTag(true);
		});
	}
	if (shares) {
		writer.writeArrayEnding("deluqHazeShares");
	}
}

/// Reads one of the three; false if the tag is none of them. After the song's instruments, as it is written.
template <typename Song>
bool readTag(Deserializer& reader, char const* tagName, Song& song) {
	using namespace song_file;
	if (strcmp(tagName, "deluqHaze") == 0) {
		Settings& settings = song.haze.settings;
		reader.match('{');
		while (*(tagName = reader.readNextTagOrAttributeName())) {
			if (strcmp(tagName, "mode") == 0) {
				int32_t const mode = reader.readTagOrAttributeValueInt();
				// One of a later DeluQ's plays as the first there is
				settings.mode = mode >= 0 && mode < kModes ? Mode(mode) : Mode::granular;
			}
			else if (strcmp(tagName, "spread") == 0) {
				settings.spread = int8_t(std::clamp<int32_t>(reader.readTagOrAttributeValueInt(), 0, 100));
			}
			else {
				for (int32_t i = 0; i < kModes * kControls; i++) {
					int32_t const mode = i / kControls;
					int32_t const control = i % kControls;
					if (strcmp(tagName, Name(mode, control).text) == 0) {
						settings.set(Mode(mode), Control(control), reader.readTagOrAttributeValueInt());
						break;
					}
				}
			}
			reader.exitTag(tagName);
		}
		reader.exitTag("deluqHaze", true);
		return true;
	}
	bool const shares = strcmp(tagName, "deluqHazeShares") == 0;
	if (!shares && strcmp(tagName, "deluqHazeSends") != 0) {
		return false;
	}
	reader.match('[');
	while (reader.match('{') && *(tagName = reader.readNextTagOrAttributeName())) {
		if (strcmp(tagName, shares ? "share" : "send") != 0) {
			reader.exitTag(tagName);
			continue;
		}
		int32_t track = -1;
		int32_t drum = -1;
		int32_t value = shares ? kFullShare : 0;
		reader.match('{');
		while (*(tagName = reader.readNextTagOrAttributeName())) {
			if (strcmp(tagName, "track") == 0) {
				track = reader.readTagOrAttributeValueInt();
			}
			else if (strcmp(tagName, "drum") == 0) {
				drum = reader.readTagOrAttributeValueInt();
			}
			else if (strcmp(tagName, shares ? "percent" : "amount") == 0) {
				value = reader.readTagOrAttributeValueInt();
			}
			reader.exitTag(tagName);
		}
		reader.match('}');
		reader.exitTag(shares ? "share" : "send", true);

		Output* output = track >= 0 ? song.firstOutput : nullptr;
		for (; output != nullptr && track > 0; track--) {
			output = output->next;
		}
		if (output == nullptr) {
			continue;
		}
		if (!shares) {
			output->hazeSend.amount = uint8_t(std::clamp<int32_t>(value, 0, kMostSend));
		}
		else if (output->type == OutputType::KIT) {
			forEachShare(static_cast<Kit&>(*output), [&](int32_t place, Share& share) {
				if (place == drum) {
					share.percent = share.loaded = uint8_t(std::clamp<int32_t>(value, 0, kFullShare));
					share.now = share.gain();
					share.rendered = false;
				}
			});
			refreshShares(static_cast<Kit&>(*output));
		}
	}
	reader.match(']');
	reader.exitTag(shares ? "deluqHazeShares" : "deluqHazeSends");
	return true;
}

} // namespace hosted::haze
