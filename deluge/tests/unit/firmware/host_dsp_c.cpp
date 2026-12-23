// Signal processing the firmware calls by its NEON name, on a host that isn't ARM: the C which NE10 and the DX7 engine
// have beside their NEON, under the NEON's names. An ARM host builds the NEON itself (CMakeLists.txt). Both are held to
// the same known answers (../headless/dsp_known_answers_tests.cpp).
#include "dsp/dx/fm_op_kernel.h"
#include <cstdint>

extern "C" {
#include "NE10_dsp.h"
}

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void ne10_fft_r2c_1d_int32_neon(ne10_fft_cpx_int32_t* fout, ne10_int32_t* fin, ne10_fft_r2c_cfg_int32_t cfg,
                                ne10_int32_t scaled_flag) {
	ne10_fft_r2c_1d_int32_c(fout, fin, cfg, scaled_flag);
}
void ne10_fft_c2r_1d_int32_neon(ne10_int32_t* fout, ne10_fft_cpx_int32_t* fin, ne10_fft_r2c_cfg_int32_t cfg,
                                ne10_int32_t scaled_flag) {
	ne10_fft_c2r_1d_int32_c(fout, fin, cfg, scaled_flag);
}

// Declared by the firmware where it calls it (dsp/dx/fm_op_kernel.cpp). What it adds the operator to is either its own
// output or zeros, which are FmOpKernel's add and not add. The assembly steps the gain after each sample and the C
// before, so the C starts a step back.
void neon_fm_kernel(const int32_t* in, const int32_t* busin, int32_t* out, int count, int32_t phase0, int32_t freq,
                    int32_t gain1, int32_t dgain);
void neon_fm_kernel(const int32_t* in, const int32_t* busin, int32_t* out, int count, int32_t phase0, int32_t freq,
                    int32_t gain1, int32_t dgain) {
	FmOpKernel::compute(out, count, in, phase0, freq, gain1 - dgain, 0, dgain, busin == out, false);
}
}
// NOLINTEND(readability-identifier-naming)
