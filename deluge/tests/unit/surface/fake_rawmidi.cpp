#include "fake_rawmidi.h"
#include <alsa/asoundlib.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace fake_rawmidi {
Port port;
}
using fake_rawmidi::port;

namespace {
constexpr size_t kBuffer = 4096;
char in, out, ctl; // what the handles point at
struct {
	unsigned device = 0;
	unsigned subdevice = 0;
	snd_rawmidi_stream_t stream = SND_RAWMIDI_STREAM_OUTPUT;
} asked; // what the info asks for

std::vector<std::string> const& names(unsigned device, snd_rawmidi_stream_t stream) {
	auto const& of = port.devices.at(device);
	return stream == SND_RAWMIDI_STREAM_INPUT ? of.inputs : of.outputs;
}
void drain() {
	port.waited += port.waiting > 0 ? 10 : port.unplugged ? 0 : 0.05;
	port.waiting = 0;
	port.drained = true;
}
} // namespace

extern "C" {
int snd_card_next(int* card) {
	*card = *card < 0 ? 0 : -1;
	return 0;
}
int snd_ctl_open(snd_ctl_t** to, char const*, int) {
	*to = reinterpret_cast<snd_ctl_t*>(&ctl);
	return 0;
}
int snd_ctl_close(snd_ctl_t*) {
	return 0;
}
int snd_ctl_rawmidi_next_device(snd_ctl_t*, int* device) {
	*device = *device + 1 < int(port.devices.size()) ? *device + 1 : -1;
	return 0;
}
int snd_ctl_rawmidi_info(snd_ctl_t*, snd_rawmidi_info_t*) {
	return asked.subdevice < names(asked.device, asked.stream).size() ? 0 : -ENOENT;
}
int snd_rawmidi_info_malloc(snd_rawmidi_info_t** info) {
	*info = reinterpret_cast<snd_rawmidi_info_t*>(&ctl);
	return 0;
}
void snd_rawmidi_info_free(snd_rawmidi_info_t*) {
}
void snd_rawmidi_info_set_device(snd_rawmidi_info_t*, unsigned device) {
	asked.device = device;
}
void snd_rawmidi_info_set_subdevice(snd_rawmidi_info_t*, unsigned subdevice) {
	asked.subdevice = subdevice;
}
void snd_rawmidi_info_set_stream(snd_rawmidi_info_t*, snd_rawmidi_stream_t stream) {
	asked.stream = stream;
}
unsigned snd_rawmidi_info_get_subdevices_count(snd_rawmidi_info_t const*) {
	return unsigned(names(asked.device, asked.stream).size());
}
char const* snd_rawmidi_info_get_subdevice_name(snd_rawmidi_info_t const*) {
	return names(asked.device, asked.stream).at(asked.subdevice).c_str();
}
char const* snd_rawmidi_info_get_name(snd_rawmidi_info_t const*) {
	return "The device's name";
}
int snd_rawmidi_open(snd_rawmidi_t** input, snd_rawmidi_t** output, char const* name, int) {
	unsigned device = 0;
	unsigned subdevice = 0;
	if (std::sscanf(name, "hw:0,%u,%u", &device, &subdevice) != 2 || device >= port.devices.size()) {
		return -ENODEV;
	}
	// The kernel opens all that is asked for or nothing.
	if ((input != nullptr && subdevice >= port.devices[device].inputs.size())
	    || (output != nullptr && subdevice >= port.devices[device].outputs.size())) {
		return -ENXIO;
	}
	if (input != nullptr) {
		*input = reinterpret_cast<snd_rawmidi_t*>(&in);
	}
	if (output != nullptr) {
		*output = reinterpret_cast<snd_rawmidi_t*>(&out);
	}
	return 0;
}
int snd_rawmidi_close(snd_rawmidi_t* handle) {
	if (handle == reinterpret_cast<snd_rawmidi_t*>(&out)) {
		port.transfersCut += !port.drained && !port.unplugged ? 1 : 0;
		if (!port.drained) {
			drain();
		}
	}
	return 0;
}
int snd_rawmidi_nonblock(snd_rawmidi_t*, int nonblock) {
	port.nonblocking = nonblock != 0;
	return 0;
}
int snd_rawmidi_drain(snd_rawmidi_t*) {
	drain();
	return 0;
}
int snd_rawmidi_drop(snd_rawmidi_t*) {
	port.waiting = 0;
	return 0;
}
ssize_t snd_rawmidi_read(snd_rawmidi_t*, void* into, size_t size) {
	if (port.unplugged) {
		return -ENODEV;
	}
	if (port.incoming.empty()) {
		return -EAGAIN;
	}
	size_t const n = std::min(size, port.incoming.size());
	std::memcpy(into, port.incoming.data(), n);
	port.incoming.erase(port.incoming.begin(), port.incoming.begin() + long(n));
	return ssize_t(n);
}
ssize_t snd_rawmidi_write(snd_rawmidi_t*, void const*, size_t size) {
	if (port.unplugged) {
		return -ENODEV;
	}
	port.waiting += size;
	return (ssize_t)size;
}
int snd_rawmidi_poll_descriptors(snd_rawmidi_t* handle, struct pollfd* files, unsigned space) {
	if (handle != reinterpret_cast<snd_rawmidi_t*>(&in) || port.inputFile < 0 || space == 0) {
		return 0;
	}
	files[0] = {.fd = port.inputFile, .events = POLLIN, .revents = 0};
	return 1;
}
int snd_rawmidi_poll_descriptors_revents(snd_rawmidi_t*, struct pollfd* files, unsigned count,
                                         unsigned short* revents) {
	*revents = count > 0 ? (unsigned short)files[0].revents : 0;
	return 0;
}
size_t snd_rawmidi_params_sizeof() {
	return 16;
}
int snd_rawmidi_params_current(snd_rawmidi_t*, snd_rawmidi_params_t*) {
	return 0;
}
size_t snd_rawmidi_params_get_buffer_size(snd_rawmidi_params_t const*) {
	return kBuffer;
}
size_t snd_rawmidi_status_sizeof() {
	return 16;
}
int snd_rawmidi_status(snd_rawmidi_t*, snd_rawmidi_status_t*) {
	return 0;
}
size_t snd_rawmidi_status_get_avail(snd_rawmidi_status_t const*) {
	return kBuffer - port.waiting;
}
char const* snd_strerror(int error) {
	return std::strerror(-error);
}
} // extern "C"
