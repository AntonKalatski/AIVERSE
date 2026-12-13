"""Verify the shipped museum's bindings and the native close-up frame reports."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path

from PIL import Image

from museum_macro import canopy_scene, bind_scene, performance_scene, planter_descent_scene, vertex_array


def verify_ribbons(doc, path, primitive):
    import numpy as np
    attrs = primitive["attributes"]

    def read(key, width):
        return vertex_array(doc, path, doc["accessors"][attrs[key]], width)
    points, normals, uv = read("POSITION", 3), read("NORMAL", 3), read("TEXCOORD_0", 2)
    assert np.isfinite(points).all() and np.isfinite(normals).all()
    roots = np.flatnonzero((uv == 0).all(axis=1))
    assert len(roots)
    fine = doc["accessors"][attrs["TEXCOORD_0"]]["name"] == "Museum fibre UV"
    stride = 9 if fine else 2
    if fine:
        rows = np.flatnonzero(uv[:, 0] == 0)
        first = roots[np.searchsorted(roots, rows, side="right")-1]
        widths = np.where(rows-first < 81, 9, 3)
        assert primitive["extras"]["rolledSheath"] == 3
        assert np.all(uv[rows+widths//2, 0] == .5) and np.all(uv[rows+widths-1, 0] == 1)
        sections = roots[:, None, None] + 9*np.arange(9)[None, :, None] + np.arange(9)
        assert np.all(uv[sections, 0] == np.arange(9)/8)
        basal = points[sections[:, :, ::4]]
        assert np.abs(np.diff(basal.astype(float), n=4, axis=1)).max() < 1e-5
        upper = rows[(points[rows+1, 1] >= .312) & (widths == 3)]
        assert np.allclose(points[upper+1], .5*(points[upper]+points[upper+2]), atol=1e-6)
        curl = .5*(points[roots]+points[roots+8])-points[roots+4]
        assert np.all(np.sum(curl*normals[roots+4], axis=1) > 0)
        assert np.max(np.linalg.norm(points[roots]-points[roots+8],axis=1)) < .00185
        assert np.all(uv[rows+widths, 1] > uv[rows, 1])
    assert np.all(points[roots, 1] < points[roots+stride, 1])
    assert np.max(np.linalg.norm(points[roots]-points[roots+stride-1], axis=1)) < .0041
    # Every ribbon must terminate at its own tip with no links to adjacent roots.
    index = doc["accessors"][primitive["indices"]]
    view = doc["bufferViews"][index["bufferView"]]
    rows_total = (len(points)-len(roots))//stride
    assert index["componentType"] == 5125
    if fine:
        # Eight full 8-strip spans, ten join triangles, then two strips and a tip.
        assert index["count"] == 3*((128+10+2)*len(roots)+4*(np.count_nonzero(widths == 3)-len(roots)))
    else:
        assert index["count"] == 3*(2*rows_total-len(roots))
    triangles = np.fromfile(path.parent / doc["buffers"][view["buffer"]]["uri"], dtype="<u4",
                            offset=view["byteOffset"], count=index["count"]).reshape(-1, 3)
    owner = np.cumsum((uv == 0).all(axis=1))
    assert np.all(owner[triangles] == owner[triangles[:, :1]])
    ends = np.r_[roots[1:], len(points)] - 1
    distance = np.linalg.norm(points[ends] - .5*(points[roots] + points[roots+stride-1]), axis=1)
    assert np.all(uv[ends, 1]*.016 >= distance - 1e-5)
    faces = np.cross(points[roots+stride-1]-points[roots], points[roots+stride]-points[roots])
    assert (np.sum(faces * normals[roots], axis=1) >= -1e-10).all()



def verify_blade_relief(folder):
    import numpy as np
    from macro_vegetation_profiles import LEAF_RELIEF, LEAF_TILE

    with Image.open(folder / "grass_height.png") as image:
        height = (np.asarray(image, dtype=float)[:,:,0]/127.5-1)*LEAF_RELIEF
    with Image.open(folder / "grass_normal.png") as image:
        normal = np.asarray(image, dtype=float)/127.5-1
    assert height.shape == (512,512) and normal.shape == (512,512,3)
    assert np.all(normal[:,:,2] > 0)
    for channel, length in enumerate(LEAF_TILE):
        delta = np.roll(height,-1,1-channel) - np.roll(height,1,1-channel)
        slope = delta*512/(2*length)
        assert np.std(slope) > .02
        assert np.max(np.abs(normal[:,:,channel]+slope*normal[:,:,2])) < .009


def verify_crumbs(doc, path):
    import numpy as np

    def positions(index):
        attrs = doc["meshes"][index]["primitives"][0]["attributes"]
        return vertex_array(doc, path, doc["accessors"][attrs["POSITION"]], 3)

    near, middle = positions(0), positions(2)
    assert np.array_equal(near[:len(middle)], middle)
    chips = near[len(middle):].reshape(-1, 11, 3)
    assert len(chips) and np.isfinite(chips).all()
    bed = middle[:,1].reshape(129,129)
    grid = (chips[:,:,[0,2]]/.040 + .5)*128
    assert grid.min() > 0 and grid.max() < 128
    x,z = grid.astype(int).transpose(2,0,1)
    fx,fz = grid.transpose(2,0,1) - (x,z)
    ground = (bed[z,x]*(1-np.maximum(fx,fz)) + bed[z+1,x+1]*np.minimum(fx,fz)
              + bed[z,x+1]*np.maximum(fx-fz,0) + bed[z+1,x]*np.maximum(fz-fx,0))
    lift = chips[:,:,1] - ground
    assert np.all(lift[:,:5] < 0) and np.all(lift[:,5:] > 0)
    assert lift.max() < .0003


def verify(scene, captures):
    recipe = json.loads((scene / "scene.json").read_bytes())
    assert recipe["macroMode"] == "auto"
    assert all(m.get("id") != "macro-meadow-blade" for m in recipe["models"])
    assert sum(m.get("id") == "macro-soil-relief" for m in recipe["models"]) == 1
    assert recipe.get("macroShadowRadius") != 14., "walk uses local planter shadow bounds"
    models = [scene / recipe["model"], scene / "landscape.gltf"]
    models.extend(scene / m["path"] for m in recipe["models"] if m.get("id", "").startswith("terra-"))

    def digest():
        return [hashlib.sha256(path.read_bytes()).digest() for path in models]

    before = digest()
    assets = Path(__file__).resolve().parents[2] / "demos/museum/macro"
    bind_scene(scene, recipe, assets)
    assert before == digest(), "packaged material binding was incomplete"
    verify_blade_relief(assets / "specimens")
    # Both sides of the repeating blade chart carry a thin, pale margin.
    # Check the actual shipped channels instead of just their filenames.
    from PIL import ImageStat
    for channel, component in (("albedo", 1), ("thickness", 0)):
        with Image.open(assets / f"specimens/grass_{channel}.png") as chart:
            assert chart.size == (512, 512)
            def mean(left, right):
                return ImageStat.Stat(chart.crop((left, 0, right, 512))).mean[component]
            interior = mean(30, 230)
            for rim in (mean(0, 3), mean(509, 512)):
                if channel == "albedo":
                    assert rim > interior + 30
                else:
                    assert 0 < rim < .65 * interior
    counts = Counter()
    coast = {scene / m["path"] for m in recipe["models"] if m.get("id") == "terra-coast"}
    for path in models:
        doc = json.loads(path.read_bytes())
        if path in coast:
            # Covered by the byte-stability check above. These are distant clumps.
            assert doc["nodes"] and doc["materials"]
            assert doc["scenes"][0]["nodes"] and doc["materials"][0]["name"] == "TerraWeave Coastal Grass"
            assert any(mesh.get("extras", {}).get("rtsLods") for mesh in doc["meshes"])
            assert all("aiverseMacro" not in mat.get("extras", {}) for mat in doc["materials"])
            continue
        for mat in doc["materials"]:
            profile = mat.get("extras", {}).get("aiverseMacro")
            if mat.get("name") == "TerraWeave Meadow Grass":
                assert profile and profile["mode"] == "normalHeight"
                transmission = mat["extras"]["aiverseSubsurface"]
                assert transmission["localLights"] and transmission["thinTransmission"] > 0
                pbr = mat["pbrMetallicRoughness"]
                assert pbr["roughnessFactor"] == 1 and pbr["metallicFactor"] == 0
                assert 1 < profile["appearance"]["dielectricIor"] <= 1.1
                texture = doc["textures"][pbr["metallicRoughnessTexture"]["index"]]
                with Image.open(path.parent / doc["images"][texture["source"]]["uri"]) as orm:
                    assert orm.size == (512, 512) and orm.getextrema()[1][0] >= 237
                base = pbr["baseColorTexture"]
                assert "KHR_texture_transform" not in base.get("extensions", {})
                assert transmission["strength"] > 0 and transmission["backlight"] > 0
                assert all(doc["materials"][primitive["material"]] == mat
                           for mesh in doc["meshes"] for primitive in mesh["primitives"])
                for mesh in doc["meshes"]:
                    for primitive in mesh["primitives"]:
                        attrs = primitive["attributes"]
                        assert "TANGENT" not in attrs
                        meta = mesh.get("extras", {})
                        levels = meta.get("aiverseLods", meta.get("rtsLods", []))
                        if levels:
                            assert levels[0]["maxPixels"] == 2400
                        uv_name = "Museum fibre UV" if levels else "Museum sheath UV"
                        verify_ribbons(doc, path, primitive)
                        for key, label in (("POSITION", "Museum blade positions"),
                                           ("TEXCOORD_0", uv_name),
                                           ("COLOR_0", "Museum blade pigment"), ("NORMAL", None)):
                            accessor = doc["accessors"][attrs[key]]
                            assert accessor.get("name") == label
                            view = doc["bufferViews"][accessor["bufferView"]]
                            buf = doc["buffers"][view["buffer"]]
                            assert (path.parent / buf["uri"]).stat().st_size == buf["byteLength"]
            if profile:
                counts[mat["name"]] += 1
                for binding in (mat["normalTexture"], profile.get("heightTexture")):
                    if binding:
                        image = doc["textures"][binding["index"]]["source"]
                        assert (path.parent / doc["images"][image]["uri"]).is_file()
    expected = {"Soil": 1, "Meadow": 1, "TerraWeave Meadow Grass": 9}
    for name in ("bark", "branch bark", "shoot bark", "leaf lamina", "leaf sunlit growth", "leaf mature"):
        expected["Terra oak " + name] = 1
    assert counts == expected, counts
    assert recipe["modelOptimization"]["rigidHeroRadiusMetres"] == .40
    assert json.loads((scene / "oak/oak.gltf.batching.json").read_bytes())["independentShadowLod"]
    local = dict(recipe, macroShadowRadius=3.6, macroShadowMinRadius=3.6,
                 macroShadowPrecision={}, macroShadowSubject=[0,1,0])
    canopy = canopy_scene(local)
    assert local["macroShadowRadius"] == 3.6 and not any(k.startswith("macroShadow") for k in canopy)
    oak = json.loads((scene / "oak/oak.gltf").read_bytes())
    soil = json.loads((scene / "specimens/soil-relief.gltf").read_bytes())
    profile = soil["materials"][0]["extras"]["aiverseMacro"]
    bark = next(m for m in oak["materials"] if m["name"] == "Terra oak bark")
    wood = bark["extras"]["aiverseMacro"]
    assert wood["mode"] == "normalHeight" and wood["maxDisplacementMetres"] == .010
    assert bark["normalTexture"]["index"] != wood["heightTexture"]["index"]
    for channel in ("albedo", "normal", "height", "orm", "transition_normal"):
        with Image.open(scene / f"specimens/soil_{channel}.png") as image:
            assert image.size == (256, 256)   # shipped soil maps are 256 x 256 (museum_soil.SOIL_TEXTURE_SIZE)
    near = soil["meshes"][0]["primitives"][0]
    assert soil["accessors"][near["attributes"]["POSITION"]]["count"] <= 193**2
    verify_crumbs(soil, scene / "specimens/soil-relief.gltf")
    layer, = [m for m in recipe["models"] if m.get("id") == "macro-soil-relief"]
    grid = layer["detailGrid"]
    assert grid["grouped"] and len(soil["nodes"]) == 10
    # The camera crosses a 4 cm grid boundary at 17 s. The capture must
    # retain the same chart origin and leave the interactive scene intact.
    landing = {"eye": [-3.455, .3045, .731], "target": [-3.448, .301, .730]}
    tour = {"shots": [{"to": landing}]}
    original = json.dumps(recipe)
    import tempfile
    from shutil import copy2
    with tempfile.TemporaryDirectory(dir=scene) as tmp:
        root = Path(tmp)
        for model in recipe["models"]:
            if model.get("id", "").startswith("terra-grass-") or model is layer:
                target = root / model["path"]
                target.parent.mkdir(exist_ok=True)
                copy2(scene / model["path"], target)
        balanced = performance_scene(root, recipe, balanced=True)
        assert balanced.get("look") == recipe.get("look")
        paths = [root / m["path"] for m in balanced["models"]
                 if m["path"].startswith("performance-planter-")]
        assert len(paths) == 10
        descriptors = [path.read_bytes() for path in paths]
        fast = performance_scene(root, recipe)
        assert fast["look"]["sunShadowCascadeRefresh"] == 8
        selected = [m for m in fast["models"] if m.get("focusRibbons")]
        assert len(selected) == 9 and all(m["id"].startswith("terra-grass-") for m in selected)
        assert [{k: v for k, v in m.items() if k != "focusRibbons"}
                for m in fast["models"]] == balanced["models"]
        temporal, = [e for e in fast["postfx"]["effects"] if e["type"] == "temporalResolve"]
        assert temporal["renderScale"] == .5
        assert descriptors == [path.read_bytes() for path in paths]
        assert fast == performance_scene(root, recipe)
        originals = {m.get("id"): m["path"] for m in recipe["models"]}

        def streams(data, parent):
            for mesh in data["meshes"]:
                for prim in mesh["primitives"]:
                    for key, index in dict(prim["attributes"], indices=prim["indices"]).items():
                        accessor = dict(data["accessors"][index])
                        view = dict(data["bufferViews"][accessor.pop("bufferView")])
                        buf = data["buffers"][view.pop("buffer")]
                        yield key, accessor, view, parent / buf["uri"], buf["byteLength"]

        assert fast["modelOptimization"]["rigidHeroRadiusMetres"] == .40
        for model in fast["models"]:
            if not model["path"].startswith("performance-planter-"):
                continue
            descriptor = root / model["path"]
            doc = json.loads(descriptor.read_bytes())
            for ref in doc["buffers"] + doc["images"]:
                assert (scene / ref["uri"]).is_file()
            if model["id"] == "macro-soil-relief":
                middle = next(m for m in doc["meshes"] if m["name"] == "soil-middle")
                assert sum("aiverseLods" in m.get("extras", {}) for m in doc["meshes"]) == 1
                distant, = middle["extras"]["aiverseLods"]
                assert distant["maxPixels"] == 105 and doc["meshes"][distant["mesh"]]["name"] == "soil-distance"
                assert sum(doc["meshes"][node["mesh"]]["name"] == "soil-middle"
                           for node in doc["nodes"]) == 9
                assert doc["materials"][0]["extras"]["aiverseMacro"]["maxDetail"] == 3
            else:
                source_path = Path(originals[model["id"]])
                source = json.loads((root / source_path).read_bytes())
                assert list(streams(source, source_path.parent)) == list(streams(doc, Path(".")))
                assert {v["buffer"] for v in doc["bufferViews"]} == set(range(len(doc["buffers"])))
                assert len(doc["buffers"]) <= len(source["buffers"])
                assert json.loads(descriptor.with_suffix(".gltf.batching.json").read_bytes())["independentShadowLod"]
                assert doc["materials"][0]["extras"]["aiverseMacro"]["maxDetail"] == 1
                assert doc["materials"][0]["extras"]["aiverseSubsurface"]["thinTransmission"] > 0
    take = planter_descent_scene(recipe, tour)
    assert original == json.dumps(recipe)
    fixed, = [m for m in take["models"] if m.get("id") == "macro-soil-relief"]
    assert fixed["detailGrid"]["fixedOrigin"] and not grid.get("fixedOrigin")
    assert (take["width"], take["height"]) == (2560, 1440)
    assert take["macroShadowRadius"] == take["macroShadowMinRadius"] == .65
    assert take["macroShadowSubject"] == landing["target"]
    assert take["look"]["shadowSoftness"] == .012
    types = [e["type"] for e in take["postfx"]["effects"]]
    assert types.count("temporalResolve") == types.count("smaa") == 1 and types[-1] == "smaa"
    assert planter_descent_scene(take, tour) == take
    assert fixed["detailGrid"]["grouped"] and fixed["path"] == layer["path"]
    assert take["near"] == .0025 and fixed["translation"] == [-3.462, .3, .74]
    for i in (0, 2):
        repeats = (fixed["translation"][i]-layer["translation"][i])/grid["step"]
        assert abs(repeats-round(repeats)) < 1e-6
    landing["eye"][1] = .301
    try:
        planter_descent_scene(recipe, tour)
    except ValueError as error:
        assert "clearance" in str(error)
    else:
        raise AssertionError("descent with a clipped landing was accepted")
    assert [m["extras"]["aiverseMacro"]["maxDetail"] for m in soil["materials"]] == [3, 2]
    assert grid["radius"] == 4.3 and grid["center"] == [0., 0.]
    assert profile["tileMetres"] == [grid["step"]]*2
    primary = json.loads(models[0].read_bytes())
    bed, = [m for m in primary["materials"] if m["name"] == "Soil"]
    assert bed["extras"]["aiverseMacro"]["maxDetail"] == 2
    assert bed["normalTexture"]["extensions"] == bed["pbrMetallicRoughness"]["baseColorTexture"]["extensions"]
    base = bed["pbrMetallicRoughness"]["baseColorTexture"]
    transform = base["extensions"]["KHR_texture_transform"]
    from macro_vegetation_profiles import SAND_TILE
    for i, x in enumerate(layer["translation"][::2]):
        scale = transform["scale"][i] / SAND_TILE[i]
        assert abs(scale*grid["step"] - 1) < 1e-6
        assert abs((x*scale + transform["offset"][i]) % 1 - .5) < 1e-6
    def image_path(doc, ref):
        return doc["images"][doc["textures"][ref["index"]]["source"]]["uri"]
    # Compare registered channels at the physical height map resolution.
    import numpy as np
    def bark_map(ref, size):
        with Image.open(scene / "oak" / image_path(oak, ref)) as image:
            assert image.size == (size, size)
            return np.asarray(image.resize((512, 512), Image.Resampling.BOX), dtype=float)
    heights = bark_map(wood["heightTexture"], 512)
    pigment = bark_map(bark["pbrMetallicRoughness"]["baseColorTexture"], 4096)
    occlusion = bark_map(bark["occlusionTexture"], 1024)[..., 0]
    low, high = np.percentile(heights, [10, 90])
    grooves, crests = heights < low, heights > high
    assert occlusion[grooves].mean() < .65 * occlusion[crests].mean()
    dark, light = (pigment[mask].mean(axis=0) for mask in (grooves, crests))
    assert dark[0] / dark[1] > 1.15 * light[0] / light[1]
    transition = soil["materials"][1]
    for ref in (transition["normalTexture"], transition["extras"]["aiverseMacro"]["heightTexture"]):
        with Image.open(scene / "specimens" / image_path(soil, ref)) as image:
            assert image.size == (512, 512)
    for model in (primary, soil):
        material = bed if model is primary else soil["materials"][0]
        maps = material["pbrMetallicRoughness"]
        macro = material["extras"]["aiverseMacro"]
        assert macro["grain"] == profile["grain"]
        for ref, suffix in ((maps["baseColorTexture"], "albedo"), (maps["metallicRoughnessTexture"], "orm"),
                            (material["normalTexture"], "base_normal" if model is primary else "normal"),
                            (macro["heightTexture"], "base_height" if model is primary else "height")):
            prefix = "specimens/" if model is primary else ""
            assert image_path(model, ref) == prefix + "soil_" + suffix + ".png"
    for channel in ("normal", "height"):
        with Image.open(scene / f"specimens/soil_base_{channel}.png") as im:
            assert im.size == (64, 64) and ImageStat.Stat(im).stddev[0] > 2
    grain = profile["grain"]
    assert profile["mode"] == "granular" and grain["layoutVersion"] == 10
    assert 0 < grain["minDiameter"] < grain["maxDiameter"] <= 2*grain["cellMetres"]
    assert 0 < grain["maxHeight"] <= .000055 <= profile["maxDisplacementMetres"]
    for model in (oak, soil):
        active = {node["mesh"] for node in model["nodes"] if "mesh" in node}
        assert active
        for index in active:
            mesh = model["meshes"][index]
            if mesh["name"].startswith("Oak wood"):
                continue
            if mesh["name"] == "soil-transition":
                assert mesh["primitives"][0]["material"] == 1
                continue
            levels = mesh["extras"]["aiverseLods"]
            if model is soil:
                assert [level["maxPixels"] for level in levels] == [440, 105]
            level = levels[0]
            assert level["mesh"] not in active and level["maxPixels"] > 0
            near = mesh["primitives"][0]
            far = model["meshes"][level["mesh"]]["primitives"][0]
            if model is oak and mesh["name"].startswith("leaf"):
                a,b = (oak["materials"][item["material"]] for item in (near,far))
                assert a["extras"]["aiverseMacro"]["mode"] == "normalHeight"
                assert "aiverseMacro" not in b["extras"]
                assert a["pbrMetallicRoughness"] == b["pbrMetallicRoughness"]
                assert a["normalTexture"] == b["normalTexture"]
                assert a["extras"]["aiverseSubsurface"] == b["extras"]["aiverseSubsurface"]
            else:
                assert near["material"] == far["material"]
            assert model["accessors"][near["indices"]]["count"] > model["accessors"][far["indices"]]["count"]
    for mesh in oak["meshes"]:
        if mesh["name"].startswith("leaf"):
            mat = oak["materials"][mesh["primitives"][0]["material"]]
            assert mat["doubleSided"] and mat["alphaMode"] == "OPAQUE"
            assert mat["extras"]["aiverseSubsurface"]["localLights"]
            assert ("aiverseMacro" in mat["extras"]) == (not mesh["name"].endswith("-far"))
    print("Museum material bindings and texture references verified:", dict(counts))
    for name, tier in (("oak", 2), ("grass", 2), ("soil", 3)):
        report = json.loads((captures / (name + "-report.json")).read_bytes())
        assert report["complete"] and not report["assetWarnings"] and report["frames"]
        for frame in report["frames"]:
            assert frame["macroAutoDetail"] and not frame["macroModelError"]
            assert frame["macroDetailDraws"][tier] > 0
        print(name, "MACRO", tier, report["device"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene", type=Path)
    parser.add_argument("captures", type=Path)
    args = parser.parse_args()
    verify(args.scene, args.captures)
