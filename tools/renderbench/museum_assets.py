#!/usr/bin/env python3
"""Lay out the museum's licensed third-party inputs inside a scene folder (packaged builds, CI).

  python3 museum_assets.py <downloads> <scene>

<downloads> holds the release assets of the private draft release museum-assets-* (downloaded by
.github/workflows/museum-windows.yml; never committed): SHA256SUMS (sha256sum format, covers every zip and <stem>.contents.sha256), optional
<stem>.contents.sha256 (sha256sum of the files inside <stem>.zip) and
  museum-metahumans.zip  <name>/model.glb (Draco already decoded) + <name>/mh_materials.json per character
  museum-weapons.zip     (optional) the Sketchfab weapon GLBs museum_rooms/range.py names
                         (fps_pistol_animations.glb, t77_handgun.glb, akm.glb), at the top level or in one folder
Every zip present is checked against SHA256SUMS (a mismatch or a zip missing from it stops the run) and
unpacked into <scene>/metahumans and <scene>/weapons. <scene>/metahumans/index.json lists the packages
with paths relative to that folder; museum_rooms/range__vivid.py writes them into scene.json relative to
the scene folder, which VividHumans.h resolves against the scene folder, so the unzipped package finds them.
Prints the shell exports for the generator (AIVERSE_MUSEUM_METAHUMANS, AIVERSE_MUSEUM_WEAPONS) on stdout
lines starting with "export ". A missing optional zip is logged; the museum keeps its fallback for it.

Licences (owner decision 2026-11-30, credited on the in-museum plaques and in THIRD-PARTY-NOTICES.txt):
MetaHuman characters "MetaHuman (c) Epic Games, Inc." (usable in any engine since UE 5.6); Sketchfab
weapons CC BY 4.0 with attribution.
"""
import hashlib
import json
import shutil
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from museum_metahumans import gltf_json, fetch_maps, bake_package, install_tooling, tooling_ready, merge_outfit  # noqa: E402

WEAPON_FILES = ("fps_pistol_animations.glb", "t77_handgun.glb", "akm.glb")
# Pinned content of museum-metahumans.zip (decoded packages from $BUILD_VOLUME material-showcase/metahumans,
# 2026-11-29): a zip rebuilt anywhere from the same files passes; any other content stops the run.
PINNED = {"museum-metahumans": {
    "ada/model.glb": "b5027654582a42b275dc18937441b6ace715e7ad2bee3096faa5a4128a609ff4",
    "bo/model.glb": "e283a71e407c892a8f802bdf0b4c96fc3469f7696588140037b13513797b6052",
    "bruce/model.glb": "46f029d9ed16087f57204352656cf13503e48659ff5ecdd62d891d01f5a8d438",
    "taro/model.glb": "747fd78f1c069ca8bdfb29e8340a29e4d12d14a27eca97b0d948a60f9c84a31e",
    "ada/mh_materials.json": "098f0896a847caca3c428a3f8fd3620a866960f1d68801d065fc636d6394f113",
    "bo/mh_materials.json": "e53eeb82a58f2c5bc524bac235d3bc7425f4e397d92eaff84203de74ed9e69a9",
    "bruce/mh_materials.json": "0b4544d3017c61153af97bae390d4f60bcc7fa54a50e6863c9570bcb8af7757f",
    "taro/mh_materials.json": "c2554bd166548d23e81d0a9c7914cb026d950191fc65c320dded84467e52cbc8",
}}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def sums(downloads):
    table = {}
    f = downloads / "SHA256SUMS"
    if f.is_file():
        for line in f.read_text().splitlines():
            parts = line.split()
            if len(parts) == 2:
                table[parts[1].lstrip("*")] = parts[0].lower()
    return table


def unpack(zip_path, dest):
    """Unzip with member names checked (no absolute paths or ..), into a fresh dest."""
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True)
    with zipfile.ZipFile(zip_path) as z:
        for info in z.infolist():
            name = Path(info.filename)
            if name.is_absolute() or ".." in name.parts:
                raise SystemExit(f"{zip_path.name}: unsafe member {info.filename}")
        z.extractall(dest)


def check_contents(downloads, stem, folder):
    """Unpacked files against PINNED[stem] (exactly those files) and <stem>.contents.sha256 (optional,
    listed in SHA256SUMS)."""
    want = {}
    f = downloads / f"{stem}.contents.sha256"
    if f.is_file():
        for line in f.read_text().splitlines():
            parts = line.split()
            if len(parts) == 2:
                want[parts[1].lstrip("*")] = parts[0].lower()
    pinned = PINNED.get(stem)
    if pinned:
        have = sorted(p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file())
        if have != sorted(pinned):
            sys.exit(f"assets: {stem}: files {have} != pinned {sorted(pinned)}")
        for k, v in pinned.items():
            if want.get(k, v) != v:
                sys.exit(f"assets: {stem}/{k}: release manifest disagrees with the pinned SHA-256")
        want = dict(pinned)
    for rel, digest in want.items():
        got = sha256(folder / rel)
        if got != digest:
            sys.exit(f"assets: {stem}/{rel}: SHA-256 {got} != {digest}")
    if want:
        print(f"assets: {stem}: {len(want)} unpacked file(s) match{' the pinned SHA-256' if pinned else ' ' + f.name}", file=sys.stderr)


def metahumans(folder):
    packages = []
    for d in sorted(p for p in folder.iterdir() if p.is_dir()):
        model = d / "model.glb"
        if not model.is_file():
            print(f"assets: metahumans/{d.name}: no model.glb, skipped", file=sys.stderr)
            continue
        spec = d / "mh_materials.json"
        if spec.is_file() and not (d / "manifest.json").is_file():
            # Studio's package step over the pinned companion source maps (metahuman-to-glb, SHA-256 per
            # file), the same as run.command on the Mac; a failure keeps the raw package (runtime fallbacks).
            try:
                maps = fetch_maps(d.name.lower(), Path(tempfile.gettempdir()) / "aiverse-metahuman-maps")
                if maps is not None:
                    import shutil as _sh
                    if not _sh.which("node"):
                        raise RuntimeError("node is not installed")
                    tooling = Path(tempfile.gettempdir()) / "aiverse-metahuman-tooling"
                    if not tooling_ready(tooling):
                        install_tooling(tooling)
                    raw = d / "model.raw.glb"
                    model.replace(raw)
                    try:
                        # <name>/outfit/ (optional): the outfit's own UE source maps (museum_metahumans.py doc)
                        bake_spec, bake_maps = merge_outfit(d, spec, maps, Path(tempfile.gettempdir()) / "aiverse-metahuman-maps" / (d.name.lower() + ".merged"))
                        prov = bake_package(raw, bake_spec, bake_maps, d, tooling)
                        raw.unlink()
                        print(f"assets: metahumans/{d.name}: baked {len(prov['bakedMaterials'])} material steps", file=sys.stderr)
                    except Exception:
                        raw.replace(model)
                        raise
            except Exception as e:  # noqa: BLE001
                print(f"assets: metahumans/{d.name}: package step skipped ({e}); raw GLB", file=sys.stderr)
        doc = gltf_json(model)
        left = set(doc.get("extensionsUsed", [])) & {"KHR_draco_mesh_compression", "EXT_meshopt_compression"}
        if left:
            raise SystemExit(f"metahumans/{d.name}: still compressed ({sorted(left)}): zip the decoded packages")
        ys = [doc["accessors"][p["attributes"]["POSITION"]].get("max", [0, 0, 0])[1]
              for m in doc.get("meshes", []) for p in m.get("primitives", []) if "POSITION" in p.get("attributes", {})]
        height = max(ys) if ys else 0.0
        entry = {"name": d.name.lower(), "model": f"{d.name}/model.glb", "sha256": sha256(model),
                 "height": round(height * (0.01 if height > 20 else 1.0), 3)}
        if (d / "mh_materials.json").is_file():
            entry["materials"] = f"{d.name}/mh_materials.json"
        entry["baked"] = (d / "manifest.json").is_file()
        packages.append(entry)
        print(f"assets: metahumans/{d.name}: {model.stat().st_size / 1048576:.1f} MB, height {entry['height']} m", file=sys.stderr)
    (folder / "index.json").write_text(json.dumps({"packages": packages}, indent=1))
    return packages


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    downloads, scene = Path(sys.argv[1]), Path(sys.argv[2])
    scene.mkdir(parents=True, exist_ok=True)
    table = sums(downloads)
    for z in sorted(list(downloads.glob("*.zip")) + list(downloads.glob("*.contents.sha256"))):
        want = table.get(z.name)
        if not want:
            sys.exit(f"assets: {z.name} is not listed in SHA256SUMS")
        got = sha256(z)
        if got != want:
            sys.exit(f"assets: {z.name}: SHA-256 {got} != {want}")
        print(f"assets: {z.name}: SHA-256 ok ({z.stat().st_size / 1048576:.1f} MB)", file=sys.stderr)

    mh = downloads / "museum-metahumans.zip"
    if mh.is_file():
        unpack(mh, scene / "metahumans")
        check_contents(downloads, "museum-metahumans", scene / "metahumans")
        pkgs = metahumans(scene / "metahumans")
        print(f"assets: {len(pkgs)} MetaHuman package(s) in {scene / 'metahumans'}", file=sys.stderr)
        print(f"export AIVERSE_MUSEUM_METAHUMANS={(scene / 'metahumans').resolve()}")
    else:
        print("assets: museum-metahumans.zip not in the release: hall 6 uses VIVID procedural humans", file=sys.stderr)

    wp = downloads / "museum-weapons.zip"
    if wp.is_file():
        unpack(wp, scene / "weapons")
        check_contents(downloads, "museum-weapons", scene / "weapons")
        root = scene / "weapons"
        for f in WEAPON_FILES:   # zipped inside one folder: move the GLBs to the top level
            if not (root / f).is_file():
                found = sorted(root.rglob(f))
                if found:
                    shutil.move(str(found[0]), root / f)
        have = [f for f in WEAPON_FILES if (root / f).is_file()]
        print(f"assets: weapons {len(have)}/{len(WEAPON_FILES)} ({', '.join(have) or 'none'}) in {root}", file=sys.stderr)
        print("export AIVERSE_MUSEUM_WEAPONS=weapons")
    else:
        print("assets: museum-weapons.zip not in the release: the range runs without weapons", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
