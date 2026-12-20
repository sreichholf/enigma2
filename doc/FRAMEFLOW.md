# Project FrameFlow — Low-latency rendering

FrameFlow aims to make the cost of rendering follow visible changes and keep
interaction responsive under sustained input. Its original baseline is
[feature/fast-scroll-selection at 382a8115ab](https://github.com/sreichholf/enigma2/tree/382a8115abbdab2688d9bb7cb9e373c7623ff40c).
See the [EGL backend guide](../README.e2egl.md) for configuration and diagnostics.

## Upstream status

The branch is based on openatv `8.0-next` plus `perf/shader-state` and
`perf/shader-uniforms`. Changes
go upstream as small dedicated PRs, and the evidence log marks each one.

| Change | Status |
| --- | --- |
| Single-rectangle clipping, selection gradient, selection command construction | Merged, [openatv/enigma2#4158](https://github.com/openatv/enigma2/pull/4158) |
| GLES shader submission | Branch [perf/shader-state](https://github.com/sreichholf/enigma2/tree/perf/shader-state), PR pending |
| Shader uniform cache, scene framebuffer queries, vertex array objects | Branch [perf/shader-uniforms](https://github.com/sreichholf/enigma2/tree/perf/shader-uniforms), PR pending (after perf/shader-state) |
| Rounded rectangle corners in one pass | FrameFlow commit, to split into a PR |
| Scene framebuffer state across paint opcodes | FrameFlow commit, to split into a PR |
| Paint clip region reuse and shared `setClip` | FrameFlow commit, to split into a PR |
| Text blit clip reuse | FrameFlow commit, to split into a PR |
| Reuse of font wrappers | FrameFlow commit, to split into a PR |
| Font registrations kept alive while laid-out text uses them | FrameFlow commit, to split into a PR with the font wrappers |
| Reuse of blit texture filters | FrameFlow commit, to split into a PR |
| Reuse of text layout buffers | Dropped (`287fe3854b`): no measurable gain in timing |
| Glyph atlas keys from glyph identity | FrameFlow commit, to split into a PR |
| Bordered glyph bitmaps cached per font wrapper | FrameFlow commit, to split into a PR |
| Ellipsis from one layout, longest fitting prefix | FrameFlow commit, to split into a PR |
| TestLab metrics, event pacing, damage experiments, GPU timing, renderer tests | FrameFlow only |

## Engineering contract

Cover all existing event-driven GLES effects, selection and window transitions.
Preserve skin and Python interfaces, animation settings, completion notifications,
painter dependencies, resource ownership and fallback behaviour. Keep synchronous
GLES, software, hardware 2D and builds without EGL working. Preserve each
renderer’s existing output and avoid performance regressions.

Prefer a common implementation for proven equivalent painter, region, text,
buffer, invalidation and ownership improvements. Keep presentation, texture,
shader, synchronization and driver decisions local to the appropriate backend.
A shared optimization must account for clipping, rounding, stride, alignment,
pixel format, alpha, palette, overlapping writes and delayed accelerator reads.
Do not recycle resources before their last consumer finishes. Keep established
synchronization and driver workarounds until tested on the affected platform.
If equivalence is uncertain, isolate the change behind a capability or retain
the current path.

Keep changes independently reversible. Separate shared changes, diagnostics
and GLES behaviour. Record risk, affected paths, checks and measurements with
each change. Keep experiments opt-in until validated. Update this checklist
and the EGL guide as work lands.

## Validation by risk

| Risk | Examples | Evidence to collect |
| --- | --- | --- |
| Low | Reserving capacity, removing redundant local calculations | Review, relevant builds and automated tests |
| Moderate | Opcode storage, lifetimes, caching, region arithmetic | Also compare old and new results and run representative checks |
| High | Invalidation, command merging, clipping, blending, ordering, threading | Also exercise affected GLES paths and both available 2D renderers for shared changes |
| Hardware-specific | DMA, coherency, synchronization, physical memory | Validate on affected hardware or preserve its existing implementation |

Assess impact, including the lifetime of in-flight reads, independently of diff
size. Use **tested**, **build-checked**, **reviewed** and **unverified** to
distinguish evidence. No universal screenshot collection or device fleet is
required. Group device checks at meaningful change boundaries. A GLES-only
change does not require rerunning unrelated accelerator tests.

Use the two available receivers with different 2D engines as reference devices.
Record their actual model and active accelerator when tested. Check other
accelerators by source review and builds where possible. Record residual
uncertainty. Exercise software rendering, EGL-disabled builds, framebuffer
fallback in an EGL build, synchronous painting, event animations off, scene
FBO, preserved swap with damage, unsupported capability fallback and builds
with and without GlesTestLab.

## Backend boundaries and handoff

The GUI submits painter commands to the shared gRC FIFO. Each command holds
a device context reference through execution. gRC dequeues under its mutex,
then releases the lock before dispatch and presentation. A due event frame
can run between commands only with the device context's permission. The
existing drain count services commands queued during a frame. A selection
repaint pauses stepping until the flush makes the scene consistent. The
gesture owns the pending completion token and hands it off at retarget.

Software and 2D use common clipping before device dispatch. The pixmap code
decides whether to use the accelerator based on backing, thresholds and format.
FrameFlow leaves these decisions, synchronization and fallback unchanged.
GLES keeps GL objects on its context. Window events use the scene FBO.
Selection events can also use the preserved surface with damage. The scene
and preserved paths have different snapshot and restoration requirements.

### Reproduce the host checks

From the repository root on Linux with C++20, Python 3.10+ and development
headers for Python, sigc++ 2.0, FreeType, EGL and GLES installed, run

```sh
BUILD_CHECK=1 GLES_CHECK=1 RENDER_CHECK=1 tests/frameflow/run.sh
```

The default run checks the native recorder, region equivalence, selection
model and deadlines. BUILD_CHECK adds syntax checks of affected translation
units across six configurations. For SYNC_PAINT the runner overlays a temporary
header because grc.h explicitly undefines it. GLES_CHECK adds pixel tests
using EGL surfaceless pbuffers, available with Mesa. RENDER_CHECK drives the
real gEGLDC through paint commands on Mesa (llvmpipe) in an X11 window on a
private Xvfb display, and checks what the window shows. It runs once on the
preserved-swap damage path and once on the scene framebuffer path and needs
Xvfb plus X11 and SDL2 development headers. Each binary pins the animation
options it needs, verifies that it runs the intended path and aborts a test
after 60 s. The tests own the animation clock, so frames are deterministic.
They cover a glide, an empty flush mid-gesture, key-repeat retargeting,
cancellation, a popup drawn over the list, OSD moves (also with an injected
eglMakeCurrent or frame copy failure, and a retry while the gesture waits for
a repaint), suspend and resume, overlapping window animations, and rounded
rectangles, alpha and scaled blits and text. Text uses the real layout code and
needs HarfBuzz and FriBidi headers; without them it is left out. For a custom sysroot
supply CXXFLAGS with the development include paths. These checks complement
a target image build and the two receiver smoke tests.

Set `FRAMEFLOW_DISPLAY` to your logged-in X11 or Xwayland display to run
the renderer stages on that display's driver. For example, on display `:1`:

```sh
FRAMEFLOW_DISPLAY=:1 TIME=1 TIME_ROUNDS=3 sh tests/frameflow/run.sh
FRAMEFLOW_DISPLAY=:1 RENDER_CHECK=1 sh tests/frameflow/run.sh
```

The test window is 1280×720. Check the harness's `GL renderer:` line to
confirm which GPU was used. A line naming llvmpipe indicates software
rendering.

PROFILE=1 builds the renderer harness with allocation hooks and reports
heap allocations and GL calls per warm unit, see [Host profile](#host-profile).

For the next device run, start with all FrameFlow options unset. Compare one
option at a time against the same binary and workload, then test combinations.
See [FrameFlow measurements](../README.e2egl.md#frameflow-measurements).
Keep scene and preserved results separate. In particular compare selection
lag, input-to-swap, damage and snapshot pixels during a sustained repeat,
a direction reversal and an unrelated widget repaint. Reset all options to
return to legacy cadence and full listbox captures.

## Roadmap

### 0. Baseline and compatibility

- [x] Publish this roadmap and link it from the EGL guide.
- [ ] Record device and driver identities and capture repeatable baseline runs.
- [x] Map backend boundaries, queue ownership and presentation dependencies.
- [x] Establish repeatable host compile checks and region equivalence tests.
- [ ] Record representative device comparisons.

### 1. Observability

- [x] Record selection press, invalidation, submission, queue age and depth, dispatch, composition and swap completion timestamps in TestLab.
- [x] Count missed paced slots, selection lag, snapshot allocations, logical damage, snapshot pixels and texture uploads.
- [x] Profile remaining heap allocations, GL state changes and framebuffer switches (host, fills only; see [Host profile](#host-profile)).
- [x] Extend the profile harness to text, blits, gradients and rounded rectangles.
- [x] Add asynchronous GPU timing where supported. Separate CPU submission, swap blocking, GPU time and measured display latency.
- [x] Collect opt-in samples in preallocated storage and export after measurement. Avoid logging and waiting for queries in the hot path.

### 2. Shared efficiency

- [ ] Audit opcode parameters, temporary containers, copying and cache locality.
- [x] Reuse the GLES fill, rectangle and blit clip for overlap checks and drawing. Reuse the current region in shared `setClip`.
- [x] Reuse the text blit clip across labels and glyph passes.
- [x] Reuse `Font` wrappers across compatible font lookups.
- [x] Keep font registrations alive while laid-out text still uses them.
- [ ] ~~Reuse the decoded text and glyph storage for warm labels.~~ Dropped: timing showed no measurable gain.
- [x] Key the glyph atlas by font, size, glyph index and border instead of hashing each glyph's pixels per draw.
- [x] Cache rasterized fill and stroked border glyphs per font wrapper instead of on every layout.
- [x] Measure ellipsis from one layout instead of laying the string out per shortening step.
- [ ] ~~Cache laid-out paragraphs for unchanged text.~~ Dropped: layout is at most 2–5% of those paints.
- [ ] Profile the text drawing path (`eTextPara::blit`, `renderGlyph`), now most of the remaining text cost.
- [ ] Reduce redundant geometry, invalidation, text layout, locking and wakeups where equivalent.
- [ ] Preserve dispatch thresholds, callbacks, painter semantics and resource lifetime. Measure the gain.

### 3. Scheduling and pacing

- [x] Schedule event frames using monotonic time and the output refresh period where known. Retain the current fallback for unknown displays.
- [ ] Skip missed states, combine compatible presentations, keep initial response immediate and sleep when idle.
- [ ] Check queue fairness by elapsed time and preserve repaint barriers.

### 4. Obsolete work

- [ ] Merge compatible invalidations and supersede obsolete visual targets before costly preparation.
- [x] Separate target updates from presentation. Respect flush, paint and lifetime barriers, all logical navigation, callbacks and completion tokens.
- [ ] Verify bounded queue age under sustained input faster than refresh.

### 5. Damage and bandwidth

- [x] Track previous, current and pending damage. Retire only restored regions whose contents are valid.
- [x] Implement opt-in damage retirement and partial snapshot updates on unscaled preserved surfaces.
- [ ] Measure long gestures and visual equivalence on receivers.
- [ ] Evaluate partial scene and window composition, redundant clears and preserved-swap cost. Fall back to full composition when needed.

### 6. Resource lifetime

- [ ] Audit start, retarget, frame and completion allocations. Reuse animation and scratch storage.
- [ ] Prepare shaders, textures, attachments and vertices outside steady-state animation. Skip unchanged uploads.
- [ ] Bound caches, handle eviction, resolution changes, context loss and resource exhaustion.

### 7. GPU execution

- [ ] Audit stalls, busy resources and implicit synchronization. Measure bounded rotation where contention exists.
- [x] Remove duplicate vertex buffer binds and cache sampler units per linked program.
- [x] Skip scene framebuffer state queries when the framebuffer exists.
- [x] Reuse the scene framebuffer and viewport across opcodes. Scope `glGetError` drains to operations that check for errors.
- [x] Cache per-draw shader uniforms per linked program.
- [x] Use vertex array objects where available. Keep the GLES2 attribute path.
- [x] Track the bound framebuffer for `setGlScissor()` without a GL query.
- [x] Set minification and magnification filters only when needed on managed blit textures.
- [ ] Skip redundant scissor enables.
- [x] Draw rounded rectangle corners in one pass, without a vertex vector per shape (36 draws for 8 rows down to 16).
- [ ] Batch rounded rectangles across shapes: rectangle parameters as vertex attributes, two draws per paint. Only if devices still show the cost.
- [ ] Evaluate broader state caching and dependency-safe batching after profiling.
- [ ] Measure blending, overdraw, pass switches and attachment discard where supported. Preserve platform workarounds.

### 8. Retained composition experiment

- [x] Prototype opt-in reuse of unchanged selection snapshot regions.
- [ ] Evaluate separate normal and selected row caches and static window layers for compatible transforms.
- [ ] Invalidate on content, geometry, font, skin or effect changes. Bound GPU memory and fall back to snapshots.
- [ ] Promote only measured improvements without visual or compatibility regressions.

## Repeatable checks

### Shared smoke test

Check that acceleration is active on each reference receiver. Exercise opaque
and transparent fills, blits above and below configured acceleration thresholds,
alpha tests and blending, text, gradients, borders, rounded corners, overlapping
clips, navigation and scrolling. Open, close and repeatedly repaint screens,
alternating software and accelerated operations and creating and destroying
resources. Look for stale pixels outside damage, corruption and missing updates.
Compare with the same backend on the baseline. Use deterministic pixel and
command comparisons where feasible. Manual inspection suffices on receivers.

### Event animation scenarios

Run idle, single step, sustained repeat, reversal, hidden rows, wrap, grid and
viewport changes. Change list content during motion, repaint background widgets,
interrupt, supersede and cancel effects, exercise all window styles, directions
and speeds, stack translucent windows and destroy widgets mid-animation.
Check graphics suspension, resolution changes, recovery, cold and warm caches.
Repeat with scene FBO and the supported preserved-surface path. Check final
output, intermediate motion, landing rows, trails and completion delivery.

### Regression checks after the animation review

| Path | Exercise | Expected result |
| --- | --- | --- |
| Listbox | Scroll or resize, then move again before the next paint | Cancel the old gesture first. The bar follows the new row coordinates. |
| Scene FBO | Flush without drawing during a repeat, with pacing both on and off | The bar stays visible until the target is reached. |
| Scene FBO | Invalidate the snapshot during a resize or fail a retarget copy | Present the completed repaint. The next selection and window transition start from current content. |
| Windows | Interrupt a compact transition with another at the same position, then with a full scene transition | Each effect uses its own frames and completes once. |
| Preserved swap | Adjust OSD margins before and after the first retarget and again after cancellation | The screen outside the list stays intact and the previous selection never reappears. |
| Preserved swap | Suspend during motion or fail one context acquisition, then repaint outside the list | No bar remains. An already repainted row stays intact. A replacement surface receives no old damage. |
| TestLab | Fail the first swap for a target, including an immediate landing | Record one latency sample on the first successful presentation of that target. |

### Measurements and targets

For a formal comparison run at least five repetitions per configuration and
revision under equivalent conditions. Record build, device, driver, resolution,
refresh, skin, settings, active backend and scenario. Report P50, P95, P99 and
maximum. Investigate changes exceeding the larger of 5% and measured run-to-run
variability. Address known regressions even below that threshold.

| Metric | Initial target |
| --- | --- |
| Idle animation | No unnecessary frames or wakeups |
| Warm unchanged content | No application heap or texture storage allocations, no unchanged uploads |
| Synchronization | No avoidable blocking GPU waits |
| 50, 59.94 and 60 Hz | P95 work within 80% of period, P99 within one period |
| Sustained repeats | Bounded backlog and damage independent of duration where content permits |
| Shared changes | Equivalent output and equal or better performance |

### Host profile

`PROFILE=1 tests/frameflow/run.sh` (with apitrace for the GL part) drives the
real gEGLDC through warm steady-state units on both selection paths: idle
wakeups, full and list repaints of solid fills, list repaints with rounded
rows (one with a gradient and border), with an alpha-blended icon per row and
a scaled rounded picture, and with a text title per row, glide frames,
key-repeat paint cycles and frames at two frames per press, and window fade
frames.
Allocations count only callers inside the renderer and painter code. A GL call
is redundant when it sets state to its current value. Mesa llvmpipe, December
2026. Call counts, not timings. "Before" is `perf/shader-state`, "now" adds
`perf/shader-uniforms`.

Already at target: animation frames and idle wakeups make no application heap
allocations, idle wakeups make no GL calls, and fills are batched into one draw.

| Path, unit | GL calls before | GL calls now | Redundant now | Queries and glGetError | Renderer allocations |
| --- | --- | --- | --- | --- | --- |
| Preserved, list repaint | 29 | 24 | 5 | 2 | 19 |
| Preserved, glide frame | 77 | 40 | 16 | 0.2 | 0 |
| Preserved, repeat paint cycle | 139 | 78 | 27 | 2 | 19 |
| Scene, full repaint | 186 | 85 | 37 | 16 | 24 |
| Scene, list repaint | 166 | 77 | 33 | 14 | 19 |
| Scene, glide frame | 80 | 41 | 17 | 0.5 | 0 |
| Scene, window fade frame | 69 | 36 | 19 | 0.2 | 0 |

Items 1 to 3 are done in `perf/shader-uniforms`: the uniform cache saves 38 to
41% of animation frame calls, skipping the framebuffer queries 46 to 48% of
scene paint calls, and VAOs another 8 to 17%. The shader branch retained the
per-opcode `glGetError` drain.

Ranked by expected gain against risk:

1. Done. Scene framebuffer per opcode (scene paints, moderate risk) —
   `perf/shader-uniforms` skips saving GL state when the framebuffer already
   exists. FrameFlow skips redundant framebuffer binds and viewport updates,
   uses the tracked binding for clipping, and drains errors at checked
   operations such as texture uploads and frame copies.
2. Done. Texture shader uniforms (all event frames, low risk) — `drawTexture`
   sends all per-draw flags (alpha, alpha test, luma, BGRA, transition,
   premultiplication) on every draw. 25 to 46 redundant uniform calls per frame
   or paint cycle, about 40% of an animation frame's calls. A per-program
   cache, reset on link, extends `perf/shader-state`.
3. Done. Vertex attribute setup (every draw, moderate risk) — no VAOs are used.
   Each draw sets, enables and disables its attributes: 3 calls per draw.
4. Fixed-function state (every frame, moderate risk) — about 9 to 18
   redundant `glDisable(GL_BLEND)`, `glActiveTexture`, `glUseProgram` and
   `glBindBuffer` per frame. A state cache must cover every call site.
5. Done. Paint clipping (GLES paints and shared `setClip`, moderate risk) —
   fill, rectangle and blit used separate clip regions for batch overlap
   checks and drawing. FrameFlow reuses one scratch region for both.
   The shared `setClip` handler intersects directly into the current region.
6. Opcode parameters (all backends, larger design) — gPainter allocates
   the parameters of every opcode: 2 per fill, 2 to 3 per clip. The harness
   mirrors this. Belongs to the opcode storage audit.

Content paints, eight list rows each, on `perf/shader-uniforms`. Arrows show
the one-pass corner commit:

| Path, unit | GL calls | Redundant | Draws | Queries and glGetError | Renderer allocations |
| --- | --- | --- | --- | --- | --- |
| Preserved, list repaint (solid) | 24 | 5 | 1 | 2 | 19 |
| Preserved, rounded list repaint | 321 → 160 | 107 → 17 | 37 → 16 | 2 | 26 → 19 |
| Preserved, icon list repaint | 190 | 78 | 10 | 2 | 38 |
| Preserved, text list repaint | 49 | 6 | 2 | 7 | 75 |
| Scene, rounded list repaint | 403 → 214 | 137 → 47 | 38 → 17 | 44 → 14 | 26 → 19 |
| Scene, icon list repaint | 280 | 130 | 11 | 23 | 38 |
| Scene, text list repaint | 126 | 53 | 3 | 27 | 75 |

7. Rounded rectangles (skinned lists and backgrounds, moderate risk) — each
   corner was a separate scissored draw: 36 draws for eight rows, with 28
   redundant scissor enables and a vertex vector per shape. Done for solid
   fills in one pass per rectangle (arrows in the table). Eight redundant
   `glBlendFuncSeparate` calls per paint remain.
8. Blits (icons and pictures, low to moderate risk) — the filter cache
   removes redundant minification and magnification updates. Texture binds,
   active texture and blend function remain candidates for profiling.
9. Text (all lists and labels, moderate risk) — the GL side already
   batches eight strings into two text draws. Reuse of clips and font
   wrappers leaves three allocations per warm label (paragraph and two
   layout buffers); retaining the buffers was measured and dropped.

Not covered: pixmaps from files, palettes, borders without radius, lines,
spinners; real drivers, where the cost per call differs; timing.

#### Scene framebuffer state

GL/EGL calls per warm paint on Mesa llvmpipe with Xvfb and apitrace. The
comparison uses the FrameFlow handover tip `2589ed069b` and the renderer change
`e1ba69e623`.

| Paint | Preserved | Scene before | Scene after | Scene reduction |
| --- | ---: | ---: | ---: | ---: |
| Full repaint | 26 | 85 | 44 | 48% |
| List repaint | 24 | 77 | 42 | 45% |
| Rounded list | 160 | 214 | 178 | 17% |
| Icon list | 190 | 280 | 209 | 25% |
| Text list | 49 | 126 | 67 | 47% |
| Repeat paint cycle | 78 | 102 | 70 | 31% |

Scene list paints now make four framebuffer binds and two viewport updates.
The icon paint previously made 24 binds, 22 viewport updates and 10
framebuffer binding queries. Each profiled scene paint now makes zero binding
queries. Calls to `glGetError` fell from 14 to 2 for the solid list and from
27 to 7 for the text list. Draw and renderer allocation counts stayed the
same. All nine preserved scenarios had the same call counts. Idle wakeups
still made zero GL calls and allocated nothing in the renderer.

#### Paint clip region reuse

The renderer keeps a scratch clip across fills, rectangles and blits.
Shared `setClip` reuses the current region's storage. Counts below cover
renderer allocations per warm unit on Mesa llvmpipe with Xvfb, from
`abeffc78d2` to `8628ccde6b`. Both presentation paths gave the same
allocation counts.

| Unit | Renderer allocations before | After |
| --- | ---: | ---: |
| Full repaint | 24 | 0 |
| List repaint | 19 | 0 |
| Rounded list repaint | 19 | 0 |
| Icon list repaint | 38 | 0 |
| Text list repaint | 75 | 56 |
| Repeat paint cycle | 19 | 0 |

The 56 remaining text list allocations are seven per label, across eight
labels. Idle wakeups and animation frames make zero renderer allocations.
GL/EGL call counts matched the baseline in all 19 scenarios. The profile
uses warm single-rectangle clips. The multi-band
intersection can still allocate a temporary region for the clipping
rectangle.

#### Text blit clip, font wrapper and layout buffer reuse

Both llvmpipe paths produced the same allocation profile per warm eight-label repaint.

| Revision | Allocations | Bytes |
| --- | ---: | ---: |
| Before text changes (`a29077650f`) | 56 | 8,288 |
| Text clip reuse (`cb43cd3a21`) | 32 | 7,776 |
| Font wrapper reuse (`bfb72f8b10`) | 24 | 6,944 |
| Baseline with review fixes (`5069262c0e`) | 24 | 6,944 |
| Layout buffer reuse (`b2464f9054`, later dropped) | 8 | 1,664 |

With layout buffer reuse the warmed workload made one paragraph allocation
per label. TV scene timing showed no measurable gain, so it was reverted
(`287fe3854b`). The repaint
made 49 GL/EGL calls on the preserved path and 67 on the scene path at each
revision. Longer inputs, additional live paragraphs and shaping buffers can
still allocate.

#### Blit texture filtering

On llvmpipe the warm icon list makes nine blits per repaint. The comparison
uses `5069262c0e` and `cf182adf46`.

| Path | Total GL/EGL calls before | After | Minification and magnification updates before | After |
| --- | ---: | ---: | ---: | ---: |
| Preserved | 190 | 172 | 18 | 0 |
| Scene | 209 | 191 | 18 | 0 |

Draw counts matched the baseline. Both paths had zero renderer allocations
per warm icon-list repaint.

#### Text CPU time in TV scenes

`TIME=1` measures main thread CPU time per warm unit on llvmpipe, with
rasterization on llvmpipe's own threads. Medians of 3–5 rounds on the
preserved path; the scene path shows the same pattern. Each scene runs with
text, without text and as layout only. Host noise is about ±5–10%.

| Scene | Paint µs | Text share | Layout µs |
| --- | ---: | ---: | ---: |
| Infobar zap (18 labels, 2 bordered) | 1,403 | 1,051 | 638 |
| Infobar reshow (unchanged text) | 1,585 | 1,244 | 791 |
| Channel list page (48 labels, ellipsis) | 908 | 613 | 83 |
| Channel list move (2 rows, unchanged) | 419 | 152 | 5 |
| EPG list page (30 labels) | 718 | 428 | 44 |
| Event description (1,400 chars, wrapped) | 1,758 | 1,464 | 215 |
| Arabic list page (24 shaped labels) | 1,062 | 777 | 155 |

Text is 36–83% of these paints. Reshowing unchanged text costs as much as
new text. Across `8.0-next`, the commit before layout buffer reuse and the
current tip, text scenes differ within noise; font wrapper reuse halves EPG
list layout (88 → 44 µs). Layout buffer reuse shows no measurable change.

Callgrind attributes the text cost as follows:

- Bordered text strokes every glyph on every layout (`FT_Glyph_Copy`,
  `FT_Glyph_Stroke`, `FT_Glyph_To_Bitmap`); FreeType caches no strokes. This
  is about 90% of infobar layout.
- `renderGlyph` hashes every drawn glyph's pixels byte by byte (FNV-1a,
  64-bit multiply per byte) to find it in the atlas. In the description this
  costs more than its layout.
- Ellipsis lays the whole string out again to measure it, then once per
  shortening step. In the channel list this costs more than the layout.
- One text batch draw per flush, then plain layout (cache lookups, shaping)
  at 10–20% of text cost for unbordered text.

Glyph atlas keys from glyph identity (`19f428653c`), paint µs, pixel hash →
identity key, median of 3 rounds:

| Scene | Preserved | Scene path |
| --- | ---: | ---: |
| Event description | 1,821 → 1,275 (−30%) | 2,471 → 1,983 (−20%) |
| Channel list page | 1,039 → 790 (−24%) | 1,518 → 1,304 (−14%) |
| EPG list page | 725 → 610 (−16%) | 1,244 → 1,165 (−6%) |
| Arabic list page | 1,141 → 1,014 (−11%) | 1,660 → 1,449 (−13%) |
| Infobar zap | 1,449 → 1,407 (−3%) | 2,031 → 1,847 (−9%) |
| Channel list move | 457 → 401 | 852 → 846 |

Layout-only times are unchanged, as expected. The infobar gains least
because its border stroking (plan step 2) dominates.

Bordered glyph bitmaps per font wrapper (`899073c214`), paint µs, before →
after, median of 3 rounds:

| Scene | Preserved | Scene path |
| --- | ---: | ---: |
| Infobar zap | 1,269 → 631 (−50%) | 1,749 → 1,073 (−39%) |
| Infobar reshow | 1,516 → 596 (−61%) | 1,960 → 1,076 (−45%) |
| Infobar layout only | 639 → 52 | 601 → 49 |

Scenes without bordered text do not use the changed code; their changes are
noise (the scene path's text-free runs were 5–15% slower in the same round).

Ellipsis from one layout (`6c4266c88c`), paint µs, before → after, median of
5 interleaved rounds:

| Scene | Preserved | Scene path |
| --- | ---: | ---: |
| Channel list page (48 labels, ellipsis) | 856 → 756 (−12%) | 1,341 → 1,213 (−10%) |
| Arabic list page (ellipsis, RTL) | 1,031 → 875 (−15%) | 1,528 → 1,404 (−8%) |
| EPG list page | 674 → 608 (−10%) | 1,113 → 1,122 |
| Channel list move | 414 → 402 | 842 → 833 |

This host was noisier than in earlier rounds: unchanged scenes moved by up
to ±8% (scene path rounded list 839 → 901, description 1,279 → 1,351 on the
preserved path). Layout-only variants do not ellipsize and moved within the
same noise. All 52 earlier preserved-path readbacks stayed byte-identical: the cuts in the
TV scenes did not change, longest fit only differs where the old
proportional guess started too short.

##### GPU timing

On `72c0f3ab3d`, both paths ran on Mesa Intel Iris Xe Graphics (ADL GT2),
Mesa 26.2.4, on X display `:1` at 1280×720. The harness reported the Intel
renderer in all six runs. `TIME=1 TIME_ROUNDS=3` reports median main-thread
CPU µs per warm paint across three rounds per path. Text cost is full paint
minus `-notext`. The layout column shows the `-layout` median and its share
of text cost. The balance estimates drawing, including glyph lookup, batching
and driver submission.

| Scene | llvmpipe preserved text µs (historical) | Iris Xe preserved paint / text µs | Iris Xe preserved layout µs (%) | Iris Xe scene paint / text µs | Iris Xe scene layout µs (%) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Infobar zap | ~231 | 313.1 / 141.6 | 19.3 (14%) | 321.0 / 118.5 | 32.1 (27%) |
| Infobar reshow | ~242 | 293.2 / 130.1 | 17.0 (13%) | 313.4 / 126.1 | 17.2 (14%) |
| Channel list page | ~463 | 403.8 / 275.6 | 52.0 (19%) | 390.2 / 228.2 | 51.1 (22%) |
| Channel list move | ~135 | 216.2 / 83.0 | 7.7 (9%) | 225.3 / 65.1 | 4.1 (6%) |
| EPG list page | ~319 | 305.5 / 166.7 | 35.1 (21%) | 324.9 / 164.9 | 32.6 (20%) |
| Event description | ~971–1,057 | 548.1 / 419.0 | 138.2 (33%) | 556.5 / 401.7 | 134.8 (34%) |
| Arabic list page | ~586 | 433.6 / 307.1 | 100.7 (33%) | 431.7 / 269.1 | 95.5 (35%) |

Preserved-path text cost was about 39–60% lower than in the historical
llvmpipe runs. Layout accounted for 6–35% of the remaining text cost across
both Iris Xe paths. The two paths' full paint medians were within 21 µs
in all seven Iris Xe scenes. In the llvmpipe ellipsis comparison above,
the scene path added 431–529 µs for the four listed paints.
Text-free and layout-only timings also moved between runs, so the historical
comparison cannot isolate the driver contribution.

On Iris Xe, text was 38–76% of preserved paint CPU time. Layout was
9–33% of text cost on that path, including 13% for infobar reshow and
9% for list moves. The rest includes glyph processing, per-label setup,
ellipsis overhead and draw submission. The scene path's text-free paints
cost 15–31% more than the preserved path on Iris Xe. This run covered the
FrameFlow tip, so the upstream comparison below still uses llvmpipe.

A first CPU profile used the preserved timing binary from the repository
root with `perf record -e cpu-clock:u -F 3999 --call-graph dwarf` and
`FRAMEFLOW_SCENARIO=channellist-page` or `infobar-zap` on display `:1`.
Of the stacks through `textScenarios`, 35 of 257 channel-list samples and
19 of 215 infobar samples included `eTextPara::blit`. Mesa's Gallium
library appeared below `flushTextBatch` in 32 and 12 samples, respectively.
Of those, 21 and 3 passed through `flushFillBatch`. These counts overlap
and the substring filter includes the full, text-free and layout-only
variants. The samples confirm that text-triggered fill submission reaches
the driver on hardware. Measuring its share requires isolating each
variant and restricting samples to the timed paint.

###### Isolated paint profiles

The follow-up used a temporary instrumented build of `60a7969b6b` on
the same Iris Xe display and preserved path. Each full, text-free and
layout-only variant ran separately for 3,000 measured units after six
warmups. The same `perf` event and frequency were used, with samples
retained only when their stack contained the timed paint wrapper.
This excluded startup, warmup and the harness's pre-paint `glFinish`.
Separate runs counted text batch submissions, solid fill batch draws
and solid fill draws made from inside `flushTextBatch`.

| Scene | Median CPU µs, full / no text / layout | Timed samples, full / no text / layout | Full samples in text flush, excluding fill | Full samples in fill via text flush |
| --- | ---: | ---: | ---: | ---: |
| Channel list page | 409.4 / 141.2 / 50.8 | 3,537 / 835 / 563 | 208 | 214 |
| Infobar zap | 342.2 / 182.2 / 19.7 | 2,790 / 1,205 / 214 | 121 | 55 |

The channel list submitted one fill batch per paint in both variants,
always through `flushTextBatch`, and one text batch in the full paint.
The fill path under `flushTextBatch` accounted for 214 of 3,537 full-paint
samples and 194 of 835 text-free samples. It represented under 1% of the
increase in sampled user CPU. The full paint had 1,026 samples (29%)
under `shortenWithEllipsis` and 616 (17%) under glyph drawing. The
layout-only variant follows its own path and skips ellipsis.

Infobar zap had 345 samples (12%) under glyph drawing, 127 (5%) under
`shortenWithEllipsis` and 574 (21%) in other text layout or paragraph
lifecycle code. Inside `flushTextBatch`, 55 full and 34 text-free samples
were in the fill path, a difference of about 1% of the increase in sampled
user CPU. Of the full samples in text flush excluding fill, 195 of 208
for channel list and 113 of 121 for infobar included Mesa driver frames.
These are stack sample estimates from one run per variant.

Infobar zap had the same draw counts as the channel list: one text
submission per full paint and one fill draw per paint in either variant,
always through `flushTextBatch`. Both layout-only variants submitted
zero text and fill batches. The measured fill draw count therefore stays
constant when text is enabled in these workloads. The channel list spent
more sampled CPU under ellipsis and glyph drawing.

###### Interleaved ellipsis timing

The two preserved-path builds differed only in the ellipsis fix in
`grc.cpp`. Both ran on Iris Xe on display `:1` with the same compiler,
dependencies and temporary timing harness. Seven measured pairs alternated
which binary ran first after a discarded warm-up pair. Each process took
300 timed paints per workload after 20 warm-up paints. Alongside the TV
scenes, the harness drew the failing Bold 28 label in a 719 px box. The
old build returned the 703 px prefix. The corrected build returned the
719 px prefix, including the additional `a`.

| Workload | Before, µs (range) | Corrected, µs (range) | Median paired change (range) |
| --- | ---: | ---: | ---: |
| Channel list page | 422.2 (395.7–619.1) | 402.7 (383.1–534.1) | −1.8% (−32.9% to +1.8%) |
| Infobar zap | 293.1 (275.3–427.5) | 294.5 (280.5–407.2) | −0.8% (−16.8% to +29.7%) |
| Tabbed ellipsis paint | 184.3 (172.6–273.0) | 289.5 (233.3–366.3) | +53.7% (+31.1% to +64.8%) |

The CPU columns report medians and ranges of the seven process medians.
The paired column compares each corrected run with its paired pre-fix run.
The earlier channel-list slowdown did not reproduce. Neither TV workload
showed a consistent slowdown. The tabbed paint was slower in all seven
pairs, by a median of 95.6 µs. That synthetic paint exercises the exact
search and draws the longer, correct result.

#### 8.0-next against the current tip

Upstream `8.0-next` (`a83437e557`) against the tip after the bordered glyph
cache (`c06c30400a`), both built from this harness (the baseline copy stubs
the newer test APIs). Five rounds, base and tip interleaved per round and
path, main thread CPU µs per unit, median of rounds (min–max in
`timing.py`). Host noise is about ±5–10%.

| Scene | Preserved | Scene path |
| --- | ---: | ---: |
| Infobar zap | 1,422 → 589 (−59%) | 1,967 → 1,032 (−48%) |
| Infobar reshow | 1,673 → 560 (−67%) | 2,112 → 1,023 (−52%) |
| Infobar layout only | 629 → 49 | 732 → 33 |
| Event description | 1,669 → 1,264 (−24%) | 2,367 → 1,885 (−20%) |
| Arabic list page | 1,115 → 960 (−14%) | 1,598 → 1,453 (−9%) |
| EPG list page | 721 → 621 (−14%) | 1,225 → 1,093 (−11%) |
| Channel list page | 941 → 821 (−13%) | 1,424 → 1,310 (−8%) |
| Channel list move | 433 → 393 (−9%) | 817 → 827 |
| Rounded list repaint | 513 → 421 (−18%) | 897 → 841 (−6%) |
| Text list repaint | 431 → 385 (−11%) | 841 → 791 (−6%) |
| Static full repaint | 321 → 309 | 768 → 812 |
| Blit list repaint | 411 → 389 | 779 → 828 |
| Glide, repeat and fade frames | 221–471 → 234–467 | 244–911 → 237–893 |

Text-free variants and frame-only scenarios are within noise. Most of
the per-frame GL savings (uniform cache, VAOs, state reuse) are spent on
llvmpipe's threads, which this CPU time leaves out; the draw call counts in
the host profile cover them. Arabic layout-only reads 160 → 233 µs on both
paths, but its rounds are bimodal with equal minimums (156 µs) and its
paint is faster, so it is not counted as a regression.

#### Text drawing profile

Callgrind of the preserved timing build at `8b9263c8b9` (main thread and
llvmpipe together; instruction counts, all three variants of each scene).
Channel list page, 7,488 labels and 59,176 drawn glyphs:

| Part | Instructions | Share of `renderText` |
| --- | ---: | ---: |
| `renderText` in `gDC::exec` | 233 M | 100% |
| Layout of labels (full lines, plain labels) | about 100 M | 43% |
| Ellipsis extra (364 cut labels: "…" box, 2 layouts each) | about 37 M | 16% |
| `eTextPara::blit` | 60 M | 26% |
| of it `renderGlyph` (clip, quad, batch bounds) | 34 M | 15% |
| of it `FTC_SBitCache_Lookup` per drawn glyph | 12 M | 5% |
| Text batch draws in llvmpipe (`drawBatchChecked`) | 112 M | outside, driver |

Per drawn glyph `blit` costs about 1,000 instructions: ~570 in
`renderGlyph`, ~200 for the FreeType bitmap lookup the atlas usually makes
unnecessary, and a stack `gPixmap` per glyph. In the infobar `blit` is only
26 M against 588 M for the picture blits of the same paints. The text
draw calls cost llvmpipe about 400 K instructions each on the main thread
(vertex processing and binning), which a receiver GPU does differently, so
this part says nothing about receivers.

Possible trims, each a few percent of host text cost:

- GLES: look the glyph up in the atlas by key before fetching its bitmap,
  placing it from the glyph's layout box; fetch only on a miss (−5%).
- `renderGlyph`: skip per-rectangle clipping when one clip rectangle
  contains the glyph.
- Ellipsis: keep the "…" box per font wrapper instead of laying it out
  per cut label.

#### Text plan

Agreed from the text timing. One commit per step, each timed with `TIME=1`
before and after and checked for identical readbacks.

1. **Atlas keys without pixel hashing.** A glyph bitmap depends only on its
   font registration (which fixes the render flags), pixel width and height,
   glyph index, its source (FreeType bitmap cache, rasterized fill or stroked
   border) and the border width. Pack these into the 64-bit atlas key, with
   a serial per registration so a replaced or freed registration can never
   alias another. Keys that do not fit fall back to the pixel hash, so the
   key stays exact.
2. **Cache bordered glyphs in the font layer (option A).** Each `Font`
   wrapper keeps its rasterized fill and stroked border bitmaps per glyph
   index and border width; glyphs share them instead of owning copies. The
   wrapper cache bounds the memory, and wrapper lifetime already covers
   glyphs that still use them. Works for every device context. Rejected
   option B, the atlas as the only bitmap store with lazily stroked glyphs:
   it couples layout to the GLES renderer, still needs bitmaps for software
   drawing and stroked metrics for layout, and atlas eviction strokes again.
3. **Ellipsis from one layout** (done, `6c4266c88c`). Lay the string out
   once; if it fits, draw that paragraph. Otherwise estimate every logical
   prefix's width from the full layout's pen positions, lay out the longest
   estimated "prefix…" and step by character while shaping, kerning or tabs
   make the estimate wrong. Chosen: the longest fitting prefix (today's
   shrink-only loop could stop short). Mixed-direction text, whose logical
   prefixes are not contiguous in the full layout, is binary searched.
4. ~~**Cache laid-out paragraphs** for unchanged text.~~ Dropped after
   measuring. Layout-only time bounds the gain: infobar reshow about 27 of
   590 µs (5%), channel list move 6–10 of 400 µs (2%); zaps and new pages
   bring new text and would miss. The bordered glyph cache already removed
   the expensive part of re-laying out unchanged text. A cache would need a
   key over text, registration, size, tab width, flags, border, width and
   marking, a memory bound, and copies of paragraphs that `renderText`
   realigns and offsets in place, plus another owner of shared glyph images.
   Revisit only if receiver timing shows layout far heavier than on the host.
4a. **Profile text drawing** (done, see "Text drawing profile"). Our own
   drawing code is about 1,000 instructions per glyph; most remaining
   host text cost is layout and llvmpipe processing the text draws.
   Candidate trims are small; none is started.
5. **Receiver timing** of the same scenes through TestLab.

### Evidence log

Record revision, change, risk, affected paths, checks, before/after metrics
and remaining uncertainty here. Receiver results are currently unverified.

- Intel Iris Xe host run (`72c0f3ab3d`). Both timing paths completed
  three rounds on Mesa 26.2.4. The preserved correctness path passed 20
  tests, then failed “ellipsis keeps the longest fitting prefix and draws
  it” at `tests/frameflow/renderer.cpp:932`. The assertion expected the
  next prefix plus ellipsis to exceed the available width. The runner
  stopped before scene-path correctness. The cause remains unverified.
  Both runs used the sibling `enigma2-build` dependencies, with a temporary
  pkg-config alias from the runner's `sigc++-2.0` lookup to staged
  `sigc++-3.0`.
  A same-host rerun on private Xvfb with llvmpipe (LLVM 22.1.2) also
  passed 20 tests and failed at line 932 before scene-path correctness.

- Ellipsis with layout controls (shared renderer code). In the Bold 28
  regression case, a 719 px box returned a 703 px prefix ending at a tab.
  The next prefix included an additional `a` and fit at exactly 719 px.
  Tabs move the pen without contributing a glyph to the prefix estimate.
  Newlines reset the pen, so an over-wide candidate can be followed by a
  longer fitting one. The fix checks actual layouts from longest to
  shortest for strings containing those controls. Both renderer paths
  passed all 21 checks on Iris Xe and all 21 on llvmpipe.
  The isolated Iris Xe channel-list rerun retained 4,008 timed samples.
  Ellipsis accounted for 1,183 (30%) and glyph drawing for 616 (15%),
  versus 29% and 17% before the fix. The single profiled median moved
  from 409.4 to 468.9 µs in separate runs. Seven interleaved pairs did
  not reproduce the channel-list slowdown. The tabbed regression workload
  paid a median 95.6 µs extra per paint with the corrected build.

- Ellipsis from one layout (moderate, shared; `6c4266c88c`) —
  `shortenWithEllipsis` lays the text out once and, if it fits, renderText
  draws that layout when there is no border or marking. Otherwise
  `eTextPara::prefixWidths` gives each logical prefix's width and
  `characterBoundaries` its byte offset, counting characters and escapes as
  `renderString` does; on a mismatch the old character-by-character loop
  runs. The cut is the longest prefix that fits with "…": the estimate picks
  one, a layout confirms it, the next character is tried while kerning
  against the ellipsis could let it fit, and too-wide candidates step down.
  Only fitting layouts update the estimate's error, so a prefix ending in a
  tab cannot push the cut back. Mixed-direction text is binary searched.
  Measuring now uses the label's tab width, as drawing does. A new test
  checks six texts (kerning, escapes, tabs, Arabic, mixed) at 127 widths
  against every longer prefix and compares drawn ellipsis text with the cut
  text, plain and bordered; without the forward step 22 checks fail. All 52 preserved-path
  earlier readbacks matched the previous build byte for byte; all 42
  renderer cases, the syntax configurations and both GLES shader variants
  passed. Ellipsized list paints fell 8–15% on the host; receiver timing
  remains unverified.
- Bordered glyph cache (moderate, shared; `899073c214`) — each `Font`
  wrapper keeps the rasterized fill and stroked border bitmap per border
  width and glyph index, up to 512 entries; glyphs past that own copies as
  before. Glyphs mark shared images, so `eTextPara::clear` skips them and
  `~Font` frees them; glyphs keep their wrapper alive. The cache is touched
  only in `appendGlyph` under the font lock. Failed bordered glyphs now free
  their partial images. All 103 readbacks of both renderer paths matched
  the previous build byte for byte. A new software test redraws a bordered
  paragraph after its sibling is freed and its wrapper evicted, and fills a
  wrapper past its limit through border widths. Under ASan the full
  preserved run is clean; freeing shared images in `clear` instead makes it
  fail with a double free in `~Font`. All 40 renderer cases, the syntax
  configurations and both GLES shader variants passed. Infobar paints fell
  39–61% on the host. Memory per bordered glyph is its two bitmaps (about
  2–3 KB at 34 px); receiver behaviour remains unverified.
- Glyph atlas key fix (`df6794f3cd`, fixup) — large glyphs the bitmap cache
  rejects are rendered directly from the face with other load flags than a
  bordered fill, so they get their own key source.

- Glyph atlas keys (low, GLES text; `19f428653c`) — `eTextPara::blit` passes
  a key built from the registration serial, pixel width and height, glyph
  index, bitmap source and border width; `renderGlyph` hashes the pixels only
  for a zero key. Registration serials are never reused, so a replaced or
  freed registration cannot alias another. Values outside the packed ranges
  fall back to the pixel hash, and hashed keys clear the identity bit. All
  107 readbacks of both renderer paths, including the new TV text scenes,
  matched the previous build byte for byte. A new test draws one glyph in two
  faces, two sizes and with a border; dropping the registration and size from
  the key makes it fail. All 40 renderer cases, the syntax configurations and
  both GLES shader variants passed. Text paints fell 3–30% on the host;
  receiver timing remains unverified.

- Recorder (moderate, TestLab builds only) — the producer stamps the occupied
  gRC queue slot under its existing lock. The consumer samples after unlock
  and retains peak depth and wait on the rendering thread. The EGL frame
  boundary records pixels, lag and timing in GlesTestLab's reserved vector.
  The UI serializes after capture. Tested bounded capture, dropped frames,
  schema alignment and peak reset locally. GPU and scanout timing unverified.

- Single-rectangle clipping (moderate, shared; merged in #4158) — compared
  direct and in-place results, rectangle ordering and extents with the general
  intersection algorithm across 180,000 input pairs including multi-rectangle
  regions. In the local host test 10,000 repeated in-place single-rectangle
  clips went from 10,000 allocations to zero. This is an allocation count, not
  a receiver frame-time result. Representative device smoke tests remain
  unverified.

- Selection gradient (moderate, GLES event and synchronous; merged in #4158) —
  transfer the opcode's gradient through the pending gesture and prepare
  opacity once per target. Native tests cover all 256 alpha values, gradient
  storage identity, superseded tokens and fast-repeat retargeting. Device
  visuals unverified.

- Event cadence (moderate, event deadlines only) — gRC compares and waits
  in microseconds. The optional GLES clock accepts a measured rate via EGL
  or a manual millihertz setting. Host tests cover missing and malformed
  rates, fractional timing, jitter and long stalls. EGL and non-EGL translation
  units checked locally. Device pacing and automatic rate discovery unverified.

- Presentation merging (high, opt-in paced GLES only) — the first frame
  presents immediately. A completed repaint before the next deadline updates
  captures, targets and tokens but leaves the pending wakeup in place.
  Tested early, on-time and overdue requests with a simulated clock.
  Device checks for live windows, rapid repeats and wrap landings are pending.

- Damage retirement (high, opt-in unscaled preserved swaps) — compose the
  previous damage first. Only after a successful swap retain the bounding
  rectangle of the bar and target, the two differences from the after-frame.
  Tested 38 successive forward/reverse moves, a jump, failed containment
  and once-per-cycle erasure in the host model. Surface preservation, stale
  pixels and retarget snapshot bandwidth still need receiver measurement.

- GLES shader submission (low, GLES only; perf/shader-state) — removed six
  redundant array buffer bind sites and set invariant sampler indices once per
  linked program. `GLES_CHECK=1 tests/frameflow/run.sh` exercises real
  offscreen draws on Mesa llvmpipe for the GLES2 and GLES3 shader paths,
  including alternating programs, previous/current textures and shader
  reinitialization. Pixel checks passed locally. This does not measure
  receiver GPU performance.

- Shader uniform cache (low, GLES only; perf/shader-uniforms) — scalar and
  vec4 uniforms are cached per linked program and reset on link and release.
  Host profile: 38 to 41% fewer GL calls per animation frame.

- Scene framebuffer queries (low, scene path; perf/shader-uniforms) — return
  before saving GL state when the framebuffer exists. The `glGetError` drain
  stays, as later checks expect cleared errors. Host profile: 46 to 48% fewer
  GL calls per scene paint.

- Vertex array objects (moderate, GLES3 only; perf/shader-uniforms) — one VAO
  per vertex layout; GLES2 and failed creation keep per-draw attributes.
  Attributes are never set at init, where another shader's VAO may be bound;
  the GLES3 reinitialization pixel test caught that. Host profile: 8 to 17%
  fewer GL calls. The text vertex buffer rebuild path is untested.

- Rounded corners in one pass (low to moderate, GLES; FrameFlow commit) —
  solid rounded fills send the visible corner squares as geometry to the
  advanced shader, one draw per rectangle, instead of one scissored full-area
  draw per corner. The bands stay one basic-shader batch. Host profile: 50%
  fewer GL calls per rounded list paint (47% on the scene path), 16 draws
  instead of 37, no vertex allocation per shape. Full-frame comparison against
  the previous version: identical on the preserved path; on the scene path 4
  antialiased corner pixels differ by one level per channel, from varying
  interpolation over smaller triangles. Gradients and borders keep one
  full-area draw. Device fill-rate is unmeasured.
  With a scaled OSD the old corner scissor rounded outward to whole pixels,
  so a translucent colour was blended twice where a corner meets a band. At
  2/3 and 3/4 scale, 218 and 201 seam pixels were too red. Corner and band
  geometry now share the projected edge, so each pixel is drawn once.
  "translucent rounded corners are drawn once on a scaled OSD" checks this:
  8.0-next fails it, FrameFlow passes it on every variant.
  On an odd side with the radius at least half of it, the corner squares
  and bands shared the middle row or column, so source-over fills blended it
  twice (8.0-next does the same with its per-corner scissored draws: 81
  pixels for an 81x41 rectangle with radius 40). The bottom and right pieces
  now end one short there, so all pieces are disjoint and every pixel is
  drawn once in both blend modes; all corners go in one draw again.
  "pill-shaped rounded rectangles draw each pixel once" checks this. The
  GlesTestLab shape check (`perf/gles-draw-state-safe`) does the same on a
  receiver.
  CPU time to submit the rounded list paint (median of 5 runs, llvmpipe with
  rasterization deferred to the flush, one pinned core): `8.0-next` 163 µs,
  plus shader-state and shader-uniforms 157 µs, plus one-pass corners 133 µs
  on the preserved path; 169, 152 and 139 µs on the scene path. GL calls for
  the same paint: 687, 321 and 160 (scene 856, 403 and 214). The 21 saved
  draws cost about 0.6 to 1.1 µs each on this host. Frame time is dominated
  by rasterization and did not change measurably. On a receiver, slower cores
  and vendor drivers make each draw more expensive; `rect_us` and `round=`
  in the `[e2egl:frame]` trace give the device figure.

- Scene framebuffer state (moderate, GLES; `e1ba69e623`) — track the draw
  framebuffer through painting, presentation, captures and animation. Reuse
  the scene viewport and resolve scissors from the tracked binding. Keep
  the error checks for copies, readback and text, and drain earlier errors
  before compact captures and cold texture uploads. Scene paint calls fell
  17–48% on llvmpipe. All six syntax configurations, the DreamNextGen syntax
  check, the GLES2 and GLES3 shader checks and all 24 renderer cases passed.
  RGB readbacks matched byte for byte across 44 preserved and 43 scene frames.
  The scene test also produced identical pixels with `GL_INVALID_ENUM`
  pending before the first icon upload. Receiver behavior and timing remain
  unverified.

- Paint clip region reuse (moderate, GLES paints and shared `setClip`;
  `8628ccde6b`) — reuse the clipped rectangles for batch overlap tests and
  drawing. Preserve the individual blit rectangles so scaled source
  coordinates are rounded as before. Checked empty, invalid, single and
  multi-rectangle regions against the general intersection, including
  using the input as the destination. The warmed region test completed
  20,000 intersections with zero allocations. The six build configurations,
  both GLES shader variants and all 26 renderer cases passed. The baseline
  and optimized renderers produced byte-identical RGB readbacks for 45
  preserved and 44 scene frames, including a scaled blit across two bands
  with an explicit clip and an offset. Receiver timing and rendering remain
  unverified. In the frame trace, `blit_us` now starts after clip preparation
  and batch overlap checks.

- Text blit clip reuse (moderate, shared; `cb43cd3a21`) — intersect the
  surface and paragraph rectangles together, then reuse the device context
  region for the glyph pass. The warmed single-rectangle profile removed
  three allocations per label. The offset multi-rectangle test passed on
  software and GLES. The baseline and clip-only builds produced identical
  RGB readbacks across 46 preserved and 45 scene frames. Banded clips can
  still allocate a temporary region. Receiver timing remains unverified.
  A later amendment adds `GEGLDC_CHECK_STATE`: before each scissor and
  scene bind it compares the tracked binding and scene viewport with GL,
  warns once and resyncs. RENDER_CHECK builds enable it and fail on any
  mismatch. PROFILE and release builds leave it out. A raw
  `glBindFramebuffer` swapped in for a tracked bind failed every scene test.

- Font wrapper reuse (moderate, shared; `bfb72f8b10`) — keep up to eight
  wrappers per registered face, keyed by pixel width and height, tab width
  and font role. Re-registering or clearing faces discards their cached
  wrappers. FreeType owns the live face and size handles. Tests cover width
  compression, tab widths, kerning across same-alias font roles and font
  registration changes. The six build configurations, both GLES shader
  variants and all 30 renderer cases passed. The same 91 captured frames
  matched the clip-only build byte for byte. Receiver behavior and timing
  remain unverified.

- Font registration lifetime (moderate, shared; `d2fd4e65b3`) — re-registering
  an alias or `ClearFonts` deleted the `fontListEntry` while laid-out
  paragraphs and glyphs still held wrappers pointing at it, so blitting old
  text read freed memory. This predates the wrapper cache. Each entry now
  counts its wrappers. Replaced entries drop their cached wrappers and are
  retired, then freed with their FreeType face once the count reaches zero.
  Entries still in use at shutdown are leaked on purpose. A new renderer
  test blits a paragraph, re-registers its alias, clears all fonts and blits
  it again with identical pixels. Under ASan the old code reports a
  heap-use-after-free in `FTC_Face_Requester` from `eTextPara::blit`. The
  fixed code is clean. All 32 renderer cases passed. Text paint GL calls
  (49/67) and allocations (62 per unit) are unchanged. The font wrapper test
  now restores the forced replacement glyphs and the registered fonts.

- Blit texture filters (low to moderate, GLES; `cf182adf46`) — track 64
  recent filter settings in the texture manager. Deletion invalidates the
  texture name. Graphics release, context reset and callbacks dispatched
  through the EGL device context clear the cache. The renderer test passed
  for alternating nearest and linear filtering, a GL callback and texture
  replacement on both paths. All 91 existing RGB readbacks matched the
  baseline. GLES2, GLES3 and DreamNextGen passed syntax checks. Receiver
  behavior and timing remain unverified.

- Text layout buffers (moderate, shared; `b2464f9054`) — retain decoder
  storage for inputs up to 1,024 bytes and one empty glyph buffer with
  capacity of up to 1,024 entries. Together they retain up to 80 KiB of
  CPU memory on the x86-64 host, plus vector bookkeeping. A live paragraph
  owns its glyphs. Destruction clears glyphs and font references before
  returning reusable storage under the FreeType lock. A regression test
  redraws a live styled, shaped and wrapped paragraph after a
  1,400-character layout and a short layout. Its bounds and pixels matched
  on both paths. With texture filtering and layout reuse integrated, all
  six syntax configurations, both GLES shader variants and all 36 renderer
  cases passed. The baseline and integrated builds produced byte-identical
  readbacks for all 97 frames, including both new tests. Receiver behavior
  and timing remain unverified.

- GPU timing (moderate, opt-in GLES TestLab) — timed only event composition
  with a bounded query ring. Tested extension dispatch on llvmpipe for both
  shader paths, and delayed result attribution in the recorder. Unavailable
  samples remain missing. Physical receiver support and scanout are unverified.

- Retained row snapshots (high, opt-in unscaled preserved swaps) — the
  existing two textures alternate. After seeding both, refresh the spare from
  the union of stale rows and current writes. Drop reuse on unknown writes,
  spinner updates or gesture reset. No additional GPU storage. The host model
  matched complete copies over 19 moves including an unrelated row update.
  With two adjacent repainted rows, the model copies three rows instead of
  twenty after warmup. Real clip sizes and driver bandwidth are unverified.

- Host matrix — syntax checks passed for the shared translation units with
  default and HiSilicon dispatch, synchronous painting without EGL, GLES2,
  GLES3 with TestLab, and synchronous painting with EGL. No target build,
  accelerator execution or receiver comparison is implied by these checks.

- Selection command construction (moderate, shared painter; merged in #4158) —
  the listbox moves its selection spec into the painter, which moves it into
  the queue-owned command after capability and lock checks. Public submission
  and completion semantics are unchanged. Checked with and without EGL and ran
  the host suite. Target allocation profiles remain pending.

- Selection latency (moderate, TestLab only) — the latest press carries the
  listbox invalidation timestamp through the queue to the first successful
  presentation of that target. Stage deltas separate callbacks, painter work,
  queue wait, renderer preparation and composition through swap. Tested timing
  field propagation and missed-slot arithmetic. These timestamps start at
  listbox navigation and exclude input driver delays and physical scanout.

- Animation review (high, listbox and event GLES) — host tests cover pending
  cancellation followed by a move, failed snapshot bookkeeping, one-time
  damage restoration after gesture reset and delayed press sampling. The
  six syntax configurations and Mesa GLES2 and GLES3 shader checks passed.
  Code review confirmed that window starts already preempt before capture.
  The renderer now makes that order explicit and releases abandoned snapshots.
  The checks above still need receiver or fault injection coverage.

- Host profile (host, Mesa) — PROFILE=1 counts heap allocations and GL
  calls per warm unit on both selection paths; results and ranking under
  [Host profile](#host-profile). The scenario counts match the trace's
  debug groups exactly, and two runs gave identical numbers. The profiling
  mode is compiled only into the PROFILE binaries; RENDER_CHECK still passes.

- Renderer tests (host, Mesa) — RENDER_CHECK runs the real gEGLDC on llvmpipe
  in an Xvfb window for both selection paths and reads back the presented
  window. Against the code before the animation review fixes it reproduces
  the stale OSD frame after a damage gesture and the bar vanishing on an empty
  scene flush. They exposed that a move following a cancellation in one paint
  composed over a before-frame with the old geometry, so the listbox now snaps
  in that cycle, including a scroll that keeps the selection rect. OSD moves
  always report success, so the hardware scaler is never enabled as well. They
  wait for a current context and a complete frame instead of blanking the
  screen or remapping a gesture drawn under the old viewport. Injected
  eglMakeCurrent and frame copy failures reproduce both problems on the earlier
  code. A later review added a popup drawn over the moving bar (the gesture
  now ends) and an OSD retry while the gesture is paused (gRC busy-waited).
  Not covered: hardware 2D renderers and driver-specific swap behaviour.
