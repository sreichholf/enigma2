#!/bin/sh
# From the repository root, with the usual native development headers installed.
set -eu
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
if [ -z "${CXXFLAGS:-}" ]; then
	CXXFLAGS="$(pkg-config --cflags sigc++-2.0 freetype2) $(python3-config --includes)"
fi
compile() {
	${CXX:-c++} $CPPFLAGS $CXXFLAGS -std=gnu++20 -I. -Ilib -Iinclude -include stdint.h -include math.h \
		-O2 -ffunction-sections -fdata-sections -Wl,--gc-sections "$@"
}
CPPFLAGS=${CPPFLAGS:-}
compile -DHAVE_EGL -DENABLE_GLES_TESTLAB tests/frameflow/capture.cpp lib/gdi/grendertest.cpp -o "$build/capture"
"$build/capture" > "$build/result.json"
PYTHONPATH=lib/python/Plugins/Extensions/GlesTestLab python3 -B tests/frameflow/check_capture.py < "$build/result.json"
compile tests/frameflow/region.cpp lib/gdi/region.cpp lib/gdi/erect.cpp -o "$build/region"
"$build/region"
compile -DHAVE_EGL -DENABLE_GLES_TESTLAB tests/frameflow/selection.cpp lib/gdi/egl/gselectiongesture.cpp \
	lib/gdi/egl/gselectionanimation.cpp lib/gdi/erect.cpp -o "$build/selection"
"$build/selection"
compile tests/frameflow/clock.cpp -o "$build/clock"
"$build/clock"
if [ "${GLES_CHECK:-0}" = 1 ]; then
	compile -DHAVE_EGL -DHAVE_GLES3 tests/frameflow/gles.cpp lib/gdi/egl/gles_version.cpp \
		lib/gdi/egl/shader/gshader.cpp lib/gdi/egl/shader/gadvanced_shader.cpp \
		lib/gdi/egl/shader/gtexture_shader.cpp -lEGL -lGLESv2 -o "$build/gles"
	MESA_SHADER_CACHE_DIR="$build" EGL_PLATFORM=surfaceless "$build/gles"
fi
