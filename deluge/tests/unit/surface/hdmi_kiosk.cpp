// The HDMI kiosk: a fullscreen X11 window on the UNO Q's HDMI output (DP-1) showing the Push 2 display frames the
// engine publishes (hdmi_shm.h), scaled up, with a status line under them: the engine's and the board's CPU, the sound
// card's underruns and output level, and this window's redraw rate. A process of its own, started by the desktop
// session at login (hdmi-kiosk-board.sh): it never opens the Push 2, the sound card or the board lock, so the
// suites run as before while it shows "ENGINE NOT RUNNING". Escape or Q quits it, leaving the desktop.
//
// Thin, checked on the board: what it draws is hdmi_mirror.h's (pure, tested in SurfaceTests). It redraws only what
// changed, at most HDMI_KIOSK_FPS times a second (default 30): the frame when a new one arrives, the status line when
// its text changes. HDMI_KIOSK_STRESS=1 sends the whole frame every time instead, to measure a busy display's cost.
#include "hdmi_mirror.h"
#include "hdmi_shared.h"
#include "hdmi_shm.h"
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace hdmi = surface::hdmi;

namespace {
double nowSeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string readFile(std::string const& path) {
	std::ifstream file(path);
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

constexpr uint32_t kTextColor = 0xC8C8C8;
constexpr uint32_t kBorderColor = 0x303030;

// The board's and the engine's CPU, from /proc, over the time since the last update.
class CpuMeter {
public:
	void update(double now, int32_t enginePid) {
		auto const board = hdmi::boardCpuTimes(readFile("/proc/stat"));
		if (board && lastBoard_ && board->total > lastBoard_->total) {
			// idle and iowait can step back a little (proc(5)): keep the figure within 0-100.
			double const busy = double(int64_t(board->busy - lastBoard_->busy));
			boardPercent_ = std::clamp(100.0 * busy / double(board->total - lastBoard_->total), 0.0, 100.0);
		}
		lastBoard_ = board;
		std::optional<uint64_t> engine;
		if (enginePid > 0) {
			engine = hdmi::processCpuTicks(readFile("/proc/" + std::to_string(enginePid) + "/stat"));
		}
		if (engine && lastEngine_ && enginePid == lastPid_ && now > lastAt_) {
			enginePercent_ = 100.0 * double(*engine - *lastEngine_) / double(sysconf(_SC_CLK_TCK)) / (now - lastAt_);
		}
		lastEngine_ = engine;
		lastPid_ = enginePid;
		lastAt_ = now;
	}
	double board() const { return boardPercent_; }
	double engine() const { return enginePercent_; }

private:
	std::optional<hdmi::CpuTimes> lastBoard_;
	std::optional<uint64_t> lastEngine_;
	int32_t lastPid_ = 0;
	double lastAt_ = 0;
	double boardPercent_ = 0;
	double enginePercent_ = 0;
};

// An invisible cursor, so the pointer doesn't sit on the picture.
void hideCursor(Display* display, Window window) {
	char const empty[1] = {0};
	Pixmap const blank = XCreateBitmapFromData(display, window, empty, 1, 1);
	XColor black{};
	Cursor const cursor = XCreatePixmapCursor(display, blank, blank, &black, &black, 0, 0);
	XDefineCursor(display, window, cursor);
	XFreeCursor(display, cursor);
	XFreePixmap(display, blank);
}

// Asks the window manager (xfwm4 on the board) for fullscreen, above other windows, and for the keyboard (so Escape
// reaches the kiosk), before the window is mapped.
void askForFullscreen(Display* display, Window window) {
	Atom const state = XInternAtom(display, "_NET_WM_STATE", False);
	Atom const wanted[2] = {XInternAtom(display, "_NET_WM_STATE_FULLSCREEN", False),
	                        XInternAtom(display, "_NET_WM_STATE_ABOVE", False)};
	XChangeProperty(display, window, state, XA_ATOM, 32, PropModeReplace, reinterpret_cast<unsigned char const*>(wanted),
	                2);
	XWMHints hints{};
	hints.flags = InputHint;
	hints.input = True;
	XSetWMHints(display, window, &hints);
}
} // namespace

int main() {
	Display* display = XOpenDisplay(nullptr);
	if (display == nullptr) {
		std::fprintf(stderr, "hdmi kiosk: can't open the X display (DISPLAY=%s)\n",
		             std::getenv("DISPLAY") ? std::getenv("DISPLAY") : "");
		return 1;
	}
	int const screen = DefaultScreen(display);
	int const width = DisplayWidth(display, screen);
	int const height = DisplayHeight(display, screen);
	Visual* visual = DefaultVisual(display, screen);
	// The picture is 0x00RRGGBB pixels (scaleFrame()): the screen must be 24-bit with those masks, as the board's is.
	if (DefaultDepth(display, screen) != 24 || visual->red_mask != 0xFF0000 || visual->green_mask != 0xFF00
	    || visual->blue_mask != 0xFF) {
		std::fprintf(stderr, "hdmi kiosk: the screen isn't 24-bit RGB (depth %d)\n", DefaultDepth(display, screen));
		return 1;
	}
	Window const window = XCreateSimpleWindow(display, RootWindow(display, screen), 0, 0, unsigned(width),
	                                          unsigned(height), 0, BlackPixel(display, screen),
	                                          BlackPixel(display, screen));
	XStoreName(display, window, "DeluQ HDMI mirror");
	XSelectInput(display, window, KeyPressMask | ExposureMask | StructureNotifyMask);
	askForFullscreen(display, window);
	hideCursor(display, window);
	XMapRaised(display, window);
	GC const gc = XCreateGC(display, window, 0, nullptr);

	// The whole screen's picture; XPutImage sends only the parts that changed. XDestroyImage frees the pixels.
	auto* pixels = static_cast<uint32_t*>(std::calloc(size_t(width) * height, sizeof(uint32_t)));
	if (pixels == nullptr) {
		std::fprintf(stderr, "hdmi kiosk: no memory for a %dx%d picture\n", width, height);
		return 1;
	}
	XImage* image = XCreateImage(display, visual, 24, ZPixmap, 0, reinterpret_cast<char*>(pixels), unsigned(width),
	                             unsigned(height), 32, 0);
	std::span<uint32_t> canvas(pixels, size_t(width) * height);
	hdmi::Layout const layout = hdmi::layoutFor(width, height);
	auto const put = [&](hdmi::Rect r) {
		if (r.width <= 0 || r.height <= 0) {
			return;
		}
		XPutImage(display, window, gc, image, r.x, r.y, r.x, r.y, unsigned(r.width), unsigned(r.height));
	};
	// A dim border just outside the frame, so the mirror's edges show while the Push 2 display is black.
	int const borderLeft = std::max(0, layout.frame.x - 2);
	int const borderRight = std::min(width, layout.frame.x + layout.frame.width + 2);
	int const borderBottom = std::min(height, layout.frame.y + layout.frame.height + 2);
	for (int y = std::max(0, layout.frame.y - 2); y < borderBottom; y++) {
		std::fill_n(&pixels[size_t(y) * width + borderLeft], borderRight - borderLeft, kBorderColor);
	}
	for (int y = layout.frame.y; y < layout.frame.y + layout.frame.height; y++) {
		std::fill_n(&pixels[size_t(y) * width + layout.frame.x], layout.frame.width, 0u);
	}
	// The frame scaled whole, then the part the layout shows copied into the picture (all of it on the board's screen).
	int const scaledWidth = hdmi::kFrameWidth * layout.scale;
	std::vector<uint32_t> scaled(size_t(scaledWidth) * hdmi::kFrameHeight * layout.scale);

	char const* fpsSetting = std::getenv("HDMI_KIOSK_FPS");
	double const maxFps = fpsSetting && std::atof(fpsSetting) > 0 ? std::atof(fpsSetting) : 30;
	bool const stress = std::getenv("HDMI_KIOSK_STRESS") != nullptr && std::string(std::getenv("HDMI_KIOSK_STRESS")) == "1";
	std::unique_ptr<hdmi::MappedMirror> mirror;
	hdmi::MirrorSnapshot snapshot; // the last good read
	bool haveSnapshot = false;
	CpuMeter cpu;
	uint64_t shownFrames = UINT64_MAX;
	std::string shownStatus;
	double fps = 0;
	int drawsThisSecond = 0;
	double secondStarted = nowSeconds();
	double lastTriedOpen = -1e9;
	double lastCpu = -1e9;
	double lastScreenSaverReset = -1e9;
	bool exposed = false;

	for (;;) {
		double const frameStarted = nowSeconds();
		while (XPending(display) > 0) {
			XEvent event;
			XNextEvent(display, &event);
			if (event.type == KeyPress) {
				KeySym const key = XLookupKeysym(&event.xkey, 0);
				if (key == XK_Escape || key == XK_q) {
					XDestroyImage(image);
					XCloseDisplay(display);
					return 0;
				}
			}
			if (event.type == Expose && event.xexpose.count == 0) {
				exposed = true;
			}
			// The screen changed size (a monitor plugged in later, a new mode): start again with a new layout.
			if (event.type == ConfigureNotify && DisplayWidth(display, screen) != width) {
				std::fprintf(stderr, "hdmi kiosk: the screen is now %dx%d: starting again\n", DisplayWidth(display, screen),
				             DisplayHeight(display, screen));
				return 3; // kiosk-session.sh starts it again
			}
		}
		double const now = nowSeconds();
		if (!mirror && now - lastTriedOpen >= 1.0) {
			lastTriedOpen = now;
			mirror = hdmi::MappedMirror::open();
		}
		// The figures every time; the pixels only for a new frame. A failed read keeps the last good one.
		bool newFrame = false;
		if (mirror) {
			bool read = false;
			for (int tries = 0; tries < 4 && !read; tries++) {
				read = hdmi::readMirror(mirror->shared(), snapshot, hdmi::Pixels::skip);
			}
			haveSnapshot = haveSnapshot || read;
			if (read && snapshot.frames > 0 && snapshot.frames != shownFrames) {
				for (int tries = 0; tries < 4 && !newFrame; tries++) {
					newFrame = hdmi::readMirror(mirror->shared(), snapshot, hdmi::Pixels::copy);
				}
			}
		}
		bool const running = haveSnapshot && hdmi::engineRunning(snapshot, now);
		if (now - lastCpu >= 0.5) {
			lastCpu = now;
			cpu.update(now, running ? snapshot.enginePid : 0);
		}
		hdmi::Readings const readings{.engineRunning = running,
		                          .engineCpu = cpu.engine(),
		                          .boardCpu = cpu.board(),
		                          .underruns = running ? snapshot.underruns : 0,
		                          .outputPeak = running ? snapshot.outputPeak : 0,
		                          .fps = fps};
		std::string const text = hdmi::statusLine(readings);

		bool drew = false;
		if (stress) {
			put(layout.frame);
			drew = true;
		}
		if (newFrame && !snapshot.pixels.empty()) {
			shownFrames = snapshot.frames;
			hdmi::scaleFrame(snapshot.pixels, layout.scale, scaled, scaledWidth);
			for (int row = 0; row < layout.frame.height; row++) {
				std::copy_n(&scaled[size_t(layout.frameTop + row) * scaledWidth + layout.frameLeft], layout.frame.width,
				            &pixels[size_t(layout.frame.y + row) * width + layout.frame.x]);
			}
			put(layout.frame);
			drew = true;
		}
		if (text != shownStatus) {
			shownStatus = text;
			hdmi::Rect const band = layout.status;
			for (int y = band.y; y < band.y + band.height; y++) {
				std::fill_n(&pixels[size_t(y) * width + band.x], band.width, 0u);
			}
			int const textWidth = int(text.size()) * hdmi::kCellWidth * layout.textScale;
			hdmi::drawText(text, layout.textScale, kTextColor, canvas, width, std::max(0, (width - textWidth) / 2),
			               band.y);
			put(band);
			drew = true;
		}
		if (exposed) {
			exposed = false;
			put({0, 0, width, height});
			drew = true;
		}
		if (drew) {
			XFlush(display);
			drawsThisSecond++;
			if (mirror) {
				mirror->shared().kioskDraws.fetch_add(1, std::memory_order_relaxed);
			}
		}
		if (now - secondStarted >= 1.0) {
			fps = drawsThisSecond / (now - secondStarted);
			drawsThisSecond = 0;
			secondStarted = now;
			if (mirror) {
				mirror->shared().kioskFpsHundredths.store(uint32_t(fps * 100), std::memory_order_relaxed);
			}
		}
		// Belt and braces: the session turns blanking off (hdmi-kiosk-board.sh), and the kiosk keeps the screen saver
		// from starting.
		if (now - lastScreenSaverReset >= 30) {
			lastScreenSaverReset = now;
			XResetScreenSaver(display);
		}
		double const spare = 1.0 / maxFps - (nowSeconds() - frameStarted);
		if (spare > 0) {
			std::this_thread::sleep_for(std::chrono::duration<double>(spare));
		}
	}
}
