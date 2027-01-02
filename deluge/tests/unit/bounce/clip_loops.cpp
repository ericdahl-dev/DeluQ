#include "clip_loops.h"
#include "clip_rounds.h"
#include "definitions.h"
#include "export_folder.h"
#include "export_progress.h"
#include "gui/ui/ui.h"
#include "gui/views/session_view.h"
#include "model/clip/audio_clip.h"
#include "model/clip/clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/song/song.h"
#include "processing/sound/sound_drum.h"
#include "processing/sound/sound_instrument.h"
#include "storage/multi_range/multisample_range.h"
#include "track_notes.h"
#include "track_tap.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <tuple>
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

/// The reverb rings longer than most clips do: a return is played for this long first, to be rendered once.
constexpr uint64_t kLeastBeforeAReturn = 10 * kRate;

/// A tail has to end a second within what played before it, or the clip is rendered again. With chance in the sound it may be longer each time.
constexpr int kMostAgain = 2;

/// A loop that a render keeps.
struct Kept {
	bool ofReturns;  ///< One of ClipLoops::returns, else of its clips
	size_t loop;     ///< Which of them
	std::vector<size_t> sources; ///< The tap's that are in it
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

/// All that the tap hears: each track, a kit's drums after it, then the reverb and HAZE. In the same order at every load of the song.
struct Sources {
	std::vector<TrackTap::Source> all;
	std::vector<size_t> ofColumn; ///< Where each of columns() is among them
	[[nodiscard]] size_t reverb() const { return all.size(); }
	[[nodiscard]] size_t haze() const { return all.size() + 1; }
};
Sources sourcesOf(std::vector<Column> const& all) {
	Sources sources;
	for (Column const& column : all) {
		sources.ofColumn.push_back(sources.all.size());
		sources.all.push_back({column.output});
		for (DrumOfKit const& drum : column.drums()) {
			sources.all.push_back({column.output, drum.drum});
		}
	}
	return sources;
}

/// One loop's file as it is rendered: hears its sources from the song's first frame on.
class Loop {
public:
	Loop(Kept const& kept, master_record::Files& files, std::string const& path) : wav(files, path), sources_(kept.sources) {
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
	/// Of any source, in the tap's order.
	void hear(size_t source, StereoSample const* heard, size_t count, TrackTap::Samples const& playing) {
		if (std::find(sources_.begin(), sources_.end(), source) == sources_.end()) {
			return;
		}
		if (sources_.size() == 1) {
			if (at_ < end() && at_ + count > start_ - fade_) {
				playing.addTo(samples);
			}
			hear(heard, count);
			return;
		}
		if (source == sources_.front()) {
			sum_.assign(count, {});
		}
		for (size_t i = 0; i < count; i++) {
			sum_[i].l = add_saturate(sum_[i].l, heard[i].l);
			sum_[i].r = add_saturate(sum_[i].r, heard[i].r);
		}
		if (source == sources_.back()) {
			hear(sum_.data(), count);
		}
	}
	/// How long its sound went on after this frame.
	[[nodiscard]] uint64_t tailAfter(uint64_t frame) const { return soundsUntil_ > frame ? soundsUntil_ - frame : 0; }
	/// It hasn't been silent so far.
	[[nodiscard]] bool sounded() const { return soundsUntil_ > 0; }

	std::set<std::string, std::less<>> samples;
	TrackWav wav;
	uint64_t frames = 0;
	int32_t quiet = kQuiet; ///< No louder than this isn't a sound

private:
	void hear(StereoSample const* heard, size_t count) {
		for (size_t i = 0; i < count; i++, at_++) {
			soundsUntil_ = loudest(heard[i]) > quiet ? at_ + 1 : soundsUntil_;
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
	/// From one to the other; at the last frame it is the other.
	[[nodiscard]] int32_t faded(int32_t from, int32_t to, size_t at) const {
		return int32_t((int64_t(from) * int64_t(fade_ - 1 - at) + int64_t(to) * int64_t(at + 1)) / int64_t(fade_));
	}
	uint64_t start_ = 0;
	uint64_t fade_ = 0;
	std::vector<size_t> sources_;
	std::vector<StereoSample> sum_;  ///< Of the sources, if there are several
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

constexpr char const* kReturns = "REVERB AND HAZE";

std::string placeInAFileName(int section, int inSection) {
	return " - SECTION " + std::to_string(section) + (inSection > 1 ? " CLIP " + std::to_string(inSection) : "") + ".WAV";
}
std::vector<Clip*> clipsOf(Scene const& scene) {
	std::vector<Clip*> clips;
	for (int32_t const clip : scene.clips) {
		clips.push_back(&clipAt(clip));
	}
	return clips;
}

/// Until these clips, playing together, come round together, and what of their reverb and HAZE doesn't.
Rounds roundsOfAReturn(std::vector<Clip*> const& clips) {
	Rounds all{1, {}};
	int64_t longest = 1;
	bool same = true;
	std::vector<int64_t> each;
	for (Clip* const clip : clips) {
		Rounds const its = roundsOf(*clip, clips);
		each.push_back(its.ticks);
		longest = std::max(longest, its.ticks);
		same &= its.notes.empty();
	}
	int64_t const most = std::max<int64_t>(longest, kMostBarsToComeRound * int64_t(currentSong->timeSignature.barLength(currentSong->getBarLength())));
	for (int64_t const ticks : each) {
		all.ticks = std::lcm(all.ticks, ticks);
		if (all.ticks > most) {
			all.ticks = longest;
			all.notes.emplace_back("the section's clips don't come round together within 64 bars: it jumps where the loop starts again");
			break;
		}
	}
	if (!same) {
		all.notes.emplace_back("some of the section's clips aren't the same every time round, so what they send here may be from another round than their loops");
	}
	bool const hazeHears = std::any_of(clips.begin(), clips.end(), [](Clip const* clip) { return clip->output->hazeSend.amount != 0; });
	auto const& haze = currentSong->haze.settings;
	if (hazeHears && !haze.off() && haze.mode == hosted::haze::Mode::granular) {
		all.notes.emplace_back("HAZE's grains are strewn by chance: the loop has them as they fell this once");
	}
	return all;
}

/// The files named by the song, even in ranges and drums that never play.
std::vector<SampleOfClips> samplesOf(std::vector<Column> const& all) {
	std::vector<SampleOfClips> samples;
	auto const add = [&](AudioFileHolder const& holder, Column const& column, DrumOfKit const* drum) {
		if (*holder.filePath.get() != 0) {
			samples.push_back({holder.filePath.get(), column.number, drum ? drum->number : 0,
			                   std::string(column.output->name.get()) + (drum ? ", " + drum->name : ""), holder.audioFile == nullptr});
		}
	};
	auto const addSound = [&](Sound& sound, Column const& column, DrumOfKit const* drum) {
		for (Source& source : sound.sources) {
			if (source.oscType != OscType::SAMPLE && source.oscType != OscType::WAVETABLE) {
				continue;
			}
			for (int32_t i = 0; i < source.ranges.getNumElements(); i++) {
				MultiRange& range = *source.ranges.getElement(i);
				add(*range.getAudioFileHolder(), column, drum);
				for (uint8_t slot = 1; source.hasMultisampleRanges() && slot < kMaxRoundRobinSlots; slot++) {
					if (auto* const other = static_cast<MultisampleRange&>(range).getVariantHolder(slot); other != nullptr) {
						add(*other, column, drum);
					}
				}
			}
		}
	};
	for (Column const& column : all) {
		if (column.output->type == OutputType::SYNTH) {
			addSound(static_cast<SoundInstrument&>(*const_cast<Output*>(column.output)), column, nullptr);
		}
		for (DrumOfKit const& drum : column.drums()) {
			addSound(*const_cast<SoundDrum*>(drum.drum), column, &drum);
		}
	}
	for (ClipArray* const clips : {&currentSong->sessionClips, &currentSong->arrangementOnlyClips}) {
		for (int32_t i = 0; i < clips->getNumElements(); i++) {
			Clip* const clip = clips->getClipAtIndex(i);
			if (clip->type == ClipType::AUDIO) {
				auto const column = std::find_if(all.begin(), all.end(), [&](Column const& c) { return c.output == clip->output; });
				if (column != all.end()) {
					add(static_cast<AudioClip*>(clip)->sampleHolder, *column, nullptr);
				}
			}
		}
	}
	auto const key = [](SampleOfClips const& sample) { return std::tie(sample.file, sample.column, sample.drum); };
	std::sort(samples.begin(), samples.end(), [&](auto const& a, auto const& b) { return key(a) < key(b); });
	samples.erase(std::unique(samples.begin(), samples.end(), [&](auto const& a, auto const& b) { return key(a) == key(b); }), samples.end());
	return samples;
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
	Sources const sources = sourcesOf(all);
	loops.samples = samplesOf(all);
	for (Column const& column : all) {
		loops.tracks.push_back({column.number, column.output->name.get(), kindOf(column.output->type), hex(RGB::fromHue(column.output->colour))});
		loops.tracks.back().drumsElsewhere = column.drumsElsewhere();
	}

	auto const setLength = [&](ClipLoop& loop, int64_t ticks) {
		loop.beats = ticks / ticksInABeat;
		Frames const exact = framesOf(ticks);
		loop.exactFrames = double(exact.whole) + std::ldexp(double(exact.part), -32);
	};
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
				if (loops.withNotes) {
					loop.asNotes = std::make_shared<ClipNotes const>(notesOf(clip));
				}
				std::vector<Clip*> const others = clipsOf(here[n]);
				std::string const place = placeInAFileName(section + 1, int(n + 1));
				// The whole of it, and then its drums if it is a kit.
				std::vector<DrumOfKit> const drums = all[column].drums();
				for (size_t which = 0; which <= drums.size(); which++) {
					DrumOfKit const* const drum = which == 0 ? nullptr : &drums[which - 1];
					Rounds rounds = roundsOf(clip, others, drum == nullptr ? nullptr : drum->drum);
					ClipLoop its = loop;
					its.drum = drum == nullptr ? 0 : drum->number;
					its.drumName = drum == nullptr ? "" : drum->name;
					its.file = "Clips/" + all[column].fileName() + (drum == nullptr ? "" : " " + drum->fileName()) + place;
					setLength(its, rounds.ticks);
					its.notes = std::move(rounds.notes);
					its.ducked = rounds.ducked;
					its.ducksOthers = rounds.ducksOthers;
					here[n].kept.push_back({false, loops.clips.size(), {sources.ofColumn[column] + which}, rounds.ticks});
					loops.clips.push_back(std::move(its));
				}
			}
		}
		for (size_t n = 0; n < most; n++) {
			Rounds rounds = roundsOfAReturn(clipsOf(here[n]));
			ClipLoop loop{.track = kReturns, .section = section + 1, .inSection = int(n + 1), .file = std::string("Clips/") + kReturns + placeInAFileName(section + 1, int(n + 1)),
			              .clipBeats = rounds.ticks / ticksInABeat, .notes = std::move(rounds.notes)};
			setLength(loop, rounds.ticks);
			here[n].kept.push_back({true, loops.returns.size(), {sources.reverb(), sources.haze()}, rounds.ticks, kLeastBeforeAReturn});
			loops.returns.push_back(std::move(loop));
		}
		std::move(here.begin(), here.end(), std::back_inserter(scenes));
	}
	return scenes;
}

ClipLoop& told(ClipLoops& loops, Kept const& kept) {
	return (kept.ofReturns ? loops.returns : loops.clips)[kept.loop];
}

/// Renders the scene, and takes from its list each clip that is done. One that is left has a tail longer than it had played.
std::string render(Scene& scene, ExportFolder& folder, Player const& player, ClipLoops& loops) {
	std::string why;
	if (!player.loadSong(why)) {
		return why;
	}
	turnOn(scene.clips);
	std::vector<std::unique_ptr<Loop>> kept;
	uint64_t end = 0;        // of the clips' loops
	uint64_t returnsEnd = 0;
	for (Kept const& loop : scene.kept) {
		kept.push_back(std::make_unique<Loop>(loop, folder.files(), folder.pathOf(told(loops, loop).file)));
		uint64_t& its = loop.ofReturns ? returnsEnd : end;
		its = std::max(its, kept.back()->end());
	}
	std::vector<Column> const all = columns();
	Sources const sources = sourcesOf(all);
	KitChecks kits(sources.all);
	TrackTap tap(sources.all, [&](size_t which, StereoSample const* frames, size_t count, TrackTap::Samples const& samples) {
		kits.hear(which, frames, count);
		for (auto& loop : kept) {
			loop->hear(which, frames, count, samples);
		}
	});
	auto const take = [&](uint64_t ahead, uint64_t frames) {
		tap.take(ahead, frames);
		loops.renderedSeconds += double(frames) / kRate;
		return player.render(ahead + frames, why);
	};
	uint64_t const ahead = player.ahead();
	player.play();
	bool ok = take(ahead, std::max(end, kLeastBefore));
	end = std::max(end, kLeastBefore);
	// On until the returns come round, unless nothing has been sent to them while all clips went round.
	bool const returns = std::any_of(kept.begin(), kept.end(), [&](auto const& loop) { return scene.kept[size_t(&loop - kept.data())].ofReturns && loop->sounded(); });
	if (ok && returns && returnsEnd > end) {
		ok = take(0, returnsEnd - end);
		end = returnsEnd;
	}
	player.stop();
	for (size_t i = 0; i < kept.size(); i++) {
		kept[i]->quiet = scene.kept[i].ofReturns ? tap.reverbsQuiet() : kQuiet;
	}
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
		ClipLoop& told = bounce::told(loops, scene.kept[i]);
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
		told.clipped = loop.wav.clipped();
		if (told.clipped) {
			told.notes.emplace_back("too loud for a file, so it is clipped: turn the track down and export again");
		}
		if (told.peak == 0 || !told.missing.empty()) {
			told.file.clear();
			told.frames = 0;
		}
		else {
			for (auto& sample : loops.samples) {
				if (sample.column == told.column && sample.drum == told.drum && loop.samples.contains(sample.file)) {
					sample.played = true;
				}
			}
		}
	}
	scene.kept = std::move(again);
	for (size_t i = 0; i < all.size(); i++) {
		loops.tracks[i].kitEffects |= kits.hasEffects(sources.ofColumn[i]);
	}
	return "";
}

/// How much will be rendered for them, at least.
uint64_t framesOf(std::vector<Scene> const& scenes) {
	uint64_t frames = 0;
	for (Scene const& scene : scenes) {
		uint64_t longest = 0;
		for (Kept const& loop : scene.kept) {
			longest = std::max(longest, loop.before + framesOf(loop.ticks).whole);
		}
		frames += longest + kQuietFor;
	}
	return frames;
}

bool isThere(ClipLoop const& loop) {
	return !loop.file.empty() || !loop.missing.empty();
}
bool sameClip(ClipLoop const& a, ClipLoop const& b) {
	return a.column == b.column && a.section == b.section && a.inSection == b.inSection;
}

/// Once all is rendered: takes whole kits that have no effects, drums of a kit's clip that is silent, and returns without a sound off the list, and
/// their files out of the folder.
void tidy(ExportFolder& folder, ClipLoops& loops) {
	std::vector<ClipLoop> clips;
	for (size_t i = 0; i < loops.clips.size();) {
		size_t end = i + 1; // of the clip's: it, or a kit and its drums
		while (end < loops.clips.size() && loops.clips[end].drum > 0 && sameClip(loops.clips[i], loops.clips[end])) {
			end++;
		}
		auto const whole = loops.clips.begin() + ptrdiff_t(i);
		auto const drums = whole + 1;
		auto const last = loops.clips.begin() + ptrdiff_t(end);
		auto const track = std::find_if(loops.tracks.begin(), loops.tracks.end(), [&](TrackOfClips const& of) { return of.column == whole->column; });
		if (drums == last || std::none_of(whole, last, isThere)) {
			clips.push_back(std::move(*whole));
		}
		else {
			if (track->kitEffects) {
				whole->wholeKit = true;
				clips.push_back(std::move(*whole));
			}
			else if (!whole->file.empty()) {
				folder.files().remove(folder.pathOf(whole->file)); // All of it is in the drums' files
			}
			std::move(drums, last, std::back_inserter(clips));
		}
		i = end;
	}
	loops.clips = std::move(clips);
	// A second clip that makes no sound has no scene to launch, so nothing to put its reverb in.
	std::erase_if(loops.returns, [&](ClipLoop const& its) {
		bool const launched = its.inSection == 1 || std::any_of(loops.clips.begin(), loops.clips.end(), [&](ClipLoop const& clip) {
			return clip.section == its.section && clip.inSection == its.inSection && !clip.file.empty(); });
		if (!launched && !its.file.empty()) {
			folder.files().remove(folder.pathOf(its.file));
		}
		return !launched || !isThere(its);
	});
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
	progress::begin(export_lines::Step::loops, uint32_t(loops.sections.size()), framesOf(scenes));
	for (Scene& scene : scenes) {
		while (!scene.kept.empty()) {
			int const section = told(loops, scene.kept[0]).section;
			progress::section(1 + uint32_t(std::count_if(loops.sections.begin(), loops.sections.end(), [&](SectionOfClips const& its) { return its.section < section; })));
			if (std::string why = render(scene, folder, player, loops); !why.empty()) {
				return why;
			}
		}
	}
	tidy(folder, loops);
	bool const forPrograms = folder.write("CLIPS.JSON", loopsAsJson(loops));
	if (!folder.write("CLIPS.TXT", loopsAsText(loops)) || !forPrograms) {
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
	auto const list = [&json](char const* name, std::vector<ClipLoop> const& loops, bool ofTracks) {
		json += std::string("\n  ],\n  \"") + name + "\": [";
		char const* next = "\n";
		for (ClipLoop const& clip : loops) {
			json += next + std::string("    {");
			if (ofTracks) {
				json += "\"track\": " + std::to_string(clip.column) + ", \"trackName\": " + quoted(clip.track) + ", ";
			}
			if (clip.drum > 0) {
				json += "\"drum\": " + std::to_string(clip.drum) + ", \"drumName\": " + quoted(clip.drumName) + ", ";
			}
			if (clip.wholeKit) {
				json += "\"wholeKit\": true, ";
			}
			json += "\"section\": " + std::to_string(clip.section) + ", \"clipInSection\": " + std::to_string(clip.inSection);
			if (ofTracks) {
				json += ", \"name\": " + quoted(clip.name) + ", \"on\": " + (clip.on ? "true" : "false") + ", \"clipBeats\": " + number(clip.clipBeats);
			}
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
	};
	list("clips", loops.clips, true);
	if (!loops.returns.empty()) {
		list("returns", loops.returns, false);
	}
	return json + "\n  ]\n}\n";
}

std::string nameOf(ClipLoop const& loop) {
	return loop.track + (loop.drum > 0 ? ", " + loop.drumName : "");
}
bool isSilentDrum(ClipLoop const& loop) {
	return loop.drum > 0 && !isThere(loop);
}

std::string loopsAsText(ClipLoops const& loops) {
	std::string all = loops.song + ", " + shortened(loops.tempo) + " BPM, every clip of the song view as a loop\n";
	auto const place = [](ClipLoop const& clip) {
		return ", section " + std::to_string(clip.section) + (clip.inSection > 1 ? ", clip " + std::to_string(clip.inSection) : "");
	};
	auto const tell = [&](ClipLoop const& clip) {
		if (clip.file.empty()) {
			all += "  " + nameOf(clip) + place(clip);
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
	};
	std::string silent; // the drums of the kit's clip so far
	for (size_t i = 0; i < loops.clips.size(); i++) {
		ClipLoop const& clip = loops.clips[i];
		if (isSilentDrum(clip)) {
			silent += (silent.empty() ? "" : ", ") + clip.drumName;
		}
		else {
			tell(clip);
		}
		bool const last = i + 1 == loops.clips.size() || !sameClip(clip, loops.clips[i + 1]);
		if (clip.wholeKit) {
			all += "    - the whole kit, with its effects over all its drums. The drums' own files are without those: use it or them\n";
		}
		if (last && !silent.empty()) {
			all += "  " + clip.track + place(clip) + ": these drums make no sound, so they have no file: " + std::exchange(silent, "") + "\n";
		}
	}
	for (ClipLoop const& its : loops.returns) {
		tell(its);
	}
	return all;
}

} // namespace bounce
