// The scene-framebuffer variant borrows HAVE_LIBSDL to select that path but
// always passes its own X11 window provider. Kept apart from the other stubs:
// SDL's X11 headers declare a Font type that clashes with enigma2's.
#ifdef HAVE_LIBSDL
#include <lib/gdi/egl/platform/sdl/sdl_window_provider.h>
#include <cstdio>
#include <cstdlib>

#define UNREACHABLE(what) do { std::fprintf(stderr, "renderer test reached stub: %s\n", what); std::abort(); } while (0)

SdlWindowProvider::SdlWindowProvider() { UNREACHABLE("SdlWindowProvider"); }
SdlWindowProvider::~SdlWindowProvider() {}
bool SdlWindowProvider::init(int, int) { UNREACHABLE("SdlWindowProvider::init"); }
EGLNativeDisplayType SdlWindowProvider::getNativeDisplay() { UNREACHABLE("SdlWindowProvider::getNativeDisplay"); }
EGLNativeWindowType SdlWindowProvider::getNativeWindow() { UNREACHABLE("SdlWindowProvider::getNativeWindow"); }
void SdlWindowProvider::cleanup() {}
#endif
