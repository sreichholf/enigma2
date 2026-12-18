#!/bin/sh
# From the repository root, with the usual native development headers installed.
set -eu
build=$(mktemp -d)
xvfb=
trap '[ -z "$xvfb" ] || kill "$xvfb" 2>/dev/null; rm -rf "$build"' EXIT
if [ -z "${CXXFLAGS:-}" ]; then
	CXXFLAGS="$(pkg-config --cflags sigc++-2.0 freetype2) $(python3-config --includes)"
fi
compile() {
	${CXX:-c++} $CPPFLAGS $CXXFLAGS -std=gnu++20 -UNDEBUG -I. -Ilib -Iinclude -include stdint.h -include math.h \
		-O2 -ffunction-sections -fdata-sections -Wl,--gc-sections "$@"
}
CPPFLAGS=${CPPFLAGS:-}
if [ "${BUILD_CHECK:-0}" = 1 ]; then
	# grc.h undefines SYNC_PAINT even with -D. Use an isolated include
	# overlay for this diagnostic build, leaving the checkout untouched.
	mkdir -p "$build/sync/lib/gdi"
	sed 's/^#undef SYNC_PAINT$/#define SYNC_PAINT/' lib/gdi/grc.h > "$build/sync/lib/gdi/grc.h"
	grep -q '^#define SYNC_PAINT$' "$build/sync/lib/gdi/grc.h"
	check() {
		echo "Checking $*"
		${CXX:-c++} "$@" $CPPFLAGS $CXXFLAGS -I. -Ilib -Iinclude -std=gnu++20 \
			-include stdint.h -include math.h -include climits -fsyntax-only
	}
	shared="lib/gdi/grc.cpp lib/gdi/region.cpp lib/gdi/gpixmap.cpp lib/gdi/accel.cpp lib/gui/elistbox.cpp lib/gui/ewidget.cpp"
	egl="lib/gdi/egl/gegldc.cpp lib/gdi/egl/gselectiongesture.cpp lib/gdi/egl/gselectionanimation.cpp lib/gdi/egl/ganimationeffects.cpp"
	shaders="lib/gdi/egl/shader/gshader.cpp lib/gdi/egl/shader/gtexture_shader.cpp lib/gdi/egl/shader/gadvanced_shader.cpp"
	check $shared
	check -DHAVE_HISILICON_ACCEL $shared
	check -I"$build/sync" $shared
	check -DHAVE_EGL $shared $egl $shaders
	check -DHAVE_EGL -DHAVE_GLES3 -DENABLE_GLES_TESTLAB -DGEGLDC_CHECK_STATE $shared $egl $shaders lib/gdi/grendertest.cpp
	check -I"$build/sync" -DHAVE_EGL $shared $egl
fi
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
# The real gEGLDC on Mesa in an X11 window on a private Xvfb display, once
# on the preserved-swap damage path and once (HAVE_LIBSDL) on the scene
# framebuffer path. Needs Xvfb and X11 and SDL2 development headers.
renderer="lib/gdi/egl/gegldc.cpp lib/gdi/egl/gselectiongesture.cpp lib/gdi/egl/gselectionanimation.cpp
	lib/gdi/egl/ganimationeffects.cpp lib/gdi/egl/ganimationstyles.cpp lib/gdi/egl/gles_version.cpp
	lib/gdi/egl/gtexture_manager.cpp lib/gdi/egl/egl_config.cpp lib/gdi/egl/shader/gshader.cpp
	lib/gdi/egl/shader/gtexture_shader.cpp lib/gdi/egl/shader/gadvanced_shader.cpp
	lib/gdi/egl/shader/gtext_shader.cpp lib/gdi/grc.cpp lib/gdi/gpixmap.cpp lib/gdi/drawing.cpp
	lib/gdi/compositing.cpp lib/gdi/region.cpp lib/gdi/erect.cpp lib/gdi/gmaindc.cpp lib/gdi/spinner.cpp
	lib/gdi/gfont_atlas.cpp lib/base/init.cpp tests/frameflow/renderer_stubs.cpp
	tests/frameflow/renderer_sdl_stubs.cpp tests/frameflow/renderer.cpp"
# Text goes through the real layout code when its libraries are installed.
text=
if pkg-config --exists harfbuzz fribidi; then
	renderer="$renderer lib/gdi/font.cpp lib/gdi/font_arabic.cpp lib/gdi/gfont.cpp"
	text="-DFRAMEFLOW_TEXT $(pkg-config --cflags --libs harfbuzz fribidi)"
fi
render() {
	out=$1
	shift
	# The tests drive the animation clock, so rename the real one.
	compile -w -DHAVE_EGL -DHAVE_GLES3 "$@" -c lib/gdi/ganimation.cpp \
		-DgAnimationNowUs=gAnimationRealNowUs -o "$out.clock.o"
	# DEBUG keeps eDebug; FRAMEFLOW_VERBOSE=1 prints the renderer log.
	compile -w -include climits -DDEBUG -DHAVE_EGL -DHAVE_GLES3 $(pkg-config --cflags x11) "$@" $renderer "$out.clock.o" \
		$text -o "$out" -ldl -lEGL -lGLESv2 -lX11 $(pkg-config --libs sigc++-2.0 freetype2) -lpthread
}
# FRAMEFLOW_DISPLAY=:0 runs the renderer stages on that X display and its
# GPU driver instead of a private Xvfb with Mesa's software rasterizer.
software=1
[ -z "${FRAMEFLOW_DISPLAY:-}" ] || software=0
startXvfb() {
	if [ -n "${FRAMEFLOW_DISPLAY:-}" ]; then
		echo "${FRAMEFLOW_DISPLAY#:}" > "$build/display"
		return 0
	fi
	[ -z "$xvfb" ] || return 0
	Xvfb -displayfd 3 -screen 0 1280x720x24 -nolisten tcp 3>"$build/display" 2>/dev/null &
	xvfb=$!
	for i in $(seq 50); do [ -s "$build/display" ] && break; sleep 0.1; done
	[ -s "$build/display" ] || { echo "Xvfb did not start" >&2; exit 1; }
}
if [ "${RENDER_CHECK:-0}" = 1 ]; then
	# The tests compare gEGLDC's tracked GL state with GL; PROFILE leaves the queries out.
	render "$build/renderer-preserved" -DGEGLDC_CHECK_STATE &
	preserved=$!
	render "$build/renderer-scene" -DGEGLDC_CHECK_STATE -DHAVE_LIBSDL $(pkg-config --cflags sdl2)
	wait "$preserved"
	startXvfb
	# The scene path runs once more on the GLES2 fallback context.
	for variant in preserved scene scene-gles2; do
		gles2=
		[ "$variant" = scene-gles2 ] && gles2=FRAMEFLOW_FORCE_GLES2=1
		# Mesa warns that Xvfb has no DRI3; keep everything else.
		status=0
		# Each test also arms its own 60 s watchdog.
		env $gles2 DISPLAY=":$(cat "$build/display")" LIBGL_ALWAYS_SOFTWARE=$software MESA_SHADER_CACHE_DIR="$build" \
			timeout 600 "$build/renderer-${variant%-gles2}" 2>"$build/stderr" || status=$?
		grep -v "DRI3" "$build/stderr" >&2 || true
		[ "$status" = 0 ]
	done
fi
if [ "${PROFILE:-0}" = 1 ]; then
	# Heap allocations and GL calls per warm steady-state unit (paint cycle,
	# animation frame, idle wakeup) on both paths. GL calls need apitrace;
	# without it only allocations are reported. PROFILE_DIR keeps the traces.
	profile=${PROFILE_DIR:-$build}
	mkdir -p "$profile"
	render "$profile/profile-preserved" -g -DFRAMEFLOW_PROFILE &
	preserved=$!
	render "$profile/profile-scene" -g -DFRAMEFLOW_PROFILE -DHAVE_LIBSDL $(pkg-config --cflags sdl2)
	wait "$preserved"
	startXvfb
	for variant in preserved scene; do
		echo "== $variant"
		run="$profile/profile-$variant --profile $profile/sites-$variant.tsv"
		dump=
		if command -v apitrace >/dev/null; then
			run="apitrace trace -a egl -o $profile/$variant.trace $run"
			dump="$profile/$variant.dump"
		fi
		DISPLAY=":$(cat "$build/display")" LIBGL_ALWAYS_SOFTWARE=$software MESA_SHADER_CACHE_DIR="$build" \
			timeout 600 $run 2>"$build/stderr" | grep -v "^apitrace:"
		grep -v "DRI3\|^apitrace:" "$build/stderr" >&2 || true
		[ -z "$dump" ] || apitrace dump -v --color=never "$profile/$variant.trace" > "$dump"
		python3 -B tests/frameflow/profile.py "$profile/profile-$variant" "$profile/sites-$variant.tsv" $dump
	done
fi
if [ "${TIME:-0}" = 1 ]; then
	# CPU time per warm unit of the calling thread on both paths, median of
	# TIME_ROUNDS runs. llvmpipe rasterizes on its own threads, so pixel
	# filling is left out. TIME_DIR keeps the per-round results.
	timing=${TIME_DIR:-$build}
	mkdir -p "$timing"
	render "$timing/time-preserved" -DFRAMEFLOW_TIME &
	preserved=$!
	render "$timing/time-scene" -DFRAMEFLOW_TIME -DHAVE_LIBSDL $(pkg-config --cflags sdl2)
	wait "$preserved"
	startXvfb
	for round in $(seq "${TIME_ROUNDS:-5}"); do
		for variant in preserved scene; do
			DISPLAY=":$(cat "$build/display")" LIBGL_ALWAYS_SOFTWARE=$software LP_NUM_THREADS=2 MESA_SHADER_CACHE_DIR="$build" \
				timeout 600 "$timing/time-$variant" --profile /dev/null 2>"$build/stderr" | grep '^time' \
				> "$timing/time-$variant-$round.tsv"
			grep -v "DRI3" "$build/stderr" >&2 || true
		done
	done
	python3 -B tests/frameflow/timing.py "$timing"
fi
