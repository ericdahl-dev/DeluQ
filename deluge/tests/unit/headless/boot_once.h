// Start-up happens once, as on the Deluge; each test that needs the firmware started asks for it. The DeluQ instance
// (deluq_instance.h) boots through the same function, so a test and an instance in one process boot once between them.
#pragma once
#include "deluq_instance.h"

inline void bootOnce() {
	deluq::bootOnce();
}
