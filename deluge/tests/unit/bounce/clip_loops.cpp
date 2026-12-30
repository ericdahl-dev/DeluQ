#include "clip_loops.h"
#include "clip_rounds.h"
#include "definitions.h"
#include "export_folder.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "model/clip/clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "track_tap.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <utility>

extern Song* currentSong;

namespace bounce {
namespace {
constexpr uint64_t kRate = master_record::kSampleRate;
constexpr uint64_t kFade = kRate / 200; ///< 5 ms
/// A clip plays at least this long, and at least once round, before the round that is kept.
constexpr uint64_t kLeastBefore = 4 * kRate;
/// A tail is timed for as long as this, and a clip plays no longer than this for its sake.
constexpr uint64_t kMostTail = 60 * kRate;
/// A tail is over once nothing was louder than -72 dBFS for this long: longer than an echo of a bar takes to come.
constexpr uint64_t kQuietFor = 5 * kRate;

/// A tail has to end a second within what played before it, or the clip is rendered again. With chance in the sound it may be longer each time.
constexpr int kMostAgain = 2;

/// A clip that a render keeps.
struct Kept {
	size_t loop;     ///< In ClipLoops::clips
	int32_t clip;    ///< In the song's
	size_t column;
	int64_t ticks;   ///< The file's length
	uint64_t before = kLeastBefore; ///< It plays at least this long first
	int again = 0;                  ///< How often it was rendered again for its tail
};
/// Clips that play together. Only some may be kept.
struct Scene {
	std::vector<int32_t> clips;
	std::vector<Kept> kept;
};

/// Ticks to frames at the song's tempo (32.32 fixed-point samples a tick), the part of a frame that is over in 2^-32ths.
struct Frames {
	uint64_t whole;
	uint32_t part;
};
Frames framesOf(int64_t ticks) {
	uint64_t const perTick = currentSong->timePerTimerTickBig;
	uint64_t const low = uint64_t(ticks) * (perTick & 0xFFFFFFFFULL);
	return {uint64_t(ticks) * (perTick >> 32) + (low >> 32), uint32_t(low)};
}

/// One clip's file as it is rendered: hears its track from the song's first frame on.
class Loop {
public:
	Loop(Kept const& kept, master_record::Files& files, std::string const& path) : wav(files, path) {
		Frames const length = framesOf(kept.ticks);
		frames = length.whole + (length.part >> 31);
		int64_t rounds = 1;
		while (framesOf(rounds * kept.ticks).whole < kept.before) {
			rounds++;
		}
		// The engine plays a tick at the whole frame before its time.
		start_ = framesOf(rounds * kept.ticks).whole;
		fade_ = std::min({kFade, frames / 2, start_});
		lead_.resize(fade_);
	}
	[[nodiscard]] uint64_t end() const { return start_ + frames; }
	[[nodiscard]] uint64_t before() const { return start_; }
	void hear(StereoSample const* heard, size_t count) {
		for (size_t i = 0; i < count; i++, at_++) {
			soundsUntil_ = loudest(heard[i]) > kQuiet ? at_ + 1 : soundsUntil_;
			if (at_ >= start_ && at_ < end()) {
				uint64_t const place = at_ - start_;
				StereoSample frame = heard[i];
				if (place >= frames - fade_) {
					size_t const into = size_t(place - (frames - fade_));
					frame.l = faded(frame.l, lead_[into].l, into);
					frame.r = faded(frame.r, lead_[into].r, into);
				}
				wav.write(&frame, 1);
			}
			else if (at_ < start_ && at_ + fade_ >= start_) {
				lead_[size_t(at_ + fade_ - start_)] = heard[i];
			}
		}
	}
	/// How long its sound went on after this frame.
	[[nodiscard]] uint64_t tailAfter(uint64_t frame) const { return soundsUntil_ > frame ? soundsUntil_ - frame : 0; }

	TrackWav wav;
	uint64_t frames = 0;

private:
	/// From one to the other; at the last frame it is the other.
	[[nodiscard]] int32_t faded(int32_t from, int32_t to, size_t at) const {
		return int32_t((int64_t(from) * int64_t(fade_ - 1 - at) + int64_t(to) * int64_t(at + 1)) / int64_t(fade_));
	}
	uint64_t start_ = 0;
	uint64_t fade_ = 0;
	std::vector<StereoSample> lead_; ///< What the song played ahead of the file's first frame
	uint64_t at_ = 0;
	uint64_t soundsUntil_ = 0;
};

Clip& clipAt(int32_t index) {
	return *currentSong->sessionClips.getClipAtIndex(index);
}

/// These clips on in the song view, and no others: whatever was on, soloed, or to be launched.
void turnOn(std::vector<int32_t> const& clips) {
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip& clip = clipAt(i);
		clip.activeIfNoSolo = std::find(clips.begin(), clips.end(), i) != clips.end();
		clip.soloingInSessionMode = false;
		clip.armState = ArmState::OFF;
		clip.launchStyle = LaunchStyle::DEFAULT; // one that plays once would stop
	}
	currentSong->reassessWhetherAnyClipsSoloing();
	currentSong->lastClipInstanceEnteredStartPos = -1; // the song view, though the song was saved in the arranger
	changeRootUI(&sessionView);
	char memory[MODEL_STACK_MAX_SIZE];
	ModelStack* const stack = setupModelStackWithSong(memory, currentSong);
	for (int32_t const i : clips) {
		clipAt(i).output->setActiveClip(stack->addTimelineCounter(&clipAt(i)), PgmChangeSend::NEVER);
	}
}

std::string hex(RGB const& color) {
	std::string text = "#";
	for (uint8_t const part : {color.r, color.g, color.b}) {
		text += "0123456789abcdef"[part >> 4];
		text += "0123456789abcdef"[part & 15];
	}
	return text;
}

char const* kindOf(OutputType type) {
	switch (type) {
	case OutputType::SYNTH:
		return "synth";
	case OutputType::KIT:
		return "kit";
	case OutputType::AUDIO:
		return "audio";
	case OutputType::MIDI_OUT:
		return "midi";
	default:
		return "cv";
	}
}

/// The list of all clips, and the renders that they take.
std::vector<Scene> plan(std::string const& songName, ClipLoops& loops) {
	double const ticksInABeat = currentSong->getBarLength() / 4.0;
	loops.song = songName;
	// To four decimals: the engine has it in samples a tick, which makes 96.99999999998 of 97.
	loops.tempo = std::round(60e4 * kRate / (std::ldexp(double(currentSong->timePerTimerTickBig), -32) * ticksInABeat)) / 1e4;
	loops.beatsInABar = currentSong->timeSignature.beats;
	loops.beatUnit = currentSong->timeSignature.unit;
	std::vector<Column> const all = columns();
	for (Column const& column : all) {
		loops.tracks.push_back({column.number, column.output->name.get(), kindOf(column.output->type), hex(RGB::fromHue(column.output->colour))});
	}

	std::map<int, std::map<size_t, std::vector<int32_t>>> sections; // the clips of each, by column
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		size_t const column = size_t(std::find_if(all.begin(), all.end(), [&](Column const& c) { return c.output == clipAt(i).output; }) - all.begin());
		sections[clipAt(i).section][column].push_back(i);
	}
	std::vector<Scene> scenes;
	for (auto const& [section, byColumn] : sections) {
		loops.sections.push_back({section + 1, hex(currentSong->sections[section].getColour())});
		if (auto const& own = currentSong->sections[section].timeSignature; own.has_value()) {
			loops.sections.back().beatsInABar = own->beats;
			loops.sections.back().beatUnit = own->unit;
		}
		size_t most = 0;
		for (auto const& [column, clips] : byColumn) {
			most = std::max(most, all[column].sounds() ? clips.size() : 0);
		}
		std::vector<Scene> here(most);
		for (size_t n = 0; n < most; n++) {
			// A track without an nth clip plays its first, for what ducks the others.
			for (auto const& [column, clips] : byColumn) {
				if (all[column].sounds()) {
					here[n].clips.push_back(clips[n < clips.size() ? n : 0]);
				}
			}
		}
		for (auto const& [column, clips] : byColumn) {
			for (size_t n = 0; n < clips.size(); n++) {
				Clip& clip = clipAt(clips[n]);
				ClipLoop loop{.column = all[column].number, .track = clip.output->name.get(), .section = section + 1, .inSection = int(n + 1), .name = clip.name.get(),
				              .on = currentSong->isClipActive(&clip), .clipBeats = clip.loopLength / ticksInABeat};
				if (!all[column].sounds()) {
					loop.notes.emplace_back("it plays another instrument over MIDI or CV: no file");
					loops.clips.push_back(std::move(loop));
					continue;
				}
				std::vector<Clip*> others;
				for (int32_t const other : here[n].clips) {
					others.push_back(&clipAt(other));
				}
				Rounds rounds = roundsOf(clip, others);
				loop.file = "Clips/" + all[column].fileName() + " - SECTION " + std::to_string(section + 1)
				            + (n > 0 ? " CLIP " + std::to_string(n + 1) : "") + ".WAV";
				loop.beats = rounds.ticks / ticksInABeat;
				Frames const exact = framesOf(rounds.ticks);
				loop.exactFrames = double(exact.whole) + std::ldexp(double(exact.part), -32);
				loop.notes = std::move(rounds.notes);
				here[n].kept.push_back({loops.clips.size(), clips[n], column, rounds.ticks});
				loops.clips.push_back(std::move(loop));
			}
		}
		std::move(here.begin(), here.end(), std::back_inserter(scenes));
	}
	return scenes;
}

/// Renders the scene, and takes from its list each clip that is done. One that is left has a tail longer than it had played.
std::string render(Scene& scene, ExportFolder& folder, Player const& player, ClipLoops& loops) {
	std::string why;
	if (!player.loadSong(why)) {
		return why;
	}
	turnOn(scene.clips);
	std::vector<std::unique_ptr<Loop>> kept;
	uint64_t end = 0;
	for (Kept const& clip : scene.kept) {
		kept.push_back(std::make_unique<Loop>(clip, folder.files(), folder.pathOf(loops.clips[clip.loop].file)));
		end = std::max(end, kept.back()->end());
	}
	std::vector<Output const*> outputs;
	for (Column const& column : columns()) {
		outputs.push_back(column.output);
	}
	TrackTap tap(outputs, [&](size_t which, StereoSample const* frames, size_t count) {
		for (size_t i = 0; i < kept.size(); i++) {
			if (scene.kept[i].column == which) {
				kept[i]->hear(frames, count);
			}
		}
	});
	auto const take = [&](uint64_t ahead, uint64_t frames) {
		tap.take(ahead, frames);
		loops.renderedSeconds += double(frames) / kRate;
		return player.render(ahead + frames, why);
	};
	uint64_t const ahead = player.ahead();
	player.play();
	bool ok = take(ahead, end);
	player.stop();
	uint64_t longest = 0;
	for (uint64_t rung = 0; ok && rung < kMostTail && rung < longest + kQuietFor;) {
		ok = take(0, kRate);
		rung += kRate;
		for (auto const& loop : kept) {
			longest = std::max(longest, loop->tailAfter(end));
		}
	}
	if (!ok) {
		return why;
	}
	std::vector<Kept> again;
	for (size_t i = 0; i < kept.size(); i++) {
		Loop& loop = *kept[i];
		ClipLoop& told = loops.clips[scene.kept[i].loop];
		uint64_t const tail = loop.tailAfter(end);
		if (tail + kRate > loop.before() && scene.kept[i].again < kMostAgain) {
			loop.wav.remove();
			again.push_back(scene.kept[i]);
			again.back().before = tail + 2 * kRate;
			again.back().again++;
			continue;
		}
		if (tail + kQuietFor > kMostTail) {
			told.notes.emplace_back("its sound hadn't died away a minute after the clip stopped: what goes on longer than that isn't in the loop");
		}
		loop.wav.flush();
		loop.wav.close(loop.frames);
		loop.wav.sync();
		told.frames = loop.frames;
		told.stereo = loop.wav.stereo();
		told.peak = loop.wav.peak();
		told.missing = loop.wav.failed();
		if (told.peak == 0) {
			told.notes = {"it makes no sound: no file"};
		}
		if (loop.wav.clipped()) {
			told.notes.emplace_back("too loud for a file, so it is clipped: turn the track down and export again");
		}
		if (told.peak == 0 || !told.missing.empty()) {
			told.file.clear();
			told.frames = 0;
		}
	}
	scene.kept = std::move(again);
	return "";
}

/// As short as it is exact.
std::string number(double value) {
	char text[32];
	return {text, std::to_chars(text, std::end(text), value).ptr};
}
/// With so many decimals, or in the short form with so many digits.
std::string rounded(double value, int digits, std::chars_format format = std::chars_format::fixed) {
	char text[64];
	return {text, std::to_chars(text, std::end(text), value, format, digits).ptr};
}
std::string shortened(double value) {
	return rounded(value, 6, std::chars_format::general);
}
std::string quoted(std::string const& words) {
	std::string json = "\"";
	for (char const c : words) {
		if (c == '"' || c == '\\') {
			json += '\\';
		}
		json += uint8_t(c) < ' ' ? ' ' : c;
	}
	return json + '"';
}
double decibels(int32_t peak) {
	return 20 * std::log10(double(peak) / 2147483647.0);
}
std::string times(double beats) {
	return shortened(beats) + (beats == 1 ? " beat" : " beats");
}
} // namespace

std::string renderClipLoops(ExportFolder& folder, Player const& player, std::string const& songName, ClipLoops& loops) {
	// Afresh: the song's tracks may have been played, and with them its tempo and what is on.
	if (std::string why; !player.loadSong(why)) {
		return why;
	}
	std::vector<Scene> scenes = plan(songName, loops);
	if (!folder.add("Clips")) {
		return "the folder for the clips couldn't be made";
	}
	for (Scene& scene : scenes) {
		while (!scene.kept.empty()) {
			if (std::string why = render(scene, folder, player, loops); !why.empty()) {
				return why;
			}
		}
	}
	if (!folder.write("CLIPS.JSON", loopsAsJson(loops)) || !folder.write("CLIPS.TXT", loopsAsText(loops))) {
		return "the list of the clips couldn't be written: the disk is full, or a write failed";
	}
	return "";
}

std::string loopsAsJson(ClipLoops const& loops) {
	std::string json = "{\n  \"song\": " + quoted(loops.song) + ",\n  \"tempo\": " + number(loops.tempo) + ",\n  \"timeSignature\": ["
	                   + std::to_string(loops.beatsInABar) + ", " + std::to_string(loops.beatUnit) + "],\n  \"tracks\": [";
	char const* next = "\n";
	for (TrackOfClips const& track : loops.tracks) {
		json += next + std::string("    {\"track\": ") + std::to_string(track.column) + ", \"name\": " + quoted(track.name) + ", \"kind\": \"" + track.kind + "\", \"color\": \""
		        + track.color + "\"}";
		next = ",\n";
	}
	json += "\n  ],\n  \"sections\": [";
	next = "\n";
	for (SectionOfClips const& section : loops.sections) {
		json += next + std::string("    {\"section\": ") + std::to_string(section.section) + ", \"color\": \"" + section.color + "\""
		        + (section.beatsInABar == 0 ? "" : ", \"timeSignature\": [" + std::to_string(section.beatsInABar) + ", " + std::to_string(section.beatUnit) + "]") + "}";
		next = ",\n";
	}
	json += "\n  ],\n  \"clips\": [";
	next = "\n";
	for (ClipLoop const& clip : loops.clips) {
		json += next + std::string("    {\"track\": ") + std::to_string(clip.column) + ", \"trackName\": " + quoted(clip.track)
		        + ", \"section\": " + std::to_string(clip.section) + ", \"clipInSection\": " + std::to_string(clip.inSection) + ", \"name\": " + quoted(clip.name)
		        + ", \"on\": " + (clip.on ? "true" : "false") + ", \"clipBeats\": " + number(clip.clipBeats);
		if (!clip.file.empty()) {
			json += ",\n     \"file\": " + quoted(clip.file) + ", \"beats\": " + number(clip.beats) + ", \"frames\": " + std::to_string(clip.frames)
			        + ", \"exactFrames\": " + number(clip.exactFrames) + ", \"channels\": " + (clip.stereo ? "2" : "1") + ", \"peakDb\": "
			        + rounded(decibels(clip.peak), 2);
		}
		else {
			json += ",\n     \"file\": null";
		}
		json += std::string(", \"exact\": ") + (!clip.file.empty() && clip.notes.empty() ? "true" : "false") + ", \"notes\": [";
		char const* comma = "";
		for (std::string const& note : clip.notes) {
			json += comma + quoted(note);
			comma = ", ";
		}
		if (!clip.missing.empty()) {
			json += comma + quoted("MISSING, " + clip.missing);
		}
		json += "]}";
		next = ",\n";
	}
	return json + "\n  ]\n}\n";
}

std::string loopsAsText(ClipLoops const& loops) {
	std::string all = loops.song + ", " + shortened(loops.tempo) + " BPM, every clip of the song view as a loop\n";
	for (ClipLoop const& clip : loops.clips) {
		if (clip.file.empty()) {
			all += "  " + clip.track + ", section " + std::to_string(clip.section)
			       + (clip.inSection > 1 ? ", clip " + std::to_string(clip.inSection) : "");
		}
		else {
			all += "  " + clip.file + ": " + times(clip.beats);
			if (clip.beats != clip.clipBeats) {
				all += ", " + shortened(clip.beats / clip.clipBeats) + " times round";
			}
			all += std::string(clip.stereo ? ", stereo" : ", mono") + ", peak " + rounded(decibels(clip.peak), 1) + " dBFS";
		}
		all += clip.missing.empty() ? "\n" : ": MISSING, " + clip.missing + "\n";
		for (std::string const& note : clip.notes) {
			all += "    - " + note + "\n";
		}
	}
	return all;
}

} // namespace bounce
