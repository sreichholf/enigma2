"""FrameFlow profile report (run.sh PROFILE=1).

    profile.py BINARY SITES.tsv [TRACE.dump]

Allocations: the renderer --profile run writes one line per call stack;
stacks are resolved with addr2line and grouped by the first frame outside
the C++ library. Frames in tests/frameflow are the harness's own opcode
parameters, which gPainter allocates the same way in production.

GL: an `apitrace dump -v` of the same run. Units are delimited by
glPushDebugGroupKHR("<scenario> <n>"). State is tracked across the whole
trace (warmup included), so a call is redundant when it sets state to the
value it already has.
"""
import collections
import re
import subprocess
import sys

LINE = re.compile(r'^(\d+) (\w+)\((.*)\)(?: = (.*))?$')


def args_of(text):
    # Split "a = 1, b = {1, 2}, c = "x"" at top-level commas.
    out, depth, cur, quote = [], 0, '', False
    for ch in text:
        if ch == '"':
            quote = not quote
        if not quote:
            if ch in '{[(':
                depth += 1
            elif ch in '}])':
                depth -= 1
            elif ch == ',' and depth == 0:
                out.append(cur.strip())
                cur = ''
                continue
        cur += ch
    if cur.strip():
        out.append(cur.strip())
    vals = []
    for a in out:
        vals.append(a.split(' = ', 1)[1] if ' = ' in a else a)
    return vals


class State:
    def __init__(self):
        self.s = {}
        self.unit = 'GL_TEXTURE0'
        self.prog = '0'
        self.vao = '0'
        self.tex = {}

    def set(self, key, value):
        old = self.s.get(key)
        self.s[key] = value
        return old == value

    def key_value(self, fn, a):
        """Returns (key, value) for state-setting calls, else None."""
        if fn == 'glUseProgram':
            return ('prog',), a[0]
        if fn == 'glActiveTexture':
            return ('unit',), a[0]
        if fn == 'glBindTexture':
            return ('tex', self.unit, a[0]), a[1]
        if fn == 'glBindBuffer':
            if a[0] == 'GL_ELEMENT_ARRAY_BUFFER':
                return ('ebuf', self.vao), a[1]
            return ('buf', a[0]), a[1]
        if fn == 'glBindVertexArray' or fn == 'glBindVertexArrayOES':
            return ('vao',), a[0]
        if fn == 'glBindFramebuffer':
            return ('fb', a[0]), a[1]
        if fn in ('glEnable', 'glDisable'):
            return ('cap', a[0]), fn
        if fn in ('glBlendFunc', 'glBlendFuncSeparate'):
            v = tuple(a) if fn == 'glBlendFuncSeparate' else (a[0], a[1], a[0], a[1])
            return ('blendfunc',), v
        if fn in ('glBlendEquation', 'glBlendEquationSeparate'):
            return ('blendeq',), tuple(a)
        if fn in ('glScissor', 'glViewport', 'glClearColor', 'glColorMask', 'glBlendColor'):
            return (fn,), tuple(a)
        if fn == 'glPixelStorei':
            return ('pixelstore', a[0]), a[1]
        if fn.startswith('glUniform'):
            return ('uni', self.prog, a[0]), tuple(a[1:])
        if fn == 'glTexParameteri' or fn == 'glTexParameterf':
            t = self.s.get(('tex', self.unit, a[0]))
            return ('texparam', t, a[1]), a[2]
        if fn in ('glEnableVertexAttribArray', 'glDisableVertexAttribArray'):
            return ('attrib', self.vao, a[0]), fn
        if fn == 'glVertexAttribPointer':
            return ('attribptr', self.vao, a[0]), (tuple(a[1:]), self.s.get(('buf', 'GL_ARRAY_BUFFER')))
        return None

    def apply(self, fn, a):
        kv = self.key_value(fn, a)
        if kv is None:
            return None
        redundant = self.set(*kv)
        if fn == 'glActiveTexture':
            self.unit = a[0]
        elif fn == 'glUseProgram':
            self.prog = a[0]
        elif fn.startswith('glBindVertexArray'):
            self.vao = a[0]
        elif fn == 'glBindFramebuffer' and a[0] == 'GL_FRAMEBUFFER':
            self.set(('fb', 'GL_DRAW_FRAMEBUFFER'), a[1])
            self.set(('fb', 'GL_READ_FRAMEBUFFER'), a[1])
        return redundant


SYNC = ('glGetError', 'glFinish', 'glReadPixels', 'glClientWaitSync', 'glGetQueryObjectui64vEXT', 'glGetQueryObjectuivEXT')
DRAW = ('glDrawArrays', 'glDrawElements')
UPLOAD = ('glTexImage2D', 'glTexSubImage2D', 'glBufferData', 'glBufferSubData', 'glCopyTexSubImage2D', 'glCopyTexImage2D', 'glBlitFramebuffer')


def gl_report(path):
    st = State()
    scen = collections.OrderedDict()
    cur = None
    for line in open(path, errors='replace'):
        m = LINE.match(line.strip())
        if not m:
            continue
        fn, a = m.group(2), args_of(m.group(3))
        if fn == 'glPushDebugGroupKHR':
            label = a[3].strip('"')
            name = label.rsplit(' ', 1)[0]
            cur = scen.setdefault(name, {'units': 0, 'calls': collections.Counter(), 'red': collections.Counter(), 'detail': collections.Counter()})
            cur['units'] += 1
            continue
        if fn == 'glPopDebugGroupKHR':
            cur = None
            continue
        if not fn.startswith(('gl', 'egl')):
            continue
        redundant = st.apply(fn, a)
        if cur is not None:
            cur['calls'][fn] += 1
            if redundant:
                cur['red'][fn] += 1
                kv = st.key_value(fn, a)
                cur['detail'][(fn, str(kv[0][0]) + ' ' + str(kv[0][-1]) if fn.startswith('glUniform') or fn in ('glEnable', 'glDisable') else '')] += 1
    for name, d in scen.items():
        u = d['units']
        tot = sum(d['calls'].values())
        red = sum(d['red'].values())
        per = lambda names: sum(v for k, v in d['calls'].items() if k in names) / u
        print(f'## {name}: {u} units, {tot / u:.1f} GL/EGL calls per unit, {red / u:.1f} redundant ({100 * red / max(tot, 1):.0f}%)')
        print(f'   draws {per(DRAW):.1f}  uploads/copies {per(UPLOAD):.1f}  sync/readback {per(SYNC):.1f}  '
              f'fb binds {d["calls"]["glBindFramebuffer"] / u:.1f}  programs {d["calls"]["glUseProgram"] / u:.1f}  swaps {d["calls"]["eglSwapBuffers"] / u:.1f}')
        if tot:
            print('   top calls: ' + ', '.join(f'{k} {v / u:.1f}' for k, v in d['calls'].most_common(12)))
        if red:
            print('   redundant: ' + ', '.join(f'{k} {v / u:.1f}' for k, v in d['red'].most_common(10)))
            print('   detail:    ' + ', '.join(f'{k[0]}({k[1]}) {v / u:.1f}' for k, v in d['detail'].most_common(8) if k[1]))


def resolve(binary, addresses):
    out = {}
    for a in addresses:
        text = subprocess.run(['addr2line', '-fiCpse', binary, a], capture_output=True, text=True).stdout
        out[a] = [l.replace(' (inlined by) ', '').strip() for l in text.strip().split('\n')]
    return out


def owner(frames):
    """First frame outside the C++ library, as (function, file:line)."""
    for f in frames:
        if ' at ' not in f:
            continue
        fn, loc = f.split(' at ', 1)
        loc = loc.split(' ')[0]
        if fn.startswith(('std::', '__gnu', 'operator new', 'void std::')) or re.match(r'^[^:]+\.(h|tcc)(:|$)', loc) or '.' not in loc.split(':')[0]:
            continue
        name = fn.split('(')[0]
        if loc.startswith('region.cpp'):
            # Name the renderer code that needed the region.
            for g in frames[frames.index(f) + 1:]:
                if ' at ' in g and not g.split(' at ', 1)[1].startswith(('region.cpp', 'stl_', 'new_')) and not re.match(r'^[^:]+\.(h|tcc)', g.split(' at ', 1)[1]):
                    gfn, gloc = g.split(' at ', 1)
                    return f'{name} <- {gfn.split("(")[0]}', gloc.split(' ')[0]
        return name, loc
    return '?', '?'


def alloc_report(binary, sites_path):
    rows = [l.rstrip('\n').split('\t') for l in open(sites_path)]
    names = resolve(binary, sorted({a for r in rows for a in r[3:]}))
    by = collections.OrderedDict()
    for r in rows:
        frames = [f for a in r[3:] for f in names[a]]
        fn, loc = owner(frames)
        kind = 'harness' if loc.startswith('renderer.cpp') else 'renderer'
        key = (r[0], kind, fn, loc)
        c = by.setdefault(key, [0, 0])
        c[0] += int(r[1])
        c[1] += int(r[2])
    print('# Allocation sites (count, bytes over all measured units)')
    for (scenario, kind, fn, loc), (n, b) in sorted(by.items(), key=lambda kv: (kv[0][0], kv[0][1], -kv[1][0])):
        print(f'  {scenario:22} {kind:8} {n:6} {b:8}  {fn}  {loc}')


if __name__ == '__main__':
    alloc_report(sys.argv[1], sys.argv[2])
    if len(sys.argv) > 3:
        print('# GL calls per measured unit')
        gl_report(sys.argv[3])
