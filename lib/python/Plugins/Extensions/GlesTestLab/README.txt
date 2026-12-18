GLES TestLab - OpenATV development option

Configure with --with-egl --enable-gles-testlab. Default is disabled.
--disable-gles-testlab omits the native diagnostic binding, recorder and plugin.
The actual renderer improvements are independent of this test option.

OE recipe override for a local test build:
EXTRA_OECONF:append:pn-enigma2 = " --enable-gles-testlab"
The normal plugin splitter produces enigma2-plugin-extensions-glestestlab.
Install that package together with the matching enigma2 package. Source-package
availability depends on the image recipe. No image-wide activation is required.

Open via Plugins or the extensions menu. Red closes, Green measures/stops the
current page, Yellow measures all pages, Blue/Right advances, Left goes back.
Keys 1 and 2 record a MANUAL visual verdict. No verdict means unreviewed.
Results: <configured debug log directory>/gles-testlab/<timestamp>-<pid>.json
and .csv (usually /home/root/logs/gles-testlab). Metadata includes the platform,
skin, relevant renderer environment switches and binary/plugin hashes.

Unattended runs: write /tmp/gles-testlab-autorun while Enigma2 runs. It may be
empty (all pages, GPU queries) or hold JSON such as
{"pages": [2, 3], "probes": [1, 1025], "repeat": 2}. The plugin polls every
3 s, removes the trigger, runs every page once per probe and repetition, then
writes /tmp/gles-testlab-done ({"status", "result", "runId"}) on every exit.
Probe flags (gRenderProbe in lib/gdi/grenderprobe.h): 1 times the scene pass
and the copy to the window surface with GL_EXT_disjoint_timer_query, 2 times a
glFinish after the scene, 4 adds a CPU sleep inside the scene query as a
control, 0x100/0x200/0x400/0x800/0x1000 skip solid fills, the advanced
(rounded/gradient/border) shader, text, texture blits and the final copy,
N << 16 adds N invisible full-frame fills. Skips break the picture on purpose.
The renderer JSON names the timer state in gpuFrameTimer. The dm900 driver
does not offer time-elapsed queries; there, probe 2 measures the GPU instead:
sceneFinishUs is the wall time of a glFinish after the scene, finishUs the
glFinish the Broadcom path does after the copy to the window surface.

Eight pages cover 8-bit palette alpha-test/blending, real 32-bit CPU/hardware
surfaces, opaque/transparent fills, selected rounded-corner masks and borders,
two/three-color horizontal/vertical gradients, overlapping layers, text and
new-texture upload pressure. Existing skin widget APIs are used for shapes.
This is a fixed initial matrix, not exhaustive coverage of all possible skins.

The alpha-test page draws white ramps through all 256 alpha values with
alpha test on: 32-bit unscaled/scaled (CPU and HW-requested) and 8-bit palette
unscaled/scaled. Red marks show where pixels must start replacing the checker
(alpha 1 for unscaled 32-bit, alpha 128 otherwise), on GLES and framebuffer.

16-bit sources use E2's big-endian BGR565 storage and a real two-byte RGB565
GLES upload. rgb565Uploads counts this path. RGB565 has no pixel alpha.
8-bit palette entries have alpha; 32-bit fixtures contain straight BGRA alpha.
Gradient from transparent at the top to opaque at the bottom: red, green, blue,
white columns. Compare the lower 32-bit CPU/HW cases with the upper 8-bit blend
case, away from rounded edges. Neither channel order nor alpha should differ.
Blend-off intentionally writes source alpha; the video underneath may show.

Each run warms for 2 seconds then records 6 seconds of full-screen repaint
requests at 20 ms. These timer requests are NOT measured render FPS. Page 7
also recreates sources every tick; 8-bit sources may hit the content cache.
Page 8 recreates three CPU and three requested hardware targets every tick.
The pairs cover fills, rounded alpha gradients/borders and rounded alpha blits.
The color bars are checked through CPU memory; zero mismatches verifies all
51200 pixels. sharedNative=true proves a native shared target was created;
physicalBacking alone does not. On DM9x0, E2EGL_DREAMBCM_ION_TARGET=1 enables
the experimental shared write path; default off. Ineligible layouts/platforms
fall back to CPU. Initial ownership uses glFinish and an uncached ION mapping;
no asynchronous fence optimization or speed improvement is presumed.
The recorder retains at most 4096 frames and reports dropped records. The
first frame crossing capture start is excluded. The final queued work can
complete after capture stops. Boundaries therefore describe a timed sample.
The run stops with resource-growth if the one-second sample detects more than
64 additional FDs since measurement started. Check the log and idle resources
before repeating; an early stop is not a successful performance result.

drawUs and operation counters are existing CPU-side renderer wall timings;
swapUs measures present-call/wait cost. They are not GPU timer queries and
do not establish scanout time. intervalUs includes idle. Do not add overlapping
operation times to drawUs. CPU time covers the entire E2 process, including TV
and instrumentation. RSS and FD counts do not measure total physical GPU/ION
memory. Capture overhead and debug settings must match between comparisons.

The screen scales from a 1920x1080 design to the actual E2 desktop. This does
not switch HDMI or the skin. Compare FHD and WQHD after changing the active
skin and restarting E2. On DM920 the current WQHD scene still outputs 1080p.
Other platforms use the same tests; physicalBacking only means the allocator
provided a physical address. It does not by itself prove ION or successful
import. ionUploads is counted only by the actual DreamBCM import path.

Skinners: GlesTestLabScreen generates its geometry and stable label0..label63,
pixmap0..pixmap23, title/details/status/footer names. Keep diagnostic fixture
colors and rectangles fixed when comparing builds. Styling a separate shell
is possible; modifying test geometry changes the workload.

Hardware checks: inspect all pages, compare 8/32-bit colors and transparency,
check each rounded edge and gradient, run all pages twice, abort/restart a run,
close/reopen, then check FD/RSS return and E2 log. Repeat with PiG/TV and on each
target platform. A successful build or recorder run does not certify visuals.

Text regression (Plugins > "GLES TestLab · Text-Regression")
Green runs about 1000 text cases: ellipsis (Latin, kerning, RTL, mixed
direction, tabs, \t \n escapes, line breaks incl. EPG U+E08A, colour markup,
CJK, long EPG text) at many widths and with alignment, border, marked text,
shadow and underline; glyph sizes 8-150 in several fonts and colours; text
borders of several widths; more bordered glyphs than one font's cache holds;
wrap/alignment/tab/overflow layouts; text partly covered by another widget;
and a channel-list style eListboxPythonMultiContent with ellipsis.
The cases use their own font aliases (GTL*, files from /usr/share/fonts) and
the skin's Regular font. A missing font file skips its cases (listed).

Every sheet is drawn, redrawn, and redrawn after registering all GTL fonts
again; all three must be pixel-identical. A swap sheet points GTLSwap at
Liberation Sans, then DejaVu Sans, then back, and must match those fonts.
Pixels come from /tmp/e2egl-osd.socket, cut out per case, and are compared
exactly, so cases draw on opaque backgrounds. Differences of at most one step
per channel are GPU rounding (mediump texture coordinates move with a glyph's
atlas position); they are counted and listed as rounding, not as failures.

Comparing builds: run on the baseline enigma2, press Yellow to make that run
the reference, install the enigma2 under test (same box, skin, resolution),
run again. Every case that differs from the reference is listed with expected,
actual and diff images. The plugin is pure Python, so the same plugin files
work with both binaries.
Results: <debug log directory>/gles-testlab/text/<run>/report.html with
cases/*.png, diff/*.png and manifest.json. Copy the folder to a PC to view:
scp -r root@<box>:/home/root/logs/gles-testlab/text/<run> .
