"""Focused query audit and paired deterministic lua_lab timings, run from the repo root."""
import argparse
from pathlib import Path
import re
from statistics import median
import subprocess


def audit():
    bound = 0
    for path in sorted(Path("engine/game").glob("*.cpp")):
        text = path.read_text()
        for name in re.findall(r"bindQ<(\w+)>", text):
            start = re.search(r"\bint\s+" + name + r"\s*\([^)]*\)\s*\{", text)
            if not start:
                raise ValueError(f"{path.name} missing query {name}")
            pos = start.end()
            depth = 1
            while depth:
                depth += (text[pos] == "{") - (text[pos] == "}")
                pos += 1
            body = text[start.end():pos]
            if re.search(r"\bCTX\b|\bGameCore\b|\.module\b", body):
                raise ValueError(f"{path.name} query {name} accesses GameCore")
            bound += 1
    if bound < 51:
        raise ValueError("missing game queries")
    print(f"{bound} bindQ registrations without direct GameCore access")


def run(exe):
    result = subprocess.run([exe, "--project", "tests/checksums/games/lua_lab",
                             "--seed", "1", "--max-seconds", "120", "--quiet"],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if result.returncode:
        raise RuntimeError("headless benchmark failed")
    return (re.findall(r"^Checksum: ([a-f0-9]{16})", result.stdout, re.M),
            int(re.search(r"sim=(\d+) ms", result.stdout)[1]))


def benchmark(before, after):
    readings = [[], []]
    expected, _ = run(before)
    if len(expected) != 1 or run(after)[0] != expected:
        raise ValueError("warm-up mismatch")
    for pair in range(7):
        for side in (pair % 2, 1 - pair % 2):
            checksum, ms = run((before, after)[side])
            if checksum != expected:
                raise ValueError("checksum mismatch in paired benchmark")
            readings[side].append(ms)
    print("lua_lab seed 1 at 120 s", expected[0])
    for name, row in zip(("before", "after"), readings):
        print(name, "sim ms", row, "median", median(row))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--benchmark", nargs=2, metavar=("BEFORE", "AFTER"))
    args = parser.parse_args()
    audit()
    if args.benchmark:
        benchmark(*args.benchmark)
