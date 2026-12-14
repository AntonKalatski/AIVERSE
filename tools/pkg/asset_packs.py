"""Asset packs: catalog packages of the categories `characters` (VIVID digital humans) and `scenes`.

A pack is installed by aiverse_pkg.py like any content package, into `content/packs/<id>/`, and stays as
published (a read-only library; `verify` checks it). Its manifest lists items by type in `provides`
(looks, characters, wardrobe, scenes, prefabs, environments, models, materials). Studio, MCP and agents list
those items next to the project's own; editing one first makes a local copy with a free name:

  looks         content/packs/<id>/looks/<x>.json (+ .png)       -> human-looks/<name>.json (+ .png)
  characters    content/packs/<id>/characters/<x>/                -> content/Characters/<name>/
  wardrobe      content/packs/<id>/wardrobe/<x>/                  -> content/Wardrobe/<name>/
  scenes        content/packs/<id>/scenes/<x>/map.json            -> maps/<name>.json + game.json "maps",
                                                                    the pack prefabs its entities use -> rules types
  prefabs       content/packs/<id>/prefabs/<x>.json               -> rules "types"
  environments  content/packs/<id>/environments/<x>.json          -> merged into a project map (--map)

Paths inside pack documents are project-relative and keep pointing into the pack (`content/packs/<id>/...`) or
into the mounts of its dependencies, so a copy never duplicates models or textures. Standard library only.
"""
from __future__ import annotations

import json
import os
import re
import shutil
from pathlib import Path

PACK_CATEGORIES = ('characters', 'scenes')
PACK_TYPES = ('looks', 'characters', 'wardrobe', 'scenes', 'prefabs', 'environments', 'models', 'materials')
COPYABLE = ('looks', 'characters', 'wardrobe', 'scenes', 'prefabs', 'environments')
NAME_RE = re.compile(r'^[A-Za-z0-9_-]{1,64}$')       # Studio look / character names (validStudioHumanLookName)
ITEM_RE = re.compile(r'^[a-z0-9][a-z0-9_-]{0,62}$')
TEXT_SCAN = {'.json', '.lua', '.rml', '.rcss', '.gltf', '.aiverse', '.md', '.txt'}
SKIP_DIRS = {'.git', 'Builds', 'build', 'logs', 'node_modules'}
CATALOG_REPO_OWNER = 'chromealex'                    # owner of AIVERSE-PACKAGES; official packs are theirs
VERIFIED_FILE = Path(__file__).resolve().parents[1] / 'studio-plugins' / 'verified-authors.json'
OWNER_RE = re.compile(r'[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})')


class PackError(Exception):
    pass


def strip_comments(text: str) -> str:
    """JSON with // and /* */ comments (the engine's reader allows them, templates use them) -> plain JSON."""
    out, i, n, in_str = [], 0, len(text), False
    while i < n:
        c = text[i]
        if in_str:
            out.append(c)
            if c == '\\' and i + 1 < n:
                out.append(text[i + 1]); i += 1
            elif c == '"':
                in_str = False
        elif c == '"':
            in_str = True; out.append(c)
        elif text.startswith('//', i):
            while i < n and text[i] != '\n':
                i += 1
            continue
        elif text.startswith('/*', i):
            end = text.find('*/', i + 2)
            i = n if end < 0 else end + 2
            continue
        else:
            out.append(c)
        i += 1
    return ''.join(out)


def _header(text: str) -> str:
    """Leading // comment lines of a project JSON file: kept when the file is rewritten."""
    lines = []
    for line in text.splitlines(keepends=True):
        if line.lstrip().startswith('//') or (lines and not line.strip()):
            lines.append(line)
        else:
            break
    return ''.join(lines).rstrip() + '\n' if lines else ''


_HEADERS: dict[Path, str] = {}   # files read with comments: header to keep, so a rewrite keeps the file's notes
_INNER: set[Path] = set()
DROPPED_COMMENTS: set[str] = set()   # rewritten files that lost comments inside the JSON (reported to the user)


def _read(path: Path, default=None):
    try:
        text = path.read_text(encoding='utf-8')
    except FileNotFoundError:
        if default is not None:
            return default
        raise PackError(f'{path.name} not found')
    plain = strip_comments(text)
    try:
        doc = json.loads(plain)
    except ValueError as e:
        raise PackError(f'{path.name}: not valid JSON ({e})')
    _HEADERS.pop(path.resolve(), None)
    _INNER.discard(path.resolve())
    if plain != text:
        head = _header(text)
        _HEADERS[path.resolve()] = head
        body = text[len(text) - len(text.lstrip()):] if not head else text[text.index(head.rstrip()) + len(head.rstrip()):]
        if strip_comments(body) != body:
            _INNER.add(path.resolve())   # comments inside the JSON are lost if the file is rewritten
    return doc


def _write(path: Path, data) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + '.pending')
    head = _HEADERS.get(path.resolve(), '')
    if path.resolve() in _INNER:
        DROPPED_COMMENTS.add(path.name)
    tmp.write_text(head + json.dumps(data, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    os.replace(tmp, path)


def _inside(root: Path, path: Path) -> Path:
    """path resolved, refused when it leaves root or passes through a symbolic link."""
    root = root.resolve()
    cur = root
    for part in path.relative_to(root).parts if path.is_absolute() else Path(path).parts:
        if part in ('', '.', '..'):
            raise PackError(f'bad path {path}')
        cur = cur / part
        if cur.is_symlink():
            raise PackError(f'{cur.relative_to(root)} is a symbolic link')
    return cur


# ---------------------------------------------------------------- lock entries and listing

def lock_fields(manifest: dict) -> dict:
    """Extra lock entry fields for an asset pack, so hosts list its items without the package cache."""
    if manifest.get('category') not in PACK_CATEGORIES or not isinstance(manifest.get('provides'), dict):
        return {}
    texts = {k: v for k, v in manifest.items() if k.split('-', 1)[0] == 'title' and isinstance(v, str)}
    provides = {}
    for kind, items in manifest['provides'].items():
        if kind in PACK_TYPES and isinstance(items, list):
            provides[kind] = [it if isinstance(it, dict) else {'id': str(it), 'title': Path(str(it)).stem} for it in items]
    return {'category': manifest['category'], 'texts': texts, 'provides': provides,
            'official': bool(manifest.get('official')), 'authors': list(manifest.get('authors') or [])}


def installed(project: Path, lock: dict) -> list[dict]:
    out = []
    for pkg, e in sorted((lock.get('packages') or {}).items()):
        if e.get('category') in PACK_CATEGORIES:
            out.append({'id': pkg, 'version': e.get('version'), 'mount': e.get('mount'), **e})
    return out


def assets(project: Path, lock: dict, kind: str | None = None, pack: str | None = None) -> list[dict]:
    """Items of the installed packs: {pack, type, id, title, title-<lang>, path, thumbnail?, look?, slot?}."""
    if kind and kind not in PACK_TYPES:
        raise PackError(f"unknown type '{kind}' (one of {', '.join(PACK_TYPES)})")
    rows = []
    for p in installed(project, lock):
        if pack and p['id'] != pack:
            continue
        mount = p['mount']
        for t, items in (p.get('provides') or {}).items():
            if kind and t != kind:
                continue
            for it in items:
                iid = str(it.get('id', ''))
                row = {k: v for k, v in it.items() if k == 'title' or k.startswith('title-') or k in ('look', 'slot')}
                row.update(pack=p['id'], packVersion=p['version'], type=t, id=iid, path=item_path(mount, t, iid))
                thumb = it.get('thumbnail') or default_thumbnail(mount, t, iid, project)
                if thumb:
                    row['thumbnail'] = thumb if thumb.startswith(mount) else f'{mount}/{thumb}'
                row['present'] = (project / row['path']).exists()
                rows.append(row)
    return rows


def item_path(mount: str, kind: str, iid: str) -> str:
    return {
        'looks': f'{mount}/looks/{iid}.json',
        'characters': f'{mount}/characters/{iid}',
        'wardrobe': f'{mount}/wardrobe/{iid}',
        'scenes': f'{mount}/scenes/{iid}/map.json',
        'prefabs': f'{mount}/prefabs/{iid}.json',
        'environments': f'{mount}/environments/{iid}.json',
    }.get(kind, f'{mount}/{iid}')


def default_thumbnail(mount: str, kind: str, iid: str, project: Path) -> str | None:
    for rel in {'looks': [f'looks/{iid}.png'], 'characters': [f'characters/{iid}/thumb.jpg', f'characters/{iid}/thumb.png'],
                'scenes': [f'scenes/{iid}/thumb.jpg', f'scenes/{iid}/thumb.png'],
                'wardrobe': [f'wardrobe/{iid}/thumb.png']}.get(kind, []):
        if (project / mount / rel).is_file():
            return f'{mount}/{rel}'
    return None


# ---------------------------------------------------------------- copies

def free_name(base: str, taken) -> str:
    base = re.sub(r'[^A-Za-z0-9_-]', '_', base)[:64] or 'item'
    name, i = base, 2
    while taken(name):
        name = f'{base[:60]}_{i}'
        i += 1
    return name


def _find(project: Path, lock: dict, pack: str, kind: str, iid: str) -> dict:
    if kind not in COPYABLE:
        raise PackError(f"'{kind}' items are used in place; copies are made of {', '.join(COPYABLE)}")
    if not ITEM_RE.match(iid):
        raise PackError(f"bad item id '{iid}'")
    for row in assets(project, lock, kind, pack):
        if row['id'] == iid:
            if not row['present']:
                raise PackError(f"{row['path']} is missing: reinstall the pack (aiverse_pkg.py install)")
            return row
    raise PackError(f"pack '{pack}' is not installed or has no {kind} item '{iid}'")


def game_rules(project: Path) -> tuple[dict, Path | None]:
    game = _read(project / 'game.json')
    rules = game.get('rules')
    return game, (_inside(project, project / rules) if isinstance(rules, str) and rules else None)


def copy_item(project: Path, lock: dict, pack: str, kind: str, iid: str, name: str | None = None,
              target_map: str | None = None) -> dict:
    project = project.resolve()
    DROPPED_COMMENTS.clear()
    row = _find(project, lock, pack, kind, iid)
    if name is not None and not NAME_RE.match(name):
        raise PackError('name: 1-64 letters, digits, "_" or "-"')
    src = project / row['path']
    if kind == 'looks':
        folder = _inside(project, project / 'human-looks')
        folder.mkdir(exist_ok=True)
        out = free_name(name or iid, lambda n: (folder / f'{n}.json').exists())
        doc = _read(src)
        if len(json.dumps(doc)) > 512 * 1024:
            raise PackError('look is larger than 512 KB')
        # The look document stays exactly as published: HumanAppearance refuses unknown sections.
        _write(folder / f'{out}.json', doc)
        if src.with_suffix('.png').is_file():
            shutil.copyfile(src.with_suffix('.png'), folder / f'{out}.png')
        return {'type': kind, 'name': out, 'path': f'human-looks/{out}.json', 'from': row['path'],
                'origin': {'pack': pack, 'version': row['packVersion'], 'item': iid}}
    if kind in ('characters', 'wardrobe'):
        root = _inside(project, project / 'content' / ('Characters' if kind == 'characters' else 'Wardrobe'))
        root.mkdir(parents=True, exist_ok=True)
        out = free_name(name or iid, lambda n: (root / n).exists())
        shutil.copytree(src, root / out, symlinks=False)
        meta = root / out / 'origin.json'
        _write(meta, {'pack': pack, 'version': row['packVersion'], 'item': iid})
        rel = (root / out).relative_to(project).as_posix()
        return {'type': kind, 'name': out, 'path': rel, 'from': row['path']}
    if kind == 'environments':
        if not target_map:
            raise PackError('an environment is applied to a map: pass map (project-relative maps/<name>.json)')
        mp = _inside(project, project / target_map)
        if not mp.is_file():
            raise PackError(f'{target_map} not found')
        env = _read(src)
        doc = _read(mp)
        keys = sorted(k for k in env if not _is_text_key(k))
        for k in keys:
            doc[k] = env[k]
        _write(mp, doc)
        return {'type': kind, 'map': target_map, 'keys': keys, 'from': row['path']}
    if kind == 'prefabs':
        game, rules_path = game_rules(project)
        added = merge_prefabs(project, lock, pack, [iid], rules_path)
        return {'type': kind, 'rules': rules_path.relative_to(project).as_posix(), 'added': added, 'from': row['path']}
    # scenes
    game, rules_path = game_rules(project)
    maps = _inside(project, project / 'maps')
    maps.mkdir(exist_ok=True)
    out = free_name(name or iid, lambda n: (maps / f'{n}.json').exists())
    doc = _read(src)
    types = sorted({e.get('type') for e in doc.get('entities') or [] if isinstance(e, dict) and e.get('type')})
    prefab_ids = {it['id'] for it in assets(project, lock, 'prefabs', pack)}
    added = merge_prefabs(project, lock, pack, [t for t in types if t in prefab_ids], rules_path) if rules_path else []
    _write(maps / f'{out}.json', doc)
    title = doc.get('name') or next((r.get('title') for r in assets(project, lock, 'scenes', pack) if r['id'] == iid), out)
    game = _read(project / 'game.json')
    game.setdefault('maps', []).append({'file': f'maps/{out}.json', 'title': title})
    _write(project / 'game.json', game)
    return {'type': kind, 'name': out, 'path': f'maps/{out}.json', 'title': title, 'prefabs': added,
            'from': row['path']}


def _is_text_key(k: str) -> bool:
    """Pack item names (title, title-ru, description-de...) describe the item, they are not map or rules keys."""
    return k.split('-', 1)[0] in ('title', 'description')


def merge_prefabs(project: Path, lock: dict, pack: str, ids: list[str], rules_path: Path | None) -> list[str]:
    """Adds pack prefabs to the rules' "types"; an id the project already uses differently is refused."""
    if not ids:
        return []
    if rules_path is None:
        raise PackError('game.json names no rules file for prefabs')
    rules = _read(rules_path, {})
    types = rules.setdefault('types', {})
    if not isinstance(types, dict):
        raise PackError('rules "types" must be an object')
    added = []
    for iid in ids:
        row = _find(project, lock, pack, 'prefabs', iid)
        doc = _read(project / row['path'])
        for k in [k for k in doc if _is_text_key(k)]:
            doc.pop(k)
        if iid in types:
            if types[iid] != doc:
                raise PackError(f"rules already have a different type '{iid}'; rename it or remove it first")
            continue
        types[iid] = doc
        added.append(iid)
    if added:
        _write(rules_path, rules)
    return added


# ---------------------------------------------------------------- removal guard

def references(project: Path, mount: str, limit: int = 20) -> list[dict]:
    """Project text files outside the pack that name a file of it (removing the pack would break them)."""
    project = project.resolve()
    needle = mount.rstrip('/') + '/'
    own = (project / mount).resolve()
    hits = []
    for dirpath, dirs, files in os.walk(project):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS and not d.startswith('.')]
        here = Path(dirpath)
        if here == own or own in here.parents:
            dirs[:] = []
            continue
        for f in files:
            p = here / f
            if p.suffix.lower() not in TEXT_SCAN or p.name in ('aiverse.lock',):
                continue
            try:
                text = p.read_text(encoding='utf-8', errors='ignore')
            except OSError:
                continue
            if needle in text:
                line = text[:text.find(needle)].count('\n') + 1
                hits.append({'file': p.relative_to(project).as_posix(), 'line': line})
                if len(hits) >= limit:
                    return hits
    return hits


# ---------------------------------------------------------------- author (shared verified-authors.json)

def github_owner(url) -> str:
    """GitHub account of an https github.com / raw.githubusercontent.com URL, lower case, or ""."""
    from urllib.parse import urlparse
    if not isinstance(url, str) or not url.startswith('https://'):
        return ''
    u = urlparse(url)
    if u.hostname not in ('github.com', 'raw.githubusercontent.com') or u.port or u.username:
        return ''
    owner = u.path.strip('/').split('/')[0]
    return owner.lower() if OWNER_RE.fullmatch(owner) else ''


def verified_authors(path: Path | None = None) -> dict:
    try:
        data = json.loads((path or VERIFIED_FILE).read_bytes())
        return {a['github'].lower(): (a.get('name') or a['github'])[:64] for a in data['authors']
                if isinstance(a, dict) and isinstance(a.get('github'), str) and OWNER_RE.fullmatch(a['github'])}
    except (OSError, ValueError, TypeError, KeyError):
        return {CATALOG_REPO_OWNER: 'AIVERSE'}


def author_of(manifest: dict, archive_url: str | None, authors: dict | None = None) -> dict:
    """{github, name, verified}. Never trusts what a manifest says about itself: an official package (the catalog
    accepts "official" only from its owner's pull requests) belongs to the catalog owner; any other package to the
    GitHub account hosting its archive. Verified: that account is listed and the archive downloads from it or, for
    the owner, from the catalog repository."""
    authors = verified_authors() if authors is None else authors
    host = github_owner(archive_url)
    catalog_hosted = isinstance(archive_url, str) and \
        archive_url.lower().startswith(f'https://github.com/{CATALOG_REPO_OWNER}/aiverse-packages/')
    if manifest.get('official') and catalog_hosted:
        account = CATALOG_REPO_OWNER
    elif catalog_hosted:
        account = ''          # accepted third-party pack: the catalog hosts it, the author is not proven
    else:
        account = host
    name = authors.get(account) or ', '.join(manifest.get('authors') or []) or account
    return {'github': account, 'name': name, 'verified': bool(account) and account in authors}
