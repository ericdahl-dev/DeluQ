#include "usb_midi_alsa.h"
#include <alsa/asoundlib.h>
#include <algorithm>
#include <vector>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <set>

namespace usb_midi {
namespace {

/// A rawmidi port, its output and (where it has one) its input, non-blocking (midi_port.h). USB MIDI out writes it;
/// USB MIDI in (Dex v6gzc943) reads it.
class AlsaPort : public surface::MidiPort {
public:
	AlsaPort(snd_rawmidi_t* in, snd_rawmidi_t* out, std::string name) : in_(in), out_(out), name_(std::move(name)) {
		if (in_ != nullptr) {
			// One read right away: the kernel starts taking a rawmidi port's input at its first read (rawmidi.c
			// triggers the input substream there), as push2_rawmidi.cpp does for the Push 2. What it takes, if
			// anything, is kept for the first read().
			uint8_t bytes[64];
			ssize_t const n = snd_rawmidi_read(in_, bytes, sizeof(bytes));
			if (n > 0) {
				early_.assign(bytes, bytes + n);
			}
		}
	}
	~AlsaPort() override { // non-blocking: what the driver still has may be cut
		if (in_ != nullptr) {
			snd_rawmidi_close(in_);
		}
		snd_rawmidi_close(out_);
	}
	size_t read(std::span<uint8_t> into) override {
		if (!early_.empty()) {
			size_t const n = std::min(into.size(), early_.size());
			std::copy_n(early_.begin(), n, into.begin());
			early_.erase(early_.begin(), early_.begin() + long(n));
			return n;
		}
		if (in_ == nullptr || failed_) {
			return 0;
		}
		ssize_t const n = snd_rawmidi_read(in_, into.data(), into.size());
		if (n < 0) {
			fail("reading", n); // -EAGAIN: nothing now
			return 0;
		}
		return size_t(n);
	}
	size_t write(std::span<uint8_t const> bytes) override {
		if (failed_) {
			return 0;
		}
		ssize_t const n = snd_rawmidi_write(out_, bytes.data(), bytes.size());
		if (n < 0) {
			fail("writing", n); // -EAGAIN: the buffer is full, try again later
			return 0;
		}
		return size_t(n);
	}
	bool outputEmpty() override { return true; }
	bool gone() override { return failed_; }

private:
	/// Anything but -EAGAIN (-ENODEV: unplugged) is a port that is gone.
	void fail(char const* what, ssize_t error) {
		if (error != -EAGAIN) {
			failed_ = true;
			std::fprintf(stderr, "%s: %s failed (%s); the port is taken as gone\n", name_.c_str(), what,
			             snd_strerror(int(error)));
		}
	}

	snd_rawmidi_t* in_;
	snd_rawmidi_t* out_;
	std::string name_;
	std::vector<uint8_t> early_;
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

std::unique_ptr<surface::MidiPort> openAlsaPort(PortInfo const& port) {
	snd_rawmidi_t* in = nullptr;
	snd_rawmidi_t* out = nullptr;
	// In and out; a port with no input (or whose input won't open) is opened for output alone.
	int r = snd_rawmidi_open(&in, &out, port.address.c_str(), SND_RAWMIDI_NONBLOCK);
	if (r < 0) {
		in = nullptr;
		out = nullptr;
		r = snd_rawmidi_open(nullptr, &out, port.address.c_str(), SND_RAWMIDI_NONBLOCK);
	}
	if (r < 0) {
		// Why, once per port and reason: USB MIDI out tries again every second, and says so once itself.
		static std::set<std::string> said;
		if (said.insert(port.name + snd_strerror(r)).second) {
			std::fprintf(stderr, "%s: can't open %s (%s)\n", port.name.c_str(), port.address.c_str(), snd_strerror(r));
		}
		return nullptr;
	}
	return std::make_unique<AlsaPort>(in, out, port.name);
}

} // namespace usb_midi
