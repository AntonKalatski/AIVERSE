#!/usr/bin/env python3
"""Back-lit subsurface check of raster and ray-traced reflection shading (G1 / G2, any RT backend).

    python3 tools/renderbench/rt_subsurface_check.py scene <out-dir> <off|ssr|hybrid|full> PRESET
    python3 tools/renderbench/rt_subsurface_check.py measure <captures dir> [name ...] [--tolerance T]

scene: the --energy layout of rt_reflections_scene.py (white mirror floor, horizontal camera at the red
cube's mid height), but the red cube becomes a thin red sheet (1.2 x 1.2 x 0.02 m) whose material carries
extras.aiverseSubsurface PRESET (a name of engine/assets/materials/subsurface-presets.json, "none" for the
same sheet without a block, or a JSON object of subsurface fields), and the sun shines from behind the sheet. The face toward the camera is then lit
only by the hemisphere ambient and the subsurface transmission. Raster shading and RT hit shading use the same
subsurface code (docs/subsurface.md), so the sheet's reflection must match the sheet within the G1 band.
Presets with an anisotropic phase (foliage anisotropy 0.35) are view dependent: the reflected ray looks at the
sheet from below, closer to the light direction, so its forward-scattered transmission is legitimately
brighter than the camera's view (M3 Ultra: foliage full 1.159, paper 1.072, none 0.998). The equality check
uses anisotropy 0; the anisotropic preset is reported for information.
Render it with tools/renderbench/rt_reflections.command <out-dir>/scene-off.json "full hybrid ssr" (renderbench
--rt-reflections replaces only the reflection effects per mode).

measure: rt_reflection_energy.py's median luminance of the red face above the horizon and of its reflection
below it, per capture rt-reflections-<name>.ppm (default full hybrid ssr); exit 1 when a full / hybrid ratio is
outside 1 - T .. 1 + T (default T = 0.15, the G1 acceptance band).
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import rt_reflection_energy as energy   # noqa: E402
import rt_reflections_scene as base     # noqa: E402


def scene(out, mode, preset):
    subprocess.check_call([sys.executable, os.path.join(HERE, "rt_reflections_scene.py"), out, mode, "--energy"],
                          stdout=subprocess.DEVNULL)
    # A JSON object selects fields over a preset, e.g. '{"preset": "foliage", "anisotropy": 0}'.
    sub = None if preset == "none" else (json.loads(preset) if preset.lstrip().startswith("{") else preset)
    mat = base.material("red-sheet", (0.85, 0.08, 0.06), 0.0, 0.55)
    if sub:
        mat["extras"] = {"aiverseSubsurface": sub}
    base.glb(os.path.join(out, "cube.glb"), *base.box(1.2, 1.2, 0.02), mat)
    path = os.path.join(out, f"scene-{mode}.json")
    doc = json.load(open(path))
    doc["id"] = f"rt-subsurface-{mode}"
    doc["sunDirection"] = [0.3, 0.8, -1.0]   # behind the sheet: the camera side gets ambient + transmission
    json.dump(doc, open(path, "w"), indent=1)
    print(path)
    return 0


def measure(args):
    tol = 0.15
    if "--tolerance" in args:
        i = args.index("--tolerance")
        tol = float(args[i + 1])
        del args[i:i + 2]
    cap, names = args[0], args[1:] or ["full", "hybrid", "ssr"]
    status = 0
    for name in names:
        path = os.path.join(cap, f"rt-reflections-{name}.ppm")
        if not os.path.exists(path):
            continue
        n0, face, n1, refl = energy.measure(path)
        ratio = refl / face if face > 0 and refl > 0 else 0.0
        ok = 1.0 - tol <= ratio <= 1.0 + tol
        print(f"{name:8s} face {n0:6d} px median {face:.4f} | reflection {n1:6d} px median {refl:.4f} | ratio {ratio:.3f}"
              f"{'' if name == 'ssr' else ('  OK' if ok else f'  OUT OF {1 - tol:.2f}..{1 + tol:.2f}')}")
        if name != "ssr" and not ok:
            status = 1
    return status


def main():
    if len(sys.argv) >= 5 and sys.argv[1] == "scene":
        return scene(sys.argv[2], sys.argv[3], sys.argv[4])
    if len(sys.argv) >= 3 and sys.argv[1] == "measure":
        return measure(sys.argv[2:])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
