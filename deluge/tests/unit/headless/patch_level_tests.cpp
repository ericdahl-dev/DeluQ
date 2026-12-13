// The engine is built from upstream plus DeluQ's engine patch series (docs/adr/0006-engine-patch-layer.md): patch 0001
// adds deluq_patch_level.h under deluge/src, defining DELUQ_PATCH_LEVEL. On a pristine upstream tree the header is
// missing and this fails, so it proves the patched tree is the one built.
#include "CppUTest/TestHarness.h"
#if __has_include("deluq_patch_level.h")
#include "deluq_patch_level.h"
#endif

TEST_GROUP(EnginePatches){};

TEST(EnginePatches, TheEngineIsBuiltFromUpstreamPlusThePatchSeries) {
#ifdef DELUQ_PATCH_LEVEL
	CHECK(DELUQ_PATCH_LEVEL >= 1);
#else
	FAIL("DELUQ_PATCH_LEVEL is not defined: deluge/src is not upstream plus deluge/patches (ADR 0006, patch 0001)");
#endif
}
