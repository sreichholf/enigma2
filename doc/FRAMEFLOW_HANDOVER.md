# FrameFlow handover

State as of `feature/frameflow` @ `da2eac1330`, December 2026.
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
- Mesa llvmpipe plus Xvfb. Use `LIBGL_ALWAYS_SOFTWARE=1`.

## Checks

Full suite, takes a few minutes:

```sh
BUILD_CHECK=1 GLES_CHECK=1 RENDER_CHECK=1 PROFILE=1 PROFILE_DIR=/some/dir sh tests/frameflow/run.sh > run.log 2>&1
```

Expect:
- exit 0;
- 24 `ok` lines: 12 renderer tests on each of the two paths;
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
- **Pixel equality**: temporarily dump `Screen::pixels` from a test via an env var. Build before and after, then `cmp` the dumps.

## Measured so far (host, llvmpipe)

GL calls per unit, `8.0-next` → now:

| Path | Unit | `8.0-next` | Now |
| --- | --- | --- | --- |
| Preserved | list repaint | 30 | 24 |
| Preserved | rounded list | 687 | 160 |
| Preserved | icon list | 318 | 190 |
| Preserved | text list | 61 | 49 |
| Preserved | glide frame | 85 | 40 |
| Scene | list repaint | 170 | 77 |
| Scene | rounded list | 856 | 214 |
| Scene | icon list | 548 | 280 |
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

Device numbers: none yet. On receivers, the `[e2egl:frame]` trace logs `rect_us`, `round=`, `blit_us`, `text_us` and so on per frame.

## Next step (agreed direction, not started)

**Scene path per-opcode cost**, as its own commit on frameflow. The same paints cost 1.5–3× more GL calls on the scene path:

| Paint | Preserved | Scene |
| --- | --- | --- |
| List | 24 | 77 |
| Icons | 190 | 280 |
| Text | 49 | 126 |

Causes:
- `gEGLDC::exec` calls `bindSceneFramebuffer()` (`gegldc.cpp` ~2877) for every drawing opcode, and also for flush and animation start. Each call rebinds the same framebuffer and viewport: 13–22 redundant pairs per paint.
- `ensureSceneFramebufferObject()` (~2695) keeps a `glGetError` drain on its early-return path, which runs per opcode (14–27 per paint). It was kept on purpose: later `glGetError` checks expect earlier errors to be cleared.
  - Before removing it, review the consumers: the drains at ~2348, ~3059 and ~3982, the text render failure path, and frame copy failure handling.
  - The renderer test fault injection (`glCopyTexSubImage2D` and `glGetError` overrides in `tests/frameflow/renderer.cpp`) covers the frame copy failure case.
- `setGlScissor()` (~1377) calls `currentFramebufferIsScene()` (~2621), which runs `glGetIntegerv(GL_FRAMEBUFFER_BINDING)` per scissor. Track the bound framebuffer in gEGLDC state instead. Every path that binds a framebuffer must update that state: snapshots, captures, window animations, text atlas, and context loss/reinit.

Risk: moderate. The scene path is shared by window animations and OSD scaling. Both renderer variants and the OSD/context failure tests exercise it.

## After that (from the roadmap)

1. **Clip scratch region**: fill, rectangle and blit each allocate 2 one-rect regions, at `exec` (~4886/4906/4960) and in `executeFill` :1789, `executeRectangle` :1806 and `executeBlit` :2095. `setClip` adds 1 more at `grc.cpp:1425`. Reuse one scratch `gRegion` with in-place `&= eRect`. Low risk.
2. **State cleanups**:
   - 2 `glTexParameteri` per blit;
   - redundant `glBlendFuncSeparate` (8 per rounded paint);
   - redundant `glDisable(GL_BLEND)` and `glActiveTexture`.
   Best done with the framebuffer state tracking above.
3. **Text layout allocations**: 7 per `renderText`, including a new `Font` per call from `fontRenderClass::getFont` (`font.cpp:306`), and 3 regions in `eTextPara::blit` (`font.cpp:1175`–`1177`).
4. **Batch rounded rectangles across shapes**, with rect parameters as vertex attributes. Only if devices still show the cost.
5. **Gotchas from the VAO work**:
   - Never set vertex attributes in a shader `init()`: another shader's VAO may be bound. The GLES3 re-init pixel test caught this.
   - In `run.sh`, `render()` clobbers the shell variable `out`.
