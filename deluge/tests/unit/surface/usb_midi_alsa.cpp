#include "usb_midi_alsa.h"
#include <alsa/asoundlib.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <poll.h>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <set>
#include <vector>

namespace usb_midi {
namespace {

/// A rawmidi port, its output and (where it has one) its input, non-blocking (midi_port.h). USB MIDI out writes it;
/// USB MIDI in (Dex v6gzc943) reads it. Neither ever waits: a read with nothing there returns 0 at once.
class AlsaPort : public surface::MidiPort {
public:
	AlsaPort(snd_rawmidi_t* in, snd_rawmidi_t* out, std::string name) : in_(in), out_(out), name_(std::move(name)) {
		snd_rawmidi_params_t* params = nullptr;
		snd_rawmidi_params_alloca(&params);
		if (snd_rawmidi_params_current(out_, params) == 0) {
			bufferSize_ = snd_rawmidi_params_get_buffer_size(params);
		}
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
	// What the driver still has is dropped first: closing an output drains it in the kernel, which waits up to 10 s
	// for a port that has gone, and the writer would wait with it. A clean end has drained it already
	// (Out::drain(), within a bound, by outputEmpty()).
	~AlsaPort() override {
		if (in_ != nullptr) {
			snd_rawmidi_close(in_);
		}
		snd_rawmidi_drop(out_);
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
			if (n != -EAGAIN) { // -EAGAIN: nothing now; anything else (-ENODEV): unplugged
				fail(std::string("reading failed (") + snd_strerror(int(n)) + ")");
			}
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
			if (n != -EAGAIN) { // -EAGAIN: the buffer is full, try again later; anything else (-ENODEV): unplugged
				fail(std::string("writing failed (") + snd_strerror(int(n)) + ")");
			}
			return 0;
		}
		return size_t(n);
	}
	/// Whether the driver's buffer is empty: all of it free.
	bool outputEmpty() override {
		if (failed_ || bufferSize_ == 0) {
			return true;
		}
		snd_rawmidi_status_t* status = nullptr;
		snd_rawmidi_status_alloca(&status);
		return snd_rawmidi_status(out_, status) < 0 || snd_rawmidi_status_get_avail(status) >= bufferSize_;
	}
	/// Gone when a write failed, or when the port's file says so (POLLERR, POLLHUP: unplugged), written to or not. A
	/// poll that doesn't wait, every 50 ms at most: the writer asks every pass, thousands of times a second.
	bool gone() override {
		if (failed_) {
			return true;
		}
		auto const now = std::chrono::steady_clock::now();
		if (now < nextPoll_) {
			return false;
		}
		nextPoll_ = now + std::chrono::milliseconds(50);
		std::array<pollfd, 4> fds{};
		int const count = snd_rawmidi_poll_descriptors(out_, fds.data(), fds.size());
		if (count > 0 && ::poll(fds.data(), nfds_t(count), 0) > 0) {
			unsigned short revents = 0;
			snd_rawmidi_poll_descriptors_revents(out_, fds.data(), unsigned(count), &revents);
			if ((revents & (POLLERR | POLLHUP)) != 0) {
				fail("the port hung up");
			}
		}
		return failed_;
	}

	std::string whyGone() const override { return why_; }

private:
	/// Said by the thread that closes the port (whyGone()), not here: this is the MIDI writer's, real-time.
	void fail(std::string const& why) {
		failed_ = true;
		why_ = why;
	}
	snd_rawmidi_t* in_;
	snd_rawmidi_t* out_;
	std::string name_;
	std::vector<uint8_t> early_; ///< What the read at open took, for the first read()
	size_t bufferSize_ = 0;
	std::chrono::steady_clock::time_point nextPoll_{};
	bool failed_ = false;
	std::string why_;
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
	// Each line once per port and reason: USB MIDI out tries again every second, and says so once itself. Called from
	// the port finder's thread only, but guarded all the same.
	static std::mutex mutex;
	static std::set<std::string> said;
	int r = snd_rawmidi_open(&in, &out, port.address.c_str(), SND_RAWMIDI_NONBLOCK);
	if (r < 0) {
		int const inFailed = r;
		in = nullptr;
		out = nullptr;
		r = snd_rawmidi_open(nullptr, &out, port.address.c_str(), SND_RAWMIDI_NONBLOCK);
		std::lock_guard const lock(mutex);
		if (r >= 0 && said.insert(port.name + " output only " + snd_strerror(inFailed)).second) {
			// Played to, never read: nothing sent from it reaches the engine.
			std::fprintf(stderr, "%s: opened for output only, no MIDI in from it (%s)\n", port.name.c_str(),
			             snd_strerror(inFailed));
		}
	}
	if (r < 0) {
		std::lock_guard const lock(mutex);
		if (said.insert(port.name + snd_strerror(r)).second) {
			std::fprintf(stderr, "%s: can't open %s (%s)\n", port.name.c_str(), port.address.c_str(), snd_strerror(r));
		}
		return nullptr;
	}
	return std::make_unique<AlsaPort>(in, out, port.name);
}

} // namespace usb_midi
