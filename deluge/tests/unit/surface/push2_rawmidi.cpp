#include "push2_rawmidi.h"
#include <alsa/asoundlib.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

namespace surface {
namespace {
constexpr char kUserPortName[] = "Push 2 User Port";

class AlsaRawMidiPort : public MidiPort {
public:
	AlsaRawMidiPort(snd_rawmidi_t* in, snd_rawmidi_t* out) : in_(in), out_(out) {}
	~AlsaRawMidiPort() override {
		// What is still in the output buffer (the palette put back at a stop, say) goes before the port closes, unless
		// writing has failed: a port that is gone would hold the drain up for seconds.
		if (!writeFailed_) {
			snd_rawmidi_nonblock(out_, 0);
			snd_rawmidi_drain(out_);
		}
		snd_rawmidi_close(in_);
		snd_rawmidi_close(out_);
	}
	size_t read(std::span<uint8_t> into) override {
		if (readFailed_) {
			return 0;
		}
		ssize_t const n = snd_rawmidi_read(in_, into.data(), into.size());
		if (n < 0) {
			if (n != -EAGAIN) {
				readFailed_ = true;
				std::fprintf(stderr, "Push 2 MIDI: reading failed (%s); nothing more is read this run\n", snd_strerror(int(n)));
			}
			return 0;
		}
		return size_t(n);
	}
	size_t write(std::span<uint8_t const> bytes) override {
		ssize_t const n = snd_rawmidi_write(out_, bytes.data(), bytes.size());
		if (n < 0) {
			if (n != -EAGAIN && !writeFailed_) { // -EAGAIN: the buffer is full, try again later
				writeFailed_ = true;
				std::fprintf(stderr, "Push 2 MIDI: writing failed (%s); what the surface sends waits, and is dropped at the "
				                     "stop\n",
				             snd_strerror(int(n)));
			}
			return 0;
		}
		return size_t(n);
	}

private:
	snd_rawmidi_t* in_;
	snd_rawmidi_t* out_;
	bool readFailed_ = false;
	bool writeFailed_ = false;
};

/// The "hw:card,device,subdevice" of the first rawmidi subdevice whose name holds kUserPortName, or "".
std::string findUserPort() {
	int card = -1;
	while (snd_card_next(&card) == 0 && card >= 0) {
		snd_ctl_t* ctl = nullptr;
		std::string const cardName = "hw:" + std::to_string(card);
		if (snd_ctl_open(&ctl, cardName.c_str(), 0) < 0) {
			continue;
		}
		snd_rawmidi_info_t* info = nullptr;
		snd_rawmidi_info_malloc(&info);
		int device = -1;
		std::string found;
		while (found.empty() && snd_ctl_rawmidi_next_device(ctl, &device) == 0 && device >= 0) {
			snd_rawmidi_info_set_device(info, device);
			snd_rawmidi_info_set_stream(info, SND_RAWMIDI_STREAM_INPUT);
			snd_rawmidi_info_set_subdevice(info, 0);
			if (snd_ctl_rawmidi_info(ctl, info) < 0) {
				continue;
			}
			int const subdevices = int(snd_rawmidi_info_get_subdevices_count(info));
			for (int sub = 0; sub < subdevices && found.empty(); sub++) {
				snd_rawmidi_info_set_subdevice(info, sub);
				if (snd_ctl_rawmidi_info(ctl, info) == 0
				    && std::strstr(snd_rawmidi_info_get_subdevice_name(info), kUserPortName) != nullptr) {
					found = cardName + "," + std::to_string(device) + "," + std::to_string(sub);
				}
			}
		}
		snd_rawmidi_info_free(info);
		snd_ctl_close(ctl);
		if (!found.empty()) {
			return found;
		}
	}
	return "";
}
} // namespace

std::unique_ptr<MidiPort> openPush2UserPort() {
	std::string const name = findUserPort();
	if (name.empty()) {
		std::fprintf(stderr, "Push 2 MIDI: no rawmidi port named \"%s\" found; running without it\n", kUserPortName);
		return nullptr;
	}
	snd_rawmidi_t* in = nullptr;
	snd_rawmidi_t* out = nullptr;
	int const r = snd_rawmidi_open(&in, &out, name.c_str(), SND_RAWMIDI_NONBLOCK);
	if (r < 0) {
		std::fprintf(stderr, "Push 2 MIDI: can't open %s (%s); running without it\n", name.c_str(), snd_strerror(r));
		return nullptr;
	}
	// One read right away, before anything is sent: the kernel starts taking a rawmidi port's input at its first read
	// (rawmidi.c triggers the input substream there), and the USB MIDI driver drops what arrives before that
	// (snd_usbmidi_input_data() checks input_triggered). The User mode reply, sent within a millisecond or two, could
	// otherwise be lost, depending on when the first pump read (Dex 59jyduv9). Nothing can be waiting yet, so nothing is
	// lost by reading now.
	uint8_t none[1];
	snd_rawmidi_read(in, none, sizeof(none));
	std::printf("Push 2 MIDI: %s (%s) open\n", name.c_str(), kUserPortName);
	return std::make_unique<AlsaRawMidiPort>(in, out);
}

} // namespace surface
