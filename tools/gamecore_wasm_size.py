#!/usr/bin/env python3
"""Measure actual release WASM, without changing its link flags.

record LABEL FILE OUT_DIR
report OUT_DIR
Requires brotli (command line); gzip uses the standard Python library.
"""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import subprocess

SECTION_NAMES = {
    0: "custom", 1: "type", 2: "import", 3: "function", 4: "table",
    5: "memory", 6: "global", 7: "export", 8: "start", 9: "element",
    10: "code", 11: "data", 12: "data_count", 13: "tag",
}

def uleb(data, pos):
    value = 0
    for shift in range(0, 35, 7):
        if pos >= len(data):
            raise ValueError("truncated section length")
        byte = data[pos]
        pos += 1
        value |= (byte & 127) << shift
        if not byte & 128:
            if value > 0xffffffff:
                raise ValueError("section length exceeds u32")
            return value, pos
    raise ValueError("invalid u32 LEB128")

def sections(data):
    if data[:8] != b"\x00asm\x01\x00\x00\x00":
        raise ValueError("not a WebAssembly v1 module")
    result = {}
    pos = 8
    while pos < len(data):
        kind = data[pos]
        pos += 1
        size, pos = uleb(data, pos)
        if pos + size > len(data):
            raise ValueError("section extends past EOF")
        key = SECTION_NAMES.get(kind, "section_" + str(kind))
        result[key] = result.get(key, 0) + size
        pos += size
    return result

ORDER = ["full", "progression-off", "actor-off", "voxel-off", "direct-control-off",
         "raid-off", "driving-off", "user-scripts-off", "computer-player-off",
         "roads-off", "2d-view-off"]

def record(label, path, out):
    if label not in ORDER:
        raise ValueError("unknown benchmark stage: " + label)
    data = path.read_bytes()
    sizes = sections(data)
    compressed = subprocess.run(["brotli", "-q", "11", "-c"], input=data,
                                capture_output=True, check=True).stdout
    result = {
        "stage": label, "raw": len(data),
        "gzip9": len(gzip.compress(data, compresslevel=9, mtime=0)),
        "brotli11": len(compressed),
        "sections": sizes, "sha256": hashlib.sha256(data).hexdigest(),
    }
    out.mkdir(parents=True, exist_ok=True)
    (out / (label + ".json")).write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result))

def report(out):
    rows = []
    for label in ORDER:
        path = out / (label + ".json")
        if path.is_file():
            rows.append(json.loads(path.read_text()))
    print("### GameCore WASM size (bytes; cumulative OFF stages)")
    print("| Stage | Raw | Gzip 9 | Brotli 11 | Code | Data | Raw delta vs previous |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    previous = None
    for row in rows:
        delta = "-" if previous is None else str(row["raw"] - previous["raw"])
        sec = row["sections"]
        print(f"| {row['stage']} | {row['raw']} | {row['gzip9']} | {row['brotli11']} | {sec.get('code',0)} | {sec.get('data',0)} | {delta} |")
        previous = row
    if len(rows) == len(ORDER):
        base, final = rows[0], rows[-1]
        print("\nFull to minimal saving (bytes): " + ", ".join(
            f"{k}: {base[k]-final[k]}" for k in ("raw","gzip9","brotli11")))
    else:
        print("\nIncomplete benchmark: " + str(len(rows)) + "/" + str(len(ORDER)) + " stages recorded.")
    print("\nSizes are measured on linked binaries; section sizes are payload bytes, not symbol attribution.")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("record")
    p.add_argument("label", choices=ORDER)
    p.add_argument("file", type=Path)
    p.add_argument("out", type=Path)
    p = sub.add_parser("report")
    p.add_argument("out", type=Path)
    args = parser.parse_args()
    if args.cmd == "record":
        record(args.label, args.file, args.out)
    else:
        report(args.out)

if __name__ == "__main__":
    main()
