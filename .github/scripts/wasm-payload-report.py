#!/usr/bin/env python3
"""Compare two actual WASM release artifacts, not expanded shader literals."""
from collections import Counter
import gzip
import re
import pathlib
import subprocess
import sys


def read_uleb(data, offset):
    """Read a bounded WASM u32 section size."""
    value = 0
    for shift in range(0, 35, 7):
        if offset >= len(data):
            raise ValueError("truncated section length")
        byte = data[offset]
        offset += 1
        value |= (byte & 127) << shift
        if not byte & 128:
            if value > 0xffffffff:
                raise ValueError("section length exceeds u32")
            return value, offset
    raise ValueError("invalid section length")


def inspect_sections(data):
    """Section payload bytes and a conservative exact-text duplication heuristic."""
    offset = 8
    code_bytes = data_bytes = 0
    candidates = Counter()
    # Long printable NUL-terminated runs only. This deliberately does not
    # infer duplicated strings across concatenated literals, runtime-generated
    # sources, or data segments without a terminating NUL.
    pattern = re.compile(rb"[\x09\x0a\x0d\x20-\x7e]{256,}(?=\x00)")
    markers = (b"void main(", b"void main (", b"kernel void ",
               b"fragment ", b"vertex ", b"#version ", b"sampler2D")
    while offset < len(data):
        section_id = data[offset]
        length, start = read_uleb(data, offset + 1)
        end = start + length
        if end > len(data):
            raise ValueError("truncated section payload")
        if section_id == 10:
            code_bytes += length
        elif section_id == 11:
            data_bytes += length
            for match in pattern.finditer(data, start, end):
                candidate = match.group()
                if b"\n" in candidate and any(token in candidate for token in markers):
                    candidates[candidate] += 1
        offset = end
    duplicates = sum((count - 1) * len(value) for value, count in candidates.items())
    return code_bytes, data_bytes, sum(candidates.values()), duplicates


def measure(directory):
    directory = pathlib.Path(directory)
    wasm = directory / "index.wasm"
    data = wasm.read_bytes()
    if not data.startswith(b"\x00asm\x01\x00\x00\x00"):
        raise ValueError(f"{wasm}: expected WebAssembly v1 binary")
    revision = (directory / "revision.txt").read_text().strip()
    if not revision:
        raise ValueError(f"{directory}: missing revision")
    compressed = subprocess.check_output(["brotli", "-q", "11", "-c", str(wasm)])
    return revision, [len(data), len(gzip.compress(data, compresslevel=9, mtime=0)), len(compressed)], inspect_sections(data)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: wasm-payload-report.py BASELINE_DIR CANDIDATE_DIR")
    before_ref, before, before_sections = measure(sys.argv[1])
    after_ref, after, after_sections = measure(sys.argv[2])
    print("# WASM payload comparison")
    print()
    print(f"Baseline: `{before_ref}`")
    print(f"Candidate: `{after_ref}`")
    print()
    print("| Encoding | Baseline bytes | Candidate bytes | Saved bytes | Saved % |")
    print("|---|---:|---:|---:|---:|")
    for label, a, b in zip(("Raw", "gzip -9", "Brotli -11"), before, after):
        print(f"| {label} | {a:,} | {b:,} | {a-b:,} | {(a-b)/a*100:.3f}% |")
    print()
    print("## Binary sections and possible duplicate shader text")
    print()
    print("| Metric | Baseline | Candidate | Difference |")
    print("|---|---:|---:|---:|")
    for label, a, b in zip(("Code section payload bytes", "Data section payload bytes",
                           "Shader-like text runs", "Exact repeated shader-like text bytes"),
                          before_sections, after_sections):
        print(f"| {label} | {a:,} | {b:,} | {a-b:,} |")
    print()
    print("Duplicate text is a conservative heuristic for exact printable NUL-terminated runs in the data section; not a complete shader inventory.")
    print("Section sizes and signed savings compare actual linked artifacts, not runtime heap, startup allocations or GPU memory.")
