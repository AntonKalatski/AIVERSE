"""Aggregate first-attempt diagnostics and offline campaign estimates for Balance Lab."""
import json
from math import sqrt
import os
from pathlib import Path
import stat
import time

from curve import integer, require, unique

# GPU-TWIN: exempt — bounded offline editor analysis of authored settings, no simulation ticks.
LIMITS = dict(players=(1, 10000000), retryPercent=(0, 100), maxAttempts=(1, 20),
              attemptSeconds=(1, 86400), initial=(0, 1000000), cost=(0, 1000000), reward=(0, 1000000))
DEFAULTS = dict(players=1000, retryPercent=80, maxAttempts=3, attemptSeconds=90,
                initial=10, cost=1, reward=1)


def settings(values):
    require(isinstance(values, dict) and set(values) <= LIMITS.keys(), "Unknown forecast setting")
    for key, value in values.items():
        require(integer(value, *LIMITS[key]), f"Invalid forecast integer: {key}")
    return {**DEFAULTS, **values}


def interval(losses, players):
    """95% Wilson score interval for a single first-attempt loss proportion."""
    rate = losses / players
    z = 1.959963984540054
    scale = 1 + z*z/players
    center = (rate + z*z/(2*players)) / scale
    radius = z * sqrt((rate*(1-rate) + z*z/(4*players))/players) / scale
    return (0 if not losses else center-radius, 1 if losses == players else center+radius)


def summarize(rows, levels, experiment):
    require(isinstance(rows, list) and len(rows) <= 2*len(levels), "Too many observations")
    observed = {}
    for row in rows:
        require(isinstance(row, dict) and set(row) == {"level", "arm", "players", "firstLosses"},
                "Only level, arm, players and firstLosses are accepted")
        i, arm, n, lost = (row[k] for k in ("level", "arm", "players", "firstLosses"))
        require(integer(i, 1, len(levels)) and arm in (("A", "B") if experiment else ("A",))
                and integer(n) and integer(lost, 0, n), "Invalid level, arm or first-attempt counts")
        require((i, arm) not in observed, "Duplicate level and arm")
        low, high = levels[i-1]["target"]
        left, right = interval(lost, n)
        signal = ("insufficient" if n < 30 else "ease" if left > high else
                  "harden" if right < low else "hold")
        observed[i, arm] = dict(players=n, rate=lost/n, interval=[left, right], signal=signal)
    return observed


def server_snapshot(request):
    """Read only the operator-selected local snapshot. Never echo file contents or names."""
    location = os.environ.get("AIVERSE_DIFFICULTY_REPORT")
    require(location, "Set AIVERSE_DIFFICULTY_REPORT on the Studio host")
    try:
        path = Path(location)
        if not path.is_absolute() or path.is_symlink() or not path.is_file():
            raise ValueError()
        flags = os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0) | getattr(os, "O_BINARY", 0)
        with os.fdopen(os.open(path, flags), "rb") as stream:
            if not stat.S_ISREG(os.fstat(stream.fileno()).st_mode):
                raise ValueError()
            data = stream.read(524289)
        if len(data) > 524288:
            raise ValueError()
        report = json.loads(data, object_pairs_hook=unique)
    except (OSError, ValueError, RecursionError):
        raise ValueError("Cannot read the server snapshot") from None
    require(isinstance(report, dict) and set(report) == {
        "schema", "gameId", "plan", "experimentId", "capturedAt", "rows"
    } and integer(report["schema"], 1, 1) and isinstance(report["rows"], list) and report["rows"],
        "Invalid or empty difficulty snapshot")
    require(all(report[k] == request[k] for k in ("gameId", "plan", "experimentId")),
            "Server snapshot does not match the saved project, plan or experiment")
    captured = report["capturedAt"]
    require(integer(captured, 1, 2**53-1) and -60 <= int(time.time()) - captured <= 86400,
            "Server snapshot is older than 24 hours or its clock is ahead")
    return report["rows"], captured


def forecast(levels, options, source, rows, experiment):
    cfg = settings(options)
    observed = summarize(rows, levels, experiment)
    require(source in ("target", "measured", "A", "B"), "Invalid forecast source")
    require(source != "B" or experiment, "No active experiment")
    # Keep the distribution of remaining balances. Using the mean here hides
    # players who cannot pay for another attempt after an unlucky streak.
    wallets = {cfg["initial"]: cfg["players"]}
    stages = []
    work = 0
    for i, level in enumerate(levels, 1):
        stats = {arm: observed[i, arm] for arm in ("A", "B") if (i, arm) in observed}
        low, high = level["target"]
        if source == "target":
            loss = (low+high)/2
        elif source == "measured":
            require(level.get("preset") is not None, "A fitted plan is required")
            loss = level["lossRate"]
        else:
            require(source in stats and stats[source]["players"] >= 30,
                    f"Level {i} needs at least 30 first attempts in {source}")
            loss = stats[source]["rate"]
        entered = sum(wallets.values())
        attempts = retries = blocked = deficit = left = 0
        passed = {}
        for balance, players in wallets.items():
            for turn in range(cfg["maxAttempts"]):
                work += 1
                require(work <= 2000000, "Reduce levels or retries for this resource model")
                if balance < cfg["cost"]:
                    blocked += players
                    deficit += (cfg["cost"]-balance)*players
                    break
                balance -= cfg["cost"]
                attempts += players
                if turn:
                    retries += players
                wins = players * (1-loss)
                if wins:
                    after = balance + cfg["reward"]
                    passed[after] = passed.get(after, 0) + wins
                failed = players * loss
                players = failed * (cfg["retryPercent"]/100 if turn+1 < cfg["maxAttempts"] else 0)
                left += failed - players
                if not players:
                    break
        wallets = passed
        stages.append(dict(level=i, entered=entered, completed=sum(passed.values()), attempts=attempts,
                           retries=retries, blocked=blocked, deficit=deficit, exited=left,
                           seconds=attempts*cfg["attemptSeconds"], rate=loss, target=[low, high], observed=stats))
    totals = {key: sum(stage[key] for stage in stages)
              for key in ("attempts", "retries", "blocked", "deficit", "exited", "seconds")}
    totals.update(completed=sum(wallets.values()), secondsPerPlayer=totals["seconds"]/cfg["players"])
    return dict(levels=stages, totals=totals, forecast=cfg, source=source, experimentId=experiment)
