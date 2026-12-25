// The Push 2's port over ALSA rawmidi (push2_rawmidi.cpp), on a stand-in for the few functions of ALSA it calls: how it
// closes. In the kernel (sound/core/rawmidi.c, 7.0) closing an output drains it, and a drain waits up to 10 s for a
// buffer that isn't empty, also of a port that has been unplugged; an empty buffer costs it at most 50 ms, for the USB
// transfers under way. The stand-in counts those seconds and doesn't wait them.
#include "CppUTest/TestHarness.h"
#include "push2_rawmidi.h"
#include <alsa/asoundlib.h>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>

namespace {
constexpr size_t kBuffer = 4096;
struct {
	size_t waiting = 0;    ///< Bytes in the output's buffer
	bool unplugged = false;
	bool nonblocking = true;
	double waited = 0;     ///< Seconds the kernel would have kept the caller
	int transfersCut = 0;  ///< Closed or dropped with no drain before it: the last transfer may be lost
	bool drained = false;
} port;
char in, out, ctl; // what the handles point at
int asked = 0;     // snd_card_next()

void drain() {
	port.waited += port.waiting > 0 ? 10 : port.unplugged ? 0 : 0.05;
	port.waiting = 0;
	port.drained = true;
}
} // namespace

extern "C" {
int snd_card_next(int* card) {
	*card = asked++ == 0 ? 0 : -1;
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
	*device = *device < 0 ? 0 : -1;
	return 0;
}
int snd_ctl_rawmidi_info(snd_ctl_t*, snd_rawmidi_info_t*) {
	return 0;
}
int snd_rawmidi_info_malloc(snd_rawmidi_info_t** info) {
	*info = reinterpret_cast<snd_rawmidi_info_t*>(&ctl);
	return 0;
}
void snd_rawmidi_info_free(snd_rawmidi_info_t*) {
}
void snd_rawmidi_info_set_device(snd_rawmidi_info_t*, unsigned) {
}
void snd_rawmidi_info_set_subdevice(snd_rawmidi_info_t*, unsigned) {
}
void snd_rawmidi_info_set_stream(snd_rawmidi_info_t*, snd_rawmidi_stream_t) {
}
unsigned snd_rawmidi_info_get_subdevices_count(snd_rawmidi_info_t const*) {
	return 1;
}
char const* snd_rawmidi_info_get_subdevice_name(snd_rawmidi_info_t const*) {
	return "Ableton Push 2 User Port";
}
int snd_rawmidi_open(snd_rawmidi_t** input, snd_rawmidi_t** output, char const*, int) {
	*input = reinterpret_cast<snd_rawmidi_t*>(&in);
	*output = reinterpret_cast<snd_rawmidi_t*>(&out);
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
ssize_t snd_rawmidi_read(snd_rawmidi_t*, void*, size_t) {
	return port.unplugged ? -ENODEV : -EAGAIN;
}
ssize_t snd_rawmidi_write(snd_rawmidi_t*, void const*, size_t size) {
	if (port.unplugged) {
		return -ENODEV;
	}
	port.waiting += size;
	return (ssize_t)size;
}
int snd_rawmidi_poll_descriptors(snd_rawmidi_t*, struct pollfd*, unsigned) {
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

namespace {
constexpr std::array<uint8_t, 3> kNote = {0x90, 36, 127};
std::unique_ptr<surface::MidiPort> opened() {
	port = {};
	asked = 0;
	auto to = surface::openPush2UserPort(true);
	CHECK(to != nullptr);
	CHECK_EQUAL(kNote.size(), to->write(kNote));
	return to;
}
} // namespace

TEST_GROUP(Push2RawMidi){};

// The clean stop: all of it seen gone to the driver, then the transfers under way waited for, so Live mode isn't cut off.
TEST(Push2RawMidi, ClosedOnceEmptyItWaitsForTheTransfersUnderWay) {
	auto push = opened();
	CHECK_FALSE(push->outputEmpty());
	port.waiting = 0; // the driver has taken it
	CHECK(push->outputEmpty());
	push.reset();
	CHECK(port.drained);
	CHECK_EQUAL(0, port.transfersCut);
	CHECK(port.waited < 0.2);
}

// A Push 2 that takes nothing any more, at a stop cut short by its deadline: what waits is dropped, not waited for.
TEST(Push2RawMidi, ClosedWithBytesWaitingItDoesntWaitForThem) {
	auto push = opened();
	CHECK_FALSE(push->outputEmpty());
	push.reset();
	CHECK(port.waited < 0.2);
}

// Unplugged with bytes still waiting: the surface's thread closes the port and looks for the Push 2 again at once.
TEST(Push2RawMidi, UnpluggedWithBytesWaitingItClosesAtOnce) {
	auto push = opened();
	port.unplugged = true;
	std::array<uint8_t, 8> into{};
	CHECK_EQUAL(0u, push->read(into));
	CHECK(push->gone());
	push.reset();
	CHECK(port.waited < 0.2);
}
