// A set in the form of Live 12.4 (its schema 12.0_12402), from facts about that form: what a set needs so that Live opens it, and nothing
// about views. Live 12.4.16 has opened a set of exactly this form (live_set_opened.xml, which live_set_tests.cpp holds it to), so an element isn't
// changed or left out here without another try in Live.
//
// What Live is strict about: every AutomationTarget, ModulationTarget and Pointee has an id of its own in the whole set, all below NextPointeeId; every track,
// the main track's freeze sequencer too, has as many clip slots as there are scenes; ids in a list differ.
//
// A group (GroupTrack) has no clips: its slots are GroupTrackSlots, one a scene, and its freeze sequencer has none, as Live 12.4 refuses a set with some there. Its
// tracks come right after it, name its id, and play into AudioOut/GroupTrack, which a track outside a group mustn't. That is from published notes on the format, by
// people who tried it in Live 12.4; no set of ours with a group has been in Live yet (2026-12-30). kKitsAreGroups (live_set.h) turns them off.
//
// For later: a track with notes is a MidiTrack, whose main sequencer has MidiClips in its slots, and a plugin goes in the Devices of the track's
// DeviceChain. Both get their ids from the same Writer.
#include "live_set.h"
#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace bounce {
namespace {
/// Where an event is that holds from the start.
constexpr char const* kEver = "-63072000";

std::string number(double value) {
	char text[64];
	std::string all(text, std::to_chars(text, std::end(text), value, std::chars_format::fixed, 12).ptr);
	all.erase(all.find_last_not_of('0') + 1);
	return all.back() == '.' ? all.substr(0, all.size() - 1) : all;
}

/// As an attribute's value: any name a song can have, which may not be UTF-8.
std::string escaped(std::string const& words) {
	std::string xml;
	for (size_t i = 0; i < words.size();) {
		uint8_t const c = uint8_t(words[i]);
		size_t const length = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
		bool whole = length > 0 && i + length <= words.size();
		uint32_t code = length < 2 ? c : c & (0x7F >> length);
		for (size_t n = 1; whole && n < length; n++) {
			whole = (uint8_t(words[i + n]) & 0xC0) == 0x80;
			code = (code << 6) | (uint8_t(words[i + n]) & 0x3F);
		}
		bool const tooLong = (length == 3 && code < 0x800) || (length == 4 && code < 0x10000);
		if (!whole || tooLong || code > 0x10FFFF || (code >= 0xD800 && code < 0xE000) || code == 0xFFFE || code == 0xFFFF) {
			xml += '_';
			i++;
			continue;
		}
		switch (c) {
		case '&':
			xml += "&amp;";
			break;
		case '<':
			xml += "&lt;";
			break;
		case '>':
			xml += "&gt;";
			break;
		case '"':
			xml += "&quot;";
			break;
		default:
			c < ' ' ? xml += ' ' : xml.append(words, i, length);
		}
		i += length;
	}
	return xml;
}

struct Attribute {
	char const* name;
	std::string value;
};
struct Element {
	std::string tag;
	std::vector<Attribute> attributes;
	std::vector<Element> inside;

	Element& add(Element element) {
		inside.push_back(std::move(element));
		return *this;
	}
	Element& add(std::vector<Element> elements) {
		std::move(elements.begin(), elements.end(), std::back_inserter(inside));
		return *this;
	}
	void write(std::string& xml, int depth = 0) const {
		xml.append(size_t(depth), '\t') += '<' + tag;
		for (Attribute const& attribute : attributes) {
			xml += std::string(" ") + attribute.name + "=\"" + escaped(attribute.value) + '"';
		}
		if (inside.empty()) {
			xml += " />\n";
			return;
		}
		xml += ">\n";
		for (Element const& element : inside) {
			element.write(xml, depth + 1);
		}
		xml.append(size_t(depth), '\t') += "</" + tag + ">\n";
	}
};

/// <tag Value="..." />, for text, whole numbers, true and false.
struct Value {
	Value(char const* words) : text(words) {}
	Value(std::string words) : text(std::move(words)) {}
	Value(bool yes) : text(yes ? "true" : "false") {}
	Value(int whole) : text(std::to_string(whole)) {}
	Value(uint64_t whole) : text(std::to_string(whole)) {}
	std::string text;
};
Element value(std::string tag, Value is) {
	return {std::move(tag), {{"Value", std::move(is.text)}}, {}};
}
std::vector<Element> values(std::initializer_list<std::pair<char const*, Value>> all) {
	std::vector<Element> elements;
	for (auto const& [tag, is] : all) {
		elements.push_back(value(tag, is));
	}
	return elements;
}
Element element(std::string tag, std::vector<Element> inside = {}) {
	return {std::move(tag), {}, std::move(inside)};
}
Element numbered(std::string tag, uint64_t id, std::vector<Element> inside = {}) {
	return {std::move(tag), {{"Id", std::to_string(id)}}, std::move(inside)};
}
/// Links to a remote control script's object: none.
std::vector<Element> unlinked(std::initializer_list<char const*> tags) {
	std::vector<Element> elements;
	for (char const* tag : tags) {
		elements.push_back({tag, {{"LomId", "0"}}, {}});
	}
	return elements;
}
Element range(char const* from, char const* to) {
	return element("MidiControllerRange", values({{"Min", from}, {"Max", to}}));
}
Element transform() {
	return element("AutomationTransformViewState", {value("IsTransformPending", false), element("TimeAndValueTransforms")});
}
Element routing(char const* tag, char const* target, char const* upper, char const* lower) {
	Element all = element(tag, values({{"Target", target}, {"UpperDisplayString", upper}, {"LowerDisplayString", lower}}));
	all.add(element("MpeSettings", values({{"ZoneType", 0}, {"FirstNoteChannel", 1}, {"LastNoteChannel", 15}})));
	return all.add(value("MpePitchBendUsesTuning", true));
}
Element toMain() {
	return routing("AudioOutputRouting", "AudioOut/Main", "Main", "");
}
Element toItsGroup() {
	return routing("AudioOutputRouting", "AudioOut/GroupTrack", "Group", "");
}
Element toTheOutputs() {
	return routing("AudioOutputRouting", "AudioOut/External/S0", "Ext. Out", "1/2");
}
Element noFollowAction() {
	return element("FollowAction", values({{"FollowTime", 4}, {"IsLinked", true}, {"LoopIterations", 1}, {"FollowActionA", 4}, {"FollowActionB", 0}, {"FollowChanceA", 100},
	                                       {"FollowChanceB", 0}, {"JumpIndexA", 1}, {"JumpIndexB", 1}, {"FollowActionEnabled", false}}));
}
/// Live numbers the time signatures: 99 to a unit.
int idOf(Signature const& signature) {
	int row = 0;
	while ((1 << row) < signature.unit) {
		row++;
	}
	return row * 99 + signature.beats - 1;
}

class Writer {
public:
	explicit Writer(LiveSet const& set) : set_(set), last_(std::max<uint64_t>(100, set.tracks.size())) {}

	Element all() {
		Element tracks = element("Tracks");
		int group = -1;
		for (size_t i = 0; i < set_.tracks.size(); i++) {
			LiveTrack const& track = set_.tracks[i];
			group = track.isGroup ? int(i + 1) : track.inGroup ? group : -1;
			tracks.add(track.isGroup ? groupTrack(track, i + 1) : audioTrack(track, i + 1, group));
		}
		Element main = mainTrack();
		Element preHear = element("PreHearTrack", head("Main", "", -1, {}, false));
		preHear.add(chain(toTheOutputs(), mixer(), {}));
		Element scenes = element("Scenes");
		for (size_t i = 0; i < set_.scenes.size(); i++) {
			scenes.add(scene(set_.scenes[i], i));
		}

		Element live = element("LiveSet", values({{"NextPointeeId", int(last_ + 1000)}, {"OverwriteProtectionNumber", 3076}, {"LomId", 0}, {"LomIdView", 0}}));
		live.add(std::move(tracks)).add(std::move(main)).add(std::move(preHear)).add(element("SendsPre")).add(std::move(scenes));
		live.add(element("Transport", values({{"PhaseNudgeTempo", 10}, {"LoopOn", false}, {"LoopStart", 0}, {"LoopLength", 16}, {"LoopIsSongStart", false},
		                                      {"CurrentTime", 0}, {"PunchIn", false}, {"PunchOut", false}, {"MetronomeTickDuration", 0}, {"DrawMode", false}})));
		live.add(element("SignalModulations")).add(values({{"GlobalQuantisation", 4}, {"AutoQuantisation", 0}})); // clips start on the bar
		live.add(element("Locators", {element("Locators")}));
		live.add(unlinked({"TracksListWrapper", "VisibleTracksListWrapper", "ReturnTracksListWrapper", "ScenesListWrapper", "CuePointsListWrapper"}));
		Element grooves = element("GroovePool", {value("LomId", 0), element("Grooves"), value("DefaultGrooveId", -1)});
		live.add(grooves.add(unlinked({"GroovesListWrapper"}))).add(value("AutomationMode", true));
		return {"Ableton", {{"MajorVersion", "5"}, {"MinorVersion", "12.0_12402"}, {"SchemaChangeCount", "5"}, {"Creator", "DeluQ"}}, {std::move(live)}};
	}

private:
	Element target(std::string tag = "AutomationTarget") { return numbered(std::move(tag), ++last_, {value("LockEnvelope", 0)}); }
	Element knob(char const* tag, Value is, char const* from, char const* to) {
		Element all = element(tag, {value("LomId", 0), value("Manual", std::move(is)), range(from, to)});
		all.add(target());
		return all.add(target("ModulationTarget"));
	}
	Element button(char const* tag, bool on = true) {
		Element all = element(tag, values({{"LomId", 0}, {"Manual", on}}));
		all.add(target());
		return all.add(element("MidiCCOnOffThresholds", values({{"Min", 64}, {"Max", 127}})));
	}
	/// What a mixer, a sequencer and a device begin with.
	std::vector<Element> device() {
		Element all = element("", values({{"LomId", 0}, {"LomIdView", 0}, {"IsExpanded", true}, {"BreakoutIsExpanded", false}}));
		all.add(button("On")).add(value("ModulationSourceCount", 0)).add(unlinked({"ParametersListWrapper"})).add(numbered("Pointee", ++last_));
		all.add(values({{"LastSelectedTimeableIndex", 0}, {"LastSelectedClipEnvelopeIndex", 0}}));
		all.add(element("LastPresetRef", {element("Value")})).add(element("LockedScripts"));
		all.add(values({{"IsFolded", false}, {"ShouldShowPresetName", true}, {"UserName", ""}, {"Annotation", ""}}));
		all.add(element("SourceContext", {element("Value")})).add(values({{"MpePitchBendUsesTuning", true}, {"ViewData", "{}"}}));
		return std::move(all.inside);
	}
	Element mixer(std::vector<Element> more = {}, bool muted = false) {
		Element all = element("Mixer", device());
		all.add(element("Sends")).add(button("Speaker", !muted)).add(values({{"SoloSink", false}, {"PanMode", 0}}));
		all.add(knob("Pan", 0, "-1", "1")).add(knob("SplitStereoPanL", -1, "-1", "1")).add(knob("SplitStereoPanR", 1, "-1", "1"));
		all.add(knob("Volume", 1, "0.0003162277571", "1.99526238")).add(value("ViewStateSessionTrackWidth", 93)); // 0 dB: a loop is as loud as its track is
		Element crossFade = element("CrossFadeState", values({{"LomId", 0}, {"Manual", 1}}));
		crossFade.add(target()).add(range("0", "2"));
		return all.add(std::move(crossFade)).add(unlinked({"SendsListWrapper"})).add(std::move(more));
	}
	static Element audioClip(AudioLoop const& loop, int color, Signature const& signature) {
		std::string const beats = number(loop.beats);
		std::string const seconds = number(double(loop.frames) / 44100);
		Element clip{"AudioClip", {{"Id", "0"}, {"Time", "0"}}, values({{"LomId", 0}, {"LomIdView", 0}, {"CurrentStart", 0}, {"CurrentEnd", beats}})};
		clip.add(element("Loop", values({{"LoopStart", 0}, {"LoopEnd", beats}, {"StartRelative", 0}, {"LoopOn", true}, {"OutMarker", beats}, {"HiddenLoopStart", 0}, {"HiddenLoopEnd", beats}})));
		clip.add(values({{"Name", loop.name}, {"Annotation", ""}, {"Color", color}, {"LaunchMode", 0}, {"LaunchQuantisation", 0}}));
		clip.add(element("TimeSignature", {element("TimeSignatures", {numbered("RemoteableTimeSignature", 0,
		                                                                       values({{"Numerator", signature.beats}, {"Denominator", signature.unit}, {"Time", 0}}))})}));
		clip.add(element("Envelopes", {element("Envelopes")})).add(element("ScrollerTimePreserver", values({{"LeftTime", 0}, {"RightTime", beats}})));
		clip.add(element("TimeSelection", values({{"AnchorTime", 0}, {"OtherTime", 0}}))).add(values({{"Legato", false}, {"Ram", false}}));
		clip.add(element("GrooveSettings", {value("GrooveId", -1)})).add(values({{"Disabled", false}, {"VelocityAmount", 0}})).add(noFollowAction());
		clip.add(element("Grid", values({{"FixedNumerator", 1}, {"FixedDenominator", 16}, {"GridIntervalPixel", 20}, {"Ntoles", 2}, {"SnapToGrid", true}, {"Fixed", false}})));
		clip.add(values({{"FreezeStart", 0}, {"FreezeEnd", 0}, {"IsWarped", true}, {"TakeId", 1}}));
		// 3: relative to the project's folder.
		Element sample = element("SampleRef", {element("FileRef", values({{"RelativePathType", 3}, {"RelativePath", loop.file}, {"Path", ""}, {"Type", 1}, {"LivePackName", ""}, {"LivePackId", ""},
		                                                                  {"OriginalFileSize", loop.bytes}, {"OriginalCrc", 0}, {"SourceHint", ""}}))});
		sample.add(value("LastModDate", 0)).add(element("SourceContext"));
		clip.add(sample.add(values({{"SampleUsageHint", 0}, {"DefaultDuration", loop.frames}, {"DefaultSampleRate", 44100}})));
		clip.add(element("Onsets", {element("UserOnsets"), value("HasUserOnsets", false)}));
		clip.add(values({{"WarpMode", 0}, {"GranularityTones", 30}, {"GranularityTexture", 65}, {"FluctuationTexture", 25}, {"TransientResolution", 6}, {"TransientLoopMode", 2},
		                 {"TransientEnvelope", 100}, {"ComplexProFormants", 100}, {"ComplexProEnvelope", 128}, {"Sync", true}, {"HiQ", true}, {"Fade", false}}));
		clip.add(element("Fades", values({{"FadeInLength", 0}, {"FadeOutLength", 0}, {"ClipFadesAreInitialized", true}, {"CrossfadeInState", 0}, {"FadeInCurveSkew", 0}, {"FadeInCurveSlope", 0},
		                                  {"FadeOutCurveSkew", 0}, {"FadeOutCurveSlope", 0}, {"IsDefaultFadeIn", false}, {"IsDefaultFadeOut", false}})));
		clip.add(values({{"PitchCoarse", 0}, {"PitchFine", 0}, {"SampleVolume", 1}}));
		// The file's end is the loop's exact length in beats, so what the file is off by, half a sample at most, doesn't add up.
		clip.add(element("WarpMarkers", {{"WarpMarker", {{"Id", "0"}, {"SecTime", "0"}, {"BeatTime", "0"}}, {}}, {"WarpMarker", {{"Id", "1"}, {"SecTime", seconds}, {"BeatTime", beats}}, {}}}));
		return clip.add(element("SavedWarpMarkersForStretched")).add(values({{"MarkersGenerated", true}, {"IsSongTempoLeader", false}}));
	}
	/// A slot a scene; without a track, empty ones. A group's freeze sequencer has none.
	Element sequencer(char const* tag, LiveTrack const* track = nullptr, bool hasSlots = true) {
		Element slots = element("ClipSlotList");
		for (size_t i = 0; hasSlots && i < set_.scenes.size(); i++) {
			LiveSlot const slot = track != nullptr ? track->slots[i] : LiveSlot{};
			Element content = element("ClipSlot");
			if (slot.loop) {
				content.add(element("Value", {audioClip(*slot.loop, track->color, set_.scenes[i].signature)}));
			}
			slots.add(numbered("ClipSlot", i, {value("LomId", 0), std::move(content), value("HasStop", slot.stops)}));
		}
		Element all = element(tag, device());
		all.add(std::move(slots)).add(values({{"MonitoringEnum", 1}, {"KeepRecordMonitoringLatency", true}}));
		all.add(element("Sample", {element("ArrangerAutomation", {element("Events"), transform()})}));
		for (char const* what : {"Volume", "Transposition", "TransientEnvelope", "GrainSize", "Flux", "SampleOffset", "ComplexProFormants", "ComplexProEnvelope"}) {
			all.add(target(std::string(what) + "ModulationTarget"));
		}
		all.add(values({{"PitchViewScrollPosition", -1073741824}, {"SampleOffsetModulationScrollPosition", -1073741824}}));
		return all.add(element("Recorder", values({{"IsArmed", false}, {"TakeCounter", 0}})));
	}
	static Element chain(Element output, Element mixer, std::vector<Element> sequencers) {
		Element all = element("DeviceChain");
		all.add(element("AutomationLanes", {element("AutomationLanes", {numbered("AutomationLane", 0, values({{"SelectedDevice", 0}, {"SelectedEnvelope", 0}, {"IsContentSelectedInDocument", false}, {"LaneHeight", 68}}))}),
		                                    value("AreAdditionalAutomationLanesFolded", false)}));
		all.add(element("ClipEnvelopeChooserViewState", values({{"SelectedDevice", 0}, {"SelectedEnvelope", 0}, {"PreferModulationVisible", false}})));
		all.add(routing("AudioInputRouting", "AudioIn/External/S0", "Ext. In", "1/2")).add(routing("MidiInputRouting", "MidiIn/External.All/-1", "Ext: All Ins", ""));
		all.add(std::move(output)).add(routing("MidiOutputRouting", "MidiOut/None", "None", "")).add(std::move(mixer)).add(std::move(sequencers));
		return all.add(element("DeviceChain", {element("Devices"), element("SignalModulations")}));
	}
	/// What a track begins with. userName: the one it was given, if any.
	static std::vector<Element> head(std::string const& name, std::string const& userName, int color, std::vector<Element> envelopes, bool unfolded, int group = -1) {
		Element all = element("", values({{"LomId", 0}, {"LomIdView", 0}, {"IsContentSelectedInDocument", false}, {"PreferredContentViewMode", 0}}));
		all.add(element("TrackDelay", values({{"Value", 0}, {"IsValueSampleBased", false}})));
		all.add(element("Name", values({{"EffectiveName", name}, {"UserName", userName}, {"Annotation", ""}, {"MemorizedFirstClipName", ""}}))).add(value("Color", color));
		all.add(element("AutomationEnvelopes", {element("Envelopes", std::move(envelopes))})).add(values({{"TrackGroupId", group}, {"TrackUnfolded", unfolded}}));
		all.add(unlinked({"DevicesListWrapper", "ClipSlotsListWrapper", "ArrangementClipsListWrapper", "TakeLanesListWrapper"})).add(value("ViewData", "{}"));
		all.add(element("TakeLanes", {element("TakeLanes"), value("AreTakeLanesFolded", true)})).add(value("LinkedTrackGroupId", -1));
		return std::move(all.inside);
	}
	Element groupTrack(LiveTrack const& track, uint64_t id) {
		Element all = numbered("GroupTrack", id, head(track.name, track.name, track.color, {}, true));
		Element slots = element("Slots");
		for (size_t i = 0; i < set_.scenes.size(); i++) {
			slots.add(numbered("GroupTrackSlot", i, {value("LomId", 0)}));
		}
		all.add(std::move(slots)).add(values({{"Freeze", false}, {"NeedArrangerRefreeze", true}}));
		Element whole = chain(toMain(), mixer(), {});
		return all.add(std::move(whole.add(sequencer("FreezeSequencer", nullptr, false))));
	}
	/// group: the id of the one it is in, or -1.
	Element audioTrack(LiveTrack const& track, uint64_t id, int group) {
		Element all = numbered("AudioTrack", id, head(track.name, track.name, track.color, {}, true, group));
		all.add(values({{"SavedPlayingSlot", -1}, {"SavedPlayingOffset", 0}, {"Freeze", false}, {"PostProcessFreezeClips", 0}}));
		Element mix = mixer({}, track.muted);
		Element clips = sequencer("MainSequencer", &track);
		Element frozen = sequencer("FreezeSequencer");
		return all.add(chain(group < 0 ? toMain() : toItsGroup(), std::move(mix), {std::move(clips), std::move(frozen)}));
	}
	/// The tempo and the time signature are automation on the main track, with one event that holds from the start, beside the knobs' own values.
	Element mainTrack() {
		std::string const bpm = number(set_.tempo);
		int const signature = idOf(set_.signature);
		Element tempo = knob("Tempo", bpm, "60", "200"); // what a MIDI knob would turn it over
		std::string const tempoId = std::to_string(last_ - 1);
		Element time = element("TimeSignature", values({{"LomId", 0}, {"Manual", signature}}));
		time.add(target()).add(range("0", "494"));
		std::string const timeId = std::to_string(last_);
		auto const envelope = [](int id, std::string const& of, char const* event, std::string const& is) {
			return numbered("AutomationEnvelope", uint64_t(id), {element("EnvelopeTarget", {value("PointeeId", of)}),
			                                                     element("Automation", {element("Events", {{event, {{"Id", "0"}, {"Time", kEver}, {"Value", is}}, {}}}), transform()})});
		};
		std::vector<Element> more{std::move(tempo), std::move(time)};
		more.push_back(knob("GlobalGrooveAmount", 100, "0", "131.25"));
		more.push_back(knob("CrossFade", 0, "-1", "1"));
		more.push_back(value("TempoAutomationViewBottom", 60));
		more.push_back(value("TempoAutomationViewTop", 200));
		Element mix = mixer(std::move(more));
		Element frozen = sequencer("AudioSequencer");
		frozen.attributes.push_back({"Id", "0"});
		Element all = element("MainTrack", head("Main", "", 13, {envelope(0, timeId, "EnumEvent", std::to_string(signature)), envelope(1, tempoId, "FloatEvent", bpm)}, false));
		return all.add(chain(toTheOutputs(), std::move(mix), {element("FreezeSequencer", {std::move(frozen)})}));
	}
	Element scene(LiveScene const& scene, size_t id) const {
		Element all = numbered("Scene", id, {noFollowAction()});
		all.add(values({{"Name", scene.name}, {"Annotation", ""}, {"Color", scene.color}, {"Tempo", number(set_.tempo)}, {"IsTempoEnabled", false}, {"TimeSignatureId", idOf(scene.signature)},
		                {"IsTimeSignatureEnabled", set_.scenesSetTheirSignature()}, {"LomId", 0}}));
		return all.add(unlinked({"ClipSlotsListWrapper"}));
	}

	LiveSet const& set_;
	uint64_t last_; ///< The last id of a target; the tracks' own are below
};
} // namespace

std::string liveSetXml(LiveSet const& set) {
	std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
	Writer(set).all().write(xml);
	return xml;
}

} // namespace bounce
