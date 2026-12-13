#!/usr/bin/env python3
"""aiverse_scene_check: repo scenes pass, a broken recipe reports every problem in one pass,
the key table covers every top-level key renderbench reads, and the reference page is current."""
import glob, json, os, re, subprocess, sys

tool, root = sys.argv[1], sys.argv[2]
os.chdir(root)

def run(*args):
    p = subprocess.run([tool, *args], capture_output=True, text=True)
    return p.returncode, p.stdout, p.stderr

# 1. Every recipe in the repository passes for every profile.
scenes = ['museum/scene.json'] + sorted(glob.glob('tools/renderbench/*.json')) + sorted(glob.glob('docs/benchmarks/*/scene*.json'))
checked = 0
for path in scenes:
    try:
        data = json.load(open(path, encoding='utf-8'))
    except (OSError, ValueError):
        continue
    if not isinstance(data, dict) or 'cameras' not in data:
        continue
    for profile in ('baseline', 'hdr', 'full', 'low'):
        code, out, err = run(path, '--profile', profile, '--json')
        assert code == 0, f'{path} ({profile}): {out}{err}'
    checked += 1
assert checked >= 3, f'only {checked} scene recipes found'

# 2. A broken recipe: all problems at once.
code, out, _ = run('tests/renderbench/bad-scene.json', '--profile', 'hdr', '--json')
assert code == 1, out
report = json.loads(out)
paths = {(i['severity'], i['path']) for i in report['issues']}
expected_errors = ['cameras[0].target', 'volumetricLight.steps', 'volumetricLight.density', 'dynamicGI.dimensions',
                   'dynamicGI.samples', 'dynamicGI.backend', 'pointLights[0].color', 'pointLights[0].radius',
                   'walk.graphicsTier', 'walk.start', 'walk.poses.door', 'walk.poses.2nd', 'webProfile']
for p in expected_errors:
    assert ('error', p) in paths, f'missing error {p}: {sorted(paths)}'
messages = ' | '.join(i['message'] for i in report['issues'])
assert 'did you mean "volumetricLight"' in messages, messages
assert "unknown effect type 'lensFlair'" in messages or 'lensFlair' in messages, messages
assert "unknown parameter 'intensty'" in messages, messages
assert 'postfx.hdr' in messages, messages
assert any(i['severity'] == 'warning' and i['path'] == 'volumetricLight' for i in report['issues']), 'profile gate warning'
assert report['errors'] >= len(expected_errors) + 3, report['errors']

# 3. Key table covers every top-level key renderbench reads.
# `config` is the recipe everywhere; `view` is the recipe with look overrides only in Bench.h.
read = set()
for f in glob.glob('apps/renderbench/*.h'):
    names = 'config|view' if os.path.basename(f) == 'Bench.h' else 'config'
    for a, b in re.findall(r'\b(?:' + names + r')(?:\["([A-Za-z]+)"\]|\.(?:has|getBool|getStr|getNum|getInt)\("([A-Za-z]+)")', open(f, encoding='utf-8').read()):
        read.add(a or b)
table = open('apps/renderbench/RecipeCheck.h', encoding='utf-8').read()
known = set(re.findall(r'\{"([A-Za-z]+)", K::', table))
missing = sorted(read - known)
assert not missing, f'keys read by renderbench but missing from RecipeCheck.h recipeKeys(): {missing}'

# 4. The reference page is generated from the table.
code, out, _ = run('--reference')
assert code == 0
doc = open('docs/renderbench-scene-reference.md', encoding='utf-8').read()
assert doc == out, 'docs/renderbench-scene-reference.md is stale: aiverse_scene_check --reference > docs/renderbench-scene-reference.md'
print(f'renderbench scene check passed ({checked} recipes, {report["errors"]} errors in the broken one)')
