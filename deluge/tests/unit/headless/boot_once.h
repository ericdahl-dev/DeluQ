// Start-up happens once, as on the Deluge; each test that needs the firmware started asks for it.
#pragma once
#include "host_main.h"

inline void bootOnce() {
	static bool booted = false;
	if (!booted) {
		host_main::boot();
		booted = true;
	}
}
