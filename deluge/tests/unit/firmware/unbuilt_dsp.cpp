// The firmware's ARM-only signal processing, which only an ARM host builds: the live pitch shifter's and the supersaw's
// NEON. Each function has the firmware's signature and fails the test which calls it (unbuilt.h). The DX7 operators'
// NEON and NE10's have C beside them, which other hosts run (host_dsp_c.cpp).
#include "dsp/fixed/osc/supersaw.h"
#include "processing/live/live_pitch_shifter_play_head.h"
#include "unbuilt.h"

// NOLINTBEGIN(readability-convert-member-functions-to-static,readability-make-member-function-const)
// On an ARM host the real NEON versions are built (CMakeLists.txt), as on the Deluge.
#if !defined(__arm__)
void LivePitchShifterPlayHead::fillInterpolationBuffer(LiveInputBuffer* /*liveInputBuffer*/, int32_t /*numChannels*/) {
	unbuiltFirmware();
}
int32_t LivePitchShifterPlayHead::getEstimatedPlaytimeRemaining(uint32_t /*repitchedBufferWritePos*/,
                                                                LiveInputBuffer* /*liveInputBuffer*/,
                                                                int32_t /*phaseIncrement*/) {
	unbuiltFirmware();
}
int32_t LivePitchShifterPlayHead::getNumRawSamplesBehindInput(LiveInputBuffer* /*liveInputBuffer*/,
                                                              LivePitchShifter* /*livePitchShifter*/,
                                                              int32_t /*phaseIncrement*/) {
	unbuiltFirmware();
}
void LivePitchShifterPlayHead::render(int32_t* /*outputBuffer*/, int32_t /*numSamples*/, int32_t /*numChannels*/,
                                      int32_t /*phaseIncrement*/, int32_t /*amplitude*/, int32_t /*amplitudeIncrement*/,
                                      int32_t* /*repitchedBuffer*/, int32_t* /*rawBuffer*/, int32_t /*whichKernel*/,
                                      int32_t /*interpolationBufferSize*/) {
	unbuiltFirmware();
}
namespace deluge {
void dsp::fixed::Supersaw::render(Buffer /*out*/, uint32_t /*phase_increment*/, int32_t /*spread*/,
                                  int32_t /*num_saws*/, uint32_t& /*centre_phase*/, SidePhases& /*side_phases*/,
                                  bool /*band_limit*/) {
	unbuiltFirmware();
}
} // namespace deluge
#endif
// NOLINTEND(readability-convert-member-functions-to-static,readability-make-member-function-const)
