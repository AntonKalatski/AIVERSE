#!/usr/bin/env python3
"""Turn the CC0 VIVID portrait library into AIVERSE-PACKAGES asset packs (category `characters`).

    python3 tools/vivid-dna-import/catalog_packs.py VividActors.zip <packages>/characters/vivid-actors
    python3 tools/vivid-dna-import/catalog_packs.py VividHeads.zip  <packages>/characters/vivid-heads

The zips are what `build_head_library.py` writes (VividActors with --actors, VividHeads without). The pack keeps
the library folder as is under its mount (content/packs/<id>/VividActors/...), so the Character Creator finds it
like a copied library, and adds one look preset per person (looks/<person>.json) with the same values the
creator's portrait recipe applies. Looks are checked against appearanceFields of HumanAppearance.h, so a pack
never carries a control the engine would refuse. Writes aiverse.package.json and files/; previews and README
stay hand-made.
"""
import json
import re
import shutil
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FEMALE = {'ama': ('Ama', 'Ама', 'curls'), 'zuri': ('Zuri', 'Зури', 'short'), 'iris': ('Iris', 'Ирис', 'waves'),
          'leila': ('Leila', 'Лейла', 'bob'), 'mira': ('Mira', 'Мира', 'long'), 'yuna': ('Yuna', 'Юна', 'long'),
          'sol': ('Sol', 'Соль', 'curls')}
MALE = {'kofi': ('Kofi', 'Кофи', 'short'), 'dawit': ('Dawit', 'Давит', 'curls'), 'luca': ('Luca', 'Лука', 'short'),
        'omar': ('Omar', 'Омар', 'short'), 'arjun': ('Arjun', 'Арджун', 'waves'), 'ren': ('Ren', 'Рэн', 'bare'),
        'mateo': ('Mateo', 'Матео', 'bob')}
STYLES = {'bare': ('no hair', 'без причёски'), 'bob': ('bob', 'каре'), 'short': ('short hair', 'короткая'),
          'curls': ('curls', 'кудри'), 'long': ('long hair', 'длинные волосы'), 'waves': ('waves', 'волнистые')}


def fields():
    text = (ROOT / 'engine/character/vivid/HumanAppearance.h').read_text()
    num = r'(-?[0-9.]+)f?'
    return {m[0]: (float(m[1]), float(m[2])) for m in
            re.findall(r'\{"([a-zA-Z0-9_.]+)","[^"]*",' + num + ',' + num + ',' + num.replace('(', '(?:') + r'\}', text)}


def iris(pid):  # linear RGB, same table as the creator's irisDefaults
    rgb = ((.083, .113, .122) if pid == 'iris' else (.10, .132, .073) if pid in ('leila', 'luca')
           else (.21, .102, .035) if pid in ('zuri', 'sol', 'arjun') else (.15, .18, .19) if pid == 'mateo'
           else (.101, .042, .017))
    return dict(zip(('eyes.irisR', 'eyes.irisG', 'eyes.irisB'), rgb))


def look(pid, style, actor):
    materials = {'Eyes': 'eyes', 'Skin': 'skin', 'Brows': 'brows', 'Lashes': 'lashes'}
    if style != 'bare':
        materials['Hair'] = 'hair'
    values = {
        **iris(pid),
        'brows.coverage': .91 if pid in ('iris', 'yuna', 'luca', 'ren') else
        1.08 if pid in ('zuri', 'leila', 'sol', 'kofi', 'omar', 'mateo') else .94,
        'brows.melanin': .89 if pid in ('ama', 'kofi', 'dawit', 'zuri') else .68, 'brows.fibreDetail': .88,
        'lashes.coverage': .78, 'lashes.cutoff': .49, 'eyes.lidShadow': .69,
        'eyes.bakedIris': 0, 'eyes.roughness': .36, 'eyes.tearFilm': .47, 'eyes.corneaIor': 1.376,
        'eyes.depth': .009, 'eyes.limbus': .42, 'eyes.leftU': .294, 'eyes.centerV': .703,
        'eyes.irisSize': .103, 'eyes.limbusWidth': .017, 'eyes.pupilSize': .038,
        'eyes.irisTexture': .94, 'eyes.scleraDetail': .31, 'eyes.scleraLightness': .53, 'eyes.redness': .18,
        'skin.roughness': .67, 'skin.pores': .70, 'skin.wrinkles': .16, 'skin.normal': 1.1,
        'skin.exposure': -.34, 'skin.saturation': .96, 'skin.complexion': .58, 'skin.vividLips': .64,
        'skin.scatter': .78, 'skin.scatterMm': 1.45, 'skin.hemoglobin': .57,
        'skin.transmission': .009, 'skin.freckles': .12, 'skin.freckleDensity': .64,
    }
    if actor:
        materials.update({'Outfit': 'cloth', 'Teeth': 'teeth', 'Tongue': 'oral'})
        values.update({'hair.diffuseDetail': .9, 'hair.variation': .55, 'hair.rootDarkening': 0, 'hair.highlights': 0,
                       'hair.shine': .15, 'hair.shineWidth': .32, 'hair.roughness': .61, 'hair.cutoff': .42})
    known = fields()
    for k, v in values.items():
        lo, hi = known.get(k, (None, None))
        if lo is None or not lo <= v <= hi:
            raise SystemExit(f'look {pid}: {k}={v} is not an appearance control in range')
    return {'version': 1, 'values': values, 'materials': materials}


def main(zip_path, out):
    zip_path, out = Path(zip_path), Path(out)
    with zipfile.ZipFile(zip_path) as z:
        names = [n for n in z.namelist() if not n.endswith('/')]
        top = names[0].split('/')[0]
        if top not in ('VividActors', 'VividHeads') or any(n.split('/')[0] != top for n in names):
            raise SystemExit('expected one VividActors/ or VividHeads/ folder in the zip')
        actor = top == 'VividActors'
        files = out / 'files'
        if files.exists():
            shutil.rmtree(files)
        z.extractall(files)
    pid_ = 'vivid-actors' if actor else 'vivid-heads'
    looks, models, viewer = [], [], []
    (files / 'looks').mkdir()
    for family, people in (('Female', FEMALE), ('Male', MALE)):
        for pid, (en, ru, style) in people.items():
            (files / 'looks' / f'{pid}.json').write_text(json.dumps(look(pid, style, actor), indent=1) + '\n')
            looks.append({'id': pid, 'title': en, 'title-ru': ru})
            for s, (sen, sru) in STYLES.items():
                rel = f'{top}/{family}/{pid}-{s}.gltf'
                if not (files / rel).is_file():
                    raise SystemExit(f'missing {rel}')
                models.append(rel)
            viewer.append({'model': f'{top}/{family}/{pid}-{style}.gltf', 'title': f'{en}, {STYLES[style][0]}',
                           'title-ru': f'{ru}, {STYLES[style][1]}'})
        models.append(f'{top}/{family}/clay.gltf')
    manifest_path = out / 'aiverse.package.json'
    old = json.loads(manifest_path.read_text()) if manifest_path.exists() else {}
    what = ('animated full-body actors (MakeHuman CC0 skeleton, expressions, teeth, casual suit and shoes)'
            if actor else 'portrait heads (face, eyes, brows, lashes, hair)')
    what_ru = ('анимируемые актёры в полный рост (скелет, выражения, зубы, костюм и обувь MakeHuman CC0)'
               if actor else 'портретные головы (лицо, глаза, брови, ресницы, волосы)')
    manifest = {
        'schema': 2, 'id': pid_, 'version': old.get('version', '1.0.0'), 'kind': 'content', 'category': 'characters',
        'title': 'VIVID actors' if actor else 'VIVID heads',
        'title-ru': 'Актёры VIVID' if actor else 'Головы VIVID',
        'summary': f'14 people (7 women, 7 men) as {what}, six hairstyles each, with a ready look per person.',
        'summary-ru': f'14 человек (7 женщин, 7 мужчин): {what_ru}, по шесть причёсок, у каждого готовый облик.',
        'description': 'Built from the MakeHuman CC0 base mesh, targets and system assets by the engine tool '
                       'tools/vivid-dna-import/build_head_library.py; hair cards, strand atlas and skin surface maps '
                       'are generated by the VIVID builder. No scans and no MetaHuman exports. The Character Creator '
                       'lists the people under Presets; the looks are copied into your project when you edit them.',
        'description-ru': 'Собраны из базовой сетки, таргетов и системных ассетов MakeHuman (CC0) инструментом '
                          'движка tools/vivid-dna-import/build_head_library.py; карточки волос, атлас прядей и '
                          'карты кожи сгенерированы сборщиком VIVID. Без сканов и без экспорта MetaHuman. Конструктор '
                          'персонажей показывает людей в «Пресетах»; облик копируется в проект при правке.',
        'license': 'CC0-1.0', 'minEngine': '4.1.0', 'official': True, 'authors': ['AIVERSE'],
        'homepage': 'https://github.com/chromealex/AIVERSE/blob/main/docs/vivid-creator.md',
        'tags': ['vivid', 'characters', 'humans', 'makehuman', 'cc0'] + (['actors', 'rig'] if actor else ['heads']),
        'provides': {'looks': looks, 'models': models},
        'install': {'mount': f'content/packs/{pid_}'},
        'previews': old.get('previews', ['preview.jpg']),
        'viewer': {'kind': 'models', 'items': viewer},
    }
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + '\n')
    size = sum(p.stat().st_size for p in files.rglob('*') if p.is_file())
    print(f'{pid_}: {len(looks)} looks, {len(models)} models, {size / 1e6:.1f} MB in files/')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
