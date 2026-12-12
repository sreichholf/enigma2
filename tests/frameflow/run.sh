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
python3 tests/frameflow/check_capture.py < "$build/result.json"
