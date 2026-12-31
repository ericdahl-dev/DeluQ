#include "live_set.h"
#include "export_folder.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <string_view>
#include <utility>

namespace bounce {
namespace {
/// Live's palette, as its color menus show it, row by row.
constexpr std::array<uint32_t, 70> kPalette = {
    0xFF94A6, 0xFFA529, 0xCC9927, 0xF7F47C, 0xBFFB00, 0x1AFF2F, 0x25FFA8, 0x5CFFE8, 0x8BC5FF, 0x5480E4, 0x92A7FF, 0xD86CE4, 0xE553A0, 0xFFFFFF, //
    0xFF3636, 0xF66C03, 0x99724B, 0xFFF034, 0x87FF67, 0x3DC300, 0x00BFAF, 0x19E9FF, 0x10A4EE, 0x007DC0, 0x886CE4, 0xB677C6, 0xFF39D4, 0xD0D0D0, //
    0xE2675A, 0xFFA374, 0xD3AD71, 0xEDFFAE, 0xD2E498, 0xBAD074, 0x9BC48D, 0xD4FDE1, 0xCDF1F8, 0xB9C1E3, 0xCDBBE4, 0xAE98E5, 0xE5DCE1, 0xA9A9A9, //
    0xC6928B, 0xB78256, 0x99836A, 0xBFBA69, 0xA6BE00, 0x7DB04D, 0x88C2BA, 0x9BB3C4, 0x85A5C2, 0x8393CC, 0xA595B5, 0xBF9FBE, 0xBC7196, 0x7B7B7B, //
    0xAF3333, 0xA95131, 0x724F41, 0xDBC300, 0x85961F, 0x539F31, 0x0A9C8E, 0x236384, 0x1A2F96, 0x2F52A2, 0x624BAD, 0xA34BAD, 0xCC2E6E, 0x3C3C3C};

/// Live's own limits.
constexpr double kSlowest = 20;
constexpr double kFastest = 999;

bool sounds(TrackOfClips const& track) {
	return std::string_view(track.kind) == "synth" || std::string_view(track.kind) == "kit" || std::string_view(track.kind) == "audio";
}
std::string counted(size_t count, std::string const& what) {
	return std::to_string(count) + " " + what + (count == 1 ? "" : "s");
}
std::string placeName(int section, int inSection) {
	return "SECTION " + std::to_string(section) + (inSection > 1 ? " CLIP " + std::to_string(inSection) : "");
}
std::string placeName(ClipLoop const& clip) {
	return placeName(clip.section, clip.inSection);
}
/// In the song view's order.
std::vector<TrackOfClips> byColumn(std::vector<TrackOfClips> tracks) {
	std::stable_sort(tracks.begin(), tracks.end(), [](auto const& a, auto const& b) { return a.column < b.column; });
	return tracks;
}
/// A MIDI or CV track has no name of its own.
std::string nameOf(TrackOfClips const& track) {
	if (!track.name.empty()) {
		return track.name;
	}
	return (sounds(track) ? "TRACK " : std::string_view(track.kind) == "midi" ? "MIDI " : "CV ") + std::to_string(track.column);
}
std::string tempoAsText(double tempo) {
	std::string text = std::to_string(tempo);
	text.erase(text.find_last_not_of('0') + 1);
	return text.back() == '.' ? text.substr(0, text.size() - 1) : text;
}
std::string signatureAsText(Signature const& signature) {
	return std::to_string(signature.beats) + "/" + std::to_string(signature.unit);
}
} // namespace

bool LiveSet::scenesSetTheirSignature() const {
	return std::any_of(scenes.begin(), scenes.end(), [&](LiveScene const& scene) { return scene.signature != signature; });
}

int liveColor(std::string const& color) {
	uint32_t const given = color.size() == 7 ? uint32_t(std::strtoul(color.c_str() + 1, nullptr, 16)) : 0xFFFFFF;
	// As bright as it gets: a hue between two of a pad's three lights has half of each, which would be one of Live's dark colors.
	uint32_t const most = std::max({given & 0xFF, (given >> 8) & 0xFF, given >> 16, 1U});
	auto const off = [&](uint32_t other) {
		int sum = 0;
		for (int const shift : {0, 8, 16}) {
			int const by = int(((given >> shift) & 0xFF) * 255 / most) - int((other >> shift) & 0xFF);
			sum += by * by;
		}
		return sum;
	};
	return int(std::min_element(kPalette.begin(), kPalette.end(), [&](uint32_t a, uint32_t b) { return off(a) < off(b); }) - kPalette.begin());
}

LiveSet liveSetOf(ClipLoops const& loops) {
	LiveSet set;
	set.tempo = std::clamp(loops.tempo, kSlowest, kFastest);
	if (set.tempo != loops.tempo) {
		set.notes.push_back("The song's tempo is " + tempoAsText(loops.tempo) + " BPM. Live goes from 20 to 999, so the set is at " + tempoAsText(set.tempo) + ".");
	}
	auto const signature = [&set](int beats, int unit, std::string const& whose) {
		bool const unitFits = unit == 1 || unit == 2 || unit == 4 || unit == 8 || unit == 16;
		if (unitFits && beats >= 1 && beats <= 99) {
			return Signature{beats, unit};
		}
		set.notes.push_back("Live has no " + std::to_string(beats) + "/" + std::to_string(unit) + " time, so " + whose + " is in 4/4.");
		return Signature{};
	};
	set.signature = signature(loops.beatsInABar, loops.beatUnit, "the set");

	// The scenes: a section's own, then one for each further clip that any track has there.
	std::map<std::pair<int, int>, size_t> sceneOf; // by section, then by which clip in it
	for (SectionOfClips const& section : loops.sections) {
		Signature const own = section.beatsInABar == 0 ? set.signature : signature(section.beatsInABar, section.beatUnit, "section " + std::to_string(section.section));
		int most = 1;
		for (ClipLoop const& clip : loops.clips) {
			most = std::max(most, clip.section == section.section && !clip.file.empty() ? clip.inSection : 1);
		}
		for (int n = 1; n <= most; n++) {
			bool const wanted = n == 1 || std::any_of(loops.clips.begin(), loops.clips.end(), [&](ClipLoop const& clip) {
				return clip.section == section.section && clip.inSection == n && !clip.file.empty();
			});
			if (wanted) {
				sceneOf[{section.section, n}] = set.scenes.size();
				set.scenes.push_back({placeName(section.section, n), liveColor(section.color), own});
			}
		}
	}

	for (TrackOfClips const& from : byColumn(loops.tracks)) {
		LiveTrack track{nameOf(from), liveColor(from.color), std::vector<LiveSlot>(set.scenes.size())};
		for (ClipLoop const& clip : loops.clips) {
			if (clip.column == from.column && !clip.file.empty()) {
				uint64_t const sound = clip.frames * (clip.stereo ? 6 : 3);
				track.slots[sceneOf.at({clip.section, clip.inSection})].loop =
				    AudioLoop{clip.name.empty() ? placeName(clip) : clip.name, clip.file, 44 + sound + sound % 2, clip.frames, clip.beats};
			}
		}
		for (auto const& [which, scene] : sceneOf) {
			track.slots[scene].stops = which.second == 1 || track.slots[scene].loop.has_value() || !track.slots[sceneOf.at({which.first, 1})].loop.has_value();
		}
		set.tracks.push_back(std::move(track));
	}
	return set;
}

std::string liveSetReport(ClipLoops const& loops, LiveSet const& set, std::string const& file, std::vector<std::string> const& fullLength) {
	std::string text = loops.song + " as a set for Ableton Live\n\n";
	if (file.empty()) {
		text += "There is no set: no clip of the song view has a loop.\n";
	}
	else {
		text += file + ": " + counted(set.tracks.size(), "track") + ", " + counted(set.scenes.size(), "scene") + ", " + tempoAsText(set.tempo) + " BPM, "
		        + signatureAsText(set.signature) + ". Made for Live 12.4. It needs the folder it is in; move them together.\n";
	}
	for (std::string const& note : set.notes) {
		text += note + "\n";
	}

	text += "\nTRACKS\n";
	std::vector<TrackOfClips> const tracks = byColumn(loops.tracks);
	for (size_t i = 0; i < tracks.size(); i++) {
		auto const& slots = set.tracks[i].slots;
		size_t const audio = size_t(std::count_if(slots.begin(), slots.end(), [](LiveSlot const& slot) { return slot.loop.has_value(); }));
		text += "  " + std::to_string(tracks[i].column) + " " + set.tracks[i].name + ": ";
		std::vector<ClipLoop const*> without;
		std::vector<ClipLoop const*> inexact;
		bool any = false;
		for (ClipLoop const& clip : loops.clips) {
			if (clip.column == tracks[i].column) {
				any = true;
				if (clip.file.empty()) {
					without.push_back(&clip);
				}
				else if (!clip.notes.empty()) {
					inexact.push_back(&clip);
				}
			}
		}
		if (audio > 0) {
			text += "audio, " + counted(audio, "looping clip") + "\n";
		}
		else if (!sounds(tracks[i])) {
			text += "an empty track: it plays another instrument over MIDI or CV\n";
			continue;
		}
		else {
			text += any ? "an empty track\n" : "an empty track: it has no clip in the song view\n";
		}
		for (ClipLoop const* clip : without) {
			text += "    - no clip for " + placeName(*clip) + ": " + (clip->missing.empty() ? "it makes no sound" : "MISSING, " + clip->missing) + "\n";
		}
		for (ClipLoop const* clip : inexact) {
			for (std::string const& note : clip->notes) {
				text += "    - " + placeName(*clip) + ": " + note + "\n";
			}
		}
	}

	text += "\nSCENES\n";
	for (size_t i = 0; i < set.scenes.size(); i++) {
		size_t const clips = size_t(std::count_if(set.tracks.begin(), set.tracks.end(), [&](LiveTrack const& track) { return track.slots[i].loop.has_value(); }));
		text += "  " + set.scenes[i].name + ": " + counted(clips, "clip") + (set.scenesSetTheirSignature() ? ", " + signatureAsText(set.scenes[i].signature) : "");
		text += set.scenes[i].name.find(" CLIP ") != std::string::npos
		            ? ", in place of the same track's in the scene of the section; the section's other clips play on\n"
		            : "\n";
	}

	text += "\nNOT IN THE SET\n";
	text += "  - The song's reverb and HAZE. The clips are without them.\n";
	text += "  - The song's own effects, compressor, volume and master.\n";
	text += "  - The arrangement.\n";
	if (!fullLength.empty()) {
		text += "  These files have the song at full length, the reverb and HAZE too if it has them. All begin together, so they can be put side\n"
		        "  by side in Live's Arrangement:\n";
		for (std::string const& name : fullLength) {
			text += "    " + name + "\n";
		}
	}
	return text;
}

std::string gzipped(std::string const& bytes) {
	std::string file("\x1f\x8b\x08\0\0\0\0\0\0\xff", 10); // no name, no time: the same set is the same file
	auto const put = [&file](uint32_t number, int count) {
		for (int i = 0; i < count; i++) {
			file += char((number >> (8 * i)) & 0xFF);
		}
	};
	constexpr size_t kMost = 65535; // of a stored block
	size_t at = 0;
	do {
		size_t const count = std::min(kMost, bytes.size() - at);
		file += at + count == bytes.size() ? '\1' : '\0';
		put(uint32_t(count), 2);
		put(uint32_t(~count), 2);
		file.append(bytes, at, count);
		at += count;
	} while (at < bytes.size());
	uint32_t crc = ~0U;
	for (char const c : bytes) {
		crc ^= uint8_t(c);
		for (int bit = 0; bit < 8; bit++) {
			crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320U : 0);
		}
	}
	put(~crc, 4);
	put(uint32_t(bytes.size()), 4);
	return file;
}

std::string writeLiveSet(ExportFolder& folder, ClipLoops const& loops, std::vector<std::string> const& fullLength) {
	LiveSet const set = liveSetOf(loops);
	bool const any = std::any_of(loops.clips.begin(), loops.clips.end(), [](ClipLoop const& clip) { return !clip.file.empty(); });
	std::string const file = any ? inAFileName(loops.song) + ".als" : "";
	if (any && (!folder.add("Ableton Project Info") || !folder.write(file, gzipped(liveSetXml(set))))) {
		return "the set for Live couldn't be written: the disk is full, or a write failed";
	}
	if (!folder.write("REPORT.TXT", liveSetReport(loops, set, file, fullLength))) {
		return "the report couldn't be written: the disk is full, or a write failed";
	}
	return "";
}

} // namespace bounce
