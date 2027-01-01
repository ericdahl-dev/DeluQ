#include "hdmi_help.h"
#include <iterator>

namespace surface::hdmi::help {
namespace {
constexpr Page kPages[] = {
#include "hdmi_help_text.inc"
};
static_assert(std::size(kPages) == size_t(View::menu), "a page for each view, in order");
} // namespace

Page const* pageOf(View view) {
	size_t const n = size_t(view);
	return n >= 1 && n <= std::size(kPages) ? &kPages[n - 1] : nullptr;
}

} // namespace surface::hdmi::help
