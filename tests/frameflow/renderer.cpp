// Headless gEGLDC tests. They render through Mesa (llvmpipe) into an X11
// window on Xvfb and check what was actually presented, read back from the
// window with XGetImage. Built twice by run.sh: once on the preserved-swap
// damage path and once (HAVE_LIBSDL) on the scene-framebuffer path, which
// run.sh also runs on a GLES2 context.
#include <lib/gdi/egl/gegldc.h>
#ifdef FRAMEFLOW_TEXT
#include <lib/gdi/font.h>
#endif
#include <lib/gdi/egl/inative_window_provider.h>
// X11 declares a Font type that clashes with enigma2's.
#define Font XFont
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#undef Font
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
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

// FRAMEFLOW_FORCE_GLES2=1 refuses GLES3 contexts, so gEGLDC falls back to GLES2.
extern "C" EGLContext eglCreateContext(EGLDisplay display, EGLConfig config, EGLContext share, const EGLint* attribs)
{
	using Real = EGLContext (*)(EGLDisplay, EGLConfig, EGLContext, const EGLint*);
	static const Real real = (Real)dlsym(RTLD_NEXT, "eglCreateContext");
	if (getenv("FRAMEFLOW_FORCE_GLES2"))
		for (const EGLint* a = attribs; a && *a != EGL_NONE; a += 2)
			if (a[0] == EGL_CONTEXT_CLIENT_VERSION && a[1] >= 3)
				return EGL_NO_CONTEXT;
	return real(display, config, share, attribs);
}

#ifdef HAVE_LIBSDL
// Present capture. While armed, the last draw into the window framebuffer
// names the texture it sampled, which on the scene path is the scene; just
// before the swap, the window back buffer and that texture are read back,
// both bottom-up RGBA.
struct PresentCapture {
	bool armed = false, gles3 = false, complete = true;
	GLuint source = 0;
	int swaps = 0;
	std::vector<unsigned char> window, scene;
};
static PresentCapture s_present;

extern "C" void glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
	using Real = void (*)(GLenum, GLint, GLsizei);
	static const Real real = (Real)dlsym(RTLD_NEXT, "glDrawArrays");
	if (s_present.armed) {
		GLint framebuffer = 0, texture = 0;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
		if (!framebuffer)
			s_present.source = texture;
	}
	real(mode, first, count);
}

static void readPresent()
{
	const int w = 1280, h = 720;
	PresentCapture& c = s_present;
	++c.swaps;
	c.window.assign(w * h * 4, 0);
	c.scene.assign(w * h * 4, 0);
	GLint framebuffer = 0, read = 0, pack = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
	// gEGLDC may leave a pixel pack buffer or a separate read framebuffer bound on GLES3.
	if (c.gles3) {
		glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
		glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
		glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, c.window.data());
	GLuint scene = 0;
	glGenFramebuffers(1, &scene);
	glBindFramebuffer(GL_FRAMEBUFFER, scene);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c.source, 0);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, c.scene.data());
	c.complete = c.complete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	glDeleteFramebuffers(1, &scene);
	if (c.gles3) {
		glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
		glBindBuffer(GL_PIXEL_PACK_BUFFER, pack);
	}
}

extern "C" EGLBoolean eglSwapBuffers(EGLDisplay display, EGLSurface surface)
{
	using Real = EGLBoolean (*)(EGLDisplay, EGLSurface);
	static const Real real = (Real)dlsym(RTLD_NEXT, "eglSwapBuffers");
	if (s_present.armed && s_present.source)
		readPresent();
	return real(display, surface);
}
#endif

#ifdef FRAMEFLOW_PROFILE
// Allocation profiling (run.sh PROFILE=1). Counts heap allocations whose
// caller lies in this executable, which links gEGLDC and the painter code,
// so Mesa's own allocations are excluded. Each site is a short call stack,
// resolved offline with addr2line.
#include <execinfo.h>
#include <link.h>
#include <new>

extern "C" void* __libc_malloc(size_t);
extern "C" void* __libc_calloc(size_t, size_t);
extern "C" void* __libc_realloc(void*, size_t);

namespace profile {
const int DEPTH = 6;
struct Site {
	void* stack[DEPTH];
	unsigned long count, bytes;
};
Site sites[2048];
size_t siteCount = 0;
unsigned long count = 0, bytes = 0;
bool active = false;
uintptr_t exeLow = ~uintptr_t(0), exeHigh = 0, exeBase = 0;
thread_local bool inside = false;

int findExecutable(dl_phdr_info* info, size_t, void*)
{
	// The first object is the executable itself.
	exeBase = info->dlpi_addr;
	for (int i = 0; i < info->dlpi_phnum; ++i) {
		const auto& ph = info->dlpi_phdr[i];
		if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X)) {
			exeLow = std::min<uintptr_t>(exeLow, info->dlpi_addr + ph.p_vaddr);
			exeHigh = std::max<uintptr_t>(exeHigh, info->dlpi_addr + ph.p_vaddr + ph.p_memsz);
		}
	}
	return 1;
}

void init()
{
	dl_iterate_phdr(findExecutable, nullptr);
	void* warm[2];
	backtrace(warm, 2); // loads the unwinder before profiling starts
}

void note(void* caller, size_t size)
{
	const uintptr_t pc = (uintptr_t)caller;
	if (!active || inside || pc < exeLow || pc >= exeHigh)
		return;
	inside = true;
	++count;
	bytes += size;
	void* frames[DEPTH + 2] = {};
	const int depth = backtrace(frames, DEPTH + 2);
	// Skip note() and the allocation function.
	void* stack[DEPTH] = {};
	for (int i = 2; i < depth && i - 2 < DEPTH; ++i)
		stack[i - 2] = frames[i];
	size_t i = 0;
	for (; i < siteCount; ++i)
		if (std::equal(stack, stack + DEPTH, sites[i].stack))
			break;
	if (i == siteCount && siteCount < 2048) {
		std::copy(stack, stack + DEPTH, sites[i].stack);
		sites[i].count = sites[i].bytes = 0;
		++siteCount;
	}
	if (i < siteCount) {
		++sites[i].count;
		sites[i].bytes += size;
	}
	inside = false;
}
} // namespace profile

extern "C" void* malloc(size_t size)
{
	profile::note(__builtin_return_address(0), size);
	return __libc_malloc(size);
}
extern "C" void* calloc(size_t n, size_t size)
{
	profile::note(__builtin_return_address(0), n * size);
	return __libc_calloc(n, size);
}
extern "C" void* realloc(void* p, size_t size)
{
	profile::note(__builtin_return_address(0), size);
	return __libc_realloc(p, size);
}
static void* profiledNew(void* caller, size_t size)
{
	profile::note(caller, size);
	void* p = __libc_malloc(size ? size : 1);
	if (!p)
		throw std::bad_alloc();
	return p;
}
void* operator new(size_t size) { return profiledNew(__builtin_return_address(0), size); }
void* operator new[](size_t size) { return profiledNew(__builtin_return_address(0), size); }
void* operator new(size_t size, const std::nothrow_t&) noexcept { profile::note(__builtin_return_address(0), size); return __libc_malloc(size ? size : 1); }
void* operator new[](size_t size, const std::nothrow_t&) noexcept { profile::note(__builtin_return_address(0), size); return __libc_malloc(size ? size : 1); }
#endif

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
	// Widget content, issued as gPainter does.
	void background(unsigned int colour)
	{
		exec(gOpcode::setBackgroundColorRGB, [&](gOpcode& o) { o.parm.setColorRGB = new gOpcode::para::psetColorRGB{rgb(colour)}; });
	}
	void radius(int radius)
	{
		exec(gOpcode::setRadius, [&](gOpcode& o) { o.parm.radius = new gOpcode::para::pradius{radius, 15}; });
	}
	// A skinned background: rounded, optionally with a vertical gradient and a border.
	void rectangle(const eRect& rect, unsigned int colour, int corner, std::vector<gRGB> gradient = {}, int border = 0)
	{
		radius(corner);
		if (!gradient.empty())
			exec(gOpcode::setGradient, [&](gOpcode& o) { o.parm.gradient = new gOpcode::para::pgradient{gradient, 1, false, 0}; });
		if (border)
			exec(gOpcode::setBorder, [&](gOpcode& o) { o.parm.border = new gOpcode::para::pborder{rgb(0xffffff), border}; });
		background(colour);
		exec(gOpcode::rectangle, [&](gOpcode& o) { o.parm.rectangle = new gOpcode::para::prectangle{rect, true}; });
	}
	void blit(gPixmap* pixmap, const eRect& position, int flags, int corner = 0)
	{
		if (corner)
			radius(corner);
		exec(gOpcode::blit, [&](gOpcode& o) {
			pixmap->AddRef();
			o.parm.blit = new gOpcode::para::pblit{pixmap, flags, position, eRect()};
		});
	}
#ifdef FRAMEFLOW_TEXT
	void font(gFont* font)
	{
		exec(gOpcode::setFont, [&](gOpcode& o) {
			font->AddRef();
			o.parm.setFont = new gOpcode::para::psetFont{font};
		});
	}
	void text(const eRect& area, const char* string, unsigned int colour,
		int flags = gPainter::RT_HALIGN_LEFT | gPainter::RT_VALIGN_CENTER, int border = 0)
	{
		exec(gOpcode::setForegroundColorRGB, [&](gOpcode& o) { o.parm.setColorRGB = new gOpcode::para::psetColorRGB{rgb(colour)}; });
		exec(gOpcode::renderText, [&](gOpcode& o) {
			o.parm.renderText = new gOpcode::para::prenderText{area, strdup(string), flags, border, rgb(0x000000), -1, 0, nullptr, -1};
		});
	}
#endif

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
	// FRAMEFLOW_DUMP=<file> appends every readback, to compare builds pixel for pixel.
	Screen screen()
	{
		Screen result{m_window->grab()};
		if (const char* path = getenv("FRAMEFLOW_DUMP"))
			if (FILE* f = std::fopen(path, "ab")) {
				std::fwrite(result.pixels.data(), sizeof(unsigned int), result.pixels.size(), f);
				std::fclose(f);
			}
		return result;
	}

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

// Row content: a rounded skinned background, a 32-bit icon and a title, as
// a skinned list or menu paints it. The pixmaps live as long as skin images.
const unsigned int ICON = 0x00c000;
const unsigned int TEXT = 0xffffff;
struct Content {
	ePtr<gPixmap> icon, picture;
#ifdef FRAMEFLOW_TEXT
	ePtr<gFont> font;
#endif
	Content()
	{
		icon = new gPixmap(eSize(40, 40), 32);
		picture = new gPixmap(eSize(160, 90), 32);
		fillPixmap(*icon, 0xff000000 | ICON, true);
		fillPixmap(*picture, 0xff808000, false);
#ifdef FRAMEFLOW_TEXT
		if (fontRenderClass::getInstance())
			font = new gFont("Regular", 28);
#endif
	}
	// Opaque inside, transparent 4-pixel frame for the alpha blend.
	static void fillPixmap(gPixmap& pixmap, unsigned int argb, bool frame)
	{
		gUnmanagedSurface& surface = *pixmap.surface;
		surface.transparent = frame;
		for (int y = 0; y < surface.y; ++y)
			for (int x = 0; x < surface.x; ++x) {
				const bool edge = frame && (x < 4 || y < 4 || x >= surface.x - 4 || y >= surface.y - 4);
				((unsigned int*)((unsigned char*)surface.data + y * surface.stride))[x] = edge ? 0 : argb;
			}
	}
};
Content* s_content;
eRect iconRect(int index) { return eRect(row(index).x() + 10, row(index).y() + 10, 40, 40); }
eRect titleRect(int index) { return eRect(row(index).x() + 60, row(index).y() + 6, row(index).width() - 70, row(index).height() - 12); }
const eRect PICTURE(STATUS.x() + 20, STATUS.y() + 20, 240, 135);

const char* const TITLES[] = {"Das Erste HD", "ZDF HD", "3sat HD", "arte HD", "ProSieben", "Sat.1", "kabel eins", "Phoenix HD"};

void paintRoundedList(Renderer& r, int selected)
{
	r.clip(LIST);
	r.fill(LIST, BACKGROUND);
	for (int i = 0; i < LIST.height() / ROW_HEIGHT; ++i) {
		const eRect area(row(i).x() + 4, row(i).y() + 4, row(i).width() - 8, row(i).height() - 8);
		if (i == selected)
			r.rectangle(area, BAR, 12, {rgb(BAR), rgb(0x800000)}, 2);
		else
			r.rectangle(area, ROW, 12);
	}
}

void paintIconList(Renderer& r, int selected)
{
	r.paintList(selected);
	for (int i = 0; i < LIST.height() / ROW_HEIGHT; ++i)
		r.blit(s_content->icon, iconRect(i), gPixmap::blitAlphaBlend);
	r.clip(STATUS);
	r.blit(s_content->picture, PICTURE, gPixmap::blitScale, 8);
}

#ifdef FRAMEFLOW_TEXT
bool textReady() { return s_content->font; }
void paintTextList(Renderer& r, int selected)
{
	r.paintList(selected);
	r.font(s_content->font);
	for (int i = 0; i < LIST.height() / ROW_HEIGHT; ++i)
		r.text(titleRect(i), TITLES[i], TEXT);
}
#endif

#ifdef FRAMEFLOW_TEXT
// Text as a viewer meets it while watching TV: zapping with the infobar,
// paging and moving in the channel list, an EPG list, an event description
// and an Arabic channel list. Each label paints as a widget does through
// gPainter: its own clip, its font, then the text.
struct Label {
	eRect area;
	std::string text;
	gFont* font;
	int flags;
	int border;
	unsigned int colour;
};
using Labels = std::vector<Label>;

const int LEFT = gPainter::RT_HALIGN_LEFT | gPainter::RT_VALIGN_CENTER;
const int RIGHT = gPainter::RT_HALIGN_RIGHT | gPainter::RT_VALIGN_CENTER;
const int TITLE = LEFT | gPainter::RT_ELLIPSIS;
const int WRAPPED = gPainter::RT_HALIGN_LEFT | gPainter::RT_VALIGN_TOP | gPainter::RT_WRAP;

const char* const CHANNELS[] = {"Das Erste HD", "ZDF HD", "3sat HD", "arte HD", "ProSieben HD", "SAT.1 HD", "kabel eins HD",
	"RTL HD", "VOX HD", "RTLZWEI HD", "Phoenix HD", "tagesschau24 HD", "ONE HD", "ZDFneo HD", "ZDFinfo HD", "KiKA HD",
	"BR Fernsehen Süd HD", "SWR BW HD", "WDR HD Köln", "NDR FS NDS HD", "hr-fernsehen HD", "MDR Sachsen HD",
	"rbb Berlin HD", "ServusTV HD Deutschland", "DMAX HD", "sixx HD", "Tele 5 HD", "n-tv HD", "WELT HD", "Eurosport 1 HD"};
const char* const EVENTS[] = {"Tagesschau", "Tatort: Der Tod ist unser ganzes Leben", "heute journal", "Wer wird Millionär?",
	"Terra X: Faszination Erde – Die Alpen", "Die Sendung mit der Maus", "Polizeiruf 110: Sabine", "Galileo",
	"Das perfekte Dinner", "Brisant", "Sturm der Liebe (4127)", "Formel 1: Großer Preis von Österreich – Das Rennen",
	"Bares für Rares", "Die Alpen von oben: Vom Königssee zum Großglockner", "Markus Lanz", "SOKO Leipzig: Familienbande",
	"In aller Freundschaft – Die jungen Ärzte", "Quarks: Warum wir schlecht schlafen", "Sportschau", "Die Rosenheim-Cops",
	"maischberger", "ZDF-Morgenmagazin", "Der Bergdoktor: Ein schwerer Weg", "plusminus", "Ein Fall für zwei",
	"Wetter vor acht", "Lindenstraße – Das Wiedersehen", "Dahoam is Dahoam", "Hart aber fair", "Live nach Neun",
	"Die Simpsons", "Two and a Half Men", "Navy CIS: L.A.", "Grey's Anatomy – Die jungen Ärzte", "auslandsjournal",
	"Länderspiegel", "Kölner Treff", "Nachtcafé: Glück im Unglück", "Planet Wissen", "MDR um Vier"};
const char* const SENTENCES[] = {
	"Kommissarin Lindholm ermittelt in einem rätselhaften Todesfall auf einem abgelegenen Hof in der Lüneburger Heide.",
	"Die Spuren führen zu einer Familie, die seit Generationen über das Dorf bestimmt und keine Fremden duldet.",
	"Während die Kollegen aus Hannover auf schnelle Ergebnisse drängen, stößt sie auf ein lange gehütetes Geheimnis.",
	"Ein anonymer Brief bringt Bewegung in die festgefahrenen Ermittlungen, doch wer hat ihn geschrieben?",
	"Gleichzeitig kämpft ihr Sohn mit Problemen in der Schule und braucht dringend ihre Aufmerksamkeit.",
	"Als ein zweites Opfer gefunden wird, gerät die ganze Gemeinde in Aufruhr und die Zeit drängt.",
	"Die Dokumentation zeigt in eindrucksvollen Bildern, wie Gletscher, Wälder und Täler über Jahrtausende entstanden sind.",
	"Experten erklären, warum sich das Klima in den Hochlagen schneller verändert als im Flachland.",
	"Bergbauern berichten von harten Wintern, späten Frühjahren und dem Wandel ihrer Arbeit über drei Generationen.",
	"Mit Drohnen und Zeitrafferaufnahmen entstehen Perspektiven, die bisher nur wenigen Menschen vorbehalten waren.",
	"Im Studio diskutieren Gäste aus Politik, Wirtschaft und Wissenschaft über die Folgen steigender Energiepreise.",
	"Zuschauerinnen und Zuschauer können ihre Fragen während der Sendung telefonisch oder online stellen.",
	"Außerdem: ein Bericht über Pendler, die täglich mehr als zwei Stunden zwischen Wohnort und Arbeitsplatz unterwegs sind.",
	"Die Familie steht vor der Entscheidung, den Betrieb aufzugeben oder einen Neuanfang zu wagen.",
	"Moderation: Anne Will. Regie: Thomas Berger. Produktion: Westdeutscher Rundfunk Köln, 2024.",
	"Mit Maria Furtwängler, Bjarne Mädel, Jördis Triebel, Ulrich Matthes und Sophie von Kessel.",
	"Untertitel für Hörgeschädigte auf Videotext-Tafel 150. Audiodeskription auf dem zweiten Tonkanal.",
	"Die Sendung ist im Anschluss 30 Tage lang in der Mediathek abrufbar."};
const char* const ARABIC_CHANNELS[] = {"الجزيرة", "العربية", "الجزيرة الإخبارية", "قناة السعودية", "دبي", "أبوظبي",
	"روتانا سينما", "إم بي سي 1", "إم بي سي مصر", "النيل للدراما", "الشروق", "سما دبي"};
const char* const ARABIC_EVENTS[] = {"نشرة الأخبار", "مسلسل الحب الأول - الحلقة ١٢", "برنامج صباح الخير يا عرب", "فيلم السهرة",
	"كرة القدم: الدوري المصري الممتاز", "وثائقي: أسرار البحار", "حوار مفتوح", "الطقس"};

template <typename T, size_t N> constexpr size_t count(T (&)[N]) { return N; }
std::string clock(int minutes)
{
	char text[8];
	std::snprintf(text, sizeof(text), "%02d:%02d", (minutes / 60) % 24, minutes % 60);
	return text;
}
std::string number(int value)
{
	return std::to_string(value);
}

const eRect INFOBAR(40, 470, 1200, 220);
const eRect PICON(60, 490, 160, 90);
const eRect PROGRESS(340, 588, 620, 6);
const eRect CHANNELLIST(60, 60, 820, 600);
const int CHANNEL_ROW = 50, CHANNEL_ROWS = 12;
const eRect EPGLIST(60, 60, 1160, 600);
const int EPG_ROW = 60, EPG_ROWS = 10;

struct TextWorkloads {
	ePtr<gFont> small, regular, large, bold, arabic;
	std::vector<Labels> infobar, channelPages, epgPages, descriptions, arabicPages;
	std::vector<std::vector<Labels>> channelRows; // [page][row]

	TextWorkloads()
	{
		small = new gFont("Regular", 22);
		regular = new gFont("Regular", 28);
		large = new gFont("Regular", 34);
		bold = new gFont("Bold", 34);
		arabic = new gFont("Arabic", 30);
		const int channels = count(CHANNELS), events = count(EVENTS);
		for (int c = 0; c < channels; ++c) {
			const int now = 20 * 60 + 15 - (c * 7) % 50, next = now + 45 + (c * 13) % 60;
			Labels l;
			l.push_back({eRect(230, 490, 70, 40), number(c + 1), regular, RIGHT, 0, TEXT});
			l.push_back({eRect(310, 490, 560, 40), CHANNELS[c], bold, LEFT, 2, TEXT});
			l.push_back({eRect(900, 488, 160, 30), "Di, 16.12.", small, RIGHT, 0, TEXT});
			l.push_back({eRect(1070, 484, 150, 40), "20:15", large, RIGHT, 2, TEXT});
			l.push_back({eRect(230, 545, 100, 36), clock(now), regular, LEFT, 0, TEXT});
			l.push_back({eRect(340, 545, 620, 36), EVENTS[c % events], regular, TITLE, 0, TEXT});
			l.push_back({eRect(980, 545, 130, 36), "+" + number(next - 20 * 60 - 15) + " min", regular, RIGHT, 0, TEXT});
			l.push_back({eRect(230, 600, 100, 36), clock(next), regular, LEFT, 0, TEXT});
			l.push_back({eRect(340, 600, 620, 36), EVENTS[(c * 7 + 3) % events], regular, TITLE, 0, TEXT});
			l.push_back({eRect(980, 600, 130, 36), number(30 + (c * 17) % 90) + " min", regular, RIGHT, 0, TEXT});
			const char* const buttons[] = {"Audio", "Untertitel", "Timeshift", "Erweiterungen"};
			for (int b = 0; b < 4; ++b)
				l.push_back({eRect(80 + b * 280, 650, 250, 30), buttons[b], small, LEFT, 0, TEXT});
			l.push_back({eRect(60, 590, 160, 26), "SNR 87%  AGC 64%", small, LEFT, 0, TEXT});
			l.push_back({eRect(1120, 545, 100, 30), "HD 16:9", small, RIGHT, 0, TEXT});
			l.push_back({eRect(1120, 600, 100, 30), c % 3 ? "DD 5.1" : "Stereo", small, RIGHT, 0, TEXT});
			l.push_back({eRect(800, 650, 420, 30), "DVB-S2  11494 H  22000  2/3  19.2°E", small, RIGHT, 0, TEXT});
			infobar.push_back(l);
		}
		// Channel list pages and their rows: number, name, event and remaining time.
		for (int page = 0; page * CHANNEL_ROWS < channels; ++page) {
			Labels pageLabels;
			std::vector<Labels> rows;
			for (int i = 0; i < CHANNEL_ROWS; ++i) {
				const int c = (page * CHANNEL_ROWS + i) % channels;
				const int y = CHANNELLIST.y() + i * CHANNEL_ROW;
				Labels row = {{eRect(70, y, 60, CHANNEL_ROW), number(c + 1), regular, RIGHT, 0, TEXT},
					{eRect(145, y, 300, CHANNEL_ROW), CHANNELS[c], regular, TITLE, 0, TEXT},
					{eRect(455, y, 320, CHANNEL_ROW), EVENTS[(c * 3) % events], small, TITLE, 0, TEXT},
					{eRect(780, y, 95, CHANNEL_ROW), "+" + number(5 + (c * 11) % 80) + " min", small, RIGHT, 0, TEXT}};
				pageLabels.insert(pageLabels.end(), row.begin(), row.end());
				rows.push_back(row);
			}
			channelPages.push_back(pageLabels);
			channelRows.push_back(rows);
		}
		// One channel's EPG list, ten events per page.
		for (int page = 0; page < 6; ++page) {
			Labels l;
			for (int i = 0; i < EPG_ROWS; ++i) {
				const int e = page * EPG_ROWS + i, start = 6 * 60 + e * 35;
				const int y = EPGLIST.y() + i * EPG_ROW;
				l.push_back({eRect(70, y, 160, EPG_ROW), (e % 7 ? "Di " : "Mi ") + clock(start), regular, LEFT, 0, TEXT});
				l.push_back({eRect(240, y, 840, EPG_ROW), EVENTS[(e * 5) % events], regular, TITLE, 0, TEXT});
				l.push_back({eRect(1090, y, 120, EPG_ROW), number(25 + (e * 13) % 95) + " min", small, RIGHT, 0, TEXT});
			}
			epgPages.push_back(l);
		}
		// Event descriptions of about 1,400 characters, wrapped.
		const int sentences = count(SENTENCES);
		for (int e = 0; e < 6; ++e) {
			std::string text;
			for (int i = 0; text.size() < 1400; ++i)
				text += std::string(SENTENCES[(e * 5 + i * 7) % sentences]) + " ";
			Labels l = {{eRect(60, 60, 1160, 44), EVENTS[(e * 9) % events], bold, TITLE, 0, TEXT},
				{eRect(60, 110, 1160, 32), "Di, 16.12.  " + clock(20 * 60 + 15 + e * 30) + " - " + clock(21 * 60 + 45 + e * 30) + "  ·  " + CHANNELS[e],
					small, LEFT, 0, TEXT},
				{eRect(60, 150, 1160, 500), text, regular, WRAPPED, 0, TEXT}};
			descriptions.push_back(l);
		}
		// An Arabic channel list: shaped, right-to-left text.
		const int arabicChannels = count(ARABIC_CHANNELS), arabicEvents = count(ARABIC_EVENTS);
		for (int page = 0; page < 3; ++page) {
			Labels l;
			for (int i = 0; i < CHANNEL_ROWS; ++i) {
				const int c = (page * 5 + i) % arabicChannels;
				const int y = CHANNELLIST.y() + i * CHANNEL_ROW;
				l.push_back({eRect(500, y, 370, CHANNEL_ROW), ARABIC_CHANNELS[c], arabic, RIGHT, 0, TEXT});
				l.push_back({eRect(70, y, 420, CHANNEL_ROW), ARABIC_EVENTS[(c + page) % arabicEvents], arabic, RIGHT | gPainter::RT_ELLIPSIS, 0, TEXT});
			}
			arabicPages.push_back(l);
		}
	}
};
TextWorkloads* s_text;
// Registers the fonts the TV scenes use and builds their labels once.
TextWorkloads& textWorkloads()
{
	fontRenderClass::getInstance()->AddFont("data/fonts/LiberationSans-Bold.ttf", "Bold", 100);
	fontRenderClass::getInstance()->AddFont("data/fonts/ae_AlMateen.ttf", "Arabic", 100);
	static TextWorkloads workloads;
	s_text = &workloads;
	return workloads;
}

// withText=false paints the same widgets without their text, to separate the
// cost of text from the rest of the paint.
void paintLabels(Renderer& r, const Labels& labels, bool withText = true)
{
	for (const Label& l : labels) {
		r.clip(l.area);
		if (!withText)
			continue;
		r.font(l.font);
		r.text(l.area, l.text.c_str(), l.colour, l.flags, l.border);
	}
}
void paintInfobar(Renderer& r, const Labels& labels, bool withText = true)
{
	r.clip(INFOBAR);
	r.rectangle(INFOBAR, ROW, 16, {rgb(0x404040), rgb(0x202020)});
	r.blit(s_content->picture, PICON, gPixmap::blitScale | gPixmap::blitAlphaBlend);
	r.fill(PROGRESS, BAR);
	paintLabels(r, labels, withText);
}
void paintChannelRow(Renderer& r, const Labels& labels, int index, bool selected, bool withText = true)
{
	const eRect area(CHANNELLIST.x(), CHANNELLIST.y() + index * CHANNEL_ROW, CHANNELLIST.width(), CHANNEL_ROW);
	r.clip(area);
	r.fill(area, selected ? BAR : BACKGROUND);
	paintLabels(r, labels, withText);
}
void paintChannelPage(Renderer& r, const Labels& labels, bool withText = true)
{
	r.clip(CHANNELLIST);
	r.fill(CHANNELLIST, BACKGROUND);
	paintLabels(r, labels, withText);
}
void paintScreenLabels(Renderer& r, const Labels& labels, const eRect& window, bool withText = true)
{
	r.clip(window);
	r.fill(window, BACKGROUND);
	paintLabels(r, labels, withText);
}
// The layout gDC::exec does for renderText, without ellipsis and drawing.
void layoutLabels(const Labels& labels)
{
	for (const Label& l : labels) {
		ePtr<eTextPara> para = new eTextPara(l.area);
		para->setFont(l.font);
		para->renderString(l.text.c_str(), (l.flags & gPainter::RT_WRAP) ? RS_WRAP : 0, l.border);
		para->realign((l.flags & gPainter::RT_HALIGN_RIGHT) ? eTextPara::dirRight : eTextPara::dirLeft);
		(void)para->getBoundBox();
	}
}
#endif

#ifdef FRAMEFLOW_TEXT
int litPixels(const Screen& screen, const eRect& area, unsigned int background)
{
	int lit = 0;
	for (int y = area.top(); y < area.bottom(); ++y)
		for (int x = area.left(); x < area.right(); ++x)
			lit += screen.at(x, y) != background;
	return lit;
}

// The TV scenes with bordered, ellipsized, wrapped and shaped text.
void testTvText(Renderer& r)
{
	const TextWorkloads& t = textWorkloads();
	paintInfobar(r, t.infobar[3]);
	r.flush();
	Screen screen = r.screen();
	// Bordered channel name: white fill and black outline.
	const eRect name = t.infobar[3][1].area;
	int white = 0;
	for (int y = name.top(); y < name.bottom(); ++y)
		for (int x = name.left(); x < name.right(); ++x)
			white += screen.at(x, y) == TEXT;
	CHECK(white > 100);
	bool outline = false;
	for (int y = name.top(); y < name.bottom() && !outline; ++y)
		for (int x = name.left(); x < name.right() && !outline; ++x)
			outline = screen.at(x, y) == 0x000000;
	CHECK(outline);
	paintChannelPage(r, t.channelPages[1]);
	r.flush();
	screen = r.screen();
	CHECK(litPixels(screen, CHANNELLIST, BACKGROUND) > 2000);
	paintScreenLabels(r, t.descriptions[2], EPGLIST);
	r.flush();
	screen = r.screen();
	// Wrapped: text reaches the lower half of the description area.
	CHECK(litPixels(screen, eRect(60, 400, 1160, 200), BACKGROUND) > 500);
	paintChannelPage(r, t.arabicPages[0]);
	r.flush();
	screen = r.screen();
	CHECK(litPixels(screen, CHANNELLIST, BACKGROUND) > 2000);
}

// One glyph drawn in two faces, two sizes and with a border must keep its own
// atlas image each time.
void testGlyphAtlasKeys(Renderer& r)
{
	textWorkloads();
	ePtr<gFont> regular = new gFont("Regular", 40), bold = new gFont("Bold", 40), larger = new gFont("Regular", 44);
	const eRect area(100, 100, 1000, 300);
	const eRect a(120, 120, 60, 60), b(220, 120, 60, 60), c(320, 120, 60, 60), d(420, 120, 70, 70), e(520, 120, 60, 60);
	r.clip(area);
	r.fill(area, BACKGROUND);
	r.font(regular);
	r.text(a, "W", TEXT);
	r.font(bold);
	r.text(b, "W", TEXT);
	r.font(larger);
	r.text(c, "W", TEXT);
	r.font(regular);
	r.text(d, "W", TEXT, gPainter::RT_HALIGN_LEFT | gPainter::RT_VALIGN_CENTER, 3);
	r.text(e, "W", TEXT);
	r.flush();
	const Screen screen = r.screen();
	const int plain = litPixels(screen, a, BACKGROUND), heavy = litPixels(screen, b, BACKGROUND);
	const int big = litPixels(screen, c, BACKGROUND), bordered = litPixels(screen, d, BACKGROUND);
	CHECK(plain > 100);
	CHECK(heavy > plain * 11 / 10);
	CHECK(big > plain * 11 / 10);
	CHECK(bordered > plain * 13 / 10);
	// The bordered pass must not replace the plain glyph drawn after it.
	CHECK(litPixels(screen, e, BACKGROUND) == plain);
}
#endif

#ifdef FRAMEFLOW_TEXT
// Bordered glyphs share their wrapper's cached bitmaps. They must outlive the
// paragraph that created them and the wrapper's eviction from the font cache,
// and paragraphs past the cache limit own their copies.
void testBorderedGlyphCache(Renderer&)
{
	const eSize size(420, 120);
	const eRect area(0, 0, 400, 100);
	const ePoint offset(10, 10);
	ePtr<gPixmap> target = new gPixmap(size, 32);
	auto draw = [&](eTextPara& paragraph) {
		for (int y = 0; y < size.height(); ++y)
			std::fill_n(reinterpret_cast<unsigned int*>(static_cast<unsigned char*>(target->surface->data) + y * target->surface->stride),
				size.width(), 0xff000000 | BACKGROUND);
		gDC dc(target);
		dc.getClip() = gRegion(eRect(ePoint(0, 0), size));
		paragraph.blit(dc, offset, rgb(BACKGROUND), rgb(0x000000), true);
		paragraph.blit(dc, offset, rgb(0x000000), rgb(TEXT));
		std::vector<unsigned int> pixels;
		for (int y = 0; y < size.height(); ++y) {
			auto row = reinterpret_cast<unsigned int*>(static_cast<unsigned char*>(target->surface->data) + y * target->surface->stride);
			pixels.insert(pixels.end(), row, row + size.width());
		}
		return pixels;
	};
	ePtr<gFont> font = new gFont("Regular", 30);
	auto layout = [&](const char* text, gFont* f, int border, const eRect& box = eRect(0, 0, 400, 100)) {
		ePtr<eTextPara> paragraph = new eTextPara(box);
		paragraph->setFont(f);
		paragraph->renderString(text, RS_WRAP, border);
		return paragraph;
	};
	ePtr<eTextPara> first = layout("Bordered Wagon", font, 2);
	const std::vector<unsigned int> expected = draw(*first);
	// The border ring: neither background nor text colour.
	int outline = 0;
	for (unsigned int pixel : expected)
		outline += (pixel & 0xffffff) != BACKGROUND && (pixel & 0xffffff) != TEXT;
	CHECK(outline > 200);
	ePtr<eTextPara> second = layout("Bordered Wagon", font, 2);
	first = nullptr;
	CHECK(draw(*second) == expected);
	// Push the wrapper out of the registration's eight-slot cache.
	for (int pixels = 31; pixels < 45; ++pixels) {
		ePtr<gFont> other = new gFont("Regular", pixels);
		layout("Wagon", other, 2);
	}
	CHECK(draw(*second) == expected);
	// Past the wrapper's limit (border width is part of its key), glyphs own
	// their copies; both kinds must draw and free correctly.
	ePtr<gFont> small = new gFont("Regular", 16);
	std::vector<ePtr<eTextPara>> widths;
	for (int border = 1; border <= 12; ++border)
		widths.push_back(layout("ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz 0123456789", small, border,
			eRect(0, 0, 1200, 400)));
	CHECK(62 * 12 > int(Font::maxBorderedGlyphs));
	CHECK(draw(*widths.front()) != draw(*widths.back()));
	widths.clear();
	CHECK(draw(*second) == expected);
}
#endif

#ifdef FRAMEFLOW_TEXT
// Ellipsis keeps the longest prefix that fits, cuts only between whole
// characters (escapes included) and draws what it measured.
void testEllipsis(Renderer& r)
{
	textWorkloads();
	const std::string dots = reinterpret_cast<const char*>(u8"\u2026");
	ePtr<gFont> regular = new gFont("Regular", 28), bold = new gFont("Bold", 28), arabic = new gFont("Arabic", 30);
	struct Case { std::string text; gFont* font; };
	const std::vector<Case> cases = {
		{"Tagesschau mit Wetter, Sport und dem Bericht aus Berlin", regular},
		{"AVAVA Wafflé Tŷ Office ffi fl \\t tabs\tand \\n escapes", bold},
		{"\\c00ff8800Orange\\C default \\c0000ff00green text that is long", regular},
		{"Ünïcödé — ½ “quotes” and ‘more’ € signs ✓ done", regular},
		{reinterpret_cast<const char*>(u8"\u0627\u0644\u0623\u062e\u0628\u0627\u0631 \u0627\u0644\u0645\u0633\u0627\u0626\u064a\u0629 \u0645\u0639 \u0627\u0644\u0637\u0642\u0633 \u0648\u0627\u0644\u0631\u064a\u0627\u0636\u0629 \u0648\u0627\u0644\u0623\u0633\u0648\u0627\u0642"), arabic},
		{reinterpret_cast<const char*>(u8"News \u0627\u0644\u0623\u062e\u0628\u0627\u0631 mixed \u0627\u0644\u0637\u0642\u0633 text"), arabic},
	};
	auto width = [&](const std::string& text, gFont* font, const eRect& area) {
		eTextPara para(area);
		para.setFont(font);
		para.renderString(text.c_str(), 0);
		return para.getBoundBox().width();
	};
	int cut = 0;
	for (const Case& c : cases) {
		const std::vector<size_t> offsets = eTextPara::characterBoundaries(c.text.c_str());
		for (int w = 12; w < 900; w += 7) {
			const eRect area(0, 0, w, 40);
			ePtr<eTextPara> laidOut;
			const std::string result = shortenWithEllipsis(c.text, c.font, -1, area, &laidOut);
			CHECK(laidOut);
			CHECK(laidOut->getBoundBox().width() == width(result, c.font, area));
			if (result == c.text) {
				CHECK(width(c.text, c.font, area) <= w);
				continue;
			}
			++cut;
			CHECK(result.size() >= dots.size() && result.compare(result.size() - dots.size(), dots.size(), dots) == 0);
			const size_t length = result.size() - dots.size();
			CHECK(c.text.compare(0, length, result, 0, length) == 0);
			const auto at = std::find(offsets.begin(), offsets.end(), length);
			CHECK(at != offsets.end());
			if (length)
				CHECK(width(result, c.font, area) <= w);
			// No longer prefix fits.
			for (auto next = at + 1; next + 1 < offsets.end(); ++next)
				CHECK(width(c.text.substr(0, *next) + dots, c.font, area) > w);
		}
	}
	CHECK(cut > 300);

	// Drawn with RT_ELLIPSIS, plain and bordered, equals drawing the cut text.
	const eRect drawn(100, 100, 300, 40), plain(100, 200, 300, 40);
	r.clip(eRect(0, 0, W, H));
	r.fill(eRect(0, 0, W, H), BACKGROUND);
	r.font(regular);
	const std::string& text = cases.front().text;
	const std::string result = shortenWithEllipsis(text, regular, -1, drawn);
	CHECK(result != text);
	for (int border : {0, 2}) {
		r.fill(eRect(0, 0, W, H), BACKGROUND);
		r.text(drawn, text.c_str(), TEXT, gPainter::RT_HALIGN_LEFT | gPainter::RT_ELLIPSIS, border);
		r.text(plain, result.c_str(), TEXT, gPainter::RT_HALIGN_LEFT, border);
		r.flush();
		const Screen screen = r.screen();
		bool same = true;
		for (int y = 0; y < drawn.height() + 8; ++y)
			for (int x = -4; x < drawn.width() + 8; ++x)
				same &= screen.at(drawn.x() + x, drawn.y() - 4 + y) == screen.at(plain.x() + x, plain.y() - 4 + y);
		CHECK(same);
		CHECK(litPixels(screen, drawn, BACKGROUND) > 200);
	}
}
#endif

void testContentPaint(Renderer& r)
{
	r.paintScreen(0);
	paintRoundedList(r, 0);
	r.flush();
	Screen screen = r.screen();
	CHECK(screen.at(row(1).center().x(), row(1).center().y()) == ROW);
	// Corners are cut: the list background shows through.
	CHECK(screen.at(row(1).x() + 5, row(1).y() + 5) != ROW);
	CHECK(screen.at(row(0).center().x(), row(0).y() + 4) == 0xffffff);
	paintIconList(r, 0);
	r.flush();
	screen = r.screen();
	CHECK(screen.at(iconRect(1).center().x(), iconRect(1).center().y()) == ICON);
	CHECK(screen.at(iconRect(1).x() + 1, iconRect(1).y() + 1) == ROW);
	CHECK(screen.at(PICTURE.center().x(), PICTURE.center().y()) == 0x808000);
	CHECK(screen.at(PICTURE.right() - 2, PICTURE.center().y()) == 0x808000);
#ifdef FRAMEFLOW_TEXT
	CHECK(textReady());
	if (!textReady())
		return;
	paintTextList(r, 0);
	r.flush();
	screen = r.screen();
	int lit = 0;
	const eRect title = titleRect(1);
	for (int y = title.top(); y < title.bottom(); ++y)
		for (int x = title.left(); x < title.right(); ++x)
			lit += screen.at(x, y) == TEXT;
	CHECK(lit > 100);
#endif
}

void testClippedPaint(Renderer& r)
{
	const ePoint offset(30, 20);
	const gRegion bands = gRegion(eRect(0, 0, 20, 5)) | gRegion(eRect(2, 5, 18, 7));
	r.exec(gOpcode::setOffset, [&](gOpcode& o) { o.parm.setOffset = new gOpcode::para::psetOffset{offset, 0}; });
	r.exec(gOpcode::setClip, [&](gOpcode& o) { o.parm.clip = new gOpcode::para::psetClip{bands}; });
	r.fill(eRect(0, 0, 22, 12), 0x00ffff);
	r.rectangle(eRect(0, 0, 3, 12), 0x00ff00, 0);

	ePtr<gPixmap> pixmap = new gPixmap(eSize(4, 4), 32);
	pixmap->surface->transparent = true;
	const unsigned int colours[] = {0xffff0000, 0xff0000ff, 0xff00ff00, 0xffffffff};
	for (int y = 0; y < 4; ++y) {
		auto* pixels = reinterpret_cast<unsigned int*>(static_cast<unsigned char*>(pixmap->surface->data) + y * pixmap->surface->stride);
		std::fill_n(pixels, 4, colours[y]);
	}
	r.exec(gOpcode::blit, [&](gOpcode& o) {
		pixmap->AddRef();
		o.parm.blit = new gOpcode::para::pblit{pixmap, gPixmap::blitScale | gPixmap::blitAlphaBlend,
			eRect(4, 0, 12, 12), eRect(1, 0, 13, 12)};
	});
	r.flush();

	const Screen screen = r.screen();
	const auto at = [&](int x, int y) { return screen.at(x + offset.x(), y + offset.y()); };
	CHECK(at(0, 1) == 0x00ff00);
	CHECK(at(0, 6) == BACKGROUND);
	// Merging the two bands after clipping to the destination would
	// sample blue here. The first band's source rectangle is one row high.
	CHECK(at(4, 4) == 0xff0000);
	CHECK(at(4, 6) == 0x0000ff);
	CHECK(at(15, 6) == 0x00ffff);
	CHECK(at(20, 6) == BACKGROUND);
}

void testBlitTextureFiltering(Renderer& r)
{
	auto makePixmap = []() {
		ePtr<gPixmap> pixmap = new gPixmap(eSize(2, 1), 32);
		pixmap->surface->transparent = true;
		auto* pixels = static_cast<unsigned int*>(pixmap->surface->data);
		pixels[0] = 0xffff0000;
		pixels[1] = 0xff00ff00;
		return pixmap;
	};
	auto pixmap = makePixmap();
	const unsigned int red = 0xff0000, green = 0x00ff00;
	const int nearest = gPixmap::blitScale | gPixmap::blitAlphaBlend;
	const int linear = gPixmap::blitScale;
	const eRect first(820, 120, 32, 24), second(860, 120, 32, 24), third(900, 120, 32, 24),
		fourth(940, 120, 32, 24), fifth(980, 120, 32, 24), sixth(1020, 120, 32, 24);
	r.clip(STATUS);
	r.blit(pixmap, first, nearest);
	r.blit(pixmap, second, linear);
	r.blit(pixmap, third, linear);
	r.blit(pixmap, fourth, nearest);

	// A dispatched GL callback can change the filters on a managed texture.
	std::function<void()> changeFilter = [&] {
		glBindTexture(GL_TEXTURE_2D, pixmap->surface->gl_texture_id);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	};
	r.exec(gOpcode::invoke, [&](gOpcode& o) { o.parm.invoke = &changeFilter; });
	r.blit(pixmap, fifth, nearest);

	// Retire the object while its cached filter is nearest. A replacement
	// starts linear, including when the driver recycles the old name.
	pixmap = nullptr;
	auto replacement = makePixmap();
	r.blit(replacement, sixth, nearest);
	r.flush();

	const auto screen = r.screen();
	auto leftOfEdge = [&](const eRect& rect) { return screen.at(rect.center().x() - 1, rect.center().y()); };
	for (const auto& rect : {first, fourth, fifth, sixth}) {
		CHECK(leftOfEdge(rect) == red);
		CHECK(screen.at(rect.center().x(), rect.center().y()) == green);
	}
	const unsigned int mixed = leftOfEdge(second);
	CHECK((mixed & red) && (mixed & green));
	CHECK(leftOfEdge(third) == mixed);
}

#ifdef FRAMEFLOW_TEXT
void testClippedText(Renderer& r)
{
	const ePoint offset(32, 20);
	const eRect textArea(0, 0, 64, 44);
	const eRect first(3, 0, 22, 44);
	const eRect second(36, 0, 42, 44);
	const gRegion bands = gRegion(first) | gRegion(second);
	const char* label = "MMMMMMMM";
	auto checkPixels = [&](int width, int height, auto pixel) {
		int firstPixels = 0, secondPixels = 0;
		bool outsideClean = true;
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x) {
				if (pixel(x, y) == BACKGROUND)
					continue;
				const ePoint point(x - offset.x(), y - offset.y());
				if (first.contains(point))
					++firstPixels;
				else if (second.contains(point) && textArea.contains(point))
					++secondPixels;
				else
					outsideClean = false;
			}
		CHECK(firstPixels > 20);
		CHECK(secondPixels > 20);
		CHECK(outsideClean);
	};

	r.exec(gOpcode::setOffset, [&](gOpcode& o) { o.parm.setOffset = new gOpcode::para::psetOffset{offset, 0}; });
	r.exec(gOpcode::setClip, [&](gOpcode& o) { o.parm.clip = new gOpcode::para::psetClip{bands}; });
	r.font(s_content->font);
	r.text(textArea, label, TEXT);
	r.flush();
	const Screen screen = r.screen();
	checkPixels(115, 86, [&](int x, int y) { return screen.at(x, y); });

	const eSize size(88, 70);
	ePtr<gPixmap> target = new gPixmap(size, 32);
	auto row = [&](int y) {
		return reinterpret_cast<unsigned int*>(static_cast<unsigned char*>(target->surface->data) + y * target->surface->stride);
	};
	for (int y = 0; y < size.height(); ++y)
		std::fill_n(row(y), size.width(), 0xff000000 | BACKGROUND);
	gDC dc(target);
	dc.getClip() = bands;
	dc.getClip().moveBy(offset);
	eTextPara paragraph(textArea);
	paragraph.setFont(s_content->font);
	paragraph.renderString(label);
	paragraph.blit(dc, offset, rgb(BACKGROUND), rgb(TEXT));
	checkPixels(size.width(), size.height(), [&](int x, int y) { return row(y)[x] & 0xffffff; });
}

void testFontWrappers(Renderer&)
{
	auto& renderer = *fontRenderClass::getInstance();
	const char* file = "data/fonts/LiberationSans-Regular.ttf";
	const char* alias = "FrameFlowVariants";
	// Leave only the font the other tests registered, without forced glyphs.
	struct Restore
	{
		fontRenderClass& renderer;
		const char* file;
		~Restore()
		{
			eTextPara::clearForcedReplacementGlyphs();
			renderer.ClearFonts();
			renderer.AddFont(file, "Regular", 100);
		}
	} restore{renderer, file};
	CHECK(renderer.AddFont(file, alias, 125) == alias);
	ePtr<Font> regular, repeated, narrow, wideTab, remapped;
	CHECK(renderer.getFont(regular, alias, 24) == 0);
	CHECK(renderer.getFont(repeated, alias, 24) == 0);
	CHECK(renderer.getFont(narrow, alias, 24, -1, 12) == 0);
	CHECK(renderer.getFont(wideTab, alias, 24, 320) == 0);
	if (!regular || !repeated || !narrow || !wideTab)
		return;
	CHECK(regular.operator->() == repeated.operator->());
	CHECK(regular->font.width == 30 && regular->font.height == 30 && regular->tabwidth == 240);
	CHECK(narrow->font.width == 12 && narrow->font.height == 30 && narrow->tabwidth == 240);
	CHECK(wideTab->font.width == 30 && wideTab->tabwidth == 320);

	gFont normalSpec(alias, 24), narrowSpec(alias, 24);
	narrowSpec.pointWidth = 12;
	auto width = [](const gFont& font, int tabwidth, const char* text = "MM\tMM") {
		eTextPara paragraph(eRect(0, 0, 480, 60));
		paragraph.setFont(&font, tabwidth);
		paragraph.renderString(text);
		return paragraph.getBoundBox().width();
	};
	const int normalWidth = width(normalSpec, -1);
	CHECK(width(narrowSpec, -1) < normalWidth);
	CHECK(width(normalSpec, 320) > normalWidth);
	CHECK(width(normalSpec, -1) == normalWidth);

	const int kerned = width(normalSpec, -1, "AV");
	eTextPara::setReplacementFont(alias);
	eTextPara::forceReplacementGlyph('V');
	// A forced replacement still starts a new font run with the same alias.
	CHECK(width(normalSpec, -1, "AV") > kerned);
	eTextPara::setReplacementFont("");

	CHECK(renderer.AddFont(file, alias, 150, FT_LOAD_NO_HINTING) == alias);
	CHECK(renderer.getFont(remapped, alias, 24) == 0);
	CHECK(remapped && remapped->font.height == 36 && remapped->font.flags == FT_LOAD_NO_HINTING);
	renderer.ClearFonts();
	CHECK(renderer.getFont(repeated, alias, 24) == -1 && !repeated);
	CHECK(renderer.AddFont(file, alias, 100) == alias);
	CHECK(renderer.getFont(repeated, alias, 24) == 0);
	CHECK(repeated && repeated->font.height == 24);
}

// A label keeps its laid-out paragraph across a skin change, which registers
// the alias again or clears all fonts. Blitting it again must still use the
// registration it was laid out with.
void testFontRegistrationLifetime(Renderer&)
{
	auto& renderer = *fontRenderClass::getInstance();
	const char* file = "data/fonts/LiberationSans-Regular.ttf";
	const char* alias = "FrameFlowLifetime";
	struct Restore
	{
		fontRenderClass& renderer;
		const char* file;
		~Restore()
		{
			renderer.ClearFonts();
			renderer.AddFont(file, "Regular", 100);
		}
	} restore{renderer, file};
	CHECK(renderer.AddFont(file, alias, 100) == alias);

	const eSize size(160, 48);
	auto draw = [&](eTextPara& paragraph) {
		ePtr<gPixmap> target = new gPixmap(size, 32);
		std::vector<unsigned int> pixels;
		for (int y = 0; y < size.height(); ++y) {
			auto* row = reinterpret_cast<unsigned int*>(static_cast<unsigned char*>(target->surface->data) + y * target->surface->stride);
			std::fill_n(row, size.width(), 0xff000000 | BACKGROUND);
		}
		gDC dc(target);
		dc.getClip() = gRegion(eRect(ePoint(0, 0), size));
		paragraph.blit(dc, ePoint(0, 0), rgb(BACKGROUND), rgb(TEXT));
		for (int y = 0; y < size.height(); ++y) {
			auto* row = reinterpret_cast<unsigned int*>(static_cast<unsigned char*>(target->surface->data) + y * target->surface->stride);
			for (int x = 0; x < size.width(); ++x)
				pixels.push_back(row[x] & 0xffffff);
		}
		return pixels;
	};
	// Lays out and draws text in the current registration, which refills
	// the FreeType caches and the heap the old registration used.
	auto churn = [&](const char* face, int pointSize) {
		gFont spec(face, pointSize);
		ePtr<eTextPara> other = new eTextPara(eRect(ePoint(0, 0), size));
		other->setFont(&spec);
		other->renderString("Wg");
		return draw(*other);
	};

	gFont spec(alias, 28);
	ePtr<eTextPara> label = new eTextPara(eRect(ePoint(0, 0), size));
	label->setFont(&spec);
	label->renderString("MAW");
	const auto expected = draw(*label);
	CHECK(std::count(expected.begin(), expected.end(), BACKGROUND) < int(expected.size()) - 50);

	CHECK(renderer.AddFont(file, alias, 150) == alias);
	const auto rescaled = churn(alias, 28);
	CHECK(draw(*label) == expected);
	CHECK(churn(alias, 28) == rescaled);

	renderer.ClearFonts();
	CHECK(renderer.AddFont(file, "Regular", 100) == "Regular");
	churn("Regular", 40);
	CHECK(draw(*label) == expected);

	// Releasing the last paragraph frees the old registrations.
	label = nullptr;
	CHECK(renderer.AddFont(file, alias, 100) == alias);
	CHECK(churn(alias, 28) != rescaled);
}
#endif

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

// Translucent rounded rectangles with the OSD scaled by a fractional factor.
// Each pixel is drawn once: where a corner meets a band no pixel may be
// clearly redder than the fill, as one blended twice would be (0xc7 for 0x8f).
// The corner and band shaders may round the same blend one level apart.
void testScaledRoundedCoverage(Renderer& r)
{
	const eRect rects[] = {eRect(101, 57, 333, 211), eRect(513, 77, 201, 99), eRect(200, 400, 101, 61), eRect(731, 301, 287, 133)};
	const int radii[] = {17, 9, 30, 50};
	const gRGB translucent(0xff, 0, 0, 127);
	for (const eRect& osd : {eRect(0, 0, W, H), eRect(0, 0, W * 2 / 3, H * 2 / 3), eRect(0, 0, W * 3 / 4, H * 3 / 4)}) {
		CHECK(r.dc().setOSDPosition(osd.x(), osd.y(), osd.width(), osd.height()));
		r.settle();
		r.clip(eRect(0, 0, W, H));
		r.fill(eRect(0, 0, W, H), BACKGROUND);
		for (int i = 0; i < 4; ++i) {
			r.radius(radii[i]);
			r.exec(gOpcode::setBackgroundColorRGB, [&](gOpcode& o) { o.parm.setColorRGB = new gOpcode::para::psetColorRGB{translucent}; });
			r.exec(gOpcode::rectangle, [&](gOpcode& o) { o.parm.rectangle = new gOpcode::para::prectangle{rects[i], true}; });
		}
		r.flush();
		const Screen screen = r.screen();
		const ePoint centre = mapped(osd, rects[0].center());
		const unsigned int fill = screen.at(centre.x(), centre.y());
		int brighter = 0;
		for (unsigned int pixel : screen.pixels)
			if ((pixel >> 16) > (fill >> 16) + 8)
				++brighter;
		if (brighter)
			std::fprintf(stderr, "  OSD %dx%d: %d pixels redder than the fill %06x\n", osd.width(), osd.height(), brighter, fill);
		CHECK(brighter == 0);
		for (int i = 0; i < 4; ++i) {
			const ePoint inside = mapped(osd, rects[i].center());
			const unsigned int at = screen.at(inside.x(), inside.y());
			CHECK(std::abs(int(at >> 16) - int(fill >> 16)) <= 1 && (at & 0xffff) == (fill & 0xffff));
		}
	}
	CHECK(r.dc().setOSDPosition(0, 0, W, H));
	r.settle();
}

// Pill shapes: an odd side with the radius at least half of it, where the
// corner squares would share the middle row or column. Each pixel is drawn
// once, blended (source-over) or replaced (legacy fills).
void testOverlappingRoundedCorners(Renderer& r)
{
	const eRect rects[] = {eRect(400, 600, 81, 41), eRect(600, 500, 41, 81), eRect(800, 500, 41, 41), eRect(900, 500, 61, 21)};
	const int radii[] = {40, 40, 30, 15};
	const int edges[] = {15, 15, 15, 5};
	for (bool useNew : {true, false}) {
		r.clip(eRect(0, 0, W, H));
		r.fill(eRect(0, 0, W, H), BACKGROUND);
		for (int i = 0; i < 4; ++i) {
			r.exec(gOpcode::setRadius, [&](gOpcode& o) { o.parm.radius = new gOpcode::para::pradius{radii[i], edges[i]}; });
			r.exec(gOpcode::setBackgroundColorRGB, [&](gOpcode& o) { o.parm.setColorRGB = new gOpcode::para::psetColorRGB{gRGB(0x60, 0, 0, 127)}; });
			r.exec(gOpcode::rectangle, [&](gOpcode& o) { o.parm.rectangle = new gOpcode::para::prectangle{rects[i], useNew}; });
		}
		r.flush();
		const Screen screen = r.screen();
		// Blended once over the background the fill stays below 0x48 red, and a
		// replaced pixel is 0x60; drawn twice they reach 0x50 and 0xc0.
		const unsigned int limit = useNew ? 0x4c : 0x68;
		int doubled = 0;
		for (const eRect& rect : rects)
			for (int y = rect.top(); y < rect.bottom(); ++y)
				for (int x = rect.left(); x < rect.right(); ++x)
					if ((screen.at(x, y) >> 16) > limit)
						++doubled;
		if (doubled)
			std::fprintf(stderr, "  %s: %d pixels drawn twice\n", useNew ? "source-over" : "replace", doubled);
		CHECK(doubled == 0);
		for (const eRect& rect : rects)
			CHECK((screen.at(rect.center().x(), rect.center().y()) >> 16) > 0x30);
	}
	r.radius(0);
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

#ifdef HAVE_LIBSDL
// Scene content with gradients, borders, alpha, odd sizes and text.
void paintVaried(Renderer& r)
{
	r.clip(eRect(0, 0, W, H));
	r.fill(eRect(0, 0, W, H), BACKGROUND);
	r.rectangle(eRect(101, 57, 333, 211), BAR, 17, {rgb(BAR), rgb(0x0000ff)}, 3);
	r.rectangle(eRect(513, 77, 201, 99), ROW, 9);
	r.rectangle(eRect(731, 41, 287, 133), ROW, 0, {rgb(0x10ff20), rgb(0x2010ff), rgb(0xffff00)});
	r.exec(gOpcode::setGradient, [&](gOpcode& o) { o.parm.gradient = new gOpcode::para::pgradient{{rgb(0xff00ff), rgb(0x00ffff)}, 2, false, 0}; });
	r.radius(0);
	r.background(0x123456);
	r.exec(gOpcode::rectangle, [&](gOpcode& o) { o.parm.rectangle = new gOpcode::para::prectangle{eRect(1041, 211, 211, 377), true}; });
	for (int i = 0; i < 7; ++i)
		r.blit(s_content->icon, eRect(103 + i * 47, 301 + (i & 1) * 3, 40, 40), gPixmap::blitAlphaBlend);
	r.blit(s_content->picture, eRect(777, 333, 251, 141), gPixmap::blitScale, 8);
	r.blit(s_content->picture, eRect(607, 489, 97, 61), gPixmap::blitScale | gPixmap::blitAlphaBlend);
	r.exec(gOpcode::setForegroundColorRGB, [&](gOpcode& o) { o.parm.setColorRGB = new gOpcode::para::psetColorRGB{gRGB(0x40, 0x80, 0xc0, 0x80)}; });
	r.exec(gOpcode::fill, [&](gOpcode& o) { o.parm.fill = new gOpcode::para::pfillRect{eRect(900, 500, 123, 77)}; });
	r.fill(eRect(0, H - 1, W, 1), 0xfedcba);
	r.fill(eRect(W - 1, 0, 1, H), 0xabcdef);
	r.fill(eRect(0, 0, 1, 1), 0x010203);
#ifdef FRAMEFLOW_TEXT
	if (textReady()) {
		r.font(s_content->font);
		r.text(eRect(117, 401, 513, 41), "Tatort: Der Tod ist unser ganzes Leben", TEXT);
		r.text(eRect(119, 449, 377, 37), "Formel 1: Großer Preis von Österreich", 0xffcc00, LEFT, 2);
		r.text(eRect(733, 601, 411, 43), "الجزيرة الإخبارية", TEXT, RIGHT);
	}
#endif
}

PresentCapture presentVaried(Renderer& r)
{
	s_present = PresentCapture();
	s_present.gles3 = r.dc().getGLESVersion() >= 3;
	s_present.armed = true;
	paintVaried(r);
	r.flush();
	s_present.armed = false;
	return s_present;
}

// Window pixels (bottom-up) that differ from the scene moved by (ox, oy); outside the scene the window must be clear.
long presentDiffs(const PresentCapture& c, int ox, int oy)
{
	static const unsigned char clear[4] = {};
	long diffs = 0;
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x) {
			const int sx = x - ox, sy = y - oy;
			const bool inside = sx >= 0 && sy >= 0 && sx < W && sy < H;
			diffs += std::memcmp(&c.window[(y * W + x) * 4], inside ? &c.scene[(sy * W + sx) * 4] : clear, 4) != 0;
		}
	return diffs;
}

void testScenePresentIsExact(Renderer& r)
{
	const int offsets[][2] = {{0, 0}, {37, 23}, {-41, -17}, {5, -3}, {-1, 1}, {W / 2, H / 3}};
	for (const auto& offset : offsets) {
		CHECK(r.dc().setOSDPosition(offset[0], offset[1], W, H));
		const PresentCapture c = presentVaried(r);
		CHECK(c.swaps >= 1 && c.complete);
		if (!c.swaps)
			continue;
		// The window is bottom-up, the OSD position top-down.
		const long diffs = presentDiffs(c, offset[0], -offset[1]);
		if (diffs)
			std::fprintf(stderr, "  OSD at %d,%d: %ld window pixels differ from the scene\n", offset[0], offset[1], diffs);
		CHECK(diffs == 0);
	}
	CHECK(r.dc().setOSDPosition(0, 0, W, H));
}

// A GL callback can leave every vertex attribute array of the default vertex
// array enabled on a buffer far too small for any draw. The shaders' own
// vertex arrays stay untouched; the present must not depend on that state.
void testPresentIgnoresStrayAttributes(Renderer& r)
{
	const PresentCapture clean = presentVaried(r);
	const bool gles3 = r.dc().getGLESVersion() >= 3;
	GLuint buffer = 0;
	GLint vertexArray = 0, enabled[8] = {};
	auto onDefaultVertexArray = [&](const std::function<void()>& change) {
		if (gles3) {
			glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
			glBindVertexArray(0);
		}
		change();
		if (gles3)
			glBindVertexArray(vertexArray);
	};
	std::function<void()> stray = [&] {
		onDefaultVertexArray([&] {
			GLint arrayBuffer = 0;
			glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
			glGenBuffers(1, &buffer);
			const float tiny[4] = {};
			glBindBuffer(GL_ARRAY_BUFFER, buffer);
			glBufferData(GL_ARRAY_BUFFER, sizeof(tiny), tiny, GL_STATIC_DRAW);
			for (GLuint i = 0; i < 8; ++i) {
				glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &enabled[i]);
				glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, 64, nullptr);
				glEnableVertexAttribArray(i);
			}
			glBindBuffer(GL_ARRAY_BUFFER, arrayBuffer);
		});
	};
	std::function<void()> restore = [&] {
		onDefaultVertexArray([&] {
			for (GLuint i = 0; i < 8; ++i)
				if (!enabled[i])
					glDisableVertexAttribArray(i);
			glDeleteBuffers(1, &buffer);
		});
	};
	r.exec(gOpcode::invoke, [&](gOpcode& o) { o.parm.invoke = &stray; });
	const PresentCapture strayed = presentVaried(r);
	r.exec(gOpcode::invoke, [&](gOpcode& o) { o.parm.invoke = &restore; });
	r.flush();
	CHECK(clean.swaps >= 1 && strayed.swaps >= 1);
	CHECK(strayed.window == clean.window);
	CHECK(presentDiffs(strayed, 0, 0) == 0);
}
#endif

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
#ifdef GEGLDC_CHECK_STATE
	if (gEGLDC::s_tracked_state_mismatches) {
		std::fprintf(stderr, "FAIL %s: tracked GL state diverged %u times\n", name, gEGLDC::s_tracked_state_mismatches);
		gEGLDC::s_tracked_state_mismatches = 0;
		++s_failures;
	}
#endif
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

#if defined(FRAMEFLOW_PROFILE) || defined(FRAMEFLOW_TIME)
// Warm steady-state scenarios. PROFILE wraps each measured unit in a KHR_debug
// group named "<scenario> <n>" so the GL trace can be split the same way, and
// counts heap allocations per unit. TIME measures the CPU time of the calling
// thread per unit. llvmpipe rasterizes on its own threads (LP_NUM_THREADS),
// so this is gEGLDC, gDC, text layout and the GL driver front end, without
// pixel filling. GL work is finished before each unit.
using DebugGroupPush = void (*)(GLenum, GLuint, GLsizei, const char*);
using DebugGroupPop = void (*)();
DebugGroupPush s_push;
DebugGroupPop s_pop;

struct Scenario {
	const char* name;
	unsigned long units = 0, count = 0, bytes = 0, maxCount = 0;
	std::vector<double> us;
};
std::vector<Scenario> s_scenarios;
FILE* s_sites;

#ifdef FRAMEFLOW_TIME
double threadUs()
{
	timespec ts;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
	return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}
template <typename F> void measure(Scenario& scenario, F&& unit)
{
	glFinish();
	const double start = threadUs();
	unit();
	scenario.us.push_back(threadUs() - start);
	++scenario.units;
}
void dumpSites(const char*) {}
const int s_repeat = 3;
#else
const int s_repeat = 1;
template <typename F> void measure(Scenario& scenario, F&& unit)
{
	const std::string label = std::string(scenario.name) + " " + std::to_string(scenario.units);
	if (s_push)
		s_push(0x824A /* GL_DEBUG_SOURCE_APPLICATION */, 1, -1, label.c_str());
	const unsigned long count = profile::count, bytes = profile::bytes;
	profile::active = true;
	unit();
	profile::active = false;
	if (s_pop)
		s_pop();
	++scenario.units;
	scenario.count += profile::count - count;
	scenario.bytes += profile::bytes - bytes;
	scenario.maxCount = std::max(scenario.maxCount, profile::count - count);
}

void dumpSites(const char* scenario)
{
	for (size_t i = 0; i < profile::siteCount; ++i) {
		const auto& site = profile::sites[i];
		std::fprintf(s_sites, "%s\t%lu\t%lu", scenario, site.count, site.bytes);
		for (void* pc : site.stack)
			if (pc)
				std::fprintf(s_sites, "\t0x%lx", (unsigned long)((uintptr_t)pc - profile::exeBase - 1));
		std::fprintf(s_sites, "\n");
	}
	profile::siteCount = 0;
}
#endif

// Runs a scenario: warmup units first, then measured ones.
template <typename F> void scenario(const char* name, int warmup, int measured, F&& unit)
{
	// FRAMEFLOW_SCENARIO=<text> runs only the scenarios whose name contains it.
	const char* only = getenv("FRAMEFLOW_SCENARIO");
	if (only && !std::strstr(name, only))
		return;
	s_scenarios.push_back({name});
	Scenario& current = s_scenarios.back();
	for (int i = 0; i < warmup; ++i)
		unit([](auto&& f) { f(); });
	for (int i = 0; i < measured * s_repeat; ++i)
		unit([&](auto&& f) { measure(current, f); });
	dumpSites(name);
}

#ifdef FRAMEFLOW_TEXT
// Each text scene also runs without its text ("-notext") and as layout only
// ("-layout", no GL), so a scene's text cost and its layout share can be
// read off. Units cycle through the data as a viewer would: every zap,
// page or event brings new text; reshow and move repaint unchanged text.
void textScenarios(Renderer& r)
{
	const TextWorkloads& t = textWorkloads();
	static std::vector<std::string> names;
	names.reserve(64);
	auto scene = [&](const std::string& name, const std::vector<Labels>& set, auto paint) {
		const char* const suffixes[] = {"", "-notext", "-layout"};
		for (int mode = 0; mode < 3; ++mode) {
			names.push_back(name + suffixes[mode]);
			size_t i = 0;
			scenario(names.back().c_str(), 6, 50, [&](auto&& m) {
				const Labels& l = set[i++ % set.size()];
				if (mode == 2)
					m([&] { layoutLabels(l); });
				else
					m([&] { paint(l, mode == 0); r.flush(); });
			});
		}
	};
	const std::vector<Labels> sameInfobar = {t.infobar[0]};
	scene("infobar-zap", t.infobar, [&](const Labels& l, bool text) { paintInfobar(r, l, text); });
	scene("infobar-reshow", sameInfobar, [&](const Labels& l, bool text) { paintInfobar(r, l, text); });
	scene("channellist-page", t.channelPages, [&](const Labels& l, bool text) { paintChannelPage(r, l, text); });
	// A selection move repaints the old and the new row; the text is unchanged.
	std::vector<Labels> moves;
	for (int i = 0; i < CHANNEL_ROWS; ++i)
		moves.push_back(t.channelRows[0][i]);
	int selected = 0;
	scene("channellist-move", moves, [&](const Labels& l, bool text) {
		const int from = selected, to = (selected + 1) % CHANNEL_ROWS;
		paintChannelRow(r, t.channelRows[0][from], from, false, text);
		paintChannelRow(r, l, to, true, text);
		selected = to;
	});
	scene("epglist-page", t.epgPages, [&](const Labels& l, bool text) { paintScreenLabels(r, l, EPGLIST, text); });
	scene("epg-description", t.descriptions, [&](const Labels& l, bool text) { paintScreenLabels(r, l, EPGLIST, text); });
	scene("arabic-list-page", t.arabicPages, [&](const Labels& l, bool text) { paintChannelPage(r, l, text); });
}
#endif

void profileScenarios(Renderer& r)
{
	r.settle();
	r.paintScreen(0);
	r.flush();
	// No deadline: a wakeup must do nothing.
	scenario("idle-wakeup", 5, 50, [&](auto&& m) { m([&] { r.frameAt(s_now_us + 16000); }); });
	scenario("static-full-repaint", 5, 50, [&](auto&& m) { m([&] { r.paintScreen(0); r.flush(); }); });
	scenario("static-list-repaint", 5, 50, [&](auto&& m) { m([&] { r.paintList(0); r.flush(); }); });
	scenario("rounded-list-repaint", 5, 50, [&](auto&& m) { m([&] { paintRoundedList(r, 0); r.flush(); }); });
	scenario("blit-list-repaint", 5, 50, [&](auto&& m) { m([&] { paintIconList(r, 0); r.flush(); }); });
#ifdef FRAMEFLOW_TEXT
	if (textReady())
		scenario("text-list-repaint", 5, 50, [&](auto&& m) { m([&] { paintTextList(r, 0); r.flush(); }); });
	if (textReady())
		textScenarios(r);
#endif
	// One gesture over three rows, down and back; every animation frame.
	int at = 0;
	scenario("glide-frame", 4, 12, [&](auto&& m) {
		const int to = at ? 0 : 3;
		selectRow(r, at, to);
		at = to;
		while (r.animating())
			m([&] { r.frameAt(s_now_us + 16000); });
	});
	// Key repeat: one row per press every two frames, as a held key at
	// about 30 Hz against a 60 Hz output, sweeping down and up.
	int row_at = 0, step = 1;
	auto press = [&](auto&& m, bool measurePaint) {
		if (row_at + step < 0 || row_at + step >= LIST.height() / ROW_HEIGHT)
			step = -step;
		const int from = row_at;
		row_at += step;
		if (measurePaint)
			m([&] { selectRow(r, from, row_at); });
		else
			selectRow(r, from, row_at);
		for (int i = 0; i < 2; ++i)
			if (!measurePaint)
				m([&] { r.frameAt(s_now_us + 16000); });
			else
				r.frameAt(s_now_us + 16000);
	};
	scenario("repeat-paint-cycle", 10, 60, [&](auto&& m) { press(m, true); });
	scenario("repeat-frame", 10, 60, [&](auto&& m) { press(m, false); });
	r.settle();
#ifdef HAVE_LIBSDL
	r.paintScreen(0);
	r.flush();
	bool second = false;
	scenario("window-fade-frame", 2, 6, [&](auto&& m) {
		showWindow(r, second ? WINDOW_B : WINDOW_A, second ? BLUE : GREEN);
		second = !second;
		while (r.animating())
			m([&] { r.frameAt(s_now_us + 16000); });
		r.paintScreen(0);
		r.flush();
	});
#endif
	r.settle();
}

int runProfile(Renderer& r, const char* sitesPath)
{
	s_push = (DebugGroupPush)eglGetProcAddress("glPushDebugGroupKHR");
	s_pop = (DebugGroupPop)eglGetProcAddress("glPopDebugGroupKHR");
	s_sites = std::fopen(sitesPath, "w");
	if (!s_sites)
		return 1;
	s_scenarios.reserve(64);
	profileScenarios(r);
	std::fclose(s_sites);
#ifdef FRAMEFLOW_TIME
	// scenario, units, median and 90th percentile CPU microseconds per unit
	for (auto& s : s_scenarios) {
		std::sort(s.us.begin(), s.us.end());
		if (!s.us.empty())
			std::printf("time\t%s\t%lu\t%.1f\t%.1f\n", s.name, s.units, s.us[s.us.size() / 2], s.us[s.us.size() * 9 / 10]);
	}
	return 0;
#endif
	std::printf("%-22s %6s %10s %10s %8s\n", "scenario", "units", "allocs/u", "bytes/u", "max");
	for (const auto& s : s_scenarios)
		std::printf("%-22s %6lu %10.2f %10.1f %8lu\n", s.name, s.units, s.units ? (double)s.count / s.units : 0.0,
			s.units ? (double)s.bytes / s.units : 0.0, s.maxCount);
	return 0;
}
#endif

} // namespace

int main(int argc, char** argv)
{
	// The event renderer with default FrameFlow options, whatever the
	// caller's environment says.
	setenv("E2EGL_EVENT_ANIMATION", "1", 1);
	setenv("E2EGL_ANIMATION_DAMAGE", "1", 1);
	for (const char* option : {"E2EGL_FRAMEFLOW_DAMAGE", "E2EGL_FRAMEFLOW_RETAIN", "E2EGL_FRAMEFLOW_MHZ", "E2EGL_FRAMEFLOW_GPU"})
		unsetenv(option);
	gEGLDCSetAnimationListbox(1);
#ifdef FRAMEFLOW_PROFILE
	profile::init();
#endif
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
	// Name the GL driver: software runs and GPU runs time very differently.
	std::fprintf(stderr, "GL renderer: %s\n", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
#ifdef FRAMEFLOW_TEXT
	// Fonts from the checkout; the renderer test only needs one face.
	new fontRenderClass;
	fontRenderClass::getInstance()->AddFont("data/fonts/LiberationSans-Regular.ttf", "Regular", 100);
#endif
	Content content;
	s_content = &content;
	std::printf("renderer path: %s, GLES%d\n", expectScene ? "scene framebuffer" : "preserved-swap damage", r.dc().getGLESVersion());
	if (getenv("FRAMEFLOW_FORCE_GLES2") && r.dc().getGLESVersion() != 2) {
		std::fprintf(stderr, "renderer did not fall back to GLES2\n");
		return 1;
	}
#if defined(FRAMEFLOW_PROFILE) || defined(FRAMEFLOW_TIME)
	if (argc > 2 && std::string(argv[1]) == "--profile")
		return runProfile(r, argv[2]);
#else
	(void)argc;
	(void)argv;
#endif
	run("static paint is presented", r, testStaticPaint);
	run("rounded rectangles, blits and text are presented", r, testContentPaint);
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
	run("translucent rounded corners are drawn once on a scaled OSD", r, testScaledRoundedCoverage);
	run("pill-shaped rounded rectangles draw each pixel once", r, testOverlappingRoundedCorners);
	run("offset multi-rectangle clip preserves scaled blit bands", r, testClippedPaint);
#ifdef FRAMEFLOW_TEXT
	run("offset multi-rectangle text clip on GLES and software", r, testClippedText);
	run("font wrappers preserve size, width, tabs and registration", r, testFontWrappers);
	run("laid-out text survives font registration changes", r, testFontRegistrationLifetime);
#endif
	run("blits preserve filtering across draws, GL callbacks and texture replacement", r, testBlitTextureFiltering);
#ifdef FRAMEFLOW_TEXT
	run("TV text scenes are presented", r, testTvText);
	run("glyphs keep their own atlas image per face, size and border", r, testGlyphAtlasKeys);
	run("bordered glyphs share cached bitmaps safely", r, testBorderedGlyphCache);
	run("ellipsis keeps the longest fitting prefix and draws it", r, testEllipsis);
#endif
#ifdef HAVE_LIBSDL
	run("scene present is a texel-exact copy at every OSD offset", r, testScenePresentIsExact);
	run("scene present ignores stray vertex attribute arrays", r, testPresentIgnoresStrayAttributes);
#endif
	return s_failures ? 1 : 0;
}
