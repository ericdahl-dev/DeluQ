#include "push2_rawmidi.h"
#include "port_wait.h"
#include <alsa/asoundlib.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace surface {
namespace {
constexpr char kUserPortName[] = "Push 2 User Port";

class AlsaRawMidiPort : public MidiPort {
public:
	AlsaRawMidiPort(snd_rawmidi_t* in, snd_rawmidi_t* out) : in_(in), out_(out) {
		snd_rawmidi_params_t* params = nullptr;
		snd_rawmidi_params_alloca(&params);
		if (snd_rawmidi_params_current(out_, params) == 0) {
			bufferSize_ = snd_rawmidi_params_get_buffer_size(params);
		}
		else { // nothing written yet, so all of the buffer is free: its size (or 0, unknown: taken as empty)
			snd_rawmidi_status_t* status = nullptr;
			snd_rawmidi_status_alloca(&status);
			if (snd_rawmidi_status(out_, status) == 0) {
				bufferSize_ = snd_rawmidi_status_get_avail(status);
			}
		}
		int const files = snd_rawmidi_poll_descriptors(in_, polled_.data(), polled_.size());
		polledCount_ = size_t(std::clamp(files, 0, int(polled_.size())));
		// One read right away, before anything is sent: the kernel starts taking a rawmidi port's input at its first
		// read (rawmidi.c triggers the input substream there), and the USB MIDI driver drops what arrives before that
		// (snd_usbmidi_input_data() checks input_triggered). The User mode reply, sent within a millisecond or two,
		// could otherwise be lost, depending on when the first pump read (Dex 59jyduv9). What this read takes, if
		// anything, is kept for the first read().
		uint8_t bytes[256];
		ssize_t const n = snd_rawmidi_read(in_, bytes, sizeof(bytes));
		if (n > 0) {
			early_.assign(bytes, bytes + n);
		}
	}
	~AlsaRawMidiPort() override {
		// The runner's stop waits, within its deadline, for outputEmpty(): the bytes have reached the driver, but its
		// USB transfers may still be under way, and closing could cut the last of them (Live mode). So once the buffer
		// was seen empty, one blocking drain, which then only waits for those transfers. Not if writing failed or the
		// buffer never emptied: what waits is dropped then, or closing would drain it in the kernel, for up to 10 s if the
		// Push 2 is gone or takes nothing any more (usb_midi_alsa.cpp drops it too).
		if (emptySeen_ && !writeFailed_ && !readFailed_) {
			snd_rawmidi_nonblock(out_, 0);
			snd_rawmidi_drain(out_);
		}
		else {
			snd_rawmidi_drop(out_);
		}
		snd_rawmidi_close(in_);
		snd_rawmidi_close(out_);
	}
	size_t read(std::span<uint8_t> into) override {
		if (!early_.empty()) { // what the read at open took, first
			size_t const n = std::min(into.size(), early_.size());
			std::copy_n(early_.begin(), n, into.begin());
			early_.erase(early_.begin(), early_.begin() + long(n));
			return n;
		}
		if (readFailed_) {
			return 0;
		}
		ssize_t const n = snd_rawmidi_read(in_, into.data(), into.size());
		if (n < 0) {
			if (n != -EAGAIN) {
				readFailed_ = true;
				std::fprintf(stderr, "Push 2 MIDI: reading failed (%s); the port is taken as gone\n", snd_strerror(int(n)));
			}
			return 0;
		}
		return size_t(n);
	}
	bool wait(std::chrono::nanoseconds atMost) override {
		if (!early_.empty()) {
			return true;
		}
		auto const until = std::chrono::steady_clock::now() + atMost;
		if (!readFailed_) {
			switch (waitForBytes(std::span(polled_).first(polledCount_), atMost)) {
			case PortSays::bytes:
				return true;
			case PortSays::nothing:
				return false;
			case PortSays::gone: // the runner closes it at its next pump
				readFailed_ = true;
				std::fputs("Push 2 MIDI: the port hung up; it is taken as gone\n", stderr);
				break;
			case PortSays::error: // as before there was a wait: read at the next pump
				break;
			}
		}
		std::this_thread::sleep_until(until);
		return false;
	}
	/// Whether the output buffer holds nothing more: everything written has reached the driver (its USB transfers may
	/// still be under way; the destructor's drain waits for them). Never waits. A port that failed to write, or whose
	/// buffer size is unknown, is taken as empty: nothing more will go, or there is no telling.
	bool outputEmpty() override {
		if (writeFailed_ || bufferSize_ == 0) {
			return true;
		}
		snd_rawmidi_status_t* status = nullptr;
		snd_rawmidi_status_alloca(&status);
		if (snd_rawmidi_status(out_, status) < 0) {
			return true;
		}
		bool const empty = snd_rawmidi_status_get_avail(status) >= bufferSize_;
		emptySeen_ = emptySeen_ || empty;
		return empty;
	}
	/// A read or a write failed with something other than "nothing now" (-EAGAIN): -ENODEV, once the Push 2 is
	/// unplugged.
	bool gone() override { return readFailed_ || writeFailed_; }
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
	size_t bufferSize_ = 0; ///< The output buffer's size: avail equals it when the buffer is empty; 0 unknown
	bool emptySeen_ = false; ///< Whether outputEmpty() has found the buffer empty
	std::array<pollfd, 4> polled_{}; ///< The input's files, for wait()
	size_t polledCount_ = 0;
	std::vector<uint8_t> early_; ///< Bytes the read at open took, for the first read()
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

std::unique_ptr<MidiPort> openPush2UserPort(bool quiet) {
	std::string const name = findUserPort();
	if (name.empty()) {
		if (!quiet) {
			std::fprintf(stderr, "Push 2 MIDI: no rawmidi port named \"%s\" found; running without it\n", kUserPortName);
		}
		return nullptr;
	}
	snd_rawmidi_t* in = nullptr;
	snd_rawmidi_t* out = nullptr;
	int const r = snd_rawmidi_open(&in, &out, name.c_str(), SND_RAWMIDI_NONBLOCK);
	if (r < 0) {
		if (!quiet) {
			std::fprintf(stderr, "Push 2 MIDI: can't open %s (%s); running without it\n", name.c_str(), snd_strerror(r));
		}
		return nullptr;
	}
	std::printf("Push 2 MIDI: %s (%s) open\n", name.c_str(), kUserPortName);
	return std::make_unique<AlsaRawMidiPort>(in, out);
}

} // namespace surface
