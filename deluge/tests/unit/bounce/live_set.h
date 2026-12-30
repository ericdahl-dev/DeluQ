// The export's folder as a set for Ableton Live (Dex umls1ybs): the song view as Live's Session view, with the clips' loops
// (clip_loops.h) as audio clips.
//
//   <SONG>.als             the set
//   Ableton Project Info/  empty: with it Live takes the folder for a project, and finds the files wherever the folder is moved
//   REPORT.TXT             what became of each track and scene, and what isn't in the set
//
// A track for each of the song's tracks, in the song view's order; a scene for each section. A track plays one clip at a time, so its
// second clip in a section has a scene of its own after the section's. Launched there, it takes the first one's place, and the section's
// other clips go on: their slots in that scene have no stop button.
//
// Two steps: liveSetOf() decides what is in the set, and liveSetXml() writes that down in Live's form (live_set_xml.cpp). The report is made
// from the same LiveSet, so it says what the set has.
#pragma once
#include "clip_loops.h"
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
/// Where a track and a scene cross. (Notes, later, are another kind of content.)
struct LiveSlot {
	std::optional<AudioLoop> loop;
	bool stops = true; ///< Without a loop: launching the scene stops the track
};
struct LiveTrack {
	std::string name;
	int color = 0; ///< Of Live's palette
	std::vector<LiveSlot> slots; ///< One a scene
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

LiveSet liveSetOf(ClipLoops const& loops);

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
