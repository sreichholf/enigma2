// Link-time stand-ins for the parts of libenigma that gEGLDC references but
// the headless renderer tests never reach: text layout, the main loop, the
// framebuffer device and the 2D blitter. Anything reached by accident aborts.
#include <lib/base/ebase.h>
#include <lib/base/eerror.h>
#include <lib/base/esimpleconfig.h>
#include <lib/base/wrappers.h>
#include <lib/gdi/accel.h>
#include <lib/gdi/fb.h>
#include <lib/gdi/font.h>
#include <lib/gdi/ganimation.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

#define UNREACHABLE(what) do { std::fprintf(stderr, "renderer test reached stub: %s\n", what); std::abort(); } while (0)

int debugLvl = lvlDebug;
eApplication* eApp = nullptr;

void eDebugImpl(int, const char* format, ...)
{
	static const bool verbose = getenv("FRAMEFLOW_VERBOSE") && getenv("FRAMEFLOW_VERBOSE")[0] == '1';
	if (!verbose)
		return;
	va_list args;
	va_start(args, format);
	std::vfprintf(stderr, format, args);
	va_end(args);
	std::fputc('\n', stderr);
}

// The tests drive the animation clock; see renderer.cpp.
unsigned long long frameflowTestNowUs();
unsigned long long gAnimationNowUs() { return frameflowTestNowUs(); }

int eSimpleConfig::getInt(const char*, int defaultvalue) { return defaultvalue; }

// gRC is never constructed; its message pump only needs these to link.
DEFINE_REF(eSocketNotifier);
eSocketNotifier::eSocketNotifier(eMainloop* context, int, int, bool) : context(*context) { UNREACHABLE("eSocketNotifier"); }
eSocketNotifier::~eSocketNotifier() {}
void eSocketNotifier::start() { UNREACHABLE("eSocketNotifier::start"); }
PSignal::PSignal() {}
PSignal::~PSignal() {}

ssize_t singleRead(int fd, void* buf, size_t count) { return read(fd, buf, count); }
ssize_t writeAll(int fd, const void* buf, size_t count) { return write(fd, buf, count); }

fbClass* fbClass::getInstance() { return nullptr; }
void fbClass::getMode(int&, int&, int&) { UNREACHABLE("fbClass::getMode"); }
fbClass::~fbClass() {}

// FRAMEFLOW_TEXT links the real text layout from font.cpp.
#ifndef FRAMEFLOW_TEXT
fontRenderClass* fontRenderClass::getInstance() { return nullptr; }
float fontRenderClass::getLineHeight(const gFont&) { return 0; }

DEFINE_REF(eTextPara);
eTextPara::~eTextPara() {}
int eTextPara::renderString(const char*, int, int, int) { UNREACHABLE("eTextPara::renderString"); }
void eTextPara::blit(gDC&, const ePoint&, const gRGB&, const gRGB&, bool, bool) { UNREACHABLE("eTextPara::blit"); }
void eTextPara::setFont(const gFont*, int) { UNREACHABLE("eTextPara::setFont"); }
void eTextPara::realign(int, int, int) { UNREACHABLE("eTextPara::realign"); }
void eTextPara::calc_bbox() { UNREACHABLE("eTextPara::calc_bbox"); }
std::vector<eRect> eTextPara::getSelectionBoxes(int, int) const { UNREACHABLE("eTextPara::getSelectionBoxes"); }
#endif

gAccel* gAccel::instance = nullptr;
bool gAccel::hasAlphaBlendingSupport() { return false; }
int gAccel::blit(gUnmanagedSurface*, gUnmanagedSurface*, const eRect&, const eRect&, int) { return -1; }
int gAccel::fill(gUnmanagedSurface*, const eRect&, unsigned long) { return -1; }
int gAccel::accumulate() { return -1; }
int gAccel::sync() { return -1; }
int gAccel::accelAlloc(gUnmanagedSurface*) { return -1; }
void gAccel::accelFree(gUnmanagedSurface*) {}
