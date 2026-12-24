// Waiting for a port's bytes (port_wait.h), on pipes: what poll() says of them is what it says of a rawmidi port.
#include "CppUTest/TestHarness.h"
#include "port_wait.h"
#include <chrono>
#include <thread>
#include <unistd.h>

using namespace std::chrono_literals;
using surface::PortSays;
using surface::waitForBytes;

namespace {
struct Pipe {
	Pipe() { CHECK_EQUAL(0, ::pipe(ends)); }
	~Pipe() {
		::close(ends[0]);
		hangUp();
	}
	void send() { CHECK_EQUAL(1, ::write(ends[1], "x", 1)); }
	void hangUp() {
		if (ends[1] >= 0) {
			::close(ends[1]);
			ends[1] = -1;
		}
	}
	PortSays wait(std::chrono::nanoseconds atMost) {
		pollfd file{.fd = ends[0], .events = POLLIN, .revents = 0};
		return waitForBytes({&file, 1}, atMost);
	}
	int ends[2] = {-1, -1};
};
template <typename F>
std::chrono::nanoseconds timeOf(F&& f) {
	auto const from = std::chrono::steady_clock::now();
	f();
	return std::chrono::steady_clock::now() - from;
}
} // namespace

TEST_GROUP(PortWait){};

TEST(PortWait, BytesThereEndTheWaitAtOnce) {
	Pipe pipe;
	pipe.send();
	CHECK(pipe.wait(10s) == PortSays::bytes); // 10 s: the test would not end in time otherwise
}

TEST(PortWait, BytesThatComeEndTheWait) {
	Pipe pipe;
	std::thread sender([&pipe] {
		std::this_thread::sleep_for(20ms);
		pipe.send();
	});
	CHECK(pipe.wait(10s) == PortSays::bytes);
	sender.join();
}

TEST(PortWait, WithNoBytesItWaitsTheWholeTime) {
	Pipe pipe;
	CHECK(timeOf([&] { CHECK(pipe.wait(3ms) == PortSays::nothing); }) >= 3ms);
	CHECK(pipe.wait(0ns) == PortSays::nothing);
}

TEST(PortWait, APortThatHangsUpIsGoneOnceItsBytesAreRead) {
	Pipe pipe;
	pipe.send();
	pipe.hangUp();
	CHECK(pipe.wait(10s) == PortSays::bytes);
	char byte = 0;
	CHECK_EQUAL(1, ::read(pipe.ends[0], &byte, 1));
	CHECK(pipe.wait(10s) == PortSays::gone);
}

// What ALSA's poll says of a rawmidi port unplugged while open: POLLERR and POLLNVAL (sound/core/init.c,
// snd_disconnect_poll()). A closed file is the POLLNVAL a pipe can show.
TEST(PortWait, AFileThatIsNoMoreIsGone) {
	pollfd file{.fd = 1 << 20, .events = POLLIN, .revents = 0};
	CHECK(waitForBytes({&file, 1}, 10s) == PortSays::gone);
}

TEST(PortWait, NothingToPollIsAnError) {
	CHECK(waitForBytes({}, 10s) == PortSays::error);
}
