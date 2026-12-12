// The encoders, for the profiles that don't build their file (instrument, engine), whose objects the firmware built
// here uses. hid/encoders.cpp, which sets up their interrupts, is built only in the headless profile, where the
// interrupts are never set up.
#include "hid/encoders.h"

// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays,cppcoreguidelines-avoid-non-const-global-variables)
namespace deluge::hid::encoders {
DetentedEncoder select;
ContinuousEncoder mod0;
ContinuousEncoder mod1;
ContinuousEncoder& modEncoderAt(size_t i) {
	static ContinuousEncoder* const table[] = {&mod0, &mod1};
	return *table[i];
}
} // namespace deluge::hid::encoders
// NOLINTEND(cppcoreguidelines-avoid-c-arrays,cppcoreguidelines-avoid-non-const-global-variables)
