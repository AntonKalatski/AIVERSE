"""JSON transport for measured presets only. No project paths or executables in the spec."""
import argparse
import json
from pathlib import Path

import study
from curve import fit, unique, targets


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("--json", action="store_true", required=True)
    cli.add_argument("--study", action="store_true")
    cli.add_argument("spec", type=Path)
    args = cli.parse_args()
    try:
        spec = json.loads(args.spec.read_bytes(), object_pairs_hook=unique)
        if args.study:
            captured = None
            if "plan" in spec:
                spec["rows"], captured = study.server_snapshot(spec)
            report = study.forecast(spec["levels"], spec.get("forecast", {}), spec.get("source", "target"),
                                    spec.get("rows", []), spec.get("experimentId", ""))
            if captured is not None:
                report["capturedAt"] = captured
            print(json.dumps({"result": report}, allow_nan=False))
            raise SystemExit
        if isinstance(spec, dict) and "forecast" in spec:
            study.settings(spec.pop("forecast"))
        if (isinstance(spec, dict) and spec.get("presets") == [] and
                not set(spec) - {"presets", "curve", "rules", "maxStep"} and
                type(spec.get("maxStep", 0)) is int and spec.get("maxStep", 0) == 0):
            report = dict(targetsOnly=True, warnings=[], levels=[
                dict(level=i, target=band, preset=None) for i, band in enumerate(targets(spec), 1)])
        else:
            report = fit(spec)
        print(json.dumps({"result": report}, allow_nan=False))
    except (ValueError, RecursionError) as error:
        print(json.dumps({"error": str(error)}))
