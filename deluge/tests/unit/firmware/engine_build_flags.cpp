#include "engine_build_flags.h"
#include <limits>

namespace engine_build_flags {
bool charIsSigned() {
	return std::numeric_limits<char>::is_signed;
}
bool fastMath() {
#ifdef __FAST_MATH__
	return true;
#else
	return false;
#endif
}
} // namespace engine_build_flags
