#!/usr/bin/env python3
"""Check the LIQUA 5.0 GPU fixtures without enabling unrelated GPU tests."""
import argparse
import math
import os
from pathlib import Path
import subprocess
import sys


def verify(api, log):
    """Require the requested backend, both numeric modes and every fixture."""
    rows = {
        "LIQUA flood fixed 385 exact masks": None,
        "LIQUA flood float 385 exact masks": None,
        "D3Q19 24 steps, 105 cells with smoke, bit-exact": 0.0,
        "D3Q19 6 steps, 105 cells with smoke, float": 2e-5,
        "LIQUA mesh 184 edges, exact topology": 2e-4,
        f"COMPUTE GPU liqua-5 PASS {api}": None,
    }
    for method in ("FLIP", "APIC"):
        rows[f"{method} 12 steps, 288 particles, bit-exact"] = 0.0
        rows[f"{method} 4 steps, 288 particles, float"] = 2e-5
    output = []
    for line in log.splitlines():
        if not line.startswith(("LIQUA ", "D3Q19 ", "FLIP ", "APIC ", "COMPUTE GPU ")):
            continue
        key, sep, number = line.partition(", max error ")
        if key not in rows:
            raise ValueError("unexpected or repeated fixture")
        tolerance = rows.pop(key)
        if tolerance is None:
            if sep:
                raise ValueError("unexpected numeric field")
            output.append(key)
        else:
            try:
                error = float(number)
            except ValueError:
                raise ValueError("missing or invalid numeric field") from None
            if not math.isfinite(error) or not 0 <= error <= tolerance:
                raise ValueError(f"{key} exceeds tolerance")
            output.append(f"{key}, max error {error:g}")
    if rows:
        raise ValueError("missing " + ", ".join(rows))
    return output


def check(directory, api):
    env = os.environ.copy()
    if api == "gles":
        env["EGL_PLATFORM"] = "surfaceless"
    result = subprocess.run([str(directory / ("aiverse_compute_gpu_" + api)), "--liqua-5"],
                            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors="replace", timeout=600, check=False)
    if result.returncode == 77:
        raise ValueError("backend unavailable or skipped")
    if result.returncode:
        raise ValueError(f"runner exited with {result.returncode}")
    return verify(api, result.stdout)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin_dir", type=Path, help="directory containing aiverse_compute_gpu_*")
    parser.add_argument("--metal", action="store_true", help="check Metal only on macOS")
    args = parser.parse_args(argv)
    failed = False
    for api in (("metal",) if args.metal else ("vulkan", "gles")):
        try:
            for row in check(args.bin_dir.resolve(), api):
                print(api, row)
        except (OSError, subprocess.TimeoutExpired, ValueError) as exc:
            detail = str(exc) if isinstance(exc, ValueError) else type(exc).__name__
            print(f"{api} FAIL {detail}", file=sys.stderr)
            failed = True
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
