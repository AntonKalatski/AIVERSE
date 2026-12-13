#!/usr/bin/env python3
"""Build a LivePatch Model or Sound payload (docs/livepatch.md, Stage 32) for livepatch_propose.

  pack_asset.py model --target model:crate crate.glb          -> LPMDL1 packet
  pack_asset.py model --target model:hero hero.gltf           -> .gltf + its .bin and textures as one GLB
  pack_asset.py sound --target sound:shot shot1.wav shot2.ogg -> LPSND1 packet

Single-file model formats (glb obj fbx ply stl vox), matching the extension of the authored model source on the
device. A .gltf is packed as a self-contained GLB: its buffers (.bin or data: URIs) and images are embedded, so the
device needs no other file; the device accepts it for a .gltf or .glb source. Referenced files must sit next to or
below the .gltf (no absolute paths, no '..'). Sounds: 1..8 WAV/OGG/MP3/FLAC files, 8 MiB total. The packet carries bytes only, never paths.
Prints {"kind","target","payload_base64"}; --out FILE writes the raw packet instead.
"""
import argparse
import base64
import json
import pathlib
import re
import struct
import sys
import urllib.parse

MODEL_MAGIC = b"LPMDL1\n"
SOUND_MAGIC = b"LPSND1\n"
MAX_MODEL = 16 * 1024 * 1024 - 8192
MAX_SOUND = 8 * 1024 * 1024
MAX_CLIPS = 8
MODEL_FORMATS = {"glb", "obj", "fbx", "ply", "stl", "vox"}
TARGET = re.compile(r"[A-Za-z0-9_\-][A-Za-z0-9_.:\-]{0,191}")


class PackError(ValueError):
    pass


def frame(magic, header, body):
    h = json.dumps(header, separators=(",", ":")).encode()
    if len(h) > 4096:
        raise PackError("header too large")
    return magic + struct.pack("<I", len(h)) + h + body


def audio_magic(data):
    return data[:4] in (b"RIFF", b"OggS", b"fLaC") or data[:3] == b"ID3" or (
        len(data) >= 2 and data[0] == 0xFF and data[1] & 0xE0 == 0xE0)


IMAGE_MIME = {".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp",
              ".ktx2": "image/ktx2"}


def _pad(b, fill=b"\0"):
    return b + fill * ((4 - len(b) % 4) % 4)


def _resolve(base, uri):
    """Bytes of a glTF URI: data: (base64) or a relative file at or below base."""
    if uri.startswith("data:"):
        head, _, data = uri.partition(",")
        if ";base64" not in head:
            raise PackError("data URIs must be base64")
        return base64.b64decode(data, validate=True)
    rel = urllib.parse.unquote(uri)
    if not rel or "\\" in rel or urllib.parse.urlparse(uri).scheme or rel.startswith("/"):
        raise PackError(f"glTF URI must be a relative file: {uri!r}")
    parts = pathlib.PurePosixPath(rel).parts
    if ".." in parts:
        raise PackError(f"glTF URI may not leave the model folder: {uri!r}")
    path = base.joinpath(*parts)
    try:
        return path.read_bytes()
    except OSError:
        raise PackError(f"glTF file not found next to the model: {rel!r}")


def gltf_to_glb(gltf_path):
    """A .gltf with its .bin buffers and image files -> one self-contained GLB (bytes)."""
    path = pathlib.Path(gltf_path)
    base = path.parent
    try:
        doc = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise PackError(f"glTF JSON: {e}")
    if not isinstance(doc, dict) or not str(doc.get("asset", {}).get("version", "")).startswith("2"):
        raise PackError("glTF 2.0 JSON expected")
    blob = bytearray()
    offsets = []
    for i, buf in enumerate(doc.get("buffers", [])):
        if "uri" not in buf:
            raise PackError(f"buffer {i} has no uri (a .gltf has no BIN chunk)")
        data = _resolve(base, buf["uri"])
        if len(data) < int(buf.get("byteLength", 0)):
            raise PackError(f"buffer {i} shorter than its byteLength")
        offsets.append(len(blob))
        blob += _pad(data)
    views = doc.setdefault("bufferViews", [])
    for v in views:
        b = v.get("buffer", 0)
        if not 0 <= b < len(offsets):
            raise PackError("bufferView names a missing buffer")
        v["buffer"] = 0
        v["byteOffset"] = int(v.get("byteOffset", 0)) + offsets[b]
    for i, im in enumerate(doc.get("images", [])):
        uri = im.pop("uri", None)
        if uri is None:
            continue
        mime = im.get("mimeType")
        if not mime:
            if uri.startswith("data:"):
                mime = uri[5:].split(";", 1)[0]
            else:
                mime = IMAGE_MIME.get(pathlib.PurePosixPath(urllib.parse.unquote(uri)).suffix.lower())
        if not mime:
            raise PackError(f"image {i}: unknown image type")
        data = _resolve(base, uri)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
        im["bufferView"] = len(views) - 1
        im["mimeType"] = mime
        blob += _pad(data)
    if not views:
        doc.pop("bufferViews")
    doc["buffers"] = [{"byteLength": len(blob)}] if blob else []
    if not blob:
        doc.pop("buffers")
    js = _pad(json.dumps(doc, separators=(",", ":")).encode(), b" ")
    chunks = struct.pack("<II", len(js), 0x4E4F534A) + js
    if blob:
        chunks += struct.pack("<II", len(blob), 0x004E4942) + bytes(blob)
    out = b"glTF" + struct.pack("<II", 2, 12 + len(chunks)) + chunks
    if len(out) > MAX_MODEL:
        raise PackError("packed model over the size limit")
    return out


def model_packet(target, name, data):
    if not target.startswith("model:") or not TARGET.fullmatch(target) or ".." in target:
        raise PackError("target must be model:TYPE_ID[:INDEX]")
    fmt = pathlib.PurePath(name).suffix.lower().lstrip(".")
    if fmt not in MODEL_FORMATS:
        raise PackError(f"single-file model formats only: {sorted(MODEL_FORMATS)}")
    if len(data) < 12 or len(data) > MAX_MODEL:
        raise PackError("model size")
    if fmt == "glb" and data[:4] != b"glTF":
        raise PackError("not a GLB file")
    return frame(MODEL_MAGIC, {"format": fmt, "bytes": len(data)}, data)


def sound_packet(target, clips):
    if not target.startswith("sound:") or len(target) == 6 or not TARGET.fullmatch(target) or ".." in target:
        raise PackError("target must be sound:NAME")
    if not clips or len(clips) > MAX_CLIPS:
        raise PackError(f"1..{MAX_CLIPS} clips")
    if sum(len(c) for c in clips) > MAX_SOUND:
        raise PackError("sound payload over 8 MiB")
    for c in clips:
        if len(c) < 12 or not audio_magic(c):
            raise PackError("clips must be WAV, OGG, MP3 or FLAC files")
    return frame(SOUND_MAGIC, {"clips": [len(c) for c in clips]}, b"".join(clips))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("kind", choices=["model", "sound"])
    ap.add_argument("--target", required=True)
    ap.add_argument("--out")
    ap.add_argument("files", nargs="+")
    a = ap.parse_args(argv)
    try:
        blobs = [pathlib.Path(f).read_bytes() for f in a.files]
        if a.kind == "model":
            if len(blobs) != 1:
                raise PackError("one model file (a .gltf brings its own .bin and textures)")
            if pathlib.PurePath(a.files[0]).suffix.lower() == ".gltf":
                data = model_packet(a.target, "model.glb", gltf_to_glb(a.files[0]))
            else:
                data = model_packet(a.target, a.files[0], blobs[0])
        else:
            data = sound_packet(a.target, blobs)
    except (PackError, OSError) as e:
        print(f"pack_asset: {e}", file=sys.stderr)
        return 2
    if a.out:
        pathlib.Path(a.out).write_bytes(data)
    else:
        print(json.dumps({"kind": a.kind.capitalize(), "target": a.target,
                          "payload_base64": base64.b64encode(data).decode()}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
