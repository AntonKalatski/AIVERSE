"""Generate actual synthetic collision and reference mesh fixtures for native CTest."""
import json
from pathlib import Path
import struct
import sys
import lift_cabin as cabin
import lift_doors as doors
import lift_shaft as shaft
import orthogonal_mesh as kernel
from lift_motion_layout import collision_layout, motion_layout
from test_lift_doors import fixture


def reference_glb(meshes, motion):
    """Test-only untextured GLB from the existing geometry kernel."""
    document = dict(asset={"version": "2.0"}, scene=0,
                    scenes=[{"nodes": list(range(len(meshes)))}],
                    nodes=[], meshes=[], accessors=[], bufferViews=[], buffers=[],
                    extras={"synthetic": True, "sourceAnchorM": motion["sourceAnchorM"]},
                    materials=[{"pbrMetallicRoughness": {"baseColorFactor": [.7,.7,.7,1]}}])
    data = bytearray()

    def accessor(values, width, bounds=False):
        start = len(data)
        for v in values:
            data.extend(struct.pack("<" + "f" * width, *v))
        view = len(document["bufferViews"])
        document["bufferViews"].append(dict(buffer=0, byteOffset=start,
                                            byteLength=len(data)-start, target=34962))
        entry = dict(bufferView=view, componentType=5126, count=len(values),
                     type="VEC3" if width == 3 else "VEC2")
        if bounds:
            packed = list(struct.iter_unpack("<fff", data[start:]))
            entry.update(min=[min(p[i] for p in packed) for i in range(3)],
                         max=[max(p[i] for p in packed) for i in range(3)])
        document["accessors"].append(entry)
        return len(document["accessors"])-1

    def yup(v):
        return [v[0], v[2], -v[1]]

    binding = {node["id"]: node for node in motion["nodes"]}
    for ident, _, mesh in meshes:
        positions, normals, uv = [], [], []
        for tri, normal, tex in zip(mesh["triangles"], mesh["faceNormals"], mesh["cornerUvM"], strict=True):
            positions.extend(yup(mesh["positionsM"][i]) for i in tri)
            normals.extend([yup(normal)]*3)
            uv.extend(tex)
        attributes = {"POSITION": accessor(positions, 3, True),
                      "NORMAL": accessor(normals, 3), "TEXCOORD_0": accessor(uv, 2)}
        document["nodes"].append(dict(name=ident, mesh=len(document["meshes"]),
                                      translation=[x/1000 for x in binding[ident]["closedMm"]]))
        document["meshes"].append(dict(name=ident, primitives=[dict(attributes=attributes, material=0, mode=4)]))
    document["buffers"].append(dict(byteLength=len(data)))
    payload = json.dumps(document, separators=(",", ":"), allow_nan=False).encode()
    payload += b" " * (-len(payload) % 4)
    return (struct.pack("<4sII", b"glTF", 2, 28+len(payload)+len(data)) +
            struct.pack("<I4s", len(payload), b"JSON") + payload +
            struct.pack("<I4s", len(data), b"BIN\0") + data)


if __name__ == "__main__":
    path = Path(sys.argv[1])
    doc = fixture()
    layout = collision_layout(doc, doors, cabin, shaft, kernel)
    meshes, motion = motion_layout(doc, doors, cabin, shaft, kernel)
    assert layout["motion"] == motion
    path.write_text(json.dumps(layout, allow_nan=False))
    path.with_suffix(".glb").write_bytes(reference_glb(meshes, motion))
