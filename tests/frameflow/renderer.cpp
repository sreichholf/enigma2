// Headless gEGLDC tests. They render through Mesa (llvmpipe) into an X11
// window on Xvfb and check what was actually presented, read back from the
// window with XGetImage. Built twice by run.sh: once on the preserved-swap
// damage path and once (HAVE_LIBSDL) on the scene-framebuffer path.
#include <lib/gdi/egl/gegldc.h>
#include <lib/gdi/egl/inative_window_provider.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <functional>
#include <string>
#include <unistd.h>
#include <vector>

static unsigned long long s_now_us = 1000000000ULL;
unsigned long long frameflowTestNowUs() { return s_now_us; }

// Fault injection. gEGLDC is linked into this executable, so its calls bind
// to these definitions; they forward to Mesa unless a failure is requested.
static int s_fail_make_current = 0;
static int s_fail_frame_copies = 0;
static bool s_copy_failed = false;

extern "C" EGLBoolean eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context)
{
	using Real = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
	static const Real real = (Real)dlsym(RTLD_NEXT, "eglMakeCurrent");
	if (context != EGL_NO_CONTEXT && s_fail_make_current > 0) {
		--s_fail_make_current;
		return EGL_FALSE;
	}
	return real(display, draw, read, context);
}

// Only full-frame copies fail; partial list snapshots keep working.
extern "C" void glCopyTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height)
{
	using Real = void (*)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
	static const Real real = (Real)dlsym(RTLD_NEXT, "glCopyTexSubImage2D");
	if (s_fail_frame_copies > 0 && !xoffset && !yoffset && !x && !y && width == 1280 && height == 720) {
		--s_fail_frame_copies;
		s_copy_failed = true;
		return;
	}
	real(target, level, xoffset, yoffset, x, y, width, height);
}

extern "C" GLenum glGetError()
{
	using Real = GLenum (*)();
	static const Real real = (Real)dlsym(RTLD_NEXT, "glGetError");
	if (s_copy_failed) {
		s_copy_failed = false;
		return GL_OUT_OF_MEMORY;
	}
	return real();
}

namespace {

const int W = 1280, H = 720;

int s_failures = 0;
std::string s_test;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s: %s (%s:%d)\n", s_test.c_str(), #cond, __FILE__, __LINE__); ++s_failures; } } while (0)

class X11Window : public INativeWindowProvider {
public:
	bool init(int width, int height) override
	{
		if (!m_display)
			m_display = XOpenDisplay(nullptr);
		if (!m_display)
			return false;
		if (!m_window) {
			m_window = XCreateSimpleWindow(m_display, DefaultRootWindow(m_display), 0, 0, width, height, 0, 0, 0);
			XMapWindow(m_display, m_window);
			XSync(m_display, False);
		}
		return true;
	}
	EGLNativeDisplayType getNativeDisplay() override { return (EGLNativeDisplayType)m_display; }
	EGLNativeWindowType getNativeWindow() override { return (EGLNativeWindowType)m_window; }
	void cleanup() override
	{
		if (m_window)
			XDestroyWindow(m_display, m_window);
		m_window = 0;
		if (m_display)
			XCloseDisplay(m_display);
		m_display = nullptr;
	}

	// What the window shows: 0xRRGGBB per pixel, row-major.
	std::vector<unsigned int> grab()
	{
		XSync(m_display, False);
		XImage* image = XGetImage(m_display, m_window, 0, 0, W, H, AllPlanes, ZPixmap);
		std::vector<unsigned int> pixels(W * H);
		for (int y = 0; y < H; ++y)
			for (int x = 0; x < W; ++x)
				pixels[y * W + x] = XGetPixel(image, x, y) & 0xffffff;
		XDestroyImage(image);
		return pixels;
	}

private:
	Display* m_display = nullptr;
	Window m_window = 0;
};

struct Screen {
	std::vector<unsigned int> pixels;
	unsigned int at(int x, int y) const { return pixels[y * W + x]; }
	bool solid(const eRect& rect, unsigned int colour) const
	{
		for (int y = rect.top(); y < rect.bottom(); ++y)
			for (int x = rect.left(); x < rect.right(); ++x)
				if (at(x, y) != colour)
					return false;
		return true;
	}
};

const unsigned int BACKGROUND = 0x203040;
const unsigned int ROW = 0x606060;
const unsigned int BAR = 0xff0000;

gRGB rgb(unsigned int colour) { return gRGB((colour >> 16) & 0xff, (colour >> 8) & 0xff, colour & 0xff); }

// A list of rows at the left of the screen, and a status area at the right
// that belongs to another widget.
const eRect LIST(100, 100, 600, 480);
const int ROW_HEIGHT = 60;
eRect row(int index) { return eRect(LIST.x(), LIST.y() + index * ROW_HEIGHT, LIST.width(), ROW_HEIGHT); }
const eRect STATUS(800, 100, 300, 200);
const unsigned long long LIST_SOURCE = 0x1234;

class Renderer {
public:
	Renderer()
	{
		m_window = new X11Window;
		m_dc = new gEGLDC(m_window, W, H);
		m_ready = m_dc->initEGL();
	}
	bool ready() const { return m_ready; }
	gEGLDC& dc() { return *m_dc; }
	X11Window& window() { return *m_window; }

	void exec(gOpcode::Opcode code, std::function<void(gOpcode&)> parm = {})
	{
		gOpcode o{};
		o.opcode = code;
		o.dc = m_dc;
		if (parm)
			parm(o);
		m_dc->exec(&o);
	}
	void clip(const eRect& rect)
	{
		exec(gOpcode::setOffset, [](gOpcode& o) { o.parm.setOffset = new gOpcode::para::psetOffset{ePoint(0, 0), 0}; });
		exec(gOpcode::setClip, [&](gOpcode& o) { o.parm.clip = new gOpcode::para::psetClip{gRegion(rect)}; });
	}
	void fill(const eRect& rect, unsigned int colour)
	{
		exec(gOpcode::setForegroundColorRGB, [&](gOpcode& o) { o.parm.setColorRGB = new gOpcode::para::psetColorRGB{rgb(colour)}; });
		exec(gOpcode::fill, [&](gOpcode& o) { o.parm.fill = new gOpcode::para::pfillRect{rect}; });
	}
	void flush() { exec(gOpcode::flush); }

	// The list repaints its rows, with the static bar on the selected one.
	void paintList(int selected)
	{
		clip(LIST);
		fill(LIST, BACKGROUND);
		for (int i = 0; i < LIST.height() / ROW_HEIGHT; ++i)
			fill(eRect(row(i).x() + 4, row(i).y() + 4, row(i).width() - 8, row(i).height() - 8), i == selected ? BAR : ROW);
	}
	void paintScreen(int selected)
	{
		clip(eRect(0, 0, W, H));
		fill(eRect(0, 0, W, H), BACKGROUND);
		fill(STATUS, ROW);
		paintList(selected);
	}
	void move(int from, int to, unsigned long long press_us = 0)
	{
		exec(gOpcode::startAnimation, [&](gOpcode& o) {
			auto* spec = new gAnimationSpec;
			spec->kind = gAnimationKind::Selection;
			spec->selection.from = row(from);
			spec->selection.to = row(to);
			spec->selection.bounds = LIST;
			spec->selection.source = LIST_SOURCE;
			spec->selection.press_us = press_us ? press_us : s_now_us;
			spec->selection.key_presses = 1;
			spec->selection.backgroundColor = rgb(BAR);
			o.parm.animationSpec = spec;
		});
	}
	void cancel()
	{
		exec(gOpcode::startAnimation, [&](gOpcode& o) {
			auto* spec = new gAnimationSpec;
			spec->kind = gAnimationKind::Selection;
			spec->selection.cancel = true;
			spec->selection.source = LIST_SOURCE;
			o.parm.animationSpec = spec;
		});
	}
	bool animating() const { return m_dc->animationFrameDeadlineUs() != 0; }
	// One presentation at the given time, as the gRC wakeup would do.
	void frameAt(unsigned long long now_us)
	{
		s_now_us = now_us;
		m_dc->renderAnimationFrame();
	}
	void settle()
	{
		for (int i = 0; i < 200 && animating(); ++i)
			frameAt(s_now_us + 16000);
	}
	Screen screen() { return {m_window->grab()}; }

private:
	X11Window* m_window;
	ePtr<gEGLDC> m_dc;
	bool m_ready = false;
};

// Colour runs of a column inside the list, for diagnostics.
std::string runs(const Screen& screen, int x)
{
	std::string out;
	int start = LIST.top();
	for (int y = LIST.top() + 1; y <= LIST.bottom(); ++y) {
		if (y < LIST.bottom() && screen.at(x, y) == screen.at(x, start))
			continue;
		char text[48];
		std::snprintf(text, sizeof(text), "%d-%d:%06x ", start, y - 1, screen.at(x, start));
		out += text;
		start = y;
	}
	return out;
}

// The renderer draws the moving bar translucently and shows the old row's
// own bar inside it, so measure the red span of the list's centre column.
struct Span {
	int top = -1, bottom = -1;
	bool empty() const { return top < 0; }
	bool operator==(const Span& other) const { return top == other.top && bottom == other.bottom; }
	bool operator!=(const Span& other) const { return !(*this == other); }
};
bool red(unsigned int colour) { return (colour >> 16) >= 0xc0 && ((colour >> 8) & 0xff) < 0x40 && (colour & 0xff) < 0x40; }
Span barSpan(const Screen& screen)
{
	Span span;
	for (int y = LIST.top(); y < LIST.bottom(); ++y)
		if (red(screen.at(LIST.center().x(), y))) {
			if (span.empty())
				span.top = y;
			span.bottom = y;
		}
	return span;
}
// The static bar of a painted row, inset by 4 pixels.
Span staticBar(int index) { return {row(index).top() + 4, row(index).bottom() - 5}; }

void testStaticPaint(Renderer& r)
{
	r.paintScreen(0);
	r.flush();
	const Screen screen = r.screen();
	CHECK(screen.at(10, 10) == BACKGROUND);
	CHECK(screen.solid(STATUS, ROW));
	CHECK(screen.at(row(0).center().x(), row(0).center().y()) == BAR);
	CHECK(screen.at(row(2).center().x(), row(2).center().y()) == ROW);
}

// One listbox paint cycle as eListbox and the widget desktop issue it.
void selectRow(Renderer& r, int from, int to)
{
	r.move(from, to);
	r.paintList(to);
	r.flush();
}

// Moving down from one row towards another, at neither end.
bool between(const Span& bar, int from, int to)
{
	return !bar.empty() && bar.top > staticBar(from).top && bar.top < staticBar(to).top;
}

std::string describe(const Span& bar)
{
	return bar.empty() ? "none" : std::to_string(bar.top) + ".." + std::to_string(bar.bottom);
}

void testGlide(Renderer& r)
{
	selectRow(r, 0, 3);
	CHECK(r.animating());
	int previous = staticBar(0).top;
	for (int frame = 1; frame <= 3; ++frame) {
		r.frameAt(s_now_us + 16000);
		const Span bar = barSpan(r.screen());
		if (!between(bar, 0, 3) || bar.top <= previous) {
			std::fprintf(stderr, "  frame %d: bar at %s\n", frame, describe(bar).c_str());
			std::fprintf(stderr, "    centre column: %s\n", runs(r.screen(), LIST.center().x()).c_str());
		}
		CHECK(between(bar, 0, 3));
		CHECK(bar.top > previous);
		previous = bar.top;
	}
	r.settle();
	const Screen screen = r.screen();
	CHECK(barSpan(screen) == staticBar(3));
	CHECK(screen.at(row(3).center().x(), row(3).center().y()) == BAR);
	CHECK(screen.at(row(0).center().x(), row(0).center().y()) == ROW);
	CHECK(screen.solid(STATUS, ROW));
}

// A flush with nothing drawn (another widget's empty paint) must present
// through the gesture rather than the bare final scene.
void testEmptyFlush(Renderer& r)
{
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	const Span moving = barSpan(r.screen());
	CHECK(between(moving, 0, 3));
	r.flush();
	const Span after = barSpan(r.screen());
	if (after != moving)
		std::fprintf(stderr, "  bar before flush %s, after %s\n", describe(moving).c_str(), describe(after).c_str());
	CHECK(after == moving);
}

// Key repeat, one row per press: a newer target retargets the running
// gesture, which continues from where the bar is instead of restarting.
// (A repeat that falls more than a row behind snaps by design.)
void testRetarget(Renderer& r)
{
	selectRow(r, 0, 2);
	Span previous;
	for (int frame = 0; frame < 6; ++frame) {
		r.frameAt(s_now_us + 16000);
		previous = barSpan(r.screen());
	}
	CHECK(between(previous, 0, 2));
	selectRow(r, 2, 3);
	for (int frame = 0; frame < 3; ++frame) {
		r.frameAt(s_now_us + 16000);
		const Span bar = barSpan(r.screen());
		if (!(bar.top > previous.top && between(bar, 0, 3)))
			std::fprintf(stderr, "  bar %s, then %s after retarget\n", describe(previous).c_str(), describe(bar).c_str());
		CHECK(bar.top > previous.top && between(bar, 0, 3));
		previous = bar;
	}
	r.settle();
	CHECK(barSpan(r.screen()) == staticBar(3));
}

// The list scrolled mid-gesture: its next paint cancels the gesture and
// paints the bar at its new place without a move. The moving bar must be
// gone from the very first presentation.
void testCancel(Renderer& r)
{
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	CHECK(between(barSpan(r.screen()), 0, 3));
	r.cancel();
	r.paintList(5);
	r.flush();
	CHECK(!r.animating());
	const Span bar = barSpan(r.screen());
	if (bar != staticBar(5))
		std::fprintf(stderr, "  bar at %s after cancel\n", describe(bar).c_str());
	CHECK(bar == staticBar(5));
}

// A popup opens over the moving bar and reaches past the list. The gesture
// ends so neither the before-frame nor the bar covers the popup, and the
// list's next move in the same cycle snaps.
void testPopupOverList(Renderer& r)
{
	const unsigned int popup_colour = 0x00c000;
	const eRect popup(LIST.center().x(), row(1).y(), LIST.width(), 3 * ROW_HEIGHT);
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	CHECK(between(barSpan(r.screen()), 0, 3));
	r.clip(popup);
	r.fill(popup, popup_colour);
	// The list's repaint is clipped away by the popup.
	r.move(3, 4);
	r.flush();
	CHECK(!r.animating());
	r.frameAt(s_now_us + 16000);
	Screen screen = r.screen();
	const eRect visible = popup & eRect(0, 0, W, H);
	CHECK(screen.at(visible.center().x(), visible.center().y()) == popup_colour);
	CHECK(screen.at(LIST.x() + 10, row(3).center().y()) == BAR);
	// The next cycle animates again.
	r.paintScreen(4);
	r.flush();
	selectRow(r, 4, 6);
	CHECK(r.animating());
	r.settle();
	CHECK(barSpan(r.screen()) == staticBar(6));
	r.paintScreen(3);
	r.flush();
}

// Moving the OSD redraws the last full frame. During a gesture that frame
// must be complete (no partial list snapshot) and must not keep the bar.
void testOSDPositionDuringGesture(Renderer& r)
{
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	CHECK(between(barSpan(r.screen()), 0, 3));
	CHECK(r.dc().setOSDPosition(0, 0, W, H));
	Screen screen = r.screen();
	CHECK(screen.at(10, 10) == BACKGROUND);
	CHECK(screen.solid(STATUS, ROW));
	CHECK(barSpan(screen) == staticBar(3));

	// Shrink and restore: the saved frame keeps its original crop.
	CHECK(r.dc().setOSDPosition(W / 4, H / 4, W / 2, H / 2));
	screen = r.screen();
	CHECK(screen.at(10, 10) == 0);
	CHECK(screen.at(W / 4 + STATUS.center().x() / 2, H / 4 + STATUS.center().y() / 2) == ROW);
	CHECK(r.dc().setOSDPosition(0, 0, W, H));
	screen = r.screen();
	CHECK(screen.at(10, 10) == BACKGROUND);
	CHECK(screen.solid(STATUS, ROW));
	r.settle();
	r.paintScreen(3);
	r.flush();
	CHECK(barSpan(r.screen()) == staticBar(3));
}

// Graphics are handed to another client mid-gesture. The gesture ends, its
// completion is released and after resume (which recreates the surface and
// repaints everything) rendering and new gestures work again.
void testSuspendDuringGesture(Renderer& r)
{
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	CHECK(between(barSpan(r.screen()), 0, 3));
	CHECK(r.dc().suspendGraphics());
	CHECK(!r.animating());
	r.frameAt(s_now_us + 16000);
	CHECK(r.dc().resumeGraphics());
	r.paintScreen(3);
	r.flush();
	Screen screen = r.screen();
	CHECK(barSpan(screen) == staticBar(3));
	CHECK(screen.solid(STATUS, ROW));
	selectRow(r, 3, 1);
	CHECK(r.animating());
	r.frameAt(s_now_us + 16000);
	const Span bar = barSpan(r.screen());
	CHECK(!bar.empty() && bar.top < staticBar(3).top && bar.top > staticBar(1).top);
	r.settle();
	CHECK(barSpan(r.screen()) == staticBar(1));
}

#ifdef HAVE_LIBSDL
const eRect WINDOW_A(750, 350, 400, 150);
const eRect WINDOW_B(750, 520, 400, 150);
const unsigned int GREEN = 0x00a000;
const unsigned int BLUE = 0x0000c0;

void showWindow(Renderer& r, const eRect& rect, unsigned int colour)
{
	r.exec(gOpcode::startAnimation, [&](gOpcode& o) {
		auto* spec = new gAnimationSpec;
		spec->kind = gAnimationKind::Window;
		spec->window.rect = rect;
		spec->window.show = true;
		spec->window.style = 17; // fade, compact snapshots
		spec->window.durationMs = 400;
		o.parm.animationSpec = spec;
	});
	r.clip(rect);
	r.fill(rect, colour);
	r.flush();
}

// A second window opens while the first one's compact animation runs. The
// first must be finished before the second captures, without deleting the
// snapshots the second animation draws.
void testOverlappingWindowAnimations(Renderer& r)
{
	showWindow(r, WINDOW_A, GREEN);
	CHECK(r.animating());
	r.frameAt(s_now_us + 50000);
	showWindow(r, WINDOW_B, BLUE);
	CHECK(r.animating());
	r.frameAt(s_now_us + 100000);
	Screen screen = r.screen();
	if (screen.at(10, 10) != BACKGROUND)
		std::fprintf(stderr, "  mid-animation: corner %06x, window A %06x, window B %06x, status %06x\n", screen.at(10, 10),
			screen.at(WINDOW_A.center().x(), WINDOW_A.center().y()), screen.at(WINDOW_B.center().x(), WINDOW_B.center().y()),
			screen.at(STATUS.center().x(), STATUS.center().y()));
	CHECK(screen.at(10, 10) == BACKGROUND);
	CHECK(screen.solid(WINDOW_A, GREEN));
	const unsigned int fading = screen.at(WINDOW_B.center().x(), WINDOW_B.center().y());
	if (!((fading >> 16) <= 0x20 && (fading & 0xff) > 0x40 && (fading & 0xff) < 0xc0))
		std::fprintf(stderr, "  window B mid-fade shows %06x\n", fading);
	CHECK((fading >> 16) <= 0x20 && (fading & 0xff) > 0x40 && (fading & 0xff) < 0xc0);
	r.settle();
	screen = r.screen();
	CHECK(screen.solid(WINDOW_A, GREEN));
	CHECK(screen.solid(WINDOW_B, BLUE));
	CHECK(screen.solid(STATUS, ROW));
}
#endif

// Outside the OSD destination nothing of the full-screen picture remains.
bool outsideOSDBlack(const Screen& screen, const eRect& osd)
{
	for (int y = 0; y < H; y += 3)
		for (int x = 0; x < W; x += 3)
			if (!osd.contains(ePoint(x, y)) && screen.at(x, y) != 0)
				return false;
	return true;
}

// A logical point as it appears with the OSD mapped into rect.
ePoint mapped(const eRect& osd, ePoint point)
{
	return ePoint(osd.x() + point.x() * osd.width() / W, osd.y() + point.y() * osd.height() / H);
}

// Saving the frame for an OSD move fails once. The old mapping stays on
// screen (no blank OSD) and the move completes on the scheduled retry.
void testOSDCaptureFailure(Renderer& r)
{
	const eRect osd(W / 4, H / 4, W / 2, H / 2);
	s_fail_frame_copies = 1;
	CHECK(r.dc().setOSDPosition(osd.x(), osd.y(), osd.width(), osd.height()));
	CHECK(s_fail_frame_copies == 0);
	Screen screen = r.screen();
	CHECK(screen.at(10, 10) == BACKGROUND);
	CHECK(screen.solid(STATUS, ROW));
	CHECK(r.animating());
	r.frameAt(s_now_us + 16000);
	CHECK(!r.animating());
	screen = r.screen();
	CHECK(outsideOSDBlack(screen, osd));
	const ePoint status = mapped(osd, STATUS.center());
	CHECK(screen.at(status.x(), status.y()) == ROW);
	CHECK(r.dc().setOSDPosition(0, 0, W, H));
	screen = r.screen();
	CHECK(screen.at(10, 10) == BACKGROUND);
	CHECK(screen.solid(STATUS, ROW));
}

// The context is briefly unavailable when the OSD moves mid-gesture. The
// move waits; once the context is back, the gesture's bar is taken out
// under the old viewport before the picture is remapped.
void testOSDContextFailure(Renderer& r)
{
	const eRect osd(W / 4, H / 4, W / 2, H / 2);
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	CHECK(between(barSpan(r.screen()), 0, 3));
	eglMakeCurrent(eglGetCurrentDisplay(), EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	s_fail_make_current = 1;
	CHECK(r.dc().setOSDPosition(osd.x(), osd.y(), osd.width(), osd.height()));
	CHECK(s_fail_make_current == 0);
	CHECK(r.animating());
	r.frameAt(s_now_us + 16000);
	Screen screen = r.screen();
	if (!outsideOSDBlack(screen, osd))
		std::fprintf(stderr, "  outside the OSD: corner %06x, list %06x\n", screen.at(10, 10), screen.at(LIST.x() + 2, row(1).center().y()));
	CHECK(outsideOSDBlack(screen, osd));
	r.settle();
	screen = r.screen();
	CHECK(outsideOSDBlack(screen, osd));
	const ePoint selected = mapped(osd, row(3).center()), previous = mapped(osd, row(0).center());
	CHECK(screen.at(selected.x(), selected.y()) == BAR);
	CHECK(screen.at(previous.x(), previous.y()) == ROW);
	CHECK(r.dc().setOSDPosition(0, 0, W, H));
	r.paintScreen(3);
	r.flush();
	CHECK(barSpan(r.screen()) == staticBar(3));
}

// The same while the gesture waits for the list's repaint to flush: gRC
// sleeps until the retry is due instead of spinning on the paused gesture.
void testOSDRetryWhilePaused(Renderer& r)
{
	const eRect osd(W / 4, H / 4, W / 2, H / 2);
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	r.paintList(3);
	eglMakeCurrent(eglGetCurrentDisplay(), EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	s_fail_make_current = 1;
	CHECK(r.dc().setOSDPosition(osd.x(), osd.y(), osd.width(), osd.height()));
	CHECK(s_fail_make_current == 0);
	CHECK(!r.dc().canStepAnimationBetweenOpcodes());
	s_now_us += 16000;
	CHECK(r.dc().canStepAnimationBetweenOpcodes());
	r.frameAt(s_now_us);
	r.flush();
	r.settle();
	CHECK(outsideOSDBlack(r.screen(), osd));
	CHECK(r.dc().setOSDPosition(0, 0, W, H));
	r.paintScreen(3);
	r.flush();
	CHECK(barSpan(r.screen()) == staticBar(3));
}

// Fails fast instead of hanging when a renderer path falls back to a
// synchronous loop, which never ends with the test-driven clock.
void watchdog(int)
{
	const char message[] = "renderer test timed out (synchronous animation fallback?)\n";
	if (write(2, message, sizeof(message) - 1) < 0) {}
	_exit(2);
}

void run(const char* name, Renderer& r, void (*test)(Renderer&))
{
	s_test = name;
	alarm(60);
	const int before = s_failures;
	r.settle();
	r.paintScreen(0);
	r.flush();
	test(r);
	r.settle();
	alarm(0);
	std::printf("%s %s\n", s_failures == before ? "ok  " : "FAIL", name);
	std::fflush(stdout);
}

// The variant must run the path it was built for. A damage gesture redraws
// only the list, so a mark painted into the window's back buffer outside it
// survives the next frame; the scene path recomposes the whole frame.
bool scenePath(Renderer& r)
{
	selectRow(r, 0, 3);
	r.frameAt(s_now_us + 16000);
	if (!r.animating() || eglGetCurrentContext() == EGL_NO_CONTEXT)
		return false;
	GLint framebuffer = 0, scissor[4];
	GLfloat clear[4];
	const GLboolean scissored = glIsEnabled(GL_SCISSOR_TEST);
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
	glGetIntegerv(GL_SCISSOR_BOX, scissor);
	glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glEnable(GL_SCISSOR_TEST);
	glScissor(0, H - 20, 20, 20);
	glClearColor(1, 0, 1, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
	if (!scissored)
		glDisable(GL_SCISSOR_TEST);
	glClearColor(clear[0], clear[1], clear[2], clear[3]);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	r.frameAt(s_now_us + 16000);
	const bool scene = r.screen().at(10, 10) != 0xff00ff;
	r.settle();
	return scene;
}

} // namespace

int main()
{
	// The event renderer with default FrameFlow options, whatever the
	// caller's environment says.
	setenv("E2EGL_EVENT_ANIMATION", "1", 1);
	setenv("E2EGL_ANIMATION_DAMAGE", "1", 1);
	for (const char* option : {"E2EGL_FRAMEFLOW_DAMAGE", "E2EGL_FRAMEFLOW_RETAIN", "E2EGL_FRAMEFLOW_MHZ", "E2EGL_FRAMEFLOW_GPU"})
		unsetenv(option);
	gEGLDCSetAnimationListbox(1);
	signal(SIGALRM, watchdog);
	alarm(60);
	Renderer r;
	if (!r.ready()) {
		std::fprintf(stderr, "gEGLDC could not initialise EGL on this display\n");
		return 1;
	}
	r.paintScreen(0);
	r.flush();
#ifdef HAVE_LIBSDL
	const bool expectScene = true;
#else
	const bool expectScene = false;
	if (!r.dc().getGraphicsPreservedSwap()) {
		std::fprintf(stderr, "the damage path needs a preserved-swap surface\n");
		return 1;
	}
#endif
	if (scenePath(r) != expectScene) {
		std::fprintf(stderr, "renderer is not on the %s path\n", expectScene ? "scene framebuffer" : "preserved-swap damage");
		return 1;
	}
	alarm(0);
	std::printf("renderer path: %s\n", expectScene ? "scene framebuffer" : "preserved-swap damage");
	run("static paint is presented", r, testStaticPaint);
	run("selection glides to its target", r, testGlide);
	run("empty flush keeps the moving bar", r, testEmptyFlush);
	run("key repeat retargets the moving bar", r, testRetarget);
	run("cancel removes the moving bar at once", r, testCancel);
	run("popup over the list ends the gesture", r, testPopupOverList);
	run("OSD position during a gesture", r, testOSDPositionDuringGesture);
	run("OSD move waits for a lost context", r, testOSDContextFailure);
	run("OSD retry does not spin a paused gesture", r, testOSDRetryWhilePaused);
#ifndef HAVE_LIBSDL
	run("OSD move survives a failed frame capture", r, testOSDCaptureFailure);
#endif
	run("suspend during a gesture", r, testSuspendDuringGesture);
#ifdef HAVE_LIBSDL
	run("overlapping window animations", r, testOverlappingWindowAnimations);
#endif
	return s_failures ? 1 : 0;
}
