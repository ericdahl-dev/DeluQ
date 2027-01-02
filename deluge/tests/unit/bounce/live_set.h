// The export's folder as a set for Ableton Live (Dex umls1ybs): the song view as Live's Session view, with the clips as notes for a plugin
// where it plays them as DeluQ does (track_notes.h; Dex 97qr2sfg), and else as audio, their loops (clip_loops.h).
//
//   <SONG>.als             the set
//   Ableton Project Info/  empty: with it Live takes the folder for a project, and finds the files wherever the folder is moved
//   REPORT.TXT             what became of each track and scene, and what isn't in the set
//
// A track for each of the song's tracks, in the song view's order, a kit's as a group with a track for each of its drums that sounds (Dex ne7w19tr); after
// them one with what the reverb and HAZE add; a scene for each section. A track plays one clip at a time, so its
// second clip in a section has a scene of its own after the section's. Launched there, it takes the first one's place, and the section's
// other clips go on: their slots in that scene have no stop button.
//
// Two steps: liveSetOf() decides what is in the set, and liveSetXml() writes that down in Live's form (live_set_xml.cpp). The report is made
// from the same LiveSet, so it says what the set has.
#pragma once
#include "clip_loops.h"
#include "track_notes.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bounce {

class ExportFolder;

/// A WAV that loops.
struct AudioLoop {
	std::string name;
	std::string file;    ///< Relative to the set, with /
	uint64_t bytes = 0;
	uint64_t frames = 0; ///< At 44.1 kHz
	double beats = 0;    ///< What all of it lasts, in quarter notes
};
/// A MIDI clip that loops.
struct NoteLoop {
	std::string name;
	double beats = 0;
	std::vector<PlayedNote> notes;
};
/// Where a track and a scene cross: a loop of either kind, or none.
struct LiveSlot {
	std::optional<AudioLoop> loop;
	bool stops = true; ///< Without a loop: launching the scene stops the track
	std::optional<NoteLoop> notes;
};
/// The plugin on a track.
struct LivePlugin {
	Plugin plugin = Plugin::DELUQ;
	std::string state;
	std::array<float, kPluginKnobs> knobs{}; ///< Where the DeluQ plugin's eight stand with that state
};
struct LiveTrack {
	std::string name;
	int color = 0; ///< Of Live's palette
	std::vector<LiveSlot> slots; ///< One a scene; a group's are empty
	bool isGroup = false;        ///< The tracks after it that are in one are its
	bool inGroup = false;
	bool muted = false;
	int column = 0;              ///< The song's track that it is, or is of; 0: the returns
	std::optional<LivePlugin> plugin; ///< Its clips are notes for this. Else they are audio
};
struct Signature {
	int beats = 4;
	int unit = 4;
	bool operator==(Signature const&) const = default;
};
struct LiveScene {
	std::string name;
	int color = 0;
	Signature signature = {};
};
struct LiveSet {
	double tempo = 120;
	Signature signature;
	std::vector<LiveTrack> tracks;
	std::vector<LiveScene> scenes;
	/// A section has a time signature of its own: then every scene sets its own, as otherwise the last one launched would go on.
	[[nodiscard]] bool scenesSetTheirSignature() const;
	std::vector<std::string> notes; ///< What of the song Live can't have as it is
};

/// The one switch for sets without groups: Live has opened no set of ours with one yet (2026-12-30). Without them a kit's drums are ordinary tracks
/// side by side, named by their kit too.
constexpr bool kKitsAreGroups = true;

LiveSet liveSetOf(ClipLoops const& loops, bool kitsAreGroups = kKitsAreGroups);

/// The nearest of Live's 70 colors to this one (#rrggbb).
int liveColor(std::string const& color);

/// The set as Live 12.4 has it in its file, ahead of being gzipped.
std::string liveSetXml(LiveSet const& set);

/// As a gzip file, not made smaller: that would need a library, and next to its audio a set is small.
std::string gzipped(std::string const& bytes);

/// fullLength: the names of the tracks' own files in the folder. set: the set's file, or "" if there is none.
std::string liveSetReport(ClipLoops const& loops, LiveSet const& set, std::string const& file, std::vector<std::string> const& fullLength);

/// The set and the report into the folder. What went wrong, or "". A song without a single loop gets the report alone.
std::string writeLiveSet(ExportFolder& folder, ClipLoops const& loops, std::vector<std::string> const& fullLength);

} // namespace bounce
