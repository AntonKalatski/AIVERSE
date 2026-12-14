#!/usr/bin/env python3
"""Offline test of asset packs (tools/pkg/asset_packs.py through aiverse_pkg.py): a local catalog, no network."""
import json
import os
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import aiverse_pkg as pkg  # noqa: E402
import asset_packs  # noqa: E402
from test_aiverse_pkg import make_zip, run  # noqa: E402


def main():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        os.environ['AIVERSE_PACKAGES_HOME'] = str(tmp / 'home')
        dist = tmp / 'dist'
        dist.mkdir()
        cast = {'schema': 2, 'id': 'demo-cast', 'version': '1.0.0', 'kind': 'content', 'category': 'characters',
                'title': 'Cast', 'title-ru': 'Состав', 'license': 'CC0-1.0', 'minEngine': '0.0.1', 'official': True,
                'authors': ['AIVERSE'], 'install': {'mount': 'content/packs/demo-cast'},
                'provides': {'looks': [{'id': 'ann', 'title': 'Ann', 'title-ru': 'Анна'}],
                             'characters': [{'id': 'ann', 'title': 'Ann', 'look': 'ann'}],
                             'models': ['VividActors/Female/ann-bob.gltf']}}
        c1 = make_zip(dist / 'cast.zip', cast, {
            'looks/ann.json': json.dumps({'version': 1, 'skin': {'tone': .4}}), 'looks/ann.png': b'png',
            'characters/ann/model.glb': b'glTF-ann', 'characters/ann/appearance.json': '{}',
            'VividActors/Female/ann-bob.gltf': '{}'})
        c1['url'] = 'https://github.com/chromealex/AIVERSE-PACKAGES/releases/download/demo-cast@1.0.0/x.zip'
        scenes = {'schema': 2, 'id': 'demo-scenes', 'version': '1.0.0', 'kind': 'content', 'category': 'scenes',
                  'title': 'Scenes', 'license': 'CC0-1.0', 'minEngine': '0.0.1', 'dependencies': {'demo-cast': '^1.0'},
                  'install': {'mount': 'content/packs/demo-scenes'},
                  'provides': {'scenes': [{'id': 'glade', 'title': 'Glade'}],
                               'prefabs': [{'id': 'oak', 'title': 'Oak'}],
                               'environments': [{'id': 'dusk', 'title': 'Dusk'}]}}
        s1 = make_zip(dist / 'scenes.zip', scenes, {
            'scenes/glade/map.json': json.dumps({'name': 'Glade', 'size': [8, 8], 'entities': [
                {'type': 'oak', 'pos': [2, 2]}, {'type': 'rock', 'pos': [3, 3]}]}),
            'prefabs/oak.json': json.dumps({'title': 'Oak', 'view': {'model': 'content/packs/demo-scenes/oak.glb'}}),
            'oak.glb': b'glTF-oak',
            'environments/dusk.json': json.dumps({'title': 'Dusk', 'title-ru': 'Вечер', 'preset': 'dusk', 'sunDir': [0.2, -0.3, 0.9]})})
        cat = tmp / 'catalog'
        index = {'schema': 2, 'packages': []}
        for m, z in ((cast, c1), (scenes, s1)):
            folder = cat / m['category'] / m['id']
            folder.mkdir(parents=True)
            (folder / pkg.MANIFEST).write_text(json.dumps(m))
            (folder / 'versions.json').write_text(json.dumps({'id': m['id'], 'latest': '1.0.0', 'versions': {'1.0.0': z}}))
            index['packages'].append({'id': m['id'], 'category': m['category'], 'path': f"{m['category']}/{m['id']}",
                                      'counts': {k: len(v) for k, v in m['provides'].items()}})
        (cat / 'index.json').write_text(json.dumps(index))
        os.environ['AIVERSE_PACKAGES_INDEX'] = str(cat / 'index.json')
        # the release URL above is not reachable: point downloads at the local zip
        real = pkg.download
        pkg.download = lambda url, dest, sha, size, log: real(str(dist / 'cast.zip') if url.startswith('https') else url,
                                                            dest, sha, size, log)

        project = tmp / 'game'
        (project / 'maps').mkdir(parents=True)
        (project / 'game.json').write_text(json.dumps({'name': 'G', 'rules': 'rules.json',
                                                        'maps': [{'file': 'maps/a.json', 'title': 'A'}]}))
        # like the official templates: a // header and a comment inside (the engine's reader allows both)
        (project / 'rules.json').write_text('// Rules of G\n// second line\n{"types": {"rock": {"name": "Rock"}} // stone\n}\n')
        (project / 'maps' / 'a.json').write_text(json.dumps({'name': 'A', 'size': [4, 4], 'entities': []}))

        code, r, err = run('search', '--category', 'characters')
        assert code == 0 and r['result'][0]['counts'] == {'looks': 1, 'characters': 1, 'models': 1}, (r, err)
        assert r['result'][0]['author'] == {'github': 'chromealex', 'name': 'AIVERSE', 'verified': True}, r

        code, r, err = run('add', 'demo-scenes', '--project', str(project))
        assert code == 0, err
        lock = json.loads((project / 'aiverse.lock').read_text(encoding='utf-8'))
        assert lock['packages']['demo-cast']['mount'] == 'content/packs/demo-cast'   # dependency first
        assert lock['packages']['demo-scenes']['provides']['scenes'][0]['id'] == 'glade'
        assert (project / 'content/packs/demo-scenes/scenes/glade/map.json').is_file()

        code, r, err = run('assets', '--project', str(project))
        items = {(i['pack'], i['type'], i['id']): i for i in r['result']['items']}
        assert len(items) == 6 and all(i['present'] for i in items.values()), items
        model = items[('demo-cast', 'models', 'VividActors/Female/ann-bob.gltf')]
        assert model['path'] == 'content/packs/demo-cast/VividActors/Female/ann-bob.gltf' and model['title'] == 'ann-bob'
        assert items[('demo-cast', 'looks', 'ann')]['thumbnail'] == 'content/packs/demo-cast/looks/ann.png'
        assert items[('demo-cast', 'looks', 'ann')]['title-ru'] == 'Анна'
        code, r, err = run('assets', '--project', str(project), '--type', 'scenes')
        assert [i['id'] for i in r['result']['items']] == ['glade']

        # looks: free names, the pack stays untouched
        for want in ('ann', 'ann_2'):
            code, r, err = run('copy', 'demo-cast/looks/ann', '--project', str(project))
            assert code == 0 and r['result']['name'] == want, (r, err)
        assert r['result']['origin'] == {'pack': 'demo-cast', 'version': '1.0.0', 'item': 'ann'}
        doc = json.loads((project / 'human-looks/ann_2.json').read_text(encoding='utf-8'))
        assert doc == {'version': 1, 'skin': {'tone': .4}}, doc   # unchanged: the engine refuses extra sections
        assert (project / 'human-looks/ann.png').read_bytes() == b'png'
        code, r, err = run('copy', 'demo-cast/characters/ann', '--project', str(project), '--name', 'hero')
        assert code == 0 and (project / 'content/Characters/hero/model.glb').read_bytes() == b'glTF-ann', err
        code, r, err = run('copy', 'demo-cast/looks/ann', '--project', str(project), '--name', '../x')
        assert code == 2 and 'name' in r['error']
        code, r, err = run('copy', 'demo-cast/looks/nobody', '--project', str(project))
        assert code == 2 and 'no looks item' in r['error'], r

        # scene: map copy + game.json maps + the prefab its entities use; existing types are kept
        code, r, err = run('copy', 'demo-scenes/scenes/glade', '--project', str(project))
        assert code == 0 and r['result']['path'] == 'maps/glade.json' and r['result']['prefabs'] == ['oak'], (r, err)
        assert 'rules.json' in r['result'].get('note', ''), r   # the inner comment could not be kept: said so
        game = json.loads((project / 'game.json').read_text(encoding='utf-8'))
        assert game['maps'][-1] == {'file': 'maps/glade.json', 'title': 'Glade'}
        text = (project / 'rules.json').read_text(encoding='utf-8')
        assert text.startswith('// Rules of G\n// second line\n{'), text   # header kept
        rules = json.loads(text.split('\n', 2)[2])
        assert set(rules['types']) == {'rock', 'oak'} and 'title' not in rules['types']['oak']
        code, r, err = run('copy', 'demo-scenes/scenes/glade', '--project', str(project))
        assert code == 0 and r['result']['name'] == 'glade_2' and r['result']['prefabs'] == []
        assert 'note' not in r['result'] and (project / 'rules.json').read_text(encoding='utf-8').startswith('// Rules of G'), r
        rules['types']['oak'] = {'name': 'Mine'}
        (project / 'rules.json').write_text(json.dumps(rules))
        code, r, err = run('copy', 'demo-scenes/prefabs/oak', '--project', str(project))
        assert code == 2 and 'different type' in r['error'], r

        # environment: merged into a chosen map
        code, r, err = run('copy', 'demo-scenes/environments/dusk', '--project', str(project), '--map', 'maps/a.json')
        assert code == 0 and r['result']['keys'] == ['preset', 'sunDir'], (r, err)
        doc = json.loads((project / 'maps/a.json').read_text(encoding='utf-8'))
        assert doc['preset'] == 'dusk' and not any(k.startswith('title') for k in doc), doc
        code, r, err = run('copy', 'demo-scenes/environments/dusk', '--project', str(project), '--map', '../x.json')
        assert code == 2

        # the pack is still as published
        code, r, err = run('verify', '--project', str(project))
        assert code == 0 and r['result']['mismatch'] == 0, r

        # removal guard: the copied scene still names the pack prefab model through rules.json
        rules['types']['oak'] = {'view': {'model': 'content/packs/demo-scenes/oak.glb'}}
        (project / 'rules.json').write_text(json.dumps(rules))
        code, r, err = run('remove', 'demo-scenes', '--project', str(project))
        assert code == 2 and 'rules.json:1' in r['error'], r
        assert (project / 'content/packs/demo-scenes/oak.glb').is_file()
        code, r, err = run('remove', 'demo-scenes', '--project', str(project), '--force')
        assert code == 0 and not (project / 'content/packs/demo-scenes').exists(), err
        # copies outlive the pack
        assert (project / 'maps/glade.json').is_file() and (project / 'human-looks/ann.json').is_file()

        # author rules: never the manifest's word
        a = asset_packs.author_of({'official': True}, 'https://github.com/someone/repo/releases/download/x.zip')
        assert a['github'] == 'someone' and not a['verified'], a
        a = asset_packs.author_of({'authors': ['Me']}, 'https://github.com/chromealex/AIVERSE-PACKAGES/releases/x.zip')
        assert a == {'github': '', 'name': 'Me', 'verified': False}, a
        a = asset_packs.author_of({}, 'https://github.com/chromealex/other/releases/x.zip')
        assert a['verified'] and a['github'] == 'chromealex'
        assert asset_packs.github_owner('https://github.com@evil.example/chromealex/x') == ''
    print('asset packs test: ok')


if __name__ == '__main__':
    main()
