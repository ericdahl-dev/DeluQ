// The export page's commands in the running firmware (Dex 6fqh5r4o; docs/ux/push-export-page.md): the page opened and closed, an
// export started and canceled (command_path::ExportPage), and what is said of them (export_command.h). The export itself is a
// process of its own, which export_job.h looks after; here is what only the engine can do for it: stop the song as Play does,
// refuse while something is in the way, and write the song as it is now, unsaved work with it, to a file of its own, with the
// card's song and the undo history as they were (song_changes.h).
//
// All on the firmware's thread, but for the song's file, which a thread of its own writes: nothing here opens a file.
#pragma once
#include "export_job.h"
#include <functional>
#include <string>

namespace export_command {

struct Setup {
	export_job::Places places; ///< With no exporter there is no export: the page has no way in
	export_job::Limits limits;
	/// Where the song's file goes for as long as its export runs: a folder that is made, on a disk with room for a song's file.
	std::string songs;
	std::function<bool()> take; ///< Whether a WAV take runs; null: there is none
	std::function<void(std::string const&)> log;
};

/// Makes the job, which clears what a power cut left of an export. Once, before the first command; again only after shutDown().
void configure(Setup setup);
/// The engine stops: an export under way is canceled first, and its folder is gone when this returns.
void shutDown();
/// Each run of the command path: what the song and the export are like is said, if it is new.
void tend();
/// The song as it is now, as the text of its file. Empty with no song.
std::string songAsItIs();

} // namespace export_command
