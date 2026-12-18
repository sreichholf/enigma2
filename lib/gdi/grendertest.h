#pragma once

#include <lib/gdi/gpixmap.h>
#include <lib/gdi/grenderprobe.h>
#include <string>
#ifndef SWIG
#include <array>

// Renderer counters and optional asynchronous event composition timing.
struct gRenderTestFrame {
	enum Column { endUs = 0, intervalUs, queueDepth = 42, queueAgeUs, eventStartUs, gpuEventNs, pressUs, invalidatedUs, submittedUs, dispatchedUs, missedSlots, finishUs, sceneFinishUs, gpuSceneNs, gpuPresentNs, count };
	std::array<unsigned long long, count> values;
};
#endif

class gRenderTest {
	static int paintFixture(ePtr<gPixmap>& output, int pattern);
public:
	// Flags from gRenderProbe, applied from the next frame on.
	static void setProbe(int flags);
	static int probe();
	static bool startCapture(int limit = 4096);
	static std::string stopCapture();
	static SWIG_VOID(int) createPixmap(ePtr<gPixmap>& SWIG_OUTPUT, int width, int height, int bpp, bool alpha = true, int accel = 0);
	static std::string pixmapInfo(ePtr<gPixmap>& pixmap);
	static SWIG_VOID(int) createAlphaRamp(ePtr<gPixmap>& SWIG_OUTPUT, int width, int height, int bpp, int accel = -1);
	static SWIG_VOID(int) createPaintedPixmap(ePtr<gPixmap>& SWIG_OUTPUT, int pattern, int accel, int width = 320, int height = 160);
	static int paintPixmap(ePtr<gPixmap>& pixmap, int pattern);
	static int verifyColorBars(ePtr<gPixmap>& pixmap);
	static int verifyPadding(ePtr<gPixmap>& pixmap);
#ifndef SWIG
	static bool capturing();
	static void recordGpu(unsigned long long startUs, unsigned long long ns);
	static void setGpuTimerStatus(const std::string& status);
	static void recordGpuFrame(unsigned long long frameStartUs, unsigned long long sceneNs, unsigned long long presentNs, bool disjoint);
	static unsigned long long captureTime();
	static void recordDequeue(unsigned long long submitted, unsigned int depth);
	static void recordFrame(const gRenderTestFrame& frame);
#endif
};
