#!/usr/bin/env python3
"""Review two independent PULSE surveys, or install the exact pair explicitly approved.

Review prints ordered SHA-256 values and does not install anything. Only pass
--approve after the operator has reviewed and approved both named surveys.
The first survey is the reference. The second verifies it. CI is read-only.
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import regression
import survey
from experiment import _capture, _digest

FILES = ("survey.json", "repeat.json")


def load_pair(paths, *, captures):
    documents = [regression.document(path) for path in paths]
    a, b = (data for data, _ in documents)
    for data in (a, b):
        regression.validate(data)
        if set(data).difference({"schema", "view", "fps", "map", "size", "seed", "gameJsonSha256",
                                 "clientSha256", "profileSha256", "lanes", "replaySha256", "gpuMode"}):
            raise ValueError("unexpected survey fields")
        if any("intervalsUs" not in lane for lane in data["lanes"]):
            raise ValueError("fresh per-frame surveys required")
    regression.compatible(a, b)
    if a["clientSha256"] != b["clientSha256"]:
        raise ValueError("different builds")
    digests = [lane["captureSha256"] for data in (a, b) for lane in data["lanes"]]
    if len(set(digests)) != len(digests):
        raise ValueError("reused capture")
    if captures:
        for path, (data, _) in zip(paths, documents):
            for row, lane in enumerate(data["lanes"]):
                # Generated sibling names only. Never resolve a path from JSON.
                frames, digest = _capture(path.parent / f"lane-{row:02d}.jsonl", data["map"])
                survey.check_context(frames, data.get("replaySha256"))
                measured = frames[:lane["frames"]]
                if (digest != lane["captureSha256"] or
                        survey.lane_metrics(measured, data["fps"]) !=
                        {k: v for k, v in lane.items() if k not in ("captureSha256", "row", "startX", "endX", "z")}):
                    raise ValueError("survey does not match recording")
    return documents


def review(documents):
    a, b = (data for data, _ in documents)
    invalid = []
    for label, base, candidate in (("second", a, b), ("first", b, a)):
        for row in regression.compare(base, candidate, fail_spikes="all")["regressions"]:
            invalid.append(dict(run=label, **row))
    return dict(schema=1, view="baseline", status="unstable" if invalid else "review",
                surveySha256=[hashlib.sha256(raw).hexdigest() for _, raw in documents],
                rows=len(a["lanes"]), differences=invalid)


def receipt(result):
    return dict(schema=1, view="baseline", status="approved", surveySha256=result["surveySha256"])


# GPU-TWIN: exempt — bounded offline validation and explicit local file installation.
def prepare(paths, out=None, approve=None):
    if len(paths) != 2 or (out is None) != (approve is None):
        raise ValueError("need two surveys and both approval arguments or neither")
    documents = load_pair(paths, captures=True)
    result = review(documents)
    if out is None or result["differences"]:
        return result
    if approve != result["surveySha256"]:
        raise ValueError("approval does not match ordered survey digests")
    for path, (data, raw) in zip(paths, documents):
        if regression.document(path)[1] != raw:
            raise ValueError("survey changed during review")
        for row, lane in enumerate(data["lanes"]):
            capture = path.parent / f"lane-{row:02d}.jsonl"
            if capture.is_symlink() or not capture.is_file() or _digest(capture) != lane["captureSha256"]:
                raise ValueError("capture changed during review")
    # Write only the checked bytes. Exclusive creation, with the approval
    # marker last, prevents overwrites and acceptance of partial directories.
    out.mkdir(mode=0o700, exist_ok=False)
    for filename, (_, raw) in zip(FILES, documents):
        with (out / filename).open("xb") as file:
            file.write(raw)
    with (out / "approval.json").open("x", encoding="utf-8") as file:
        json.dump(receipt(result), file)
        file.write("\n")
    return verify(out)


def verify(directory, candidate=None, repeat=None):
    if directory.is_symlink() or not directory.is_dir() or (candidate is None) != (repeat is None):
        raise ValueError("expected baseline directory and optional candidate pair")
    marker = regression.read(directory / "approval.json")
    documents = load_pair([directory / name for name in FILES], captures=False)
    result = review(documents)
    if result["differences"] or marker != receipt(result) or type(marker["schema"]) is not int:
        raise ValueError("changed or unapproved reference")
    if candidate is None:
        return marker
    # Compare against the exact verified object, never reopen a verified path.
    current, again = load_pair([candidate, repeat], captures=True)
    return regression.compare(documents[0][0], current[0], repeat=again[0])


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("surveys", type=Path, nargs="*")
    cli.add_argument("--out", type=Path, help="new directory, never overwritten")
    cli.add_argument("--approve", nargs=2, metavar=("FIRST_SHA256", "SECOND_SHA256"))
    cli.add_argument("--verify", type=Path, help="read-only check of an approved directory")
    cli.add_argument("--candidate", type=Path)
    cli.add_argument("--repeat", type=Path)
    args = cli.parse_args()
    try:
        if args.verify:
            if args.surveys or args.approve or args.out:
                raise ValueError("read-only verification")
            result = verify(args.verify, args.candidate, args.repeat)
        else:
            if args.candidate or args.repeat:
                raise ValueError("missing baseline")
            result = prepare(args.surveys, args.out, args.approve)
    except (OSError, KeyError, ValueError, TypeError, RecursionError, ArithmeticError):
        print(json.dumps({"schema": 1, "view": "baseline", "status": "incomparable"}))
        return 2
    print(json.dumps(result, allow_nan=False))
    return int(result["status"] in ("regression", "unstable"))


if __name__ == "__main__":
    sys.exit(main())
