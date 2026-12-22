#include "usb_midi_alsa.h"
#include <alsa/asoundlib.h>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <set>

namespace usb_midi {
namespace {

/// A rawmidi port's output, non-blocking (midi_port.h). Nothing is read: USB MIDI in is its own ticket (v6gzc943).
class AlsaOutput : public surface::MidiPort {
public:
	AlsaOutput(snd_rawmidi_t* out, std::string name) : out_(out), name_(std::move(name)) {}
	~AlsaOutput() override { snd_rawmidi_close(out_); } // non-blocking: what the driver still has may be cut
	size_t read(std::span<uint8_t> /*into*/) override { return 0; }
	size_t write(std::span<uint8_t const> bytes) override {
		if (failed_) {
			return 0;
		}
		ssize_t const n = snd_rawmidi_write(out_, bytes.data(), bytes.size());
		if (n < 0) {
			if (n != -EAGAIN) { // -EAGAIN: the buffer is full, try again later; anything else (-ENODEV): unplugged
				failed_ = true;
				std::fprintf(stderr, "%s: writing failed (%s); the port is taken as gone\n", name_.c_str(),
				             snd_strerror(int(n)));
			}
			return 0;
		}
		return size_t(n);
	}
	bool outputEmpty() override { return true; }
	bool gone() override { return failed_; }

private:
	snd_rawmidi_t* out_;
	std::string name_;
	bool failed_ = false;
};

std::string usbIdOf(int card) {
	std::ifstream file("/proc/asound/card" + std::to_string(card) + "/usbid");
	std::string id;
	std::getline(file, id);
	return id;
}

} // namespace

std::vector<PortInfo> listAlsaPorts() {
	std::vector<PortInfo> ports;
	int card = -1;
	while (snd_card_next(&card) == 0 && card >= 0) {
		snd_ctl_t* ctl = nullptr;
		std::string const cardName = "hw:" + std::to_string(card);
		if (snd_ctl_open(&ctl, cardName.c_str(), 0) < 0) {
			continue;
		}
		std::string const usbId = usbIdOf(card);
		snd_rawmidi_info_t* info = nullptr;
		snd_rawmidi_info_malloc(&info);
		int device = -1;
		while (snd_ctl_rawmidi_next_device(ctl, &device) == 0 && device >= 0) {
			snd_rawmidi_info_set_device(info, device);
			snd_rawmidi_info_set_stream(info, SND_RAWMIDI_STREAM_OUTPUT);
			snd_rawmidi_info_set_subdevice(info, 0);
			if (snd_ctl_rawmidi_info(ctl, info) < 0) {
				continue; // no output
			}
			int const subdevices = int(snd_rawmidi_info_get_subdevices_count(info));
			for (int sub = 0; sub < subdevices; sub++) {
				snd_rawmidi_info_set_subdevice(info, sub);
				if (snd_ctl_rawmidi_info(ctl, info) < 0) {
					continue;
				}
				std::string name = snd_rawmidi_info_get_subdevice_name(info);
				if (name.empty()) {
					name = snd_rawmidi_info_get_name(info);
				}
				ports.push_back({.address = cardName + "," + std::to_string(device) + "," + std::to_string(sub),
				                 .name = name,
				                 .usbId = usbId,
				                 .subdevice = sub});
			}
		}
		snd_rawmidi_info_free(info);
		snd_ctl_close(ctl);
	}
	return ports;
}

std::unique_ptr<surface::MidiPort> openAlsaOutput(PortInfo const& port) {
	snd_rawmidi_t* out = nullptr;
	int const r = snd_rawmidi_open(nullptr, &out, port.address.c_str(), SND_RAWMIDI_NONBLOCK);
	if (r < 0) {
		// Why, once per port and reason: USB MIDI out tries again every second, and says so once itself.
		static std::set<std::string> said;
		if (said.insert(port.name + snd_strerror(r)).second) {
			std::fprintf(stderr, "%s: can't open %s (%s)\n", port.name.c_str(), port.address.c_str(), snd_strerror(r));
		}
		return nullptr;
	}
	return std::make_unique<AlsaOutput>(out, port.name);
}

} // namespace usb_midi
