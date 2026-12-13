"""Motion Director stage G3: motion_* operations end to end through the headless Workspace (aiverse_modeling CLI),
with native reopen between calls: create/get/set/undo/redo with revisions, validation, sampling, providers,
generation into an authoring model through modeling_edit, and humanoid retarget to a second rig.

Usage: motion_director_ops.py <aiverse_modeling-binary> <engine-root>"""
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

cli, root = sys.argv[1:]


def skeleton(prefix='', scale=1.0):
    """A humanoid rig in the authoring document format; `prefix` mimics exporter bone prefixes."""
    def n(name, parent, t):
        node = {'id': prefix + name, 'translation': [v * scale for v in t]}
        if parent:
            node['parent'] = prefix + parent
        return node
    nodes = [n('root', None, [0, 0, 0]), n('hips', 'root', [0, .93, 0]), n('spine', 'hips', [0, .1, 0]),
             n('chest', 'spine', [0, .14, 0]), n('upperChest', 'chest', [0, .14, 0]), n('neck', 'upperChest', [0, .12, 0]),
             n('head', 'neck', [0, .1, 0])]
    for side, x in (('L', 1), ('R', -1)):
        nodes += [n('thigh' + side, 'hips', [.1 * x, -.06, 0]), n('shin' + side, 'thigh' + side, [0, -.42, 0]),
                  n('foot' + side, 'shin' + side, [0, -.42, 0]), n('toe' + side, 'foot' + side, [0, -.07, .14]),
                  n('shoulder' + side, 'upperChest', [.04 * x, .1, 0]), n('upperArm' + side, 'shoulder' + side, [.14 * x, 0, 0]),
                  n('lowerArm' + side, 'upperArm' + side, [0, -.28, 0]), n('hand' + side, 'lowerArm' + side, [0, -.25, 0])]
    return {'version': 1, 'parameters': {}, 'nodes': nodes, 'materials': [{'id': 'default', 'color': [.6, .6, .6, 1]}],
            'clips': [], 'skins': [], 'graph': None}


with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp)
    (project / 'game.json').write_text('{"name":"Motion","id":"motion","maps":[]}')
    (project / 'rules.json').write_text('{"types":{"object":{}}}')

    def call(op, **kw):
        line = json.dumps({'op': op, 'arguments': kw})
        p = subprocess.run([cli, tmp, root], text=True, input=line + '\n', capture_output=True, check=True, timeout=60)
        return json.loads(p.stdout.splitlines()[-1])

    providers = call('motion_providers')['providers']
    assert [p['id'] for p in providers] == ['director.stub'], providers
    assert providers[0]['capabilities']['effectors'] and not providers[0]['capabilities']['prompts']

    assert call('modeling_create', name='hero', document=skeleton())['revision'] == 1
    assert call('modeling_create', name='giant', document=skeleton('rig_', 1.3))['revision'] == 1

    created = call('motion_create', name='reach', skeleton='hero', duration=2, fps=30)
    assert created['revision'] == 1 and created['diagnostics'] == [], created
    assert 'error' in call('motion_create', name='reach')
    assert 'error' in call('motion_create', name='../escape')
    first = created['document']

    doc = dict(first)
    doc['root'] = {'path': [[0, 0, 0], [0, 0, 2]], 'interpolation': 'linear', 'timing': [{'t': 0, 'd': 0}, {'t': 2, 'd': 1}],
                   'facing': 'path'}
    doc['effectors'] = [{'id': 'wave', 'role': 'RightHand', 'space': 'root', 'fade': 0.3,
                         'keys': [{'t': 1, 'position': [-0.3, 1.45, 0.25]}]}]
    doc['keyPoses'] = [{'id': 'nod', 't': 0.5, 'bones': [{'bone': 'head', 'rotation': [0.2588190, 0, 0, 0.9659258]}]}]
    doc['prompts'] = [{'start': 0, 'end': 2, 'text': 'walk forward and wave'}]
    saved = call('motion_set', name='reach', expectedRevision=1, document=doc)
    assert saved['revision'] == 2 and saved['diagnostics'] == [], saved
    assert 'revision conflict' in call('motion_set', name='reach', expectedRevision=1, document=doc)['error']
    bad = dict(doc, effectors=[{'id': 'x', 'role': 'Head', 'keys': [{'t': 5, 'position': [0, 0, 0]}]}])
    checked = call('motion_validate', document=bad)
    assert not checked['ok'] and any(d['path'] == 'effectors[0].keys[0].time' for d in checked['diagnostics']), checked
    assert 'error' in call('motion_set', name='reach', expectedRevision=2, document={'root': {'facing': 'sideways', 'path': [[0, 0, 0], [1, 0, 0]]}})

    sample = call('motion_sample', name='reach', time=1)
    assert abs(sample['root']['position'][2] - 0.5) < 1e-4 and sample['effectors'][0]['active'], sample
    assert sample['prompts'] == ['walk forward and wave'] and sample['keyPose']['from'] == 'nod'

    dry = call('motion_generate', name='reach', dryRun=True)
    assert dry['ok'] and dry['dryRun'] and dry['clip'] == 'reach', dry
    met = {c['id']: c for c in dry['constraints']}
    assert met['wave']['met'] and met['nod']['met'], dry['constraints']
    assert dry['maxRootError'] < 1e-4
    assert 'model revision conflict' in call('motion_generate', name='reach', expectedModelRevision=7)['error']
    gen = call('motion_generate', name='reach', expectedModelRevision=1, clip='Reach')
    assert gen['modelRevision'] == 2 and gen['keys'] > 0, gen
    hero = call('rig_get', name='hero')
    clip = next(c for c in hero['document']['clips'] if c['id'] == 'Reach')
    root_t = next(c for c in clip['channels'] if c['node'] == 'root' and c['path'] == 'translation')
    assert abs(root_t['values'][-1][2] - 1.0) < 1e-4 and abs(root_t['times'][-1] - 2.0) < 1e-6, root_t['values'][-1]
    pose = call('animation_sample', name='hero', clip='Reach', time=1)
    assert 'error' not in pose, pose

    ret = call('motion_retarget', source='hero', clip='Reach', target='giant', expectedRevision=1, out='ReachGiant')
    assert ret['mode'] == 'humanoid' and ret['modelRevision'] == 2, ret
    giant = call('rig_get', name='giant')
    gclip = next(c for c in giant['document']['clips'] if c['id'] == 'ReachGiant')
    head = next(c for c in gclip['channels'] if c['node'] == 'rig_head' and c['path'] == 'rotation')
    w = max(abs(v[0]) for v in head['values'])
    assert w > 0.2, 'retargeted head nod reaches the giant rig'
    gen_ret = call('motion_retarget', source='hero', clip='Reach', target='giant', expectedRevision=2, out='ReachGeneric',
                   mode='generic', aliases={'root/hips': 'rig_root/rig_hips'})
    assert gen_ret['mode'] == 'generic', gen_ret
    assert 'error' in call('motion_retarget', source='hero', clip='Missing', target='giant', expectedRevision=3)

    undone = call('motion_undo', name='reach', expectedRevision=2)
    assert undone['revision'] == 3 and undone['document'] == first
    redone = call('motion_redo', name='reach', expectedRevision=3)
    assert redone['revision'] == 4 and redone['document'] == doc
    assert call('motion_list')['sequences'] == ['reach']
    assert (project / 'motion' / 'reach.motion.json').is_file()
print('motion_* operations: create/get/set/undo/redo, validate, sample, providers, generate, retarget passed')
