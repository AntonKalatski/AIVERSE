"""Bind the native MACRO profiles to the museum's existing glTF materials."""
import copy
import filecmp
import json
from pathlib import Path
import shutil

from macro_vegetation_profiles import LEAF_TILE, SAND_TILE, SOIL_RELIEF, grass_profile, soil_profile

PLANTER_CENTER = (-3.382, .30, .620)


def texture(doc, directory, source):
    dest = directory / "textures" / ("museum_" + source.name)
    dest.parent.mkdir(exist_ok=True)
    if not dest.exists() or not filecmp.cmp(source, dest, shallow=False):
        shutil.copyfile(source, dest)
    return texture_reference(doc, "textures/" + dest.name)


def texture_reference(doc, filename):
    image = {"uri": filename}
    images = doc.setdefault("images", [])
    if image not in images:
        images.append(image)
    item = {"source": images.index(image)}
    textures = doc.setdefault("textures", [])
    if item not in textures:
        textures.append(item)
    return {"index": textures.index(item)}


def bind_soil(doc, directory, assets, mat):
    """Share the insert's material and align its centre to the planter fan UVs."""
    src = assets / "specimens"
    bed = json.loads((src / "soil-relief.gltf").read_bytes())
    # The disc has no displaced vertex normals. Match the ring's chart
    # phase, with a lower frequency height/normal pair for larger footprints.
    source, = [m for m in bed["materials"] if m["name"] == "Planter continuous height"]
    profile = copy.deepcopy(source["extras"]["aiverseMacro"])
    tile = profile["tileMetres"]
    transform = dict(scale=[a/b for a, b in zip(SAND_TILE, tile)],
                     offset=[round((.5-x/b) % 1, 9) for x, b in zip(PLANTER_CENTER[::2], tile)])
    dest = directory / "specimens"
    dest.mkdir(exist_ok=True)

    def shared(info, transform_uv=True):
        if isinstance(info, str):
            name = info
        else:
            image = bed["textures"][info["index"]]["source"]
            name = bed["images"][image]["uri"]
        target = dest / name
        if not target.exists() or not filecmp.cmp(src / name, target, shallow=False):
            shutil.copy2(src / name, target)
        ref = texture_reference(doc, "specimens/" + name)
        if transform_uv:
            ref["extensions"] = {"KHR_texture_transform": transform}
        return ref

    used = doc.setdefault("extensionsUsed", [])
    if "KHR_texture_transform" not in used:
        used.append("KHR_texture_transform")
    profile["heightTexture"] = shared("soil_base_height.png", False)
    profile["maxDisplacementMetres"] = SOIL_RELIEF
    pbr = dict(source["pbrMetallicRoughness"])
    for key in ("baseColorTexture", "metallicRoughnessTexture"):
        pbr[key] = shared(pbr[key])
    mat.update(pbrMetallicRoughness=pbr, normalTexture=dict(shared("soil_base_normal.png"), scale=1.65),
               occlusionTexture=shared(source["occlusionTexture"]))
    return profile


def comb_ribbons(positions, normals, uv, offset):
    """Reduce crossing with a common, slowly varying lean in world space."""
    import numpy as np
    start = np.flatnonzero((uv[:, 0] == 0) & (uv[:, 1] == 0))
    lengths = np.diff(np.r_[start, len(uv)])
    if not len(start) or start[0] or not np.isin(lengths, (3,5,7,9)).all():
        return False
    roots = (positions[start] + positions[start+1])*.5
    x, z = (roots[:, [0,2]] + np.asarray(offset)[[0,2]]).T
    # Group short basal leaves with their parent even on the one-segment LOD.
    basal = np.r_[False, np.linalg.norm(np.diff(roots,axis=0),axis=1)<.0001] & (lengths==3)
    lean = np.stack((.18*np.sin(3*x+2*z)+.064*np.cos(6*z),
                     .16*np.cos(2*x-3*z)+.064*np.sin(5*x)),axis=1)
    for size in np.unique(lengths):
        mask = lengths==size
        ids = start[mask,None]+np.arange(size)
        p = positions[ids]
        sides = p[:,:-1].reshape(len(p),-1,2,3)
        mid = np.concatenate((sides.mean(axis=2), p[:,-1:]),axis=1)
        base = mid[:,0:1]
        delta = mid-base
        reach = np.where(basal[mask],.17,.24)[:,None,None]
        drift = lean[mask,None,:]
        old = delta[:,:,[0,2]]
        shift = (reach-1)*old + delta[:,:,1:2]*drift
        # Keep transverse width and the precise centre of every root.
        adjusted = p.copy()
        adjusted[:,:,[0,2]] += np.repeat(shift,2,axis=1)[:,:size]
        adjusted[basal[mask],-1,1] -= .54*delta[basal[mask],-1,1]
        # Winding is (left, right, next left). An upward shading normal
        # from the meadow export can point through the back of the blade.
        # Fold each side gently around the new longitudinal tangent.
        def unit(v):
            return v/np.maximum(np.linalg.norm(v, axis=2, keepdims=True), 1e-9)
        spine = adjusted[:, :-1].reshape(len(p), -1, 2, 3)
        line = np.concatenate((spine.mean(axis=2), adjusted[:, -1:]), axis=1)
        across = unit(spine[:, :, 1] - spine[:, :, 0])
        across = np.concatenate((across, across[:, -1:]), axis=1)
        facing = unit(np.cross(across, np.gradient(line, axis=1)))
        fold = np.stack((facing-.16*across, facing+.16*across), axis=2)
        normals[ids] = unit(fold.reshape(len(p), -1, 3)[:, :size])
        normals[ids[:, -1]] = facing[:, -1]
        positions[ids] = adjusted
    return True


def vertex_array(doc, path, a, channels):
    import numpy as np
    view = doc["bufferViews"][a["bufferView"]]
    if a["componentType"] != 5126 or "byteStride" in view:
        return None
    file = path.parent / doc["buffers"][view["buffer"]]["uri"]
    if not file.is_file():
        return None
    offset = view.get("byteOffset", 0) + a.get("byteOffset", 0)
    return np.fromfile(file, dtype="<f4", count=a["count"]*channels, offset=offset).reshape(-1,channels)


def shape_blades(doc, path, primitive, offset):
    """Taper the buried sheath and map fibres by arc length, including short leaves."""
    import numpy as np
    attrs = primitive["attributes"]
    keys = ("POSITION", "NORMAL", "TEXCOORD_0", "COLOR_0")
    if offset is None or set(attrs) - {"TANGENT"} != set(keys):
        return False
    pos, normal, uv, color = [doc["accessors"][attrs[k]] for k in keys]
    if uv.get("name") == "Museum sheath UV":
        return False
    if [a["type"] for a in (pos, normal, uv, color)] != ["VEC3", "VEC3", "VEC2", "VEC4"]:
        return False
    points, normals, coords, rgba = [vertex_array(doc, path, a, width)
                                     for a, width in zip((pos, normal, uv, color), (3, 3, 2, 4))]
    if any(a is None or len(a) != pos["count"] for a in (points, normals, coords, rgba)):
        return False
    if pos.get("name") != "Museum blade positions" and not comb_ribbons(points, normals, coords, offset):
        return False
    starts = np.flatnonzero((coords == 0).all(axis=1))
    lengths = np.diff(np.r_[starts, len(coords)])
    if not len(starts) or starts[0] or not np.isin(lengths, (3, 5, 7, 9)).all():
        return False

    # Insert a shoulder above each root. Original rings above it remain
    # untouched. Keep every seed fixed in XZ, with variation stable across LODs.
    base = starts + 2*np.arange(len(starts))
    remap = np.arange(len(points)) + 2*np.repeat(np.arange(len(starts))+1, lengths)
    def expand(data):
        out = np.empty((len(points)+2*len(starts), data.shape[1]), dtype="<f4")
        out[remap] = data
        out[base], out[base+1] = data[starts], data[starts+1]
        return out
    xyz, n, st, pigment = map(expand, (points, normals, coords, rgba))
    root = .5*(points[starts]+points[starts+1])
    side = .5*(points[starts+1]-points[starts])
    x, z = (root[:, [0, 2]] + np.asarray(offset)[[0, 2]]).T
    phase = np.sin(174.3*x+91.1*z+np.arctan2(side[:, 0], side[:, 2]))
    width = np.linalg.norm(side, axis=1, keepdims=True)
    unit = side / np.maximum(width, 1e-8)
    buried = root.copy()
    buried[:, 1] -= .0035 + .0015*phase
    foot = unit * np.minimum(width*.34, (.00155+.00045*phase[:, None]))
    xyz[base], xyz[base+1] = buried-foot, buried+foot
    pigment[base, :3] *= .48
    pigment[base+1, :3] *= .48
    for size in np.unique(lengths):
        mask = lengths == size
        ids = base[mask, None]+np.arange(size+2)
        blade = xyz[ids]
        next_pt = blade[:, 4] if size == 3 else blade[:, 4:6].mean(axis=1)
        rise = next_pt-root[mask]
        h = np.minimum(.014+.005*phase[mask], .36*np.maximum(rise[:, 1], 0))
        centre = root[mask] + rise*(h/np.maximum(rise[:, 1], 1e-6))[:, None]
        centre += unit[mask]*(phase[mask]*h*.18)[:, None]
        shoulder = side[mask]*(.48 if size == 3 else .89)
        blade[:, 2], blade[:, 3] = centre-shoulder, centre+shoulder
        xyz[ids] = blade
        pairs = blade[:, :-1].reshape(len(ids), -1, 2, 3)
        spine = np.concatenate((pairs.mean(axis=2), blade[:, -1:]), axis=1)
        arc = np.linalg.norm(np.diff(spine, axis=1), axis=2).cumsum(axis=1)
        st[ids[:, 2:], 1] = np.repeat(arc / LEAF_TILE[1], 2, axis=1)[:, :size]
        # Match the normal to the first face and retain a gentle fold.
        face = np.cross(unit[mask], centre-buried[mask])
        face /= np.maximum(np.linalg.norm(face, axis=1, keepdims=True), 1e-8)
        for j, sign in enumerate((-1, 1)):
            v = face + sign*.16*unit[mask]
            n[ids[:, j]] = v/np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-8)

    # Triangle strip winding, with an unpaired apex on every ribbon.
    i = np.arange(len(xyz))
    i = i[(i-np.repeat(base, lengths+2)) < np.repeat(lengths, lengths+2)]
    odd = (i-np.repeat(base, lengths)) % 2
    triangles = np.stack((i+odd, i+1-odd, i+2), axis=1).astype("<u4").ravel()
    write_blades(doc, path, primitive, (xyz, n, st, pigment), triangles, "sheath", "Museum sheath UV")
    return True


def write_blades(doc, path, primitive, arrays, triangles, suffix, uv_label):
    attrs = primitive["attributes"]
    keys = ("POSITION", "NORMAL", "TEXCOORD_0", "COLOR_0")
    xyz, n, st, pigment = arrays
    name = f"{path.stem}-{suffix}-{attrs['POSITION']}.bin"
    with (path.parent / name).open("wb") as f:
        for key, data, label in zip((*keys, "indices"), (xyz, n, st, pigment, triangles),
                                    ("Museum blade positions", None, uv_label, "Museum blade pigment", None)):
            index = key == "indices"
            doc["bufferViews"].append(dict(buffer=len(doc["buffers"]), byteOffset=f.tell(),
                                           byteLength=data.nbytes, target=34963 if index else 34962))
            a = dict(bufferView=len(doc["bufferViews"])-1, componentType=5125 if index else 5126,
                     count=len(data), type="SCALAR" if index else f"VEC{data.shape[1]}")
            if label:
                a["name"] = label
            if key == "POSITION":
                a.update(min=data.min(axis=0).tolist(), max=data.max(axis=0).tolist())
            (primitive if index else attrs)[key] = len(doc["accessors"])
            doc["accessors"].append(a)
            data.tofile(f)
        doc["buffers"].append(dict(uri=name, byteLength=f.tell()))


def refine_blade_fibres(doc, path, primitive):
    """Round the near ribbon and keep U=.5 on its spine through every taper."""
    import numpy as np
    attrs = primitive["attributes"]
    uv = doc["accessors"][attrs["TEXCOORD_0"]]
    if uv.get("name") != "Museum sheath UV":
        return False
    keys = ("POSITION", "NORMAL", "TEXCOORD_0", "COLOR_0")
    points, normals, coords, pigment = [
        vertex_array(doc, path, doc["accessors"][attrs[k]], width)
        for k, width in zip(keys, (3, 3, 2, 4))]
    starts = np.flatnonzero((coords == 0).all(axis=1))
    lengths = np.diff(np.r_[starts, len(coords)])
    if not len(starts) or starts[0] or not np.isin(lengths, (5, 7, 9, 11)).all():
        raise ValueError(f"Unexpected sheath topology in {path}")

    # Quadratic corner cutting with shared endpoint tangents. Keep the buried
    # foot and the apex fixed. Rows carry both edges through the same spline.
    batches, indices = [], []
    first = 0
    for size in np.unique(lengths):
        ids = starts[lengths == size, None] + np.arange(size)
        count = len(ids)
        rings = (size+1)//2
        eye = np.eye(rings, dtype="f")
        knots = np.vstack((eye[0], .5*(eye[:-1]+eye[1:]), eye[-1]))
        t = np.arange(4, dtype="f")[:, None]/4
        weights = np.vstack([*(knots[i]*(1-t)**2 + eye[i]*2*t*(1-t) + knots[i+1]*t*t
                               for i in range(rings)), eye[-1]])
        # The first and last half-spans are straight.
        weights = np.vstack((eye[0], weights[2:-2], eye[-1]))
        rows = len(weights)-1
        across = np.linspace(0, 1, 3, dtype="f")[None, None, :, None]
        def sample(data):
            source = data[ids]
            ends = np.concatenate((source, source[:, -1:]), axis=1)
            edges = (weights @ ends.reshape(count, rings, -1)).reshape(count, rows+1, 2, -1)
            grid = edges[:, :-1, :1]*(1-across) + edges[:, :-1, 1:]*across
            return np.concatenate((grid.reshape(count, rows*3, -1), source[:, -1:]), axis=1)

        xyz, n, color = map(sample, (points, normals, pigment))
        n /= np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-8)
        # Roll the margins around the midrib over the last centimetre.
        # Use height above the planter, not stretched UV distance. The
        # centreline, buried seed, arc length and all upper rows stay put.
        blades = xyz[:, :-1].reshape(count, rows, 3, 3)
        facing = n[:, :-1].reshape(count, rows, 3, 3)
        rgb = color[:, :-1].reshape(count, rows, 3, 4)
        h = blades[:, :, 1, 1] - PLANTER_CENTER[1]
        t = np.clip(h/.012, 0., 1.)
        fold = (1.-t*t*(3.-2.*t))[..., None]
        side = .5*(blades[:, :, 2]-blades[:, :, 0])
        extent = np.linalg.norm(side, axis=-1, keepdims=True)
        unit = side/np.maximum(extent, 1e-8)
        for j, sign in ((0, -1.), (2, 1.)):
            blades[:, :, j] += fold*(.26*extent*facing[:, :, 1] - sign*.55*side)
            facing[:, :, j] -= sign*.57*fold*unit
            facing[:, :, j] /= np.maximum(np.linalg.norm(facing[:, :, j], axis=-1, keepdims=True), 1e-8)
        # Occlusion and warm soil staining fall away before the sheath opens.
        contact = np.clip(1.-h/.008, 0., 1.)
        contact = contact*contact*(3.-2.*contact)
        rgb[:, :, :, :3] *= 1.-contact[..., None, None]*np.array([.40,.87,.76], dtype="f")
        # After folding, fit a single cubic through the basal span. Its
        # outgoing tangent follows the next ring, avoiding a second shoulder
        # in the silhouette. Interpolate the same section for both margins,
        # pigment and normals, then recompute the fibre arc length below.
        t = np.linspace(0, 1, 10, dtype="f")[:-1, None]
        curve = np.hstack(((1-t)**3, 3*t*(1-t)**2, 3*t*t*(1-t), t**3))
        def smooth_base(data):
            section = data[:, :-1].reshape(count, rows, -1)
            control = section[:, [0, 2, 4, 5]].copy()
            control[:, 2] = section[:, 5] - .55*(section[:, 6]-section[:, 5])
            base = (curve @ control).reshape(count, -1, data.shape[-1])
            return np.concatenate((base, data[:, 15:]), axis=1)
        xyz, n, color = map(smooth_base, (xyz, n, color))
        rows += len(curve)-5
        n /= np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-8)
        spine = np.concatenate((xyz[:, 1::3], xyz[:, -1:]), axis=1)
        arc = np.linalg.norm(np.diff(spine, axis=1), axis=2).cumsum(axis=1)
        st = np.zeros((count, rows*3+1, 2), dtype="<f4")
        st[:, :-1, 0] = np.tile([0., .5, 1.], rows)
        st[:, -1, 0] = .5
        st[:, 3:, 1] = np.repeat(arc/LEAF_TILE[1], 3, axis=1)[:, :-2]
        # Wide trapezoids shear the vein texture at every triangle diagonal.
        # Split only the basal span across U. The upper ribbon retains the
        # three original columns. The join shares vertices, without T-joints.
        def strips(data):
            low = data[:, :27].reshape(count, 9, 3, -1)
            u = np.arange(9, dtype="f")*.25
            left = np.minimum(u.astype(int), 1)
            f = (u-left).astype("f")[None, None, :, None]
            low = low[:, :, left]*(1-f)+low[:, :, left+1]*f
            return np.concatenate((low.reshape(count, -1, data.shape[-1]), data[:, 27:]), axis=1)
        xyz, n, st, color = map(strips, (xyz, n, st, color))
        n /= np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-8)
        batches.append(tuple(a.reshape(-1, a.shape[-1]) for a in (xyz, n, st, color)))
        strip = []
        for row in range(rows-1):
            width = 9 if row < 9 else 3
            start = 9*min(row, 9) + 3*max(0, row-9)
            for col in range(width-1):
                i = start + col
                if row == 8:
                    j = start+width+col//4
                    if col%4 == 2:
                        strip.extend((i, j+1, j))
                    strip.extend((i, i+1, j+int(col%4 >= 2)))
                elif col < width//2:
                    strip.extend((i,i+1,i+width, i+1,i+width+1,i+width))
                else:
                    strip.extend((i,i+1,i+width+1, i,i+width+1,i+width))
        end = xyz.shape[1]-1
        strip = np.r_[strip, end-3,end-2,end, end-2,end-1,end]
        indices.append((first + (end+1)*np.arange(count)[:, None] + strip).astype("<u4").ravel())
        first += count*(end+1)
    arrays = [np.concatenate(group) for group in zip(*batches)]
    write_blades(doc, path, primitive, arrays, np.concatenate(indices), "strips", "Museum fibre UV")
    primitive.setdefault("extras", {})["rolledSheath"] = 3
    return True


def blade_pigment(doc, path, attrs):
    """Keep the original linear root pigment from being darkened twice by the leaf map."""
    import numpy as np
    if "COLOR_0" not in attrs or "TEXCOORD_0" not in attrs:
        return False
    color = doc["accessors"][attrs["COLOR_0"]]
    if color.get("name") == "Museum blade pigment":
        return False
    uv = doc["accessors"][attrs["TEXCOORD_0"]]
    if color["type"] != "VEC4" or uv["type"] != "VEC2" or uv["count"] != color["count"]:
        return False
    rgba, coords = vertex_array(doc, path, color, 4), vertex_array(doc, path, uv, 2)
    if rgba is None or coords is None:
        return False
    # The tip already has enough reflected light. Retain dry blade hue and alpha.
    basal = np.clip(1. - coords[:,1]/.63, 0., 1.)
    green = np.clip((rgba[:,1]-rgba[:,0]) / np.maximum(rgba[:,1], .001)*3., 0., 1.)
    rgba[:,:3] += (basal**2 * green)[:,None]*np.array([.038,.218,.026])
    np.clip(rgba, 0., 1., out=rgba)
    name = f"{path.stem}-color-{attrs['COLOR_0']}.bin"
    rgba.tofile(path.parent / name)
    doc["buffers"].append(dict(uri=name, byteLength=rgba.nbytes))
    doc["bufferViews"].append(dict(buffer=len(doc["buffers"])-1, byteLength=rgba.nbytes, target=34962))
    doc["accessors"].append(dict(bufferView=len(doc["bufferViews"])-1, componentType=5126,
                                 count=len(rgba), type="VEC4", name="Museum blade pigment"))
    attrs["COLOR_0"] = len(doc["accessors"])-1
    return True


def bind_model(path, assets, offset=None):
    doc = json.loads(path.read_bytes())
    changed = False
    count = 0
    for mat in doc.get("materials", []):
        name = mat.get("name")
        if name == "Soil":
            before = copy.deepcopy(mat)
            profile = bind_soil(doc, path.parent, assets, mat)
            changed |= mat != before
        elif name in ("Meadow", "TerraWeave Meadow Grass"):
            grass = name == "TerraWeave Meadow Grass"
            prefix = "grass" if grass else "soil"
            maps = assets / "specimens" if grass else assets
            normal = texture(doc, path.parent, maps / (prefix + "_normal.png"))
            height = texture(doc, path.parent, maps / (prefix + "_height.png"))
            profile = grass_profile(height) if grass else soil_profile(height)
            if grass:
                # Terra meadow exports a constant +X placeholder. The native
                # importer builds a blade-aligned basis from the ribbon UVs.
                for mesh in doc.get("meshes", []):
                    for primitive in mesh["primitives"]:
                        if doc["materials"][primitive.get("material", 0)] is mat:
                            changed |= blade_pigment(doc, path, primitive["attributes"])
                            changed |= shape_blades(doc, path, primitive, offset)
                            meta = mesh.get("extras", {})
                            changed |= primitive["attributes"].pop("TANGENT", None) is not None
                            levels = meta.get("aiverseLods", meta.get("rtsLods"))
                            if levels and len(mesh["primitives"]) == 1:
                                # Upgrade an already staged fibre tier from the unchanged
                                # sheath mesh without introducing another LOD.
                                if (doc["accessors"][primitive["attributes"]["TEXCOORD_0"]].get("name") == "Museum fibre UV"
                                        and primitive.get("extras", {}).get("rolledSheath") != 3):
                                    source = doc["meshes"][levels[0]["mesh"]]["primitives"][0]
                                    replacement = copy.deepcopy(source)
                                    if not refine_blade_fibres(doc, path, replacement):
                                        raise ValueError(f"Missing sheath source in {path}")
                                    primitive.update(replacement)
                                    changed = True
                                    continue
                                simple = copy.deepcopy(primitive)
                                if refine_blade_fibres(doc, path, primitive):
                                    # Keep the original mesh between the new macro tier and
                                    # TerraWeave's two distance tiers. Rebinding is idempotent.
                                    levels.insert(0, dict(mesh=len(doc["meshes"]), maxPixels=2400))
                                    doc["meshes"].append(dict(name="Grass sheath", primitives=[simple]))
                                    changed = True
                # Keep the thin green sheath visible under grazing illumination.
                profile["appearance"].update(dielectricIor=1.09, diffuseCoupling=.12,
                                             firstScaleMetres=.00012, strength=.20, chroma=.04)
                pbr = mat["pbrMetallicRoughness"]
                # The meadow factor multiplied the dry roughness map a second time.
                if pbr.get("roughnessFactor") != 1.:
                    pbr["roughnessFactor"] = 1.
                    changed = True
                for key, file in (("baseColorTexture", "grass_albedo.png"), ("metallicRoughnessTexture", "grass_orm.png")):
                    info = texture(doc, path.parent, maps / file)
                    if pbr.get(key) != info:
                        pbr[key] = info
                        changed = True
                transmission = mat.setdefault("extras", {}).setdefault("aiverseSubsurface", {})
                for key, value in {"preset": "grass", "mode": "thin", "thinTransmission": .55, "anisotropy": .34,
                                   "strength": .21, "wrap": .22, "backlight": .72,
                                   "color": [.56, .84, .30], "mfp": [.00012, .00028, .00010],
                                   "transmissionTint": [1, 1, .76], "localLights": True,
                                   "thickness": .00016, "thicknessChannel": "r",
                                   "thicknessTexture": texture(doc, path.parent, maps / "grass_thickness.png")}.items():
                    if transmission.get(key) != value:
                        transmission[key] = value
                        changed = True
            if name == "Meadow":
                profile["tileMetres"] = [6., 6.]  # Existing outdoor albedo repeats every six metres.
            if mat.get("normalTexture") != normal:
                mat["normalTexture"] = normal
                changed = True
        elif name == "TerraWeave Bark" and "normalTexture" in mat:
            pbr = mat.get("pbrMetallicRoughness", {})
            base = pbr.get("baseColorTexture")
            if base is None:
                continue
            image = doc["textures"][base["index"]]["source"]
            if Path(doc["images"][image].get("uri", "")).name != "oak_bark_basecolor.png":
                continue
            normal = texture(doc, path.parent, assets / "oak_normal.png")
            height = texture(doc, path.parent, assets / "oak_height.png")
            profile = dict(version=1, mode="normalHeight", maxDetail=3, tileMetres=[.24, .36],
                           maxDisplacementMetres=.002, heightTexture=height)
            # Arbor wraps one source tile around the mature trunk. At the museum's
            # 0.58 scale its circumference is about 1.7 m and one axial UV unit
            # spans about 0.58 m. Match the 24 x 36 cm bark scan on that trunk.
            transform = {"scale": [7., 1.6]}
            for info in (base, pbr.get("metallicRoughnessTexture"), mat.get("occlusionTexture")):
                if info is not None:
                    extensions = info.setdefault("extensions", {})
                    if extensions.get("KHR_texture_transform") != transform:
                        extensions["KHR_texture_transform"] = transform
                        changed = True
            # MACRO height inherits the material UV and accepts a plain texture index.
            normal["extensions"] = {"KHR_texture_transform": transform}
            used = doc.setdefault("extensionsUsed", [])
            if "KHR_texture_transform" not in used:
                used.append("KHR_texture_transform")
                changed = True
            if mat.get("normalTexture") != normal:
                mat["normalTexture"] = normal
                changed = True
        elif name == "TerraWeave Foliage" and "normalTexture" in mat:
            profile = dict(version=1, mode="normal", maxDetail=1, tileMetres=[.036, .072],
                           maxDisplacementMetres=.00018)
        else:
            continue
        extras = mat.setdefault("extras", {})
        if extras.get("aiverseMacro") != profile:
            extras["aiverseMacro"] = profile
            changed = True
        count += 1
    if changed:
        path.write_text(json.dumps(doc, separators=(",", ":"), ensure_ascii=False), encoding="utf-8")
    return count


def configure_canopy_lod(recipe):
    # Use the renderer's distance clamp even when a group crosses the near
    # plane and its conservative projected error becomes infinite.
    settings = recipe.setdefault("modelOptimization", {})
    settings.setdefault("rigidHeroTriangleBudget", 12000000)
    settings.setdefault("rigidHeroRadiusMetres", .40)


def canopy_scene(recipe):
    scene = copy.deepcopy(recipe)
    configure_canopy_lod(scene)
    # The atrium remains visible between leaves. A tiny planter shadow
    # volume sends the gallery wall into the distant landscape cascade.
    for key in ("macroShadowRadius", "macroShadowMinRadius", "macroShadowPrecision", "macroShadowSubject"):
        scene.pop(key, None)
    return scene


def bind_scene(scene, recipe, assets):
    if any(m.get("id") == "terra-tree" and not m.get("path", "").startswith("terra/") for m in recipe["models"]):
        configure_canopy_lod(recipe)
    primary = scene / recipe["model"]
    if primary.suffix == ".gltf" and bind_model(primary, assets):
        recipe["macroMode"] = "auto"
        # The walk spans the entire building. A planter-sized moving sun
        # map drops the far wall of the 38 m gallery during an approach.
        # Only dedicated close-up tours should request local bounds.
        if recipe.get("macroShadowRadius") == recipe.get("macroShadowMinRadius") == 14.0:
            for key in ("macroShadowRadius", "macroShadowMinRadius", "macroShadowPrecision"):
                recipe.pop(key, None)
    landscape = scene / "landscape.gltf"
    if landscape.exists():
        bind_model(landscape, assets)
    for model in recipe["models"]:
        # The streamed coast field already has its own batched, distant LODs.
        # Rebinding planter fibres would replace its native meadow material.
        if model.get("id") == "terra-coast":
            continue
        if model.get("id", "").startswith("terra-"):
            path = scene / model["path"]
            if path.suffix == ".gltf":
                bind_model(path, assets, model.get("translation", [0,0,0]))


def bind_planter_details(scene, recipe, assets):
    """Repeat the relief over the bed, using the same UV origin as the base."""
    dest = scene / "specimens"
    dest.mkdir(exist_ok=True)
    for source in (assets / "specimens").glob("soil*"):
        target = dest / source.name
        if not target.exists() or not filecmp.cmp(source, target, shallow=False):
            shutil.copy2(source, target)
    models = recipe["models"]
    models[:] = [model for model in models if model.get("id") not in
                 ("macro-meadow-blade", "macro-soil-relief")]
    models.append({"id": "macro-soil-relief", "path": "specimens/soil-relief.gltf",
                   "translation": list(PLANTER_CENTER), "bake": False,
                   "detailGrid": {"step": .04, "center": [0., 0.], "radius": 4.3, "grouped": True}})


def planter_descent_scene(recipe, tour):
    """Stabilize a single landing shot without pinning the interactive planter."""
    import math
    scene = copy.deepcopy(recipe)
    layer, = [m for m in scene["models"] if m.get("id") == "macro-soil-relief"]
    grid = layer["detailGrid"]
    grid["fixedOrigin"] = True
    if not grid.get("grouped"):
        raise ValueError("The descent needs the grouped relief and its transition skirt")
    end = tour["shots"][-1]["to"]
    origin = layer["translation"]
    step = grid["step"]
    # Lock all three tiers to the landing point. Integer chart repeats preserve
    # the bed UV phase even when the eye crosses a cell boundary above it.
    for axis in (0, 2):
        origin[axis] += round((end["target"][axis]-origin[axis])/step)*step
    if math.dist(origin[::2], grid["center"]) > grid["radius"]:
        raise ValueError("Descent lands outside the planter")
    # The main shot finishes 4.5 mm above the bed. Reserve room for the
    # raised substrate while keeping depth precision at the start of the push.
    scene["near"] = .0025
    # Resolve subpixel edges before the film is downsampled to 1280x720.
    # Keep temporal accumulation for the detailed bed beneath the blade.
    scene.update(width=2560, height=1440, macroShadowRadius=.65, macroShadowMinRadius=.65)
    scene["macroShadowSubject"] = list(end["target"])
    scene.setdefault("look", {}).update(shadowSoftness=.012, shadowMapSize=4096)
    effects = scene.setdefault("postfx", {}).setdefault("effects", [])
    effects[:] = [e for e in effects if e["type"] != "smaa"]
    if not any(e["type"] == "temporalResolve" for e in effects):
        effects.append(dict(type="temporalResolve", historyWeight=.68))
    effects.append(dict(type="smaa", threshold=.055, searchSteps=32, cornerRounding=.25))
    if end["eye"][1]-origin[1] <= scene["near"] + .001:
        raise ValueError("Insufficient clearance for the descent near plane")
    return scene


def compact_grass_buffers(doc):
    """Drop obsolete generation passes from static, external-buffer grass exports."""
    primitives = [p for mesh in doc["meshes"] for p in mesh["primitives"]]
    if (any(doc.get(k) for k in ("skins", "animations", "extensionsUsed"))
            or any("targets" in p for p in primitives)
            or any("bufferView" in image for image in doc.get("images", []))
            or any("sparse" in a for a in doc["accessors"])):
        return

    def compact(table, refs):
        indices = sorted({obj[key] for obj, key in refs})
        remap = {old: new for new, old in enumerate(indices)}
        doc[table] = [doc[table][i] for i in indices]
        for obj, key in refs:
            obj[key] = remap[obj[key]]

    refs = [(p, "indices") for p in primitives]
    refs.extend((p["attributes"], k) for p in primitives for k in p["attributes"])
    compact("accessors", refs)
    compact("bufferViews", [(a, "bufferView") for a in doc["accessors"]])
    compact("buffers", [(v, "buffer") for v in doc["bufferViews"]])


def performance_scene(directory, source, *, balanced=False):
    """Write only alternate glTF descriptors. Share geometry and maps with the film."""
    scene = copy.deepcopy(source)
    patches = [m for m in scene["models"] if m.get("id", "").startswith("terra-grass-")]
    bed, = [m for m in scene["models"] if m.get("id") == "macro-soil-relief"]
    if not patches:
        raise ValueError("Performance recipe needs a staged meadow")
    for index, model in enumerate([bed, *patches]):
        path = Path(model["path"])
        doc = json.loads((directory / path).read_bytes())
        # Alternate descriptors stay out of the Terra export discovery folder.
        for item in doc["buffers"] + doc.get("images", []):
            if "uri" in item and not item["uri"].startswith("data:"):
                item["uri"] = (path.parent / item["uri"]).as_posix()
        target = directory / f"performance-planter-{index}.gltf"
        if model is bed:
            meshes = {m["name"]: i for i, m in enumerate(doc["meshes"])}
            # Keep the original distant cut when skipping the film-only grid.
            # Balanced keeps the film's relief grid: its granular soil costs ~0.6 ms at a close camera.
            if balanced:
                continue
            tiers = doc["meshes"][meshes["soil-relief"]]["extras"].pop("aiverseLods")
            distant, = [tier for tier in tiers if tier["mesh"] == meshes["soil-distance"]]
            doc["meshes"][meshes["soil-middle"]].setdefault("extras", {})["aiverseLods"] = [distant]
            for node in doc["nodes"]:
                if node.get("mesh") == meshes["soil-relief"]:
                    node["mesh"] = meshes["soil-middle"]
        else:
            if not balanced:
                model["focusRibbons"] = True
            compact_grass_buffers(doc)
            # Preserve the rolled mesh, mapped normals, thin SSS and albedo.
            # Avoid per-fragment height traversal on overlapping ribbons.
            for material in doc["materials"]:
                if material.get("name") == "TerraWeave Meadow Grass":
                    material["extras"]["aiverseMacro"]["maxDetail"] = 1
            target.with_suffix(".gltf.batching.json").write_text(
                json.dumps({"independentShadowLod": True}) + "\n")
        target.write_text(json.dumps(doc, separators=(",", ":")) + "\n")
        model["path"] = target.name
    # Grass blades are two-sided thin-subsurface cards with heavy overdraw: a depth-only
    # replay first lets each covered pixel shade once (grass 325 camera 89 -> 17 ms on M3 Ultra).
    scene.setdefault("modelOptimization", {}).update(
        rigidHeroTriangleBudget=12000000, rigidHeroRadiusMetres=.40, depthPrepass=True)
    # Crouched at the planter, a local sun map: the whole-museum map has 30 mm texels there, so
    # the oak's leaf shadows read as grey blur and stair-stepped patches on the soil. Altitude
    # counts from the soil; a standing eye keeps the whole-museum map (the gallery's far wall).
    # maxFilterTexels: the local map has ~0.3 mm texels, so the 9 cm world softness would filter
    # across ~300 texels with a fixed tap disk (blocky chevrons on the soil, dark wedges on blades).
    # The 0.5 m minimum radius made blade shadows on the soil razor-hard and black at a crouch;
    # 1.5 m keeps a visible penumbra.
    scene.update(macroShadowRadius=3.0, macroShadowMinRadius=1.5,
                 macroShadowGround={"y": bed.get("translation", [0, 0, 0])[1], "releaseAltitude": .6},
                 macroShadowPrecision={"lateralMetres": .1, "nearMetres": 12.0, "farMetres": 3.0, "biasTexels": .35,
                                       "maxFilterTexels": 6.0})
    # Sky fill on the planter only: the baked grid sees the soil under the grass as closed, so its
    # shade went black. The box spans the bed from just under the soil to above the blades (the atrium
    # floor stays outside its 0.1 m blend); fill 16 (the maximum) lifts the scene's weak hemisphere ambient there.
    soil_y = bed.get("translation", [0, 0, 0])[1]
    scene.setdefault("interiorVolumes", []).append({"center": [0, soil_y + .25, 0], "halfSize": [4.6, .3, 4.6],
                                                    "skyVisibility": 1.0, "blend": .1, "fill": 16.0})
    # Exposure metered for the sunlit soil while the eye is low over the planter: the shade under the
    # grass fills most of such a frame, so the auto exposure lifted the sunlit soil to near white.
    # The PRISMA camera volume fades out 0.4 m above the box, so a standing eye keeps the gallery's.
    scene["prismaVolumes"] = {"volumes": [{"id": "planter-low-camera", "shape": "box",
        "center": [0, soil_y + .3, 0], "halfExtents": [4.6, .3, 4.6], "blendDistance": .4,
        "profile": {"effects": [{"type": "autoExposure", "compensation": -.5}]}}]}
    effects = scene.setdefault("postfx", {}).setdefault("effects", [])
    if balanced and not any(e["type"] == "sharpen" for e in effects):
        # The 0.88 temporal history halves the soil's measured sharpness (Laplacian variance);
        # restore the grain edges after it.
        effects.append(dict(type="sharpen", amount=.3))
    if balanced:
        for effect in effects:
            # 0.42 m screen-space AO at full strength turned the shade under the blades black.
            if effect["type"] == "ambientOcclusion":
                effect["intensity"] = .3
            # The film grade saturated the lit blades to a neon green at walk exposure.
            if effect["type"] == "colorGrade":
                effect["saturation"] = .92
    if not balanced:
        scene.setdefault("look", {}).update(sunShadowCascadeRefresh=8,
            shadowMapSize=2048, sunShadowCascadeSize=2048, screenBounce=False)
        scene["modelReflections"] = False
        if "volumetricLight" in scene:
            scene["volumetricLight"]["steps"] = min(8, scene["volumetricLight"].get("steps", 16))
        # One temporal reconstruction pass owns both antialiasing and sharpening.
        effects = scene.setdefault("postfx", {}).setdefault("effects", [])
        effects[:] = [e for e in effects if e["type"] not in
                      ("sharpen", "smaa", "fxaa", "temporalResolve")]
        effects.append(dict(type="temporalResolve", historyWeight=.78,
                            renderScale=.5, reconstructionSharpness=.28))
    return scene


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Prepare the museum grass descent beside its source scene.")
    parser.add_argument("scene", type=Path, help="Prepared macro capture scene JSON")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("tour", type=Path, nargs="?", help="Single descent tour JSON or its evidence record")
    mode.add_argument("--canopy", action="store_true", help="Keep atrium shadow coverage in leaf captures")
    mode.add_argument("--performance", action="store_true", help="Prepare interactive macro quality")
    mode.add_argument("--balanced", action="store_true", help="Use interactive grass and soil with normal shadow cadence")
    args = parser.parse_args()
    source = json.loads(args.scene.read_bytes())
    if args.canopy:
        take = canopy_scene(source)
        suffix = "-canopy.json"
    elif args.performance or args.balanced:
        take = performance_scene(args.scene.parent, source, balanced=args.balanced)
        suffix = "-balanced.json" if args.balanced else "-performance.json"
    else:
        camera = json.loads(args.tour.read_bytes())
        take = planter_descent_scene(source, camera.get("tour", camera))
        suffix = "-descent.json"
    output = args.scene.with_name(args.scene.stem + suffix)
    output.write_text(json.dumps(take, indent=2) + "\n")
    print(output)
