// deluq: the DeluQ engine as a program of its own (Dex drxaap06, cv0q37ef). The engine service on the UNO Q runs it
// (deluq-engine.service, hdmi-kiosk-board.sh): one DeluQ instance (deluq_instance.h), made from the HEADLESS_*
// environment variables, that plays the card's song until it is told to stop (SIGTERM from systemctl stop or restart,
// Ctrl-C), then stops cleanly and prints its report. No test framework runs here. HEADLESS_PLAY_SECONDS, if set, ends
// it after that long, as a stop does.
// Exit status: 0 after a clean stop; 1 if the card's song couldn't be loaded (the service starts it again).
#include "build_version.h"
#include "deluq_instance.h"
#include "host_stop.h"
#include <cstdio>
#include <cstdlib>
#include <utility>

int main() {
	host_stop::install(); // first, before any thread starts: SIGTERM, SIGINT and SIGHUP ask for a clean stop
	std::setvbuf(stdout, nullptr, _IOLBF, 0); // a line at a time, so the journal has each as it is said
	int status = 0;
	{
		auto config = deluq::Config::fromEnvironment();
		config.resumeFreezes = true;
		config.startBuild = deluq::buildVersion();
		deluq::Instance instance(std::move(config));
		instance.run();
		auto const& report = instance.stop();
		std::printf("\n%s", report.text().c_str());
		status = report.exitStatus();
	}
	// The firmware never exits, so its global objects are never destroyed on the device, and some of their destructors
	// reach the SD card, which isn't built: leave without running them (as the test runners do, leak_checks.h).
	std::fflush(nullptr);
	std::_Exit(status);
}
