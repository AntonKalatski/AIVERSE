"""Opt-in iOS Metal smoke. The automatic path only uses a stopped simulator."""
import argparse
import json
import math
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools" / "env"))
sys.path.insert(0, str(ROOT / "tools" / "pulse"))
from analyze import analyze
from build_volume import require_build_volume


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def verify(folder):
    """Also usable on the isolated files exported from an approved device run."""
    status = folder / "status.txt"
    if status.exists():
        require(status.read_text().strip() == "0", "device smoke failed")
    for mode in ("on", "off"):
        lines = (folder / (mode + ".jsonl")).read_text().splitlines()
        rows = [json.loads(line) for line in lines]
        cpu = [row for row in rows if "f" in row]
        gpu = {row["gpu"]: row["ms"] for row in rows if "gpu" in row}
        observer = (folder / (mode + ".txt")).read_text().splitlines()
        timed = {int(n): float(v) for n, v in (line.split() for line in observer)}
        require(len(observer) == 25 and set(timed) == set(range(1, 26)) and
                all(math.isfinite(x) and x > 0 for x in timed.values()), "invalid Metal observer")
        serials = list(range(1, 25))
        require([r["f"] for r in cpu] == [r["serial"] for r in cpu] == serials, "unexpected frame serials")
        require(set(gpu) == (set(serials) if mode == "on" else set()) and len(rows) == len(cpu) + len(gpu),
                "incorrect GPU coverage")
        require(all(abs(timed[k] - ms) < 1e-8 for k, ms in gpu.items()), "observer timestamp mismatch")
        summary = analyze(lines)["summary"]
        require(summary["frames"] == len(serials) and summary["gpuSamples"] == len(gpu), "analyzer coverage")
        print(f"PASS PULSE tags {mode}, 25 positive Metal observations, {len(gpu)}/24 timed frames, "
              f"GPU p95 ms {summary['gpuP95Ms']}")


def run(*args, timeout=90, env=None):
    # Raw tool output can include device IDs and host paths.
    proc = subprocess.run(args, cwd=ROOT, timeout=timeout, env=env, capture_output=True)
    require(proc.returncode == 0, f"{args[0]} {args[1]} exited {proc.returncode}")
    return proc.stdout.decode().strip()


def build(out, physical):
    sdk = "iphoneos" if physical else "iphonesimulator"
    target = "arm64-apple-ios17.0" + ("" if physical else "-simulator")
    apple = ["xcrun", "--sdk", sdk]
    flags = ["-target", target, "-isysroot", run(*apple, "--show-sdk-path"),
             f"-ffile-prefix-map={ROOT}=.", f"-ffile-prefix-map={out}=."]
    objects = []
    for src in ("monocypher/monocypher", "zstd/zstddeclib"):
        obj = out / (Path(src).name + ".o")
        run(*apple, "clang", *flags, "-c", f"third_party/{src}.c", "-o", str(obj))
        objects.append(str(obj))
    sources = ["tests/pulse/ios_metal.mm", "engine/gfx/metal/GfxMetal.mm",
               "engine/pack/http/HttpApple.mm", "engine/core/Fixed.cpp", "engine/data/Json.cpp"]
    sources += [f"engine/platform/{name}.cpp" for name in ("PlatformCommon", "Plugins", "PluginJson")]
    sources += [f"engine/pack/{name}.cpp" for name in ("Chunks", "Pack", "PackCrypto", "ProtectedKey", "Sha256", "Volume")]
    binary = out / "PulseMetal"
    run(*apple, "clang++", *flags, "-std=c++20", "-O1", "-fobjc-arc", "-fno-omit-frame-pointer",
        "-I.", "-Ilibraries/include", *sources, *objects, "-Wl,-dead_strip",
        "-framework", "Metal", "-framework", "QuartzCore", "-framework", "CoreGraphics",
        "-framework", "Foundation", "-framework", "UIKit", "-o", str(binary), timeout=600)
    return binary


def simulator():
    runtimes = json.loads(run("xcrun", "simctl", "list", "devices", "available", "-j"))["devices"]
    candidates = []
    for runtime, devices in runtimes.items():
        if ".iOS-" not in runtime:
            continue
        version = tuple(map(int, runtime.split(".iOS-")[-1].split("-")))
        for device in devices:
            if version >= (17,) and "iPhone" in device["deviceTypeIdentifier"] and device["state"] == "Shutdown":
                candidates.append((version, device["udid"]))
    require(candidates, "no stopped iPhone Simulator with iOS 17 or later")
    return max(candidates)[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--verify", type=Path, help="check previously exported results only")
    mode.add_argument("--build-device", action="store_true", help="compile iPhoneOS executable only")
    args = parser.parse_args()
    if args.verify:
        return verify(args.verify)
    if not args.build_device and os.getenv("AIVERSE_PULSE_IOS_METAL") != "1":
        print("SKIP iOS Metal requires explicit AIVERSE_PULSE_IOS_METAL=1")
        return
    require(platform.system() == "Darwin" and platform.machine() == "arm64", "requires Apple Silicon and Xcode")
    volume = require_build_volume().resolve()
    require(os.path.ismount(volume), "external build volume must be mounted")
    base = volume / "AIVERSE-builds" / "pulse-ios"
    base.mkdir(exist_ok=True, parents=True)
    out = Path(tempfile.mkdtemp(dir=base, prefix="device-" if args.build_device else "sim-"))
    os.environ.update(TMPDIR=str(out), CLANG_MODULE_CACHE_PATH=str(out / "modules"),
                      AIVERSE_NO_FOCUS="1", AIVERSE_BACKGROUND="1")
    binary = build(out, args.build_device)
    if args.build_device:
        print(f"Build only, $BUILD_VOLUME/AIVERSE-builds/pulse-ios/{out.name}/PulseMetal")
        return
    target = simulator()
    # Only a successful boot makes us responsible for shutting this simulator down.
    run("xcrun", "simctl", "boot", target)
    try:
        run("xcrun", "simctl", "bootstatus", target, timeout=180)
        run("xcrun", "simctl", "spawn", target, str(binary),
            env={**os.environ, "SIMCTL_CHILD_PULSE_CWD": str(out)})
        verify(out)
    finally:
        run("xcrun", "simctl", "shutdown", target)


if __name__ == "__main__":
    try:
        main()
    except RuntimeError as err:
        raise SystemExit(str(err)) from None
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as err:
        raise SystemExit(f"iOS Metal check failed ({type(err).__name__})") from None
