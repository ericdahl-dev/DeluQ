// Stand-ins for the firmware's ARM-only paths, which __arm__ selects on an ARM host as on the Deluge.
#include "util/chainload.h"
#include "definitions.h"
#include "OSLikeStuff/fault_handler/fault_handler.h"

// util/chainload.cpp takes its Deluge-hardware path (interrupts, the RZ/A1 DMA, cache). Loading new firmware over
// sysex means nothing on Linux, so the hosted build on ARM refuses it instead.
void chainload_from_buf(uint8_t*, int) {
	FREEZE_WITH_ERROR("CHLD");
}

// FREEZE_WITH_ERROR on ARM first prints the caller's LR and SP through the fault handler (not built); the freeze
// itself still reports the error.
extern "C" void fault_handler_print_freeze_pointers(uint32_t, uint32_t) {
}
