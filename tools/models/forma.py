"""Build a trusted Forma-Pipe scene into an AIVERSE Modeling document and GLB."""
import argparse
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

from autolod import Asset

ROOT = Path(__file__).resolve().parents[2]


class FormaScene(Asset):
    """Use the existing glTF accessor reader for Forma's single embedded buffer."""

    def __init__(self, path):
        if not path.is_file() or not 28 <= path.stat().st_size <= 10 * 1024 * 1024:
            raise ValueError("missing or oversized Forma GLB (10 MiB maximum)")
        data = path.read_bytes()
        magic, version, size, length, kind = struct.unpack_from("<4sIII4s", data)
        end = 20 + length
        if (magic, version, size, kind) != (b"glTF", 2, len(data), b"JSON") or end + 8 > size:
            raise ValueError("invalid GLB header")
        count, kind = struct.unpack_from("<I4s", data, end)
        if kind != b"BIN\0" or end + 8 + count != size:
            raise ValueError("invalid GLB binary chunk")
        self.doc = json.loads(data[20:end])
        self.buffers = [data[end + 8:]]
        if self.doc["asset"].get("extras", {}).get("forma_yup") is not True:
            raise ValueError("expected Forma Y-up GLB")

    def document(self):
        def identifier(name, used):
            base = re.sub(r"[^a-zA-Z0-9_.-]", "_", name)[:88] or "part"
            key = base
            i = 1
            while key in used:
                i += 1
                key = f"{base}_{i}"
            used.add(key)
            return key

        materials, nodes = [], []
        material_ids, node_ids = set(), set()
        for item in self.doc.get("materials", []):
            pbr = item.get("pbrMetallicRoughness", {})
            materials.append({"id": identifier(item.get("name", "material"), material_ids),
                              "color": pbr.get("baseColorFactor", [1, 1, 1, 1]),
                              "metallic": pbr.get("metallicFactor", 1),
                              "roughness": pbr.get("roughnessFactor", 1)})
        default = None
        vertices = indices = 0
        for idx in self.doc["scenes"][self.doc.get("scene", 0)]["nodes"]:
            part = self.doc["nodes"][idx]
            if any(k in part for k in ("matrix", "translation", "rotation", "scale", "children", "skin")):
                raise ValueError("expected a flat Forma scene with baked transforms")
            for prim in self.doc["meshes"][part["mesh"]]["primitives"]:
                if prim.get("mode", 4) != 4 or len(nodes) >= 512:
                    raise ValueError("expected triangles and at most 512 model nodes")
                pos, faces = prim["attributes"]["POSITION"], prim["indices"]
                vertices += self.doc["accessors"][pos]["count"]
                indices += self.doc["accessors"][faces]["count"]
                if vertices > 500000 or indices > 1500000:
                    raise ValueError("model exceeds Modeling geometry limits")
                if "material" in prim:
                    material = materials[prim["material"]]["id"]
                else:
                    if default is None:
                        default = identifier("default", material_ids)
                        materials.append({"id": default, "color": [1, 1, 1, 1], "metallic": 1, "roughness": 1})
                    material = default
                nodes.append({"id": identifier(part.get("name", "part"), node_ids), "material": material,
                              "geometry": {"kind": "mesh", "vertices": self.values(pos),
                                           "indices": [i for i, in self.values(faces)]}})
        if not nodes:
            raise ValueError("empty Forma scene")
        return {"version": 1, "nodes": nodes, "materials": materials, "parameters": {}, "skins": [], "clips": []}


def evaluate(source, forma):
    # Resolve the executable before switching to the source directory for relative load() paths.
    executable = shutil.which(forma)
    if not executable:
        raise ValueError("Forma CLI missing. Set --forma to the native forma executable.")
    with tempfile.TemporaryDirectory(prefix="forma-") as temp:
        output = Path(temp).resolve() / "scene.glb"
        with source.open("rb") as stream:
            result = subprocess.run([Path(executable).resolve(), "eval", "--strict", "--scene", "--out", output],
                                    cwd=source.parent, stdin=stream, capture_output=True, timeout=60)
        if result.returncode:
            raise ValueError((result.stderr or result.stdout).decode(errors="replace")[:2000])
        return FormaScene(output).document()


def publish(project, name, document, modeling, revision=None):
    def call(op, **args):
        request = json.dumps({"op": op, "arguments": dict(args, name=name)}, allow_nan=False)
        result = subprocess.run([modeling, project, ROOT], input=request + "\n", text=True,
                                capture_output=True, timeout=90)
        if result.returncode or not result.stdout.strip():
            raise ValueError(result.stderr or "Modeling failed without a response")
        reply = json.loads(result.stdout.splitlines()[-1])
        if "error" in reply or reply.get("ok") is False:
            raise ValueError(f"{op}: {reply.get('error', reply)}")
        return reply

    if not re.fullmatch(r"[a-zA-Z0-9_-]{1,64}", name):
        raise ValueError("invalid model name")
    models = project / "models"
    target = models / (name + ".glb")
    source = models / "source" / (name + ".model.json")
    if any(path.is_symlink() for path in (models, source.parent, source)):
        raise ValueError("refusing a symlinked model source or directory")
    if len(json.dumps(document, allow_nan=False, indent=2)) > 16 * 1024 * 1024:
        raise ValueError("expanded document exceeds the 16 MiB import budget")
    if target.is_symlink() or (revision is None and target.exists()):
        raise ValueError("refusing to overwrite an existing GLB or symlink")
    if revision is None:
        saved = call("modeling_create", document=document)
    else:
        saved = call("modeling_edit", expectedRevision=revision, commands=[{"op": "replace", "document": document}])
    try:
        return call("modeling_export", expectedRevision=saved["revision"])
    except (ValueError, OSError, subprocess.TimeoutExpired) as error:
        raise ValueError(f"source saved at revision {saved['revision']}, export failed: {error}") from error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="trusted Forma-Pipe file")
    parser.add_argument("project", type=Path, help="existing AIVERSE project")
    parser.add_argument("--name", help="model name (default: file stem)")
    parser.add_argument("--forma", default="forma")
    parser.add_argument("--modeling", default="aiverse_modeling")
    parser.add_argument("--replace-revision", type=int, help="replace the entire document at this revision")
    args = parser.parse_args()
    try:
        document = evaluate(args.source.resolve(), args.forma)
        print(json.dumps(publish(args.project.resolve(), args.name or args.source.stem, document,
                                 args.modeling, args.replace_revision)))
    except (ValueError, OSError, subprocess.TimeoutExpired, KeyError, IndexError, TypeError, struct.error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
