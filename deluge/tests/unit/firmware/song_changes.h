// Whether the song loaded has changed since a moment (since it was loaded, or saved): its work, which loading another song
// would lose, and apart from it what is only performance: which clips play, mutes and solos, the song's volume, the
// tempo (docs/ux/push-everyday.md).
//
// By what a save would write, not by watching edits: Song::writeToFile() is run with a serializer that writes nothing and
// adds up each value (song_changes.cpp). So no way of editing can be missed, one yet to be made neither, as long as a save
// keeps it; and an edit undone is no change. It is a look and no save: the song's drums and its undo history stay as they
// are, which a save changes (hosted::song_file::drumsForALook). What a save writes of the view (scroll, zoom, the clip selected) is left out.
#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace song_changes {

/// The song as it is, in two numbers: any difference in one is a change.
struct Song {
	uint64_t work = 0;
	uint64_t performance = 0;
	/// The performance in its parts, as the song browser names them: which clips play, mutes and solos; the song's volume;
	/// the tempo.
	uint64_t mutes = 0;
	uint64_t volume = 0;
	uint64_t tempo = 0;
	bool operator==(Song const&) const = default;
};

/// The firmware's thread, outside the audio routine and any card access: the song loaded, as it is now. The audio routine runs
/// meanwhile; the scheduler's other tasks wait, for some milliseconds.
/// each, for tests and to look into a difference: every value taken, by where it is in the song.
enum class Kind : uint8_t { work, performance, view };
Song now(std::function<void(Kind, std::string const& where, std::string const& value)> const& each = nullptr);

/// The song as it is now as the text of a song file, as a save would write it, unsaved work with it: for an export
/// (export_command_engine.h). A look as now() is: nothing is written to the card, the song isn't marked saved, and its drums
/// and undo history stay. Empty with no song. On the firmware's thread, as now().
std::string asAFile();

} // namespace song_changes
