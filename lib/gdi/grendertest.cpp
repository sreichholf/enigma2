#include <lib/gdi/grendertest.h>
#include <lib/gdi/accel.h>
#include <lib/gdi/grc.h>
#include <lib/gdi/region.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <sstream>
#include <time.h>
#include <vector>

namespace {
std::mutex captureMutex;
std::atomic<bool> captureActive{false};
std::vector<gRenderTestFrame> captureFrames;
unsigned int captureLimit = 0;
unsigned int captureDropped = 0;
unsigned long long captureStart = 0;
std::string gpuTimerStatus = "not initialised";
unsigned int captureGpuFrames = 0;
unsigned int captureGpuDisjoint = 0;

// The render thread consumes the queue and finishes the frame. Never take
// the capture mutex while holding the command queue lock.
struct QueueSample {
	unsigned long long age = 0;
	unsigned int depth = 0;
};
thread_local QueueSample queueSample;

unsigned long long monotonicUs()
{
	timespec value;
	clock_gettime(CLOCK_MONOTONIC, &value);
	return static_cast<unsigned long long>(value.tv_sec) * 1000000ULL + value.tv_nsec / 1000;
}
}

std::atomic<int> gRenderProbeFlags{0};

void gRenderTest::setProbe(int flags)
{
	gRenderProbeFlags.store(flags, std::memory_order_relaxed);
}

int gRenderTest::probe()
{
	return gRenderProbeFlags.load(std::memory_order_relaxed);
}

bool gRenderTest::startCapture(int limit)
{
	std::lock_guard<std::mutex> lock(captureMutex);
	if (captureActive.load())
		return false;
	captureLimit = std::max(1, std::min(4096, limit));
	captureFrames.clear();
	captureFrames.reserve(captureLimit);
	captureDropped = 0;
	captureGpuFrames = captureGpuDisjoint = 0;
	captureStart = monotonicUs();
	captureActive.store(true);
	return true;
}

bool gRenderTest::capturing()
{
	return captureActive.load(std::memory_order_relaxed);
}

void gRenderTest::recordGpu(unsigned long long startUs, unsigned long long ns)
{
	std::lock_guard<std::mutex> lock(captureMutex);
	if (!captureActive.load() || startUs < captureStart)
		return;
	// Associate a delayed query with the original event, including when
	// intervening frames had no timer. Never carry it across captures.
	auto it = std::lower_bound(captureFrames.begin(), captureFrames.end(), startUs,
		[](const gRenderTestFrame& frame, unsigned long long stamp) { return frame.values[gRenderTestFrame::endUs] < stamp; });
	for (; it != captureFrames.end(); ++it) {
		if (it->values[gRenderTestFrame::eventStartUs] == startUs) {
			it->values[gRenderTestFrame::gpuEventNs] = ns;
			return;
		}
		if (it->values[gRenderTestFrame::endUs] > startUs)
			break;
	}
}

void gRenderTest::setGpuTimerStatus(const std::string& status)
{
	std::lock_guard<std::mutex> lock(captureMutex);
	gpuTimerStatus = status;
}

void gRenderTest::recordGpuFrame(unsigned long long frameStartUs, unsigned long long sceneNs, unsigned long long presentNs, bool disjoint)
{
	std::lock_guard<std::mutex> lock(captureMutex);
	if (!captureActive.load() || frameStartUs < captureStart)
		return;
	++captureGpuFrames;
	if (disjoint) {
		++captureGpuDisjoint;
		return;
	}
	// Results arrive a few frames late; the frame started where its interval began.
	for (auto it = captureFrames.rbegin(); it != captureFrames.rend(); ++it) {
		auto& values = it->values;
		const auto started = values[gRenderTestFrame::endUs] - values[gRenderTestFrame::intervalUs];
		if (started == frameStartUs) {
			values[gRenderTestFrame::gpuSceneNs] = sceneNs;
			values[gRenderTestFrame::gpuPresentNs] = presentNs;
			return;
		}
		if (started < frameStartUs)
			return;
	}
}

unsigned long long gRenderTest::captureTime()
{
	return capturing() ? monotonicUs() : 0;
}

void gRenderTest::recordDequeue(unsigned long long submitted, unsigned int depth)
{
	const auto now = monotonicUs();
	if (now >= submitted)
		queueSample.age = std::max(queueSample.age, now - submitted);
	queueSample.depth = std::max(queueSample.depth, depth);
}

void gRenderTest::recordFrame(const gRenderTestFrame& frame)
{
	const auto queue = queueSample;
	queueSample = {};
	if (!captureActive.load())
		return;
	std::lock_guard<std::mutex> lock(captureMutex);
	// Exclude a frame that began before capture; values[gRenderTestFrame::intervalUs] includes idle time.
	if (!captureActive.load() || frame.values[gRenderTestFrame::endUs] < frame.values[gRenderTestFrame::intervalUs] || frame.values[gRenderTestFrame::endUs] - frame.values[gRenderTestFrame::intervalUs] < captureStart)
		return;
	if (captureFrames.size() < captureLimit) {
		captureFrames.push_back(frame);
		auto& values = captureFrames.back().values;
		values[gRenderTestFrame::queueDepth] = queue.depth;
		values[gRenderTestFrame::queueAgeUs] = queue.age;
	} else
		++captureDropped;
}

std::string gRenderTest::stopCapture()
{
	std::vector<gRenderTestFrame> frames;
	unsigned int dropped;
	unsigned long long start, end;
	std::string timerStatus;
	unsigned int gpuFrames, gpuDisjoint;
	{
		std::lock_guard<std::mutex> lock(captureMutex);
		captureActive.store(false);
		frames.swap(captureFrames);
		dropped = captureDropped;
		start = captureStart;
		end = monotonicUs();
		timerStatus = gpuTimerStatus;
		gpuFrames = captureGpuFrames;
		gpuDisjoint = captureGpuDisjoint;
	}
	std::ostringstream result;
	const bool timed = std::any_of(frames.begin(), frames.end(), [](const auto& frame) { return frame.values[gRenderTestFrame::gpuEventNs] != 0; });
	const bool frameTimed = std::any_of(frames.begin(), frames.end(), [](const auto& frame) { return frame.values[gRenderTestFrame::gpuSceneNs] || frame.values[gRenderTestFrame::gpuPresentNs]; });
	result << "{\"schema\":7,\"gpuTimerQuery\":" << (timed ? "true" : "false") << ",\"gpuFrameQuery\":" << (frameTimed ? "true" : "false") << ",\"probe\":" << probe() << ",\"gpuFrameTimer\":\"" << timerStatus << "\",\"gpuFrames\":" << gpuFrames << ",\"gpuDisjoint\":" << gpuDisjoint
		<< ",\"scanoutConfirmed\":false,\"startUs\":" << start
		<< ",\"endUs\":" << end << ",\"dropped\":" << dropped
		<< ",\"columns\":[\"endUs\",\"intervalUs\",\"drawUs\",\"swapUs\",\"fillUs\",\"rectUs\",\"blitUs\",\"textUs\",\"copyUs\",\"uploadBytes\",\"uploads\",\"ionUploads\",\"ionAvoidedBytes\",\"clutUploads\",\"convertedUploads\",\"fillOps\",\"gradientOps\",\"roundedOps\",\"blitOps\",\"glyphs\",\"frameCopies\",\"copyPixels\",\"rgb565Uploads\",\"dmabufImports\",\"importFailures\",\"cpuUploadBytes\",\"importedBytes\",\"nativeWrites\",\"nativeWaitUs\",\"nativeSyncUs\",\"nativeSyncFailures\",\"nativeBytes\",\"contentBlits\",\"contentBytes\",\"snapshotPixels\",\"snapshotAllocations\",\"eventFrames\",\"lateUs\",\"selectionFrames\",\"lagPx\",\"pressToSwapUs\",\"damagePixels\",\"queueDepth\",\"queueAgeUs\",\"eventStartUs\",\"gpuEventNs\",\"pressUs\",\"invalidatedUs\",\"submittedUs\",\"dispatchedUs\",\"missedSlots\",\"finishUs\",\"sceneFinishUs\",\"gpuSceneNs\",\"gpuPresentNs\"],\"frames\":[";
	bool first = true;
	for (const auto& frame : frames) {
		if (!first) result << ',';
		first = false;
		result << '[';
		for (size_t i = 0; i < frame.values.size(); ++i) {
			if (i) result << ',';
			result << frame.values[i];
		}
		result << ']';
	}
	result << "]}";
	return result.str();
}

int gRenderTest::createPixmap(ePtr<gPixmap>& output, int width, int height, int bpp, bool alpha, int accel)
{
	output = 0;
	if (width < 1 || height < 1 || width > 1024 || height > 1024 || (bpp != 8 && bpp != 16 && bpp != 32) || accel < -1 || accel > 1)
		return -1;
	output = new gPixmap(eSize(width, height), bpp, accel);
	gUnmanagedSurface* surface = output->surface;
	if (!surface || !surface->data) {
		output = 0;
		return -1;
	}
	const gRGB colors[] = {gRGB(255, 0, 0), gRGB(0, 255, 0), gRGB(0, 0, 255), gRGB(255, 255, 255)};
	if (bpp == 8) {
		delete[] surface->clut.data;
		surface->clut.start = 0;
		surface->clut.colors = 256;
		surface->clut.data = new gRGB[256];
		for (int i = 0; i < 256; ++i) {
			surface->clut.data[i] = colors[i / 64];
			surface->clut.data[i].a = alpha ? 255 - (i % 64) * 255 / 63 : 0;
		}
	}
	memset(surface->data, 0, surface->stride * height);
	for (int y = 0; y < height; ++y) {
		unsigned char* row = static_cast<unsigned char*>(surface->data) + y * surface->stride;
		int step = height > 1 ? y * 63 / (height - 1) : 63;
		for (int x = 0; x < width; ++x) {
			int band = std::min(3, x * 4 / width);
			const gRGB& color = colors[band];
			if (bpp == 8)
				row[x] = band * 64 + step;
			else if (bpp == 32)
				reinterpret_cast<uint32_t*>(row)[x] = color.value | (static_cast<uint32_t>(alpha ? step * 255 / 63 : 255) << 24);
			else {
				const uint16_t bgr565 = ((color.b >> 3) << 11) | ((color.g >> 2) << 5) | (color.r >> 3);
				row[x * 2] = bgr565 >> 8;
				row[x * 2 + 1] = bgr565 & 0xff;
			}
		}
	}
	surface->transparent = alpha && bpp != 16;
	return 0;
}

// White horizontal ramp through all 256 alpha values: column x has alpha x * 256 / width.
// 8-bit sources use a 256-entry palette with the same alpha per index.
int gRenderTest::createAlphaRamp(ePtr<gPixmap>& output, int width, int height, int bpp, int accel)
{
	output = 0;
	if (width < 1 || height < 1 || width > 1024 || height > 1024 || (bpp != 8 && bpp != 32) || accel < -1 || accel > 1)
		return -1;
	output = new gPixmap(eSize(width, height), bpp, accel);
	gUnmanagedSurface* surface = output->surface;
	if (!surface || !surface->data) {
		output = 0;
		return -1;
	}
	if (bpp == 8) {
		delete[] surface->clut.data;
		surface->clut.start = 0;
		surface->clut.colors = 256;
		surface->clut.data = new gRGB[256];
		for (int i = 0; i < 256; ++i)
			surface->clut.data[i] = gRGB(255, 255, 255, 255 - i); // E2 alpha: 0 is opaque
	}
	for (int y = 0; y < height; ++y) {
		unsigned char* row = static_cast<unsigned char*>(surface->data) + y * surface->stride;
		for (int x = 0; x < width; ++x) {
			const uint32_t alpha = x * 256 / width;
			if (bpp == 8)
				row[x] = alpha;
			else
				reinterpret_cast<uint32_t*>(row)[x] = (alpha << 24) | 0x00ffffff;
		}
	}
	surface->transparent = true;
	return 0;
}

std::string gRenderTest::pixmapInfo(ePtr<gPixmap>& pixmap)
{
	if (!pixmap || !pixmap->surface)
		return "{}";
	const gUnmanagedSurface* surface = pixmap->surface;
	const bool cpuReady = pixmap->checkCPUContent();
	std::ostringstream result;
	result << "{\"width\":" << surface->x << ",\"height\":" << surface->y << ",\"bpp\":" << surface->bpp
		<< ",\"stride\":" << surface->stride << ",\"cpuBytes\":" << surface->stride * surface->y
		<< ",\"paletteEntries\":" << surface->clut.colors << ",\"physicalBacking\":" << (surface->data_phys ? "true" : "false")
		<< ",\"sharedNative\":" << (surface->gl_native_shared ? "true" : "false")
		<< ",\"nativeImported\":" << (surface->nativeImported ? "true" : "false")
		<< ",\"cpuReady\":" << (cpuReady ? "true" : "false");
	if (cpuReady && surface->bpp == 32 && surface->data && surface->x > 0 && surface->y > 0) {
		const volatile uint32_t* first = static_cast<const volatile uint32_t*>(surface->data);
		const volatile uint32_t* last = reinterpret_cast<const volatile uint32_t*>(static_cast<const uint8_t*>(surface->data) + (surface->y - 1) * surface->stride);
		result << ",\"cornerAlpha\":[" << (first[0] >> 24) << ',' << (first[surface->x - 1] >> 24) << ',' << (last[0] >> 24) << ',' << (last[surface->x - 1] >> 24) << ']';
	}
	result << '}';
	return result.str();
}

int gRenderTest::paintFixture(ePtr<gPixmap>& output, int pattern)
{
	if (!output || !output->surface || output->surface->bpp != 32 || pattern < 0 || pattern > 2)
		return -1;
	const int width = output->surface->x, height = output->surface->y;
	const eRect bounds(0, 0, width, height);
	const gRegion clip(bounds);
	if (pattern == 0) {
		const gRGB colors[] = {gRGB(255, 0, 0), gRGB(0, 255, 0), gRGB(0, 0, 255), gRGB(255, 255, 255)};
		for (int i = 0; i < 4; ++i) {
			const int left = (i * width + 3) / 4, right = ((i + 1) * width + 3) / 4;
			output->fill(gRegion(eRect(left, 0, right - left, height)), colors[i]);
		}
	} else {
		output->fill(clip, gRGB(0xff000000));
		if (pattern == 1) {
			const std::vector<gRGB> gradient = {gRGB(0x00f03048), gRGB(0x80e9c75a), gRGB(0xff1a9aee)};
			output->drawRectangle(clip, bounds, gRGB(), gRGB(0x00ffffff), 3, gradient, 2, 26, 15, true, 0, true);
		} else {
			ePtr<gPixmap> source;
			if (createPixmap(source, width, height, 32, true, -1))
				return -1;
			output->blit(*source, bounds, clip, 26, 15, gPixmap::blitAlphaBlend);
		}
	}
	return 0;
}

int gRenderTest::createPaintedPixmap(ePtr<gPixmap>& output, int pattern, int accel, int width, int height)
{
	output = 0;
	if (pattern < 0 || pattern > 2 || (accel != -1 && accel != 1) || width < 4 || width > 1024 || height < 1 || height > 1024)
		return -1;
	output = new gPixmap(eSize(width, height), 32, accel);
	if (!output->surface || !output->surface->data) {
		output = 0;
		return -1;
	}
	memset(output->surface->data, 0xa5, output->surface->stride * height);
	return paintFixture(output, pattern);
}

int gRenderTest::paintPixmap(ePtr<gPixmap>& output, int pattern)
{
	gRC* rc = gRC::getInstance();
	if (!rc)
		return -1;
	// A queued blit can still read this published surface. Clear and paint it
	// in one render command before the GUI invalidates the widget again.
	int result = -1;
	rc->invoke([&]() { result = paintFixture(output, pattern); });
	return result;
}

int gRenderTest::verifyColorBars(ePtr<gPixmap>& pixmap)
{
	if (!pixmap || !pixmap->surface || pixmap->surface->bpp != 32 || pixmap->surface->x < 4 || pixmap->surface->y < 1)
		return -1;
	if (gAccel::getInstance())
		gAccel::getInstance()->sync();
	if (!pixmap->checkCPUContent())
		return -2;
	const uint32_t colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffffff};
	const gUnmanagedSurface* surface = pixmap->surface;
	int mismatches = 0;
	for (int y = 0; y < surface->y; ++y) {
		const volatile uint32_t* row = reinterpret_cast<const volatile uint32_t*>(static_cast<const uint8_t*>(surface->data) + y * surface->stride);
		for (int x = 0; x < surface->x; ++x)
			mismatches += row[x] != colors[std::min(3, x * 4 / surface->x)];
	}
	return mismatches;
}

int gRenderTest::verifyPadding(ePtr<gPixmap>& pixmap)
{
	if (!pixmap || !pixmap->surface || pixmap->surface->bpp != 32 || !pixmap->checkCPUContent()) return -1;
	const gUnmanagedSurface* surface = pixmap->surface;
	int mismatches = 0;
	for (int y = 0; y < surface->y; ++y) {
		const uint8_t* row = static_cast<const uint8_t*>(surface->data) + y * surface->stride;
		for (int x = surface->x * 4; x < surface->stride; ++x) mismatches += row[x] != 0xa5;
	}
	return mismatches;
}
