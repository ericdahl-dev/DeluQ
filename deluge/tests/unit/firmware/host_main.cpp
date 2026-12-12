// The firmware's start-up on a Linux host, headless (host_main.h): deluge_main() (deluge.cpp, which is built) in the
// same order, without what sets up the Deluge's hardware: the PIC, pins, SPI, the OLED's link, the codec's SSI, the
// encoders' interrupts, the external RAM's bus, the caches and USB. The display is the firmware's own OLED, whose
// frames go nowhere yet.
#include "host_main.h"
#include "gui/ui_timer_manager.h"
#include "hid/display/oled.h"
#include "io/midi/midi_device_manager.h"
#include "io/midi/midi_follow.h"
#include "hid/mic_velocity/mic_velocity.h"
#include "hid/led/pad_leds.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "processing/engines/audio_engine.h"
#include "scheduler_api.h"
#include "task_scheduler/task_scheduler.h"
#include "storage/audio/audio_file_manager.h"
#include "storage/flash_storage.h"
#include "storage/storage_manager.h"
#include "util/functions.h"

// deluge.cpp's, which it doesn't declare in a header.
void setupBlankSong();
void setupStartupSong();
void registerTasks();
extern bool sdRoutineLock;
extern "C" void init_crc_table();
extern TaskManager taskManager;

namespace host_main {
void boot() {
	functionsInit();
	currentPlaybackMode = &session;

	display = new deluge::hid::display::OLED;
	deluge::hid::display::have_oled_screen = true;

	init_crc_table();
	// Not cvEngine.init(): it sets up the CV outputs' DAC and the gate pins, which the host hasn't got.

	AudioEngine::init();
	audioFileManager.init();

	// The flash holds no settings: a device's as blank flash leaves them (FlashStorage::readSettings() finds none).
	FlashStorage::resetSettings();
	runtimeFeatureSettings.init();

	runtimeFeatureSettings.readSettingsFromFile();
	deluge::mic_velocity::readSettings();
	MIDIDeviceManager::readDevicesFromFile();
	midiFollow.readDefaultsFromFile();
	PadLEDs::setBrightnessLevel(FlashStorage::defaultPadBrightness);
	setupBlankSong(); // we always need to do this
	addConditionalTask(setupStartupSong, 100, isCardReady, "load startup song", RESOURCE_SD | RESOURCE_SD_ROUTINE);

	uiTimerManager.setTimer(TimerName::GRAPHICS_ROUTINE, 50);
	sdRoutineLock = false; // Allow SD routine to start happening
}

// deluge_main() registers the tasks and starts the scheduler, which never returns; the host runs it for a while, with
// the scheduler's own end time for testing (TaskManager::start(duration)), and registers the tasks only the first time.
void run(double seconds) {
	static bool registered = false;
	if (!registered) {
		registerTasks();
		registered = true;
	}
	taskManager.start(Time(seconds));
}
} // namespace host_main
