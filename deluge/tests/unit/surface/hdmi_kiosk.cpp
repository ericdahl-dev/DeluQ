// The HDMI kiosk: a fullscreen X11 window on the UNO Q's HDMI output (DP-1). On the board's 1920 x 1080 screen it shows
// the HDMI screen (hdmi_mix_page.h; the design: docs/ux/hdmi-mix-page.md): a header with the song, the transport and the
// engine's health, and a Mix page in track colors with a strip for each track, the popup's banner over it, and the
// Push 2's picture as a panel while the Deluge has a menu open. On any other size it shows the Push 2 display frames the
// engine publishes (hdmi_shm.h), scaled up, with a status line. A process of its own, started by the desktop session at
// login (hdmi-kiosk-board.sh): it never opens the Push 2, the sound card or the board lock, so the suites run as before
// while it shows ENGINE NOT RUNNING. Escape or Q quits it, leaving the desktop.
//
// Thin, checked on the board: what it draws is hdmi_mix_page.h's and hdmi_mirror.h's (pure, tested in SurfaceTests;
// HdmiPageShot draws the same page into files). It redraws only what changed, at most HDMI_KIOSK_FPS times a second
// (default 30): the rectangles the page says changed, or the frame when a new one arrives. HDMI_KIOSK_STRESS=1 sends the
// whole screen every time instead, to measure a busy display's cost.
#include "build_version.h"
#include "hdmi_dashboard.h"
#include "hdmi_mirror.h"
#include "hdmi_mix_page.h"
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

// The board's CPU, from /proc/stat, over the time since the last update.
class CpuMeter {
public:
	void update() {
		auto const board = hdmi::boardCpuTimes(readFile("/proc/stat"));
		if (board && lastBoard_ && board->total > lastBoard_->total) {
			// idle and iowait can step back a little (proc(5)): keep the figure within 0-100.
			double const busy = double(int64_t(board->busy - lastBoard_->busy));
			boardPercent_ = std::clamp(100.0 * busy / double(board->total - lastBoard_->total), 0.0, 100.0);
		}
		lastBoard_ = board;
	}
	double board() const { return boardPercent_; }

private:
	std::optional<hdmi::CpuTimes> lastBoard_;
	double boardPercent_ = 0;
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
	XSelectInput(display, window, KeyPressMask | ExposureMask);
	// The screen's size comes as the root window's ConfigureNotify (RandR resizes the root): a monitor plugged in after
	// boot, or a new mode (x2wc6nsg). DisplayWidth() stays at the size the kiosk opened with, so it isn't asked.
	Window const root = RootWindow(display, screen);
	XSelectInput(display, root, StructureNotifyMask);
	// A resize between XOpenDisplay() and the line above sent no event to the kiosk: the root's size asked now, after.
	{
		Window rootOfRoot;
		int x, y;
		unsigned int rootWidth, rootHeight, border, depth;
		if (XGetGeometry(display, root, &rootOfRoot, &x, &y, &rootWidth, &rootHeight, &border, &depth)
		    && hdmi::restartsForScreen(width, height, int(rootWidth), int(rootHeight))) {
			std::fprintf(stderr, "hdmi kiosk: the screen is now %ux%u: starting again\n", rootWidth, rootHeight);
			return 3; // the session script starts it again
		}
	}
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
	// The HDMI screen on the board's 1920 x 1080; on any other size, the mirror with its status line.
	bool const pageShown = width == hdmi::mixpage::kWidth && height == hdmi::mixpage::kHeight;
	hdmi::Layout const layout = hdmi::layoutFor(width, height);
	auto const put = [&](hdmi::Rect r) {
		if (r.width <= 0 || r.height <= 0) {
			return;
		}
		XPutImage(display, window, gc, image, r.x, r.y, r.x, r.y, unsigned(r.width), unsigned(r.height));
	};
	if (!pageShown) {
		hdmi::drawBorder(layout, canvas, width);
	}
	std::vector<uint32_t> scaled; // drawFrame()'s scratch space
	hdmi::mixpage::Model model(deluq::buildVersion());
	hdmi::mixpage::Painter painter;
	std::optional<uint64_t> panelFrames; // the Push picture's frame copied for the panel, while it shows

	char const* fpsSetting = std::getenv("HDMI_KIOSK_FPS");
	double const maxFps = fpsSetting && std::atof(fpsSetting) > 0 ? std::atof(fpsSetting) : 30;
	bool const stress = std::getenv("HDMI_KIOSK_STRESS") != nullptr && std::string(std::getenv("HDMI_KIOSK_STRESS")) == "1";
	std::unique_ptr<hdmi::MappedMirror> mirror;
	hdmi::MirrorSnapshot snapshot; // the last good read
	bool haveSnapshot = false;
	CpuMeter cpu;
	hdmi::MirrorWatch mirrorWatch;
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
			if (event.type == ConfigureNotify && event.xconfigure.window == root
			    && hdmi::restartsForScreen(width, height, event.xconfigure.width, event.xconfigure.height)) {
				std::fprintf(stderr, "hdmi kiosk: the screen is now %dx%d: starting again\n", event.xconfigure.width,
				             event.xconfigure.height);
				return 3; // the session script starts it again
			}
		}
		double const now = nowSeconds();
		if (!mirror && now - lastTriedOpen >= 1.0) {
			lastTriedOpen = now;
			mirror = hdmi::MappedMirror::open();
		}
		// The figures every time; the pixels only for a new frame, and only a running engine's. A failed read keeps the
		// last good one.
		bool newFrame = false;
		bool read = false;
		if (mirror) {
			for (int tries = 0; tries < 4 && !read; tries++) {
				read = hdmi::readMirror(mirror->shared(), snapshot, hdmi::Pixels::skip);
			}
			haveSnapshot = haveSnapshot || read;
			if (!pageShown && read && mirrorWatch.wants(hdmi::engineRunning(snapshot, now), snapshot.frames)) {
				for (int tries = 0; tries < 4 && !newFrame; tries++) {
					newFrame = hdmi::readMirror(mirror->shared(), snapshot, hdmi::Pixels::copy);
				}
			}
		}
		bool const running = haveSnapshot && hdmi::engineRunning(snapshot, now);
		if (now - lastCpu >= (pageShown ? 0.25 : 0.5)) {
			lastCpu = now;
			cpu.update();
		}

		bool drew = false;
		if (stress) {
			put(pageShown ? hdmi::Rect{0, 0, width, height} : layout.frame);
			drew = true;
		}
		if (pageShown) {
			hdmi::mixpage::View const& view = model.update(snapshot, running, cpu.board(), now);
			// The Push's picture only while the panel shows it: copied when it shows, and when the frame moves on.
			if (!view.panel) {
				panelFrames.reset();
			}
			else if (mirror && read && panelFrames != snapshot.frames) {
				bool copied = false;
				for (int tries = 0; tries < 4 && !copied; tries++) {
					copied = hdmi::readMirror(mirror->shared(), snapshot, hdmi::Pixels::copy);
				}
				if (copied) {
					panelFrames = snapshot.frames;
				}
				else {
					snapshot.pixels.clear(); // part-written: a black panel until a read succeeds
				}
			}
			std::span<uint16_t const> const push =
			    view.panel && panelFrames ? std::span<uint16_t const>(snapshot.pixels) : std::span<uint16_t const>();
			for (hdmi::Rect const& changed : painter.draw(view, push, canvas)) {
				put(changed);
				drew = true;
			}
		}
		else {
			hdmi::Readings const readings{.engineRunning = running,
			                              .audioLoad = running ? snapshot.audioLoad : 0,
			                              .boardCpu = cpu.board(),
			                              .underruns = running ? snapshot.underruns : 0,
			                              .outputPeak = running ? snapshot.outputPeak : 0,
			                              .fps = fps};
			if (mirrorWatch.clears(running)) {
				for (int y = layout.frame.y; y < layout.frame.y + layout.frame.height; y++) {
					std::fill_n(&pixels[size_t(y) * width + layout.frame.x], layout.frame.width, 0u);
				}
				put(layout.frame);
				drew = true;
			}
			if (running && newFrame && !snapshot.pixels.empty()) {
				mirrorWatch.shown(snapshot.frames);
				hdmi::drawFrame(snapshot.pixels, layout, scaled, canvas, width);
				put(layout.frame);
				drew = true;
			}
			if (std::string const text = hdmi::statusLine(readings); text != shownStatus) {
				shownStatus = text;
				hdmi::Rect const band = layout.status;
				for (int y = band.y; y < band.y + band.height; y++) {
					std::fill_n(&pixels[size_t(y) * width + band.x], band.width, 0u);
				}
				int const textWidth = int(text.size()) * hdmi::kCellWidth * layout.textScale;
				hdmi::drawText(text, layout.textScale, hdmi::kTextColor, canvas, width,
				               std::max(0, (width - textWidth) / 2), band.y);
				put(band);
				drew = true;
			}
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
