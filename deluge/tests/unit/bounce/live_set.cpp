#include "live_set.h"
#include "export_folder.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string_view>
#include <strings.h>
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

constexpr char const* kWholeKit = "WHOLE KIT";

/// A file in one of the folders that the Deluge records to.
bool isARecording(std::string const& file) {
	for (char const* const folder : {"SAMPLES/RECORD/", "SAMPLES/CLIPS/", "SAMPLES/RESAMPLE/"}) {
		if (strncasecmp(file.c_str(), folder, std::strlen(folder)) == 0) {
			return true;
		}
	}
	return false;
}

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

LiveSet liveSetOf(ClipLoops const& loops, bool kitsAreGroups) {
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

	auto const isIn = [&](int column, std::pair<int, int> const& place, auto const& which) {
		return std::any_of(loops.clips.begin(), loops.clips.end(), [&](ClipLoop const& clip) {
			return clip.column == column && clip.section == place.first && clip.inSection == place.second && which(clip); });
	};
	// A loop that plays on keeps its ducking even when the clip that ducks it changes.
	for (auto const& [place, scene] : sceneOf) {
		if (place.second == 1) {
			continue;
		}
		auto const first = std::pair{place.first, 1};
		auto const sends = [](ClipLoop const& clip) { return clip.ducksOthers; };
		auto const hasClip = [](ClipLoop const&) { return true; };
		for (TrackOfClips const& source : loops.tracks) {
			if (!isIn(source.column, place, hasClip) || !(isIn(source.column, first, sends) || isIn(source.column, place, sends))) {
				continue;
			}
			for (TrackOfClips const& track : loops.tracks) {
				if (!isIn(track.column, place, hasClip) && isIn(track.column, first, [](ClipLoop const& clip) { return clip.ducked && !clip.file.empty(); })) {
					set.notes.push_back(set.scenes[scene].name + ": " + nameOf(track) + " plays on with the ducking of " + placeName(place.first, 1)
					                    + ". It can't follow the new clip on " + nameOf(source) + ".");
				}
			}
		}
	}
	auto const put = [&](LiveTrack& track, ClipLoop const& clip) {
		uint64_t const sound = clip.frames * (clip.stereo ? 6 : 3);
		LiveSlot& slot = track.slots[sceneOf.at({clip.section, clip.inSection})];
		std::string const name = clip.name.empty() ? placeName(clip) : clip.name;
		if (track.plugin) {
			slot.notes = NoteLoop{name, clip.asNotes->beats, clip.asNotes->notes};
		}
		else {
			slot.loop = AudioLoop{name, clip.file, 44 + sound + sound % 2, clip.frames, clip.beats};
		}
	};
	// drum: its number in the kit; 0: all of the track.
	auto const add = [&](TrackOfClips const& from, std::string const& name, int drum) -> LiveTrack& {
		LiveTrack track{name, liveColor(from.color), std::vector<LiveSlot>(set.scenes.size())};
		track.column = from.column;
		if (AsNotes const decided = asNotes(loops, from); decided) {
			track.plugin = LivePlugin{decided.sound->plugin, decided.sound->state, decided.sound->knobs};
		}
		for (ClipLoop const& clip : loops.clips) {
			if (clip.column == from.column && clip.drum == drum && !clip.file.empty()) {
				put(track, clip);
			}
		}
		// In the scene of a further clip in a section, a track without such a clip plays on. One that has it, but silent, stops: a drum too, if its kit has it.
		for (auto const& [place, scene] : sceneOf) {
			bool const playsOn = place.second > 1 && !isIn(from.column, place, [](auto const&) { return true; })
			                     && isIn(from.column, {place.first, 1}, [](ClipLoop const& clip) { return !clip.file.empty(); });
			track.slots[scene].stops = !playsOn;
		}
		set.tracks.push_back(std::move(track));
		return set.tracks.back();
	};
	for (TrackOfClips const& from : byColumn(loops.tracks)) {
		std::map<int, std::string> drums; // those that sound in any clip, by their place in the kit
		bool whole = false;
		for (ClipLoop const& clip : loops.clips) {
			if (clip.column == from.column && clip.drum > 0 && !clip.file.empty()) {
				drums.emplace(clip.drum, clip.drumName);
			}
			whole |= clip.column == from.column && clip.drum == 0 && !clip.file.empty();
		}
		std::string const name = nameOf(from);
		if (drums.empty()) {
			add(from, name, 0);
			continue;
		}
		if (kitsAreGroups) {
			LiveTrack group{name, liveColor(from.color), std::vector<LiveSlot>(set.scenes.size())};
			group.isGroup = true;
			group.column = from.column;
			set.tracks.push_back(std::move(group));
		}
		std::string const before = kitsAreGroups ? "" : name + " ";
		for (auto const& [number, drum] : drums) {
			add(from, before + drum, number).inGroup = kitsAreGroups;
		}
		if (whole) {
			LiveTrack& kit = add(from, before + kWholeKit, 0);
			kit.inGroup = kitsAreGroups;
			kit.muted = true;
		}
	}
	if (!loops.returns.empty()) {
		LiveTrack returns{loops.returns.front().track, liveColor("#ffffff"), std::vector<LiveSlot>(set.scenes.size())};
		for (ClipLoop const& clip : loops.returns) {
			if (!clip.file.empty()) {
				put(returns, clip);
			}
		}
		set.tracks.push_back(std::move(returns));
	}
	return set;
}

namespace {
size_t clipsOn(LiveTrack const& track) {
	return size_t(std::count_if(track.slots.begin(), track.slots.end(), [](LiveSlot const& slot) { return slot.loop || slot.notes; }));
}
/// What the loops don't have, each thing once, and where: "SECTION 1, SECTION 2".
std::string whatIsntThere(std::vector<ClipLoop const*> const& loops) {
	std::vector<std::pair<std::string, std::string>> all; // what, where
	for (ClipLoop const* clip : loops) {
		for (std::string const& note : clip->notes) {
			auto const same = std::find_if(all.begin(), all.end(), [&](auto const& told) { return told.first == note; });
			std::string const where = placeName(*clip) + (clip->drum > 0 ? " " + clip->drumName : "");
			if (same == all.end()) {
				all.emplace_back(note, where);
			}
			else {
				same->second += ", " + where;
			}
		}
	}
	std::string text;
	for (auto const& [what, where] : all) {
		text += "    - " + where + ": " + what + "\n";
	}
	return text;
}
/// Those of a track's clips that aren't in the set, and why.
std::string noLoops(std::vector<ClipLoop const*> const& all) {
	std::string text;
	for (ClipLoop const* clip : all) {
		if (clip->file.empty() && !isSilentDrum(*clip)) {
			text += "    - no clip for " + placeName(*clip) + (clip->drum > 0 ? " " + clip->drumName : "") + ": "
			        + (clip->missing.empty() ? "it makes no sound" : "MISSING, " + clip->missing) + "\n";
		}
	}
	return text;
}
std::string trackReport(ClipLoops const& loops, LiveSet const& set, TrackOfClips const& of) {
	std::vector<LiveTrack const*> its;
	size_t clips = 0;
	bool group = false;
	for (LiveTrack const& track : set.tracks) {
		if (track.column == of.column) {
			group |= track.isGroup;
			clips += clipsOn(track);
			if (!track.isGroup) {
				its.push_back(&track);
			}
		}
	}
	std::string text = "  " + std::to_string(of.column) + " " + nameOf(of) + ": ";
	if (!sounds(of)) {
		return text + "an empty track: it plays another instrument over MIDI or CV\n";
	}
	std::vector<ClipLoop const*> all;
	std::vector<ClipLoop const*> sounding;
	std::map<int, std::pair<std::string, bool>> drums; // each: its name, and whether it sounds or should
	for (ClipLoop const& clip : loops.clips) {
		if (clip.column == of.column) {
			all.push_back(&clip);
			if (!clip.file.empty()) {
				sounding.push_back(&clip);
			}
			if (clip.drum > 0) {
				auto& drum = drums[clip.drum];
				drum.first = clip.drumName;
				drum.second |= !isSilentDrum(clip);
			}
		}
	}
	bool const isKit = std::any_of(sounding.begin(), sounding.end(), [](ClipLoop const* clip) { return clip->drum > 0; });
	if (isKit) {
		text += std::string("a kit, as ") + (group ? "a group of " : "") + counted(its.size(), "audio track") + ", " + counted(clips, "looping clip") + "\n";
	}
	else if (clips > 0 && its.front()->plugin) {
		text += std::string("notes for the ") + infoOf(its.front()->plugin->plugin).name + " plugin (" + asNotes(loops, of).sound->synth + "), " + counted(clips, "looping clip") + "\n";
		return text + noLoops(all);
	}
	else if (clips > 0) {
		text += "audio, " + counted(clips, "looping clip") + "\n";
		if (loops.withNotes) {
			for (std::string const& why : asNotes(loops, of).why) {
				text += "    - audio, since " + why + "\n";
			}
		}
	}
	else {
		text += all.empty() ? "an empty track: it has no clip in the song view\n" : "an empty track\n";
	}
	if (of.kitEffects && isKit) {
		text += std::string("    - The kit has effects over all of its drums together, which can't be split: the drums are without them. ") + kWholeKit
		        + " has the kit with\n      them, and is muted. To hear the kit as on DeluQ, unmute it and mute the drums.\n";
	}
	std::string silent;
	for (auto const& [number, drum] : drums) {
		silent += drum.second ? "" : (silent.empty() ? "" : ", ") + drum.first;
	}
	if (!silent.empty()) {
		text += "    - no track for " + silent + ": " + (silent.find(", ") == std::string::npos ? "it makes" : "they make") + " no sound\n";
	}
	if (of.drumsElsewhere > 0) {
		text += "    - no track for " + counted(size_t(of.drumsElsewhere), "drum") + " that " + (of.drumsElsewhere == 1 ? "plays" : "play") + " another instrument over MIDI or a gate\n";
	}
	return text + noLoops(all) + whatIsntThere(sounding);
}
std::string returnsReport(ClipLoops const& loops, LiveSet const& set) {
	std::vector<ClipLoop const*> there;
	std::string text;
	for (ClipLoop const& clip : loops.returns) {
		if (!clip.file.empty()) {
			there.push_back(&clip);
		}
		else {
			text += "    - no clip for " + placeName(clip) + ": MISSING, " + clip.missing + "\n";
		}
	}
	if (loops.returns.empty()) {
		return "  No track for the reverb and HAZE: nothing in the song view sends to them.\n";
	}
	return "  " + set.tracks.back().name + ": audio, " + counted(there.size(), "looping clip") + ", one for each scene that sends to them\n" + text
	       + "    - It is what the scene as a whole sends, as on DeluQ. So a track that you mute, turn down or change, or a clip from another scene, is still\n"
	         "      heard, or missing, in it. Mute it if you put a reverb of your own on.\n"
	         "    - At a scene's start it has the reverb of the round before in it already, and at a stop its tail is cut off.\n"
	       + whatIsntThere(there);
}
/// The files named by the song, with recordings listed separately by folder.
std::string samplesReport(ClipLoops const& loops) {
	std::string text = "\nBEFORE YOU PASS IT ON\n";
	if (loops.samples.empty()) {
		return text + "  No track plays a sample or a wavetable from a file.\n";
	}
	auto const list = [&](bool recorded) {
		std::string files;
		for (SampleOfClips const& sample : loops.samples) {
			if (isARecording(sample.file) == recorded) {
				files += "    " + sample.file + ": ";
				if (sample.column != 0) {
					files += "column " + std::to_string(sample.column) + " " + sample.track + " ";
				}
				files += sample.missing ? "(missing or can't be played)\n" : sample.played ? "(played)\n" : "(not played)\n";
			}
		}
		return files;
	};
	if (std::string const files = list(false); !files.empty()) {
		text += "  The song names these files. Check the terms before sharing factory samples or samples from a pack.\n"
		        "  A drum in a file of its own can be close to the original sample.\n" + files;
	}
	if (std::string const files = list(true); !files.empty()) {
		text += "  These were recorded on DeluQ or a Deluge, going by their folder. They are yours if what was recorded was:\n" + files;
	}
	return text;
}
} // namespace

namespace {
/// Which plugins the tracks with notes need, if there are any.
std::string pluginsReport(LiveSet const& set) {
	std::string needed;
	int count = 0;
	bool delugeSynth = false;
	for (Plugin const plugin : {Plugin::DELUQ, Plugin::DELUGE_SYNTH}) {
		if (std::any_of(set.tracks.begin(), set.tracks.end(), [&](LiveTrack const& track) { return track.plugin && track.plugin->plugin == plugin; })) {
			needed += std::string(count++ > 0 ? "and " : "") + "the " + infoOf(plugin).name + " plugin, " + infoOf(plugin).version + " or later, ";
			delugeSynth |= plugin == Plugin::DELUGE_SYNTH;
		}
	}
	if (count == 0) {
		return "";
	}
	std::string text = "Tracks with notes need " + needed + "as VST3 on the computer. Without it they are silent: their audio is in Clips too, and an export\n"
	                   "without --notes has it in the set. The plugin adds no reverb: that is in REVERB AND HAZE, as for the other tracks.\n";
	if (delugeSynth) {
		text += "DelugeSynth is another developer's plugin (deluge-vst), for the Deluge's own synths. Versions before 0.3.0 play each note up to 1.5 ms late.\n";
	}
	return text;
}
} // namespace

std::string liveSetReport(ClipLoops const& loops, LiveSet const& set, std::string const& file, std::vector<std::string> const& fullLength) {
	std::string text = loops.song + " as a set for Ableton Live\n\n";
	if (file.empty()) {
		text += "There is no set: no clip of the song view has a loop.\n";
	}
	else {
		size_t const groups = size_t(std::count_if(set.tracks.begin(), set.tracks.end(), [](LiveTrack const& track) { return track.isGroup; }));
		text += file + ": " + counted(set.tracks.size() - groups, "track") + (groups > 0 ? " and " + counted(groups, "group") : "") + ", " + counted(set.scenes.size(), "scene")
		        + ", " + tempoAsText(set.tempo) + " BPM, " + signatureAsText(set.signature) + ". Made for Live 12.4. It needs the folder it is in; move them together.\n";
	}
	for (std::string const& note : set.notes) {
		text += note + "\n";
	}
	text += pluginsReport(set);

	text += "\nTRACKS\n";
	for (TrackOfClips const& track : byColumn(loops.tracks)) {
		text += trackReport(loops, set, track);
	}
	text += returnsReport(loops, set);

	text += "\nSCENES\n";
	for (size_t i = 0; i < set.scenes.size(); i++) {
		size_t const clips = size_t(std::count_if(set.tracks.begin(), set.tracks.end(), [&](LiveTrack const& track) { return track.slots[i].loop || track.slots[i].notes; }));
		text += "  " + set.scenes[i].name + ": " + counted(clips, "clip") + (set.scenesSetTheirSignature() ? ", " + signatureAsText(set.scenes[i].signature) : "");
		text += set.scenes[i].name.find(" CLIP ") != std::string::npos
		            ? ", in place of the same track's in the scene of the section; the section's other clips play on\n"
		            : "\n";
	}
	text += "  A scene as it is launched adds up to the same on DeluQ ahead of the song's own effects, to within about 66 dB under full scale, but for what is told of\n"
	        "  above.\n";

	text += "\nNOT IN THE SET\n";
	text += "  - The song's own effects, compressor, volume and master.\n";
	text += "  - The arrangement.\n";
	if (!fullLength.empty()) {
		text += "  These files have the song at full length, the reverb and HAZE too if it has them. All begin together, so they can be put side\n"
		        "  by side in Live's Arrangement:\n";
		for (std::string const& name : fullLength) {
			text += "    " + name + "\n";
		}
	}
	return text + samplesReport(loops);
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
