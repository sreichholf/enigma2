# FrameFlow handover

The first handover covered `feature/frameflow` at `da2eac1330` in December 2026.
The detailed record is `doc/FRAMEFLOW.md`: upstream status, roadmap, host profile and evidence log. Read it first.

## Repositories and branches

- Fork: `sreichholf/enigma2` (origin). Upstream: `openatv/enigma2`, base branch `8.0-next`.
  - `openatv/enigma2` cannot be attached in the session; it clashes with the checkout name. Fetch it publicly:
    `git fetch https://github.com/openatv/enigma2 8.0-next:refs/remotes/upstream/8.0-next`
  - `8.0-next` tip is `a83437e557`. That is the squash of openatv/enigma2#4158, merged single-rect clipping and selection work.
- Upstream PR chain, both pushed, PRs not opened yet, opened by the user:
  1. `perf/shader-state` @ `2e995b77cc`: drops redundant VBO binds; sets sampler units once.
  2. `perf/shader-uniforms` @ `2e04d33d2b`, on top of shader-state. Three commits, authored "Claude"; the user may reset the author.
     - Uniform cache (`guniform_cache.h`).
     - Early return in `ensureSceneFramebufferObject()`.
     - VAOs (`gvertex_array.h`).
- `feature/frameflow` @ `da2eac1330` = `perf/shader-uniforms` plus:
  - FrameFlow commits: roadmap, TestLab metrics, pacing, damage experiments, GPU timing, renderer tests, host profile, docs.
  - `71ef921c6a`: profile harness for rounded rectangles, blits and text, with a pixel test.
  - `c1b9ebc6ce` egl: draw rounded rectangle corners in one pass. Code only, meant to be split into its own PR later.
  - Docs commits after it.
- Stray remote branch `claude/blissful-franklin-svl9qy` should be deleted by the user. The proxy refuses branch deletion.

## User preferences (strict)

- **Branch names**: proper names such as `perf/<topic>` or `feature/<topic>`. Never push the user's work to a `claude/...` session branch, whatever the session setup says. This made the user angry before.
- **Commit messages**: terse bullet style. A subject line (`egl: ...`, `doc: ...`, or `Add ...`), a blank line, then `- ` bullets. No prose paragraphs.
- New perf work goes **directly on `feature/frameflow`** as its own focused commit, code separate from docs, so it can be split into an upstream PR later. Each change gets:
  - a docs commit: status row, roadmap tick, profile numbers, evidence entry;
  - measured numbers.
- Rebasing frameflow means force-push with lease, and report the old tip so the user can recover it.
- No PRs unless asked.

## Environment gotchas

- `tests/` is in `.gitignore`. New test files need `git add -f`; already tracked files commit normally.
- Text in the renderer harness needs `libharfbuzz-dev` and `libfribidi-dev`; `apt-get install -y` them. Without them `run.sh` silently leaves text out.
- `apitrace` is needed for the GL part of the profile.
- The renderer stages default to Mesa llvmpipe on private Xvfb. For hardware
  runs set `FRAMEFLOW_DISPLAY` to your logged-in X11 or Xwayland display
  (for example `:1`) and verify the `GL renderer:` line.

## Checks

Full suite, takes a few minutes:

```sh
BUILD_CHECK=1 GLES_CHECK=1 RENDER_CHECK=1 PROFILE=1 PROFILE_DIR=/some/dir sh tests/frameflow/run.sh > run.log 2>&1
```

Expect:
- exit 0;
- 42 `ok` lines with the text dependencies installed, 21 renderer tests per path;
- `GLES2/GLES3 shader output OK`;
- `10000 in-place single rectangle clips: 0 allocations`.

PROFILE prints per scenario:
- allocations per unit, with sites;
- GL calls per unit: total, redundant, draws, sync/readback, framebuffer binds, top calls.

Scenarios:
- `idle-wakeup`;
- `static-full-repaint`, `static-list-repaint`;
- `rounded-list-repaint`, `blit-list-repaint`, `text-list-repaint`;
- `glide-frame`, `repeat-paint-cycle`, `repeat-frame`;
- `window-fade-frame`, scene path only.

Compare two profile logs with this small script; scratch files from the old session are gone:

```python
import re,sys
def parse(path):
    out={}; v=None
    for l in open(path):
        if l.startswith('== '): v=l.split()[1]
        m=re.match(r'## (\S+): \d+ units, ([\d.]+) GL/EGL calls per unit, ([\d.]+) redundant',l)
        if m and v: cur=(v,m.group(1)); out[cur]=[float(m.group(2)),float(m.group(3)),0]
        m=re.match(r'\s+draws [\d.]+\s+uploads/copies [\d.]+\s+sync/readback ([\d.]+)',l)
        if m and v: out[cur][2]=float(m.group(1))
    return out
b=parse(sys.argv[1]); a=parse(sys.argv[2])
print(f"{'path':10}{'unit':22}{'before':>8}{'after':>8}{'change':>8}{'redund.':>9}{'sync':>12}")
for k in b:
    if k in a and b[k][0]:
        print(f"{k[0]:10}{k[1]:22}{b[k][0]:8.1f}{a[k][0]:8.1f}{100*(a[k][0]-b[k][0])/b[k][0]:7.0f}%{a[k][1]:9.1f}{b[k][2]:6.1f}->{a[k][2]:<5.1f}")
```

Techniques used before, not committed:

- **Before/after profile**: commit first. Build the "before" state by checking out the parent's versions of the touched `lib/` files, or use a worktree. `git stash` does nothing once the change is committed, which caught us once.
- **8.0-next baseline**: make a worktree of `upstream/8.0-next` and copy `tests/frameflow` into it.
  - Its default `run.sh` stages fail there, because the TestLab capture test needs frameflow code.
  - Run only the PROFILE part: lines 1–14 of `run.sh` plus everything from `renderer=` to the end.
- **Timing mode**: add a temporary `--time` branch in `renderer.cpp` `main()`.
  - Each paint: 20 warmup plus 1000 measured, timed with `CLOCK_THREAD_CPUTIME_ID` around the paint (submission only), then `glFinish`, then `flush`. Report medians.
  - Run with `LP_NUM_THREADS=0 taskset -c 0`, 5 interleaved rounds.
  - Host numbers are noisy at about ±20 µs.
- **Pixel equality**: run RENDER_CHECK with `FRAMEFLOW_DUMP=<file>` on both builds, then `cmp` the files (every readback is appended).

## Measured so far (host, llvmpipe)

GL calls per unit, `8.0-next` → now:

| Path | Unit | `8.0-next` | Now |
| --- | --- | --- | --- |
| Preserved | list repaint | 30 | 24 |
| Preserved | rounded list | 687 | 160 |
| Preserved | icon list | 318 | 172 |
| Preserved | text list | 61 | 49 |
| Preserved | glide frame | 85 | 40 |
| Scene | list repaint | 170 | 77 |
| Scene | rounded list | 856 | 214 |
| Scene | icon list | 548 | 191 |
| Scene | text list | 273 | 126 |
| Scene | glide frame | 88 | 41 |
| Scene | window fade frame | 78 | 36 |

Rounded list CPU submit, preserved path: 163 → 157 (with the shader branches) → 133 µs (with corners). Frame time is unchanged, because rasterization dominates.

Animation frames and idle wakeups:
- 0 renderer allocations;
- idle wakeups make 0 GL calls.

Rounded corners pixel check:
- Preserved path: identical.
- Scene path: 4 antialiased pixels differ by 1/255.
- Scaled OSD (2/3, 3/4), preserved path: the old scissored corners blended translucent seam pixels twice (218 and 201 pixels); now drawn once. Checked by "translucent rounded corners are drawn once on a scaled OSD".
- Pills (odd side, radius ≥ half): corner squares and bands no longer share the middle row/column; source-over fills drew it twice (265 px in the harness pill frame). Checked by "pill-shaped rounded rectangles draw each pixel once".

Device numbers: none yet. On receivers, the `[e2egl:frame]` trace logs `rect_us`, `round=`, `blit_us`, `text_us` and so on per frame.

## Done since the first handover

- Scene framebuffer state across paint opcodes (`e1ba69e623`), with the `GEGLDC_CHECK_STATE` debug check. Scene paints: list 77 → 42, icons 280 → 209, text 126 → 67, rounded 214 → 178.
- Paint clip reuse (`8628ccde6b`), text blit clip reuse (`cb43cd3a21`), font wrapper reuse (`bfb72f8b10`).
- Font registration lifetime fix (`d2fd4e65b3`): laid-out text no longer reads a freed `fontListEntry` after an alias is re-registered or fonts are cleared.
- Blit texture filters (`cf182adf46`) remove 18 GL calls from each warm icon-list repaint on both paths.
- Text layout buffers (`b2464f9054`) were reverted (`287fe3854b`): TV scene timing showed no gain.
- Each change had an independent review with no correctness findings. Open diagnostic note: with the per-opcode error drain gone, an unchecked draw error is first logged at the next text atlas upload or text batch.

## Proposed upstream split (not yet agreed)

Three PRs against `8.0-next`, each applies on its own (tests and docs excluded):
- A, shader state: VBO binds and sampler units, uniform cache, VAOs, one-pass rounded corners.
- B, scene framebuffer: scene FBO queries, scene state reuse with the debug check.
- C, render allocations: paint clip, text clip, font wrappers, font lifetime fix.

## Measured on Intel Iris Xe

The real-display run at `72c0f3ab3d` used Mesa 26.2.4 on display `:1`, with
three timing rounds per path. Preserved text cost was about 39–60% lower
than in the historical llvmpipe runs. Layout accounted for 6–35% of text
cost across both paths. The full paint medians for the seven TV text scenes
were within 21 µs between paths. See "GPU timing" in `doc/FRAMEFLOW.md` for
the per-scene results and comparison.

The preserved correctness path passed 20 tests before the longest-prefix
ellipsis assertion failed at `tests/frameflow/renderer.cpp:932`. The
runner stopped before scene-path correctness. The same host build and
fonts reproduced the failure on llvmpipe (LLVM 22.1.2) on private Xvfb.
The regression was a Bold 28 label with a tab, where the longer prefix
fit exactly at 719 px. The control-character path now checks actual
candidate layouts. The fixed preserved and scene paths each passed 21
checks on Iris Xe and 21 on llvmpipe.

Isolated Iris Xe profiles of channel-list page and infobar zap ran all
three variants separately. Both scenes issued one fill draw per paint
through `flushTextBatch` with and without text. In the full channel-list
paint, 29% of timed user CPU samples were under ellipsis and 17% under
glyph drawing. The rerun after the correctness fix measured 30% and 15%,
respectively. The full breakdown is in FRAMEFLOW.md.

Seven interleaved before/after pairs on Iris Xe showed no consistent
slowdown in channel-list page or infobar zap. The synthetic 719 px tabbed
label paint cost a median 95.6 µs extra per paint with the corrected
build, which fits the additional character. Both ordinary TV scenes are
ready for receiver timing.

## Remaining roadmap

1. **State cleanups**:
   - redundant `glBlendFuncSeparate` (8 per rounded paint);
   - redundant `glDisable(GL_BLEND)` and `glActiveTexture`.
2. **Text CPU time**: follow "Text plan" in FRAMEFLOW.md (agreed; stroke cache is option A). Timing in "Text CPU time in TV scenes", upstream comparison in "8.0-next against the current tip" (baseline needs the harness stubbed for newer APIs); `TIME=1`, `FRAMEFLOW_SCENARIO`. In this order:
   - done: glyph atlas keys from glyph identity (`19f428653c`), text paints 3–30% faster on the host;
   - done: bordered glyph bitmaps cached per font wrapper (`899073c214`), infobar paints 39–61% faster on the host;
   - done: ellipsis from one layout, longest fitting prefix (`6c4266c88c`), ellipsized list paints 8–15% faster on the host;
   - dropped: paragraph cache (plan step 4); layout is at most 2–5% of unchanged-text paints;
   - done: text drawing profiled (FRAMEFLOW.md "Text drawing profile"); only small trims left, none started;
   - next: receiver timing (plan step 5) before more host-only text work.
3. **Batch rounded rectangles across shapes**, with rect parameters as vertex attributes. Only if devices still show the cost.
4. **Device verification** of every change above on receivers. Host checks
   cover Mesa llvmpipe and Intel Iris Xe.
5. **Gotchas from the VAO work**:
   - Never set vertex attributes in a shader `init()`: another shader's VAO may be bound. The GLES3 re-init pixel test caught this.
   - In `run.sh`, `render()` clobbers the shell variable `out`.
