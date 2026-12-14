#!/usr/bin/env python3
"""Metal text dropped by `#if !AIVERSE_MSL_SOURCE_KEPT ... #else <MSL> #endif` must stay balanced for MSVC.

When the Metal source is dropped (size-optimised Windows Release, AIVERSE_STRIP_FOREIGN_SHADERS) MSVC skips the
#else branch without lexing raw string literals: every line that starts with #if / #ifdef / #ifndef / #elif /
#else / #endif inside the shader text counts as a directive, and a directive glued after `R"(` on the same line
does not. An unbalanced #endif then closes the guard early and the rest of the shader is compiled as C++
(GameTerrainShaders.h, cloud build Windows job, 2026-12-14). Clang and GCC lex raw strings and never see this.
"""
import re
import subprocess
import sys
from pathlib import Path

DIRECTIVE = re.compile(r'\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)')
ROOT = Path(__file__).resolve().parents[3]


def guarded_blocks(lines):
    """(start, else, end) line numbers of real `#if ... AIVERSE_MSL_SOURCE_KEPT` blocks, raw strings honoured."""
    stack, raw, out = [], None, []
    for i, line in enumerate(lines, 1):
        rest = line
        if raw is not None:
            close = line.find(')' + raw + '"')
            if close < 0:
                continue
            raw, rest = None, line[close:]
        else:
            m = DIRECTIVE.match(line)
            if m:
                kind = m.group(1)
                if kind in ('if', 'ifdef', 'ifndef'):
                    stack.append([i, None, 'AIVERSE_MSL_SOURCE_KEPT' in m.group(2)])
                elif kind == 'else' and stack:
                    stack[-1][1] = i
                elif kind == 'endif' and stack:
                    start, other, msl = stack.pop()
                    if msl:
                        out.append((start, other, i))
        pos = 0
        while True:
            r = re.search(r'R"([^()\s\\]{0,16})\(', rest[pos:])
            if not r:
                break
            delim, begin = r.group(1), pos + r.end()
            close = rest.find(')' + delim + '"', begin)
            if close < 0:
                raw = delim
                break
            pos = close + len(delim) + 2
    return out


def msvc_problems(lines, first, last):
    """Directives MSVC sees in skipped lines first..last that would end or flip the guard."""
    depth, problems = 0, []
    for i in range(first, last + 1):
        m = DIRECTIVE.match(lines[i - 1])
        if not m:
            continue
        kind = m.group(1)
        if kind in ('if', 'ifdef', 'ifndef'):
            depth += 1
        elif kind == 'endif':
            depth -= 1
            if depth < 0:
                problems.append((i, '#endif closes the Metal guard'))
                depth = 0
        elif depth == 0:
            problems.append((i, f'#{kind} at the level of the Metal guard'))
    if depth:
        problems.append((last, f'{depth} #if left open'))
    return problems


def main():
    files = subprocess.check_output(['git', 'grep', '-l', 'AIVERSE_MSL_SOURCE_KEPT', '--', '*.h', '*.hpp', '*.cpp', '*.mm'],
                                    cwd=ROOT, text=True).split()
    bad = 0
    for name in files:
        lines = (ROOT / name).read_text(encoding='utf-8', errors='replace').split('\n')
        for start, other, end in guarded_blocks(lines):
            spans = [(start + 1, (other or end) - 1)] + ([(other + 1, end - 1)] if other else [])
            for first, last in spans:
                for line, why in msvc_problems(lines, first, last):
                    print(f'{name}:{line}: {why} (block {start}-{end}); put shader directives on their own line')
                    bad += 1
    if bad:
        return 1
    print(f'PASS Metal guards balanced for MSVC ({len(files)} files)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
