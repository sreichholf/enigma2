#pragma once

// GlesTestLab measurement probes. Skips leave out GPU work of one kind; the
// extra fill count sits in bits 16..23 and draws invisible full-frame fills.
enum gRenderProbe {
	probeGpuQueries = 1,
	probeSceneFinish = 2,
	probeSleepControl = 4,
	probeSkipSolid = 0x100,
	probeSkipAdvanced = 0x200,
	probeSkipText = 0x400,
	probeSkipTexture = 0x800,
	probeSkipCopy = 0x1000,
	probeNoPresentFinish = 0x2000,
	probePresentFlush = 0x4000,
	probeCopyBlit = 0x8000,
	probeExtraFillShift = 16,
	probeCopyNearest = 0x1000000,
	probeCopySimple = 0x2000000,
	probeSurfaceInvalidate = 0x4000000,
	probeCopySimpleFiltered = 0x8000000,
	probeCopyVerify = 0x10000000
};

#ifndef SWIG
#ifdef ENABLE_GLES_TESTLAB
#include <atomic>
extern std::atomic<int> gRenderProbeFlags;
inline bool gRenderProbing(int flag)
{
	return gRenderProbeFlags.load(std::memory_order_relaxed) & flag;
}
#else
constexpr bool gRenderProbing(int)
{
	return false;
}
#endif
#endif
