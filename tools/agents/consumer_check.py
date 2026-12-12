#!/usr/bin/env python3
"""Check an AIVERSE engine checkout used from another project (docs/agents/using-aiverse.md, issue #483).

    python3 tools/agents/consumer_check.py --engine <engine dir> [--rev <tag or commit>] [--target web|native] [--json]

Reports missing instruction files (a sparse or partial checkout), a revision that differs from the pinned one, and the
toolchain for the target, each with the command that fixes it. Exit code 1 when any check fails. Standard library only.
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

REQUIRED = [
    'AGENTS.md',
    'docs/agents/using-aiverse.md',
    'docs/agents/templates/project-AGENTS.md',
    'skills/catalog.json',
    'tools/skills/catalog.py',
    'tools/skills/intents.json',
    'skills/workflow/aiverse-orchestrator/SKILL.md',
    'docs/enhanced-input.md',
    'CMakeLists.txt',
]
# Emscripten versions the web build is tested with; others may build but are not verified (#484).
WEB_TESTED_EMSCRIPTEN = ('6.0',)


def run(cmd, cwd=None):
    try:
        r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=120)
        return r.returncode, (r.stdout + r.stderr).strip()
    except (OSError, subprocess.TimeoutExpired) as e:
        return 1, str(e)


def check(engine: Path, rev, target):
    out = []

    def add(name, ok, detail, fix=''):
        out.append({'check': name, 'ok': ok, 'detail': detail, 'fix': '' if ok else fix})

    if not (engine / 'AGENTS.md').is_file():
        add('engine', False, 'no AIVERSE checkout at --engine',
            'git clone https://github.com/chromealex/AIVERSE.git <engine dir>')
        return out
    add('engine', True, 'AIVERSE checkout found')

    missing = [p for p in REQUIRED if not (engine / p).is_file()]
    add('instruction files', not missing, 'all present' if not missing else 'missing: ' + ', '.join(missing),
        'use a full checkout: git -C <engine dir> sparse-checkout disable && git -C <engine dir> checkout <rev>')
    catalog = engine / 'skills/catalog.json'
    if catalog.is_file():
        skills = json.loads(catalog.read_text(encoding='utf-8'))['skills']
        absent = [s['path'] for s in skills if not (engine / s['path']).is_file()]
        add('skills', not absent, f'{len(skills)} skills' if not absent else f'{len(absent)} of {len(skills)} SKILL.md missing',
            'use a full checkout: git -C <engine dir> sparse-checkout disable')
    code, text = run([sys.executable, 'tools/skills/catalog.py', 'check'], cwd=engine)
    add('skill catalog', code == 0, text.splitlines()[-1] if text else 'no output',
        'the checkout is modified or partial: git -C <engine dir> status; restore it or re-clone')

    if (engine / '.git').exists():
        code, head = run(['git', 'rev-parse', 'HEAD'], cwd=engine)
        if rev:
            code2, want = run(['git', 'rev-parse', rev + '^{commit}'], cwd=engine)
            if code2 != 0:
                add('revision', False, f'pinned revision {rev} is not in the checkout',
                    f'git -C <engine dir> fetch origin {rev} && git -C <engine dir> checkout {rev}')
            else:
                add('revision', head == want, f'HEAD {head[:10]}' + ('' if head == want else f', pinned {want[:10]}'),
                    f'git -C <engine dir> checkout {rev}')
        else:
            add('revision', True, f'HEAD {head[:10]} (no --rev given: pin it in your project AGENTS.md)')
        code, sparse = run(['git', 'config', '--get', 'core.sparseCheckout'], cwd=engine)
        add('sparse checkout', sparse.strip() != 'true', 'off' if sparse.strip() != 'true' else 'on',
            'git -C <engine dir> sparse-checkout disable')
    else:
        add('revision', not rev, 'not a git checkout' + (f'; cannot confirm {rev}' if rev else ''),
            'use a git checkout or an SDK package of the pinned revision')

    tools = {'cmake': 'install CMake 3.22 or newer'}
    if target == 'web':
        tools['emcc'] = 'install Emscripten (emsdk install 6.0.13 && emsdk activate 6.0.13), then source emsdk_env'
        tools['node'] = 'install Node.js (used by the web smoke test)'
    else:
        tools['c++'] = 'install a C++20 compiler (clang, gcc, MSVC or Xcode)'
    for tool, fix in tools.items():
        path = shutil.which(tool)
        add(f'toolchain: {tool}', bool(path), 'found' if path else 'not on PATH', fix)
    if target == 'web' and shutil.which('emcc'):
        code, text = run(['emcc', '--version'])
        m = re.search(r'(\d+\.\d+\.\d+)', text)
        version = m.group(1) if m else 'unknown'
        tested = version.startswith(WEB_TESTED_EMSCRIPTEN)
        add('toolchain: emscripten version', tested,
            f'{version}' + ('' if tested else f' (tested: {", ".join(v + ".x" for v in WEB_TESTED_EMSCRIPTEN)})'),
            'emsdk install 6.0.13 && emsdk activate 6.0.13; or run aiversebuild --check-toolchain web')
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--engine', default=str(Path(__file__).resolve().parents[2]))
    ap.add_argument('--rev')
    ap.add_argument('--target', choices=['web', 'native'], default='native')
    ap.add_argument('--json', action='store_true')
    a = ap.parse_args()
    result = check(Path(a.engine).resolve(), a.rev, a.target)
    failed = [r for r in result if not r['ok']]
    if a.json:
        print(json.dumps({'ok': not failed, 'checks': result}, ensure_ascii=False, indent=2))
    else:
        for r in result:
            print(('ok   ' if r['ok'] else 'FAIL ') + f"{r['check']}: {r['detail']}" + (f"\n     fix: {r['fix']}" if r['fix'] else ''))
        print('next: read docs/agents/using-aiverse.md, then tools/skills/catalog.py intent "<feature>"')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
