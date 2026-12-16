"""Fit an ordered set of measured difficulty presets to a curve or per-level rules."""
import argparse
import json
import math
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "libraries"))
import playlab


def require(condition, message):
    if not condition:
        raise ValueError(message)


def integer(x, minimum=1, maximum=2147483647):
    return type(x) is int and minimum <= x <= maximum


def probability(x):
    return type(x) in (float, int) and 0 <= x <= 1


def targets(spec):
    require(("curve" in spec) != ("rules" in spec), "specify exactly one of curve or rules")
    if "rules" in spec:
        rules = spec["rules"]
        require(isinstance(rules, list) and 1 <= len(rules) <= 1024, "expected 1–1024 rules")
        for rule in rules:
            require(isinstance(rule, list) and len(rule) == 2 and all(map(probability, rule))
                    and rule[0] <= rule[1], "expected ordered loss probability bounds")
        return rules
    points = spec["curve"]
    require(isinstance(points, list) and 1 <= len(points) <= 1024, "expected 1–1024 control points")
    result = []
    for point in points:
        require(isinstance(point, list) and len(point) == 2 and integer(point[0], len(result)+1, 1024)
                and probability(point[1]), "expected increasing [level, loss probability] points")
        end, y = point
        start = len(result)
        require(start or end == 1, "curve must start at level 1")
        previous = result[-1][0] if start else y
        for i in range(start+1, end+1):
            value = y if i == end else previous + (y-previous)*(i-start)/(end-start)
            result.append([value, value])
    return result


def calibrate(spec, names, client, out, base):
    seeds = spec.get("seeds")
    require(isinstance(seeds, list) and 1 <= len(seeds) <= 256 and all(integer(s) for s in seeds)
            and len(set(seeds)) == len(seeds), "expected distinct positive seeds")
    cases, labels = [], []
    for index, preset in enumerate(spec["presets"]):
        require(set(preset) == {"id", "starts"}, "expected two prepared starts per preset")
        starts = preset["starts"]
        require(isinstance(starts, list) and len(starts) == 2, "expected two mirrored starts")
        seen = set()
        for side, start in enumerate(starts):
            require(isinstance(start, dict) and set(start) == {"project", "win", "loss"} and
                    all(isinstance(s, str) and s.strip() for s in start.values()) and
                    start["win"] != start["loss"], "supply project and distinct winner labels")
            project = (base / start["project"]).resolve()
            require(project not in seen, "mirrored starts must be separate project variants")
            seen.add(project)
            for seed in seeds:
                cases.append(dict(id=f"p{index}-s{side}-{seed}", seed=seed, project=str(project)))
                labels.append((preset["id"], side, start["win"], start["loss"]))
    require(len(cases) <= 4096, "too many calibration runs")
    require(client.is_file(), "missing headless executable")
    out.mkdir(mode=0o700, exist_ok=False)
    rows = playlab.run_cases(client.resolve(), cases, out)
    require(len(rows) == len(cases), "incomplete calibration")
    losses = {name: [0, 0] for name in names}
    for case, row, (name, side, win, loss) in zip(cases, rows, labels):
        require(row["id"] == case["id"] and row["status"] == "finished" and row["winner"] in (win, loss),
                f"unresolved match {case['id']}, check the local logs")
        losses[name][side] += int(row["winner"] == loss)
    return losses


# GPU-TWIN: exempt — bounded offline host analysis of aggregate match results.
def fit(spec, *, client=None, out=None, base=Path(".")):
    require(isinstance(spec, dict) and not set(spec) - {"curve", "rules", "presets", "maxStep", "seeds", "cohorts", "profile", "heroLevel"},
            "unexpected specification fields")
    def hero_level(stage):
        if "heroLevel" not in stage:
            return None
        require("profile" in stage and integer(stage["heroLevel"], 1, 255) and client is None,
                "heroLevel requires a measured profile and a level from 1 to 255")
        return stage["heroLevel"]

    starting_level = hero_level(spec)
    goals = targets(spec)
    presets = spec.get("presets")
    require(isinstance(presets, list) and 1 <= len(presets) <= 32, "expected 1–32 ordered presets")
    names = []
    for p in presets:
        require(isinstance(p, dict) and isinstance(p.get("id"), str)
                and re.fullmatch(r"[a-zA-Z0-9_-]{1,64}", p["id"]) and p["id"] not in names,
                "invalid or duplicate preset")
        names.append(p["id"])
    step = spec.get("maxStep", len(names)-1)
    require(integer(step, 0, len(names)-1), "maxStep must be a valid preset index distance")
    by_start = {}
    if client is not None:
        require(out is not None, "provide a fresh local --out directory")
        by_start = calibrate(spec, names, client, out, base)
        counts = [(sum(by_start[name]), 2*len(spec["seeds"])) for name in names]
    else:
        require(out is None and "seeds" not in spec, "calibration requires --headless and --out")
        counts = []
        for p in presets:
            require(set(p) - {"starts", "comparison"} == {"id", "losses", "matches"} and integer(p["matches"])
                    and integer(p["losses"], 0, p["matches"]), "invalid measured match counts")
            if "comparison" in p:
                check = p["comparison"]
                require(isinstance(check, dict) and set(check) == {"losses", "matches", "heroLevel"}
                        and integer(check["heroLevel"], 1, 255)
                        and integer(check["matches"]) and check["matches"] == p["matches"]
                        and integer(check["losses"], 0, p["matches"]), "invalid comparison counts")
            if "starts" in p:
                starts = p["starts"]
                require(isinstance(starts, list) and len(starts) == 2 and
                        all(isinstance(s, dict) and set(s) == {"losses", "matches"} and integer(s["matches"])
                            and 2*s["matches"] == p["matches"] and integer(s["losses"], 0, s["matches"])
                            for s in starts) and sum(s["losses"] for s in starts) == p["losses"],
                        "invalid mirrored match counts")
                by_start[p["id"]] = [s["losses"] for s in starts]
            counts.append((p["losses"], p["matches"]))
    rates = [lost/n for lost, n in counts]
    samples = []
    warnings = []
    flat = len(names) > 1 and len(set(rates)) == 1
    if flat:
        warnings.append("identicalLossRates")
    for name, (lost, n) in zip(names, counts):
        row = dict(id=name, losses=lost, matches=n)
        if name in by_start:
            row["starts"] = [dict(losses=x, matches=n//2) for x in by_start[name]]
            if sorted(by_start[name]) == [0, n//2] and "oppositeStartOutcomes" not in warnings:
                warnings.append("oppositeStartOutcomes")
        if client is None and "comparison" in presets[len(samples)]:
            row["comparison"] = presets[len(samples)]["comparison"]
        samples.append(row)
    comparisons = [p.get("comparison") for p in samples]
    if any(comparisons):
        require(all(comparisons) and len({c["heroLevel"] for c in comparisons}) == 1
                and comparisons[0]["heroLevel"] != starting_level, "expected one distinct comparison level")
    # Each stage has its own measured response to the same ordered presets.
    # Optimize once across all stages so maxStep also holds at boundaries.
    stages = spec.get("cohorts", [])
    require(isinstance(stages, list) and len(stages) <= 9 and (not stages or client is None),
            "expected up to nine measured stages")
    def profile(value):
        require(isinstance(value, str) and re.fullmatch(r"[a-zA-Z0-9_-]{1,64}", value), "invalid player profile")
        return value
    table = [(rates, flat, profile(spec.get("profile", "default")), starting_level, comparisons, samples)] * len(goals)
    previous = 1
    for stage in stages:
        require(isinstance(stage, dict) and set(stage) - {"heroLevel"} == {"from", "profile", "presets"} and
                integer(stage["from"], previous+1, len(goals)), "expected increasing stage levels")
        previous = stage["from"]
        measured = fit(dict(curve=[[1, 0]], **{k: v for k, v in stage.items() if k != "from"}))
        require([row["id"] for row in measured["samples"]] == names, "stage preset IDs or order differ")
        values = [row["losses"]/row["matches"] for row in measured["samples"]]
        for warning in measured["warnings"]:
            if warning not in warnings:
                warnings.append(warning)
        entry = (values, "identicalLossRates" in measured["warnings"], profile(stage["profile"]), hero_level(stage),
                 [p.get("comparison") for p in measured["samples"]], measured["samples"])
        table[previous-1:] = [entry] * (len(goals)-previous+1)
    # Minimize total squared distance to target bands over the whole sequence.
    # Prefer less movement and then earlier presets on ties.
    costs = [(0.0, 0)] * len(names)
    back = []
    for (low, high), (rates, _, _, _, _, _) in zip(goals, table):
        next_costs, parents = [], []
        for i, rate in enumerate(rates):
            prior, movement, j = min((score, moves + abs(i-j), j)
                                     for j, (score, moves) in enumerate(costs) if abs(i-j) <= step)
            error = max(low-rate, rate-high, 0)
            next_costs.append((prior+error*error, movement))
            parents.append(j)
        back.append(parents)
        costs = next_costs
    i = min(range(len(costs)), key=costs.__getitem__)
    levels = []
    for level in range(len(goals), 0, -1):
        rates, flat, cohort, hero, comparisons, measured_rows = table[level-1]
        low, high = goals[level-1]
        delta = rates[i] - min(high, max(low, rates[i]))
        levels.append(dict(level=level, preset=None if flat else names[i], lossRate=rates[i], target=[low, high],
                           deviation=delta, inRange=math.isclose(delta, 0, abs_tol=1e-12)))
        # Heat describes distance from the nearest author-approved bound.
        heat = ("unknown" if flat else "target" if levels[-1]["inRange"] else "near" if abs(delta) <= .05 + 1e-12
                else "hard" if delta > 0 else "easy")
        if not flat:
            levels[-1].update(matches=measured_rows[i]["matches"], losses=measured_rows[i]["losses"])
        if not flat and comparisons[i]:
            other = comparisons[i]
            difference = other["losses"]/other["matches"] - rates[i]
            levels[-1].update(comparisonLevel=other["heroLevel"], comparisonDelta=difference)
            if abs(difference) >= .20 - 1e-12:
                heat = "sensitive"
        levels[-1]["heat"] = heat
        if stages or "profile" in spec:
            levels[-1]["profile"] = cohort
        if hero is not None:
            levels[-1]["heroLevel"] = hero
        i = back[level-1][i]
    return dict(schema=1, metric="lossRate", maxStep=step, levels=levels[::-1],
                allInRange=all(x["inRange"] for x in levels),
                samples=samples, warnings=warnings,
                seeds=spec.get("seeds"))


def unique(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, "duplicate JSON key")
        result[key] = value
    return result


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("spec", type=Path)
    cli.add_argument("--headless", type=Path)
    cli.add_argument("--out", type=Path)
    args = cli.parse_args()
    try:
        require(args.spec.stat().st_size <= 1024*1024, "spec exceeds 1 MiB")
        spec = json.loads(args.spec.read_text(encoding="utf-8"), object_pairs_hook=unique)
        report = fit(spec, client=args.headless, out=args.out, base=args.spec.resolve().parent)
        text = json.dumps(report, allow_nan=False, indent=2)
        if args.out:
            with (args.out / "curve.json").open("x", encoding="utf-8") as file:
                file.write(text + "\n")
        print(text)
    except (OSError, ValueError, RecursionError) as error:
        cli.error(str(error) if isinstance(error, ValueError) else "check files and local runner")
