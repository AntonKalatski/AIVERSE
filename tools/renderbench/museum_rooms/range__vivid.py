"""Hall 6 front area: VIVID digital humans (owned by the VIVID agent; the range lane u 12..42 is range.py's).

A portrait gallery of four procedural VIVID humans on plinths at eye level, set in an arc around one
key light with a cool rim light behind them (2 point lights), a sign in Russian and a plaque per bust;
two full-body VIVID figures walk a loop in the right half of the front area, stop and turn.
The humans themselves are built by renderbench at load time (recipe "vivid", apps/renderbench/
VividHumans.h) from human_edit transactions — the same preset + DNA keys as the aiversemcp
human_edit tool and the Studio Human Creator (vivid::applyHumanCreatorEdit).

Front area: u 0..12, v -6..6, floor 1.125 m (hall-local y 0), door at u 0, v 0.
Streaming: the humans follow hall 6's cell "hall-range" (museum_showcase.split_detail_by_hall, shared with range.py; the draw-only
signs and plaques land in detail_range.gltf of the same cell).
"""
import json
import math
import os
import sys

import __main__ as show   # museum_showcase run as a script: its sign_texture() renders the panels

PREFERRED = ("ada", "taro", "bo", "bruce")          # gallery order of local MetaHuman packages
WALKER_PREFERRED = ("bruce", "taro", "bo", "ada")   # walkers: bodies that rig cleanly first
PEDESTAL_H = 0.12                                   # MetaHumans stand on low round pedestals
# Per-package VIVID look values (HumanAppearance keys; empty = the export's own look under VIVID BRDFs).
LOOKS = {"ada": {"skin.roughness": 0.55, "eyes.tearFilm": 0.8}, "taro": {"skin.roughness": 0.6},
         "bo": {"skin.roughness": 0.58}, "bruce": {"skin.roughness": 0.66, "hair.gray": 0.15}}
for name in ("ada", "taro"):
    LOOKS[name].update({"eyes.bakedIris": 1.0, "eyes.depth": 0.003, "eyes.roughness": 0.24,
                        "eyes.tearFilm": 0.60, "hair.roughness": 0.78, "hair.coverage": 1.08,
                        "hair.cutoff": 0.44, "hair.shine": 0.28})
ARC_CENTRE = (6.2, -1.7)          # (u, v): the key light hangs above it; busts face it
ARC_RADIUS = 2.75
ARC_ANGLES = (-51.0, -17.0, 17.0, 51.0)
PLINTH_H = 1.22                   # plinth top: the busts' eyes end up at ~1.58 m
WALK_CENTRE, WALK_AXES = (6.6, 2.7), (3.5, 1.95)

# Four distinct humans: age (wrinkles, grey hair), skin tone (melanin), eye and hair colour.
PORTRAITS = [
    ("lena", "Lena, 27", "Fair skin · blue eyes · red hair",
     {"preset": "neutral", "set": {"seed": 1101, "skin.melanin": 0.16, "skin.melaninColor": [0.62, 0.42, 0.33],
                                   "skin.hemoglobin": 0.55, "skin.wrinkleStrength": 0.05, "skin.oiliness": 0.22,
                                   "eyes.irisColor": [0.22, 0.42, 0.62], "eyes.pupil": 0.32,
                                   "groom.color": [0.42, 0.15, 0.06], "groom.melanin": 0.45, "groom.lengthMeters": 0.34,
                                   "groom.curl": 0.25, "groom.density": 0.8,
                                   "anatomy.jawWidth": 0.9, "anatomy.cheekFullness": 0.55, "anatomy.lipFullness": 0.62,
                                   "anatomy.eyeScale": 1.05}}),
    ("kwame", "Kwame, 34", "Dark skin · brown eyes · short curls",
     {"preset": "warm", "set": {"seed": 2203, "skin.melanin": 0.86, "skin.melaninColor": [0.30, 0.17, 0.10],
                                "skin.hemoglobin": 0.35, "skin.oiliness": 0.32, "skin.roughness": 0.38,
                                "eyes.irisColor": [0.16, 0.08, 0.04], "groom.color": [0.03, 0.025, 0.02],
                                "groom.melanin": 0.95, "groom.lengthMeters": 0.05, "groom.curl": 0.95,
                                "groom.density": 0.9, "anatomy.jawWidth": 1.12, "anatomy.noseWidth": 0.72,
                                "anatomy.lipFullness": 0.75, "anatomy.headWidth": 1.04}}),
    ("mei", "Mei, 45", "Tan skin · dark brown eyes · long black hair",
     {"preset": "cool", "set": {"seed": 3307, "skin.melanin": 0.45, "skin.melaninColor": [0.55, 0.38, 0.24],
                                "skin.hemoglobin": 0.4, "skin.wrinkleStrength": 0.35,
                                "eyes.irisColor": [0.10, 0.06, 0.035], "eyes.irisRadius": 0.58,
                                "groom.color": [0.02, 0.018, 0.02], "groom.melanin": 0.98, "groom.lengthMeters": 0.5,
                                "groom.curl": 0.02, "groom.density": 0.85, "anatomy.eyeSpacing": 0.42,
                                "anatomy.noseLength": 0.38, "anatomy.cheekFullness": 0.6}}),
    ("ivan", "Ivan, 71", "Wrinkles · grey-green eyes · grey hair",
     {"preset": "neutral", "set": {"seed": 4409, "skin.melanin": 0.28, "skin.melaninColor": [0.58, 0.4, 0.3],
                                   "skin.hemoglobin": 0.5, "skin.wrinkleStrength": 0.95, "skin.roughness": 0.55,
                                   "skin.poreScale": 0.8, "eyes.irisColor": [0.30, 0.38, 0.30],
                                   "eyes.scleraRedness": 0.25, "groom.color": [0.72, 0.71, 0.68], "groom.melanin": 0.08,
                                   "groom.lengthMeters": 0.12, "groom.density": 0.45, "groom.curl": 0.15,
                                   "anatomy.jawLength": 1.08, "anatomy.noseLength": 0.7, "anatomy.earScale": 1.15,
                                   "anatomy.browHeight": 0.4}}),
]
WALKERS = [
    ("walker-a", {"preset": "warm", "set": {"seed": 5501, "anatomy.heightMeters": 1.82, "skin.melanin": 0.55,
                                            "groom.lengthMeters": 0.08, "groom.color": [0.08, 0.05, 0.03],
                                            "anatomy.shoulderWidth": 0.7, "anatomy.bodyBuild": 0.6}},
     {"top": [0.06, 0.16, 0.30], "bottom": [0.11, 0.10, 0.09], "shoes": [0.30, 0.18, 0.09]}, 0.0),
    ("walker-b", {"preset": "cool", "set": {"seed": 6607, "anatomy.heightMeters": 1.66, "skin.melanin": 0.22,
                                            "groom.lengthMeters": 0.4, "groom.color": [0.30, 0.20, 0.10],
                                            "anatomy.shoulderWidth": 0.35, "anatomy.bodyBuild": 0.35}},
     {"top": [0.55, 0.12, 0.08], "bottom": [0.04, 0.04, 0.05], "shoes": [0.05, 0.05, 0.05]}, 0.5),
]

SIGN = ("VIVID · Digital Humans",
        ["Skin uses subsurface scattering, melanin and haemoglobin.",
         "Eyes have sclera, iris and cornea, with gaze and blinking.",
         "Hair cards and 52 ARKit facial animation channels.",
         "At right, MotionWeave blends walk clips with foot IK."],
        (230, 170, 120))


def cylinder(radius, height, sides):
    """Closed vertical cylinder centred at the origin (pedestal)."""
    import museum_arch as A
    m = A.Tris()
    for i in range(sides):
        a0, a1 = 2 * math.pi * i / sides, 2 * math.pi * (i + 1) / sides
        p = lambda a, y: [radius * math.cos(a), y, radius * math.sin(a)]
        n0, n1 = [math.cos(a0), 0, math.sin(a0)], [math.cos(a1), 0, math.sin(a1)]
        h = height / 2
        m.quad(p(a0, -h), p(a1, -h), p(a1, h), p(a0, h), (n0, n1, n1, n0))
        m.tri([0, h, 0], p(a1, h), p(a0, h), [0, 1, 0])
        m.tri([0, -h, 0], p(a0, -h), p(a1, -h), [0, -1, 0])
    return m


def _panel(ctx, name, title, lines, accent, w, h, u, y, v, yaw):
    uri = show.sign_texture(name, title, lines, accent)
    panel = ctx.Tris()
    panel.quad([-w / 2, -h / 2, 0], [w / 2, -h / 2, 0], [w / 2, h / 2, 0], [-w / 2, h / 2, 0], [0, 0, 1],
               ((0, 1), (1, 1), (1, 0), (0, 0)))
    mat = {"name": f"Sign_{name}", "color": (0.02, 0.02, 0.02), "metal": 0, "rough": 0.6, "albedo": uri,
           "emissive": [1, 1, 1], "strength": 1.4, "emissive_tex": uri}
    ctx.add(f"Sign_{name}", panel, mat, u, y, v, yaw, collide=False, emissive=True)
    # dark frame 3 cm behind the panel (local -Z of the panel)
    a = math.radians(yaw)
    ctx.add(f"SignFrame_{name}", ctx.arch.sign_frame(w, h, .03, .03), "dark", u - 0.02 * math.sin(a), y, v - 0.02 * math.cos(a),
            yaw, collide=False)


def _scene_path(path, base, scene):
    """A package / clip path from an index.json: relative paths are relative to the index's folder.
    Returns (absolute path, path written into scene.json): relative to the scene folder when the file lies
    inside it (a packaged scene finds it after unzip; VividHumans.h resolves relative paths against the
    scene folder), else absolute (local runs that keep the assets outside the scene, e.g. on the build volume)."""
    if not path:
        return "", ""
    full = os.path.abspath(path if os.path.isabs(path) else os.path.join(base, path))
    if scene:
        root = os.path.abspath(scene)
        if os.path.commonpath([full, root]) == root:
            return full, os.path.relpath(full, root).replace(os.sep, "/")
    return full, full


def metahuman_packages(scene=""):
    """MetaHuman packages prepared by tools/renderbench/museum_metahumans.py (never in the repository; a
    packaged build carries them inside its scene folder): $AIVERSE_MUSEUM_METAHUMANS/index.json ->
    [{"name", "model", "materials"?}], ordered by PREFERRED then name. "model" / "materials" come back in
    scene form (see _scene_path), "modelFile" is the absolute file."""
    folder = os.environ.get("AIVERSE_MUSEUM_METAHUMANS", "")
    index = os.path.join(folder, "index.json") if folder else ""
    if not index or not os.path.isfile(index):
        return []
    base = os.path.dirname(os.path.abspath(index))
    items = []
    for e in json.load(open(index)).get("packages", []):
        full, rel = _scene_path(e.get("model", ""), base, scene)
        if not full or not os.path.isfile(full):
            continue
        e = dict(e, model=rel, modelFile=full)
        if e.get("materials"):
            mfull, mrel = _scene_path(e["materials"], base, scene)
            e["materials"] = mrel if os.path.isfile(mfull) else ""
        items.append(e)
    rank = {n: i for i, n in enumerate(PREFERRED)}
    return sorted(items, key=lambda e: (rank.get(e["name"], len(rank)), e["name"]))


def mocap_clips(scene=""):
    """Captured walks (museum_mocap.py): $AIVERSE_MUSEUM_MOCAP/index.json -> [{"name", "file", ...}] that
    exist; "file" in scene form (see _scene_path)."""
    folder = os.environ.get("AIVERSE_MUSEUM_MOCAP", "")
    index = os.path.join(folder, "index.json") if folder else ""
    if not index or not os.path.isfile(index):
        return []
    base = os.path.dirname(os.path.abspath(index))
    clips = []
    for c in json.load(open(index)).get("clips", []):
        full, rel = _scene_path(c.get("file", ""), base, scene)
        if full and os.path.isfile(full):
            clips.append(dict(c, file=rel))
    return clips


def package_height(pkg):
    """Standing height in metres: index.json "height", else the largest POSITION max-y of the glTF/GLB."""
    if pkg.get("height"):
        return float(pkg["height"])
    try:
        import struct
        path = pkg.get("modelFile", pkg["model"])
        with open(path, "rb") as f:
            if path.endswith(".glb"):
                f.read(12)
                size, _ = struct.unpack("<II", f.read(8))
                doc = json.loads(f.read(size))
            else:
                doc = json.load(f)
        ys = [a["max"][1] for m in doc.get("meshes", []) for p in m.get("primitives", [])
              for a in [doc["accessors"][p["attributes"]["POSITION"]]] if "max" in a]
        h = max(ys) if ys else 1.7
        return h * 0.01 if h > 20 else h
    except Exception:
        return 1.7


def build(hall, ctx):
    humans, portraits = [], []
    cu, cv = ARC_CENTRE
    packages = metahuman_packages(str(ctx.out))
    if not packages:
        print("museum: no MetaHuman packages (AIVERSE_MUSEUM_METAHUMANS unset or empty): "
              "hall 6 portraits use VIVID procedural humans", file=sys.stderr)
    for k, (hid, title, caption, edit) in enumerate(PORTRAITS):
        a = math.radians(ARC_ANGLES[k])
        u, v = cu + ARC_RADIUS * math.sin(a), cv - ARC_RADIUS * math.cos(a)
        # Facing the arc centre: local +Z of the plinth / plaque points to (cu, cv).
        face = math.degrees(math.atan2(cu - u, cv - v))           # angle from +v towards +u
        fu, fv = u + 0.232 * math.sin(math.radians(face)), v + 0.232 * math.cos(math.radians(face))
        world_face = [ctx.local(cu, 0, cv)[i] - ctx.local(u, 0, v)[i] for i in (0, 2)]
        yaw = math.degrees(math.atan2(world_face[0], world_face[1]))   # renderbench: model +Z = face
        common = {"seed": edit["set"]["seed"], "expressions": True, "expressionPeriod": 22 + 3 * k,
                  # Museum faces stay calm: mild emotions at a third, alive idle (blinks, gaze, small drift).
                  "expressionIntensity": 0.3, "subtleExpressions": True, "microMotion": 1.0, "lidRest": 0.12, "yawDegrees": round(yaw, 3)}
        if k < len(packages):
            # A MetaHuman standing on a low round pedestal; the procedural figure is its fallback.
            pkg = packages[k]
            ctx.add(f"VividPedestal{k}", cylinder(0.42, PEDESTAL_H, 32), "stone", u, PEDESTAL_H / 2, v, face)
            fu, fv = u + 0.47 * math.sin(math.radians(face)), v + 0.47 * math.cos(math.radians(face))
            name = pkg["name"].capitalize()
            _panel(ctx, f"vivid_{pkg['name']}", f"{name} · MetaHuman",
                   ["VIVID skin, eyes and hair materials", "51 ARKit channels for blinking, gaze and expressions",
                    "MetaHuman © Epic Games, Inc."],
                   (230, 170, 120), 0.40, 0.225, fu, 0.55, fv, face)
            stand = [round(x, 4) for x in ctx.local(u, PEDESTAL_H, v)]
            fallback = dict(common, kind="figure", edit=WALKERS[k % 2][1], outfit=WALKERS[k % 2][2], standOn=stand)
            humans.append(dict(common, id=f"mh-{pkg['name']}", kind="imported", package=pkg["model"],
                               materials=pkg.get("materials", ""), look=LOOKS.get(pkg["name"], {}), standOn=stand,
                               fallback=fallback))
            portraits.append({"id": f"mh-{pkg['name']}", "package": pkg["name"], "u": round(u, 3), "v": round(v, 3)})
            continue
        ctx.add(f"VividPlinth{k}", ctx.box(0.46, PLINTH_H, 0.46), "stone", u, PLINTH_H / 2, v, face)
        ctx.add(f"VividSocle{k}", ctx.box(0.30, 0.035, 0.30), "dark", u, PLINTH_H + 0.0175, v, face, collide=False)
        _panel(ctx, f"vivid_{hid}", title, [caption], (230, 170, 120), 0.40, 0.225, fu, 1.0, fv, face)
        base = ctx.local(u, PLINTH_H + 0.035, v)
        humans.append(dict(common, id=hid, kind="bust", edit=edit, base=[round(x, 4) for x in base], headHeight=0.235))
        portraits.append({"id": hid, "u": round(u, 3), "v": round(v, 3)})

    # Sign on the wall behind the arc, above the heads.
    half = hall["size"]["width"] / 2
    sign_lines = list(SIGN[1])
    clips = mocap_clips(str(ctx.out))
    if not clips:
        print("museum: no mocap clips (AIVERSE_MUSEUM_MOCAP unset or empty): "
              "hall 6 walkers use the MotionWeave generated walk", file=sys.stderr)
    if clips:
        # The walkers move with real motion capture (credit required by the CMU database terms).
        sign_lines[-1] = "At right, MotionWeave retargets captured walks."
        sign_lines.append("Walk data from mocap.cs.cmu.edu (CMU, NSF EIA-0196217)")
    if packages:
        # Credit for the MetaHuman characters (Epic Games MetaHuman licence) on the hall's main sign.
        sign_lines.append("MetaHuman characters © Epic Games, Inc.")
    _panel(ctx, "vivid", SIGN[0], sign_lines, SIGN[2], 2.4, 1.35, cu, 2.78, -half + 0.05, 0.0)

    # No new point lights (the museum is at the 32-light grid maximum). The hall's own front-left light
    # (range-0, u 6 / v -3 / 3 m) is moved over the arc centre, lower and nearer the faces, as the key
    # light; the dark wall behind gets two vertical emissive light bars as a visible backlight.
    key = ctx.local(cu, 2.45, cv + 0.25)
    moved = None
    for l in ctx._lights:
        if l.get("room") == "range" and max(abs(x - y) for x, y in zip(l["position"], ctx.local(6.0, 3.0, -3.0))) < 1e-3:
            l["position"] = [round(x, 4) for x in key]
            l["color"] = [1.0, 0.92, 0.84]
            l["radius"] = 6.5
            moved = l
            break
    for side in (-1, 1):
        bar = ctx.Tris()
        bar.quad([-0.03, -0.9, 0], [0.03, -0.9, 0], [0.03, 0.9, 0], [-0.03, 0.9, 0], [0, 0, 1])
        ctx.add(f"VividBacklightLed{'LR'[side > 0]}", bar, "led", cu + side * 1.55, 1.65, -half + 0.03, 0.0, collide=False, emissive=True)

    # Walkers: closed oval in the right half of the front area, two stops per lap.
    wu, wv = WALK_CENTRE
    au, av = WALK_AXES
    points = []
    for i in range(12):
        t = 2 * math.pi * i / 12
        p = ctx.local(wu + au * math.cos(t), 0, wv + av * math.sin(t))
        points.append([round(p[0], 4), round(p[2], 4)])
    walkers = sorted(packages, key=lambda e: WALKER_PREFERRED.index(e["name"]) if e["name"] in WALKER_PREFERRED else 99)
    for i, (hid, edit, outfit, phase) in enumerate(WALKERS):
        entry = {"id": hid, "kind": "figure", "edit": edit, "seed": edit["set"]["seed"], "outfit": outfit,
                 "floorY": hall["floorY"], "expressions": False,
                 "path": {"points": points, "speed": 1.15, "cycleSeconds": 1.1, "offset": round(phase * 22.0, 3),
                          "stops": [{"at": 0.0, "seconds": 3.5, "lookYawDegrees": 70},
                                    {"at": 0.5, "seconds": 3.5, "lookYawDegrees": -70}]}}
        if walkers:   # a MetaHuman walks the loop with the same path; the procedural figure is the fallback
            pkg = walkers[i % len(walkers)]
            entry = {"id": f"{hid}-{pkg['name']}", "kind": "imported", "package": pkg["model"], "materials": pkg.get("materials", ""),
                     "look": LOOKS.get(pkg["name"], {}), "seed": entry["seed"] + 1, "expressions": False,
                     "floorY": hall["floorY"], "path": dict(entry["path"]), "fallback": entry}
            if clips:   # captured walk (CMU mocap) retargeted by MotionWeave; the generated walk is its fallback
                entry["path"]["mocap"] = clips[i % len(clips)]["file"]
                # One pace for both walkers (they share the loop half a period apart): the captures' own
                # pace on these bodies is 1.21-1.33 m/s (35_05 1.30, 16_15 1.21 on Bruce), so the recorded
                # cadence changes by < 5 %; planted feet are held by MotionWeave's stance lock on the turns.
                entry["path"]["speed"] = 1.25
        humans.append(entry)

    ctx.camera("Hall6-VIVID-Portraits", (cu, 1.65, cv + 2.2), (cu, 1.35 if packages else 1.45, cv - 2.6), fov=50 if not packages else 58)
    # Close-up of the first portrait's face: a MetaHuman's eyes are ~0.935 of its height above its
    # pedestal; a bust's at ~1.6 m. The camera stands 1.2 m in front, on the line to the arc centre.
    a0 = math.radians(ARC_ANGLES[0])
    fu0, fv0 = cu + ARC_RADIUS * math.sin(a0), cv - ARC_RADIUS * math.cos(a0)
    face_y = PEDESTAL_H + 0.935 * package_height(packages[0]) if packages else 1.6
    du, dv = cu - fu0, cv - fv0
    dist = math.hypot(du, dv)
    ctx.camera("Hall6-VIVID-Closeup", (fu0 + du / dist * 1.2, face_y, fv0 + dv / dist * 1.2), (fu0, face_y - 0.03, fv0), fov=35)
    ctx.camera("Hall6-VIVID-Walkers", (1.0, 1.65, -0.5), (wu, 1.0, wv), fov=55)
    # "recipe": top-level renderbench recipe keys (museum_showcase merges them into scene.json).
    return {"portraits": portraits, "metahumans": [p["name"] for p in packages], "walkLoop": {"centre": list(WALK_CENTRE), "axes": list(WALK_AXES)},
            "keyLight": "moved hall light range-0" if moved else "hall light range-0 not found (unchanged)",
            "recipe": {"vivid": {"groomQuality": "high", "cardHalfWidthMeters": 0.009, "cell": "hall-range",
                                 "humans": humans}}}
