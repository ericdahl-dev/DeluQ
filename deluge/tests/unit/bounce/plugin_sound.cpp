#include "plugin_sound.h"
#include "definitions.h"
#include "hosted_slot.h"
#include "model/clip/instrument_clip.h"
#include "model/song/song.h"
#include "modulation/params/param_set.h"
#include "numbered_values.h"
#include "processing/sound/sound_instrument.h"
#include "storage/storage_manager.h"
#include "util/d_stringbuf.h"
#include <algorithm>
#include <string_view>
#include <utility>

extern Song* currentSong;

namespace bounce {
namespace {
namespace params = deluge::modulation::params;

struct Tag {
	std::string name;
	std::vector<std::pair<std::string, std::string>> attributes;
	std::vector<Tag> inside;

	[[nodiscard]] std::string attribute(std::string_view wanted) const {
		auto const at = std::find_if(attributes.begin(), attributes.end(), [&](auto const& one) { return one.first == wanted; });
		return at == attributes.end() ? "" : at->second;
	}
	void write(std::string& xml, int depth) const {
		xml.append(size_t(depth), '\t') += '<' + name;
		for (auto const& [key, value] : attributes) {
			xml += ' ' + key + "=\"";
			for (char const c : value) {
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
					xml += c;
				}
			}
			xml += '"';
		}
		if (inside.empty()) {
			xml += " />\n";
			return;
		}
		xml += ">\n";
		for (Tag const& tag : inside) {
			tag.write(xml, depth + 1);
		}
		xml.append(size_t(depth), '\t') += "</" + name + ">\n";
	}
};

/// Takes what the firmware writes to a file, as tags in memory. Nothing is written anywhere.
class Collector : public Serializer {
public:
	Collector() { open_.push_back(&root); }
	Tag root;

	void writeAttribute(char const* name, int32_t number, bool /*onNewLine*/) override { add(name, std::to_string(number)); }
	void writeAttribute(char const* name, char const* value, bool /*onNewLine*/) override { add(name, value); }
	void writeAttributeHex(char const* name, int32_t number, int32_t numChars, bool /*onNewLine*/) override {
		char digits[9];
		intToHex(uint32_t(number), digits, numChars);
		add(name, std::string("0x") + digits);
	}
	void writeAttributeHexBytes(char const* name, uint8_t* data, int32_t numBytes, bool /*onNewLine*/) override {
		std::string all;
		for (int32_t i = 0; i < numBytes; i++) {
			char digits[3];
			intToHex(data[i], digits, 2);
			all += digits;
		}
		add(name, all);
	}
	// A value written in pieces: its name, then write() from one quote to the next.
	void writeTagNameAndSeperator(char const* tag) override {
		name_ = tag;
		quoted_ = false;
	}
	void write(char const* output) override {
		for (char const* at = output; !name_.empty() && *at != '\0'; at++) {
			if (*at != '"') {
				if (quoted_) {
					pieces_ += *at;
				}
			}
			else if (!std::exchange(quoted_, true)) {
				pieces_.clear();
			}
			else {
				add(std::exchange(name_, "").c_str(), pieces_);
			}
		}
	}
	// A preset's reader takes a tag with a value for an attribute.
	void writeTag(char const* tag, int32_t number, bool /*box*/) override { add(tag, std::to_string(number)); }
	void writeTag(char const* tag, char const* contents, bool /*box*/, bool /*quote*/) override { add(tag, contents); }
	void writeOpeningTag(char const* tag, bool /*startNewLineAfter*/, bool /*box*/) override { open(tag); }
	void writeOpeningTagBeginning(char const* tag, bool /*box*/, bool /*newLineBefore*/) override { open(tag); }
	void writeOpeningTagEnd(bool /*startNewLineAfter*/) override {}
	void closeTag(bool /*box*/) override { open_.pop_back(); }
	void writeClosingTag(char const* /*tag*/, bool /*shouldPrintIndents*/, bool /*box*/) override { open_.pop_back(); }
	void writeArrayStart(char const* tag, bool /*startNewLineAfter*/, bool /*box*/) override { open(tag); }
	void writeArrayEnding(char const* /*tag*/, bool /*shouldPrintIndents*/, bool /*box*/) override { open_.pop_back(); }
	void printIndents() override {}
	void insertCommaIfNeeded() override {}
	Error closeFileAfterWriting(char const* /*path*/, char const* /*beginning*/, char const* /*end*/) override { return Error::NONE; }
	void reset() override {}

private:
	void add(char const* name, std::string value) { open_.back()->attributes.emplace_back(name, std::move(value)); }
	void open(char const* tag) {
		// The tags around the open ones don't grow while they are open, so their places stay.
		open_.back()->inside.push_back({tag, {}, {}});
		open_.push_back(&open_.back()->inside.back());
	}
	std::vector<Tag*> open_;
	std::string name_;
	std::string pieces_;
	bool quoted_ = false;
};
} // namespace

PluginSound pluginSoundOf(SoundInstrument& synth, InstrumentClip& clip) {
	Collector all;
	all.root.name = "sound";
	all.writeAttribute("firmwareVersion", "c1.3.0", true); // the plugin's own, whose settings these are
	all.writeAttribute("earliestCompatibleFirmware", "4.1.0", true);
	synth.writeDataToFile(all, &clip, currentSong);

	PluginSound sound;
	sound.state = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<delugeVstState version=\"1\">\n<vstSettings mpe=\"0\" outputTrimDb=\"-6.0206\" arpBypass=\"0\" reverbModel=\"1\" "
	              "reverbRoom=\"0.6\" reverbDamp=\"0.72\" reverbWidth=\"1\" reverbHpf=\"0\" reverbLpf=\"1\" />\n";
	all.root.write(sound.state, 0);
	sound.state += "</delugeVstState>\n";
	UnpatchedParamSet& unpatched = *clip.paramManager.getUnpatchedParamSet();
	for (size_t i = 0; i < kPluginKnobs; i++) {
		sound.knobs[i] = hosted::numbered::hostValueOf(synth.hosted_.controlPosition(int32_t(i), unpatched.params[params::UNPATCHED_HOSTED_1 + int32_t(i)].getCurrentValue()));
	}
	return sound;
}

} // namespace bounce
