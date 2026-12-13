#!/usr/bin/env python3
"""Helpers of the tag release workflow (.github/workflows/release.yml, release-site §8).

    python3 tools/release/release_assets.py version [--tag v4.1.0]
        Prints the engine version (project(AIVERSE VERSION) in CMakeLists.txt). With --tag it exits
        non-zero unless the tag is v<version> or v<version>-<suffix> (pre-release).
    python3 tools/release/release_assets.py notes --version 4.1.0 [--commit <sha>] [--assets DIR]
        Prints the English GitHub release body: the version's entry in docs/devlog/releases.json
        (summaryEn + highlights) or, before that entry exists, the next.summaryEn of that version,
        then a table of the attached packages found in DIR.
    python3 tools/release/release_assets.py scan-paths --root DIR [--root DIR ...] PATH [PATH ...]
        Exits non-zero if a file under PATH contains one of this machine's paths: each --root, the
        home folder (package_engine.py's check, for release files package_engine does not make:
        sample games, the iOS simulator app). Names the file and the kind of path, never the path.
"""
import argparse, json, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import package_engine  # noqa: E402

SITE = "https://chromealex.github.io/AIVERSE/en/releases.html"

# what each release file is, by the end of its name (first match wins)
ASSET_KINDS = [
    (re.compile(r"-macos\.zip$"), "Engine for macOS: Studio and tools, universal (Apple Silicon and Intel)"),
    (re.compile(r"-windows\.zip$"), "Engine for Windows x64: Studio and tools"),
    (re.compile(r"-linux\.zip$"), "Engine tools for Linux x64 (MCP server, aiversebuild, headless, game client)"),
    (re.compile(r"-android\.apk$"), "Sample game for Android (APK, arm64)"),
    (re.compile(r"-android\.aab$"), "Sample game for Android (App Bundle for Google Play)"),
    (re.compile(r"-ios-simulator\.zip$"), "Sample game for the iOS Simulator (unsigned .app)"),
    (re.compile(r"-web\.zip$"), "Sample game for the web (WebGL2; serve the folder over HTTP)"),
]


def engine_version():
    text = open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8").read()
    m = re.search(r"project\(AIVERSE VERSION ([0-9]+\.[0-9]+\.[0-9]+)", text)
    if not m:
        sys.exit("CMakeLists.txt declares no project(AIVERSE VERSION x.y.z)")
    return m.group(1)


def check_tag(tag, version):
    """'' when the tag names this version, else the reason it does not."""
    m = re.fullmatch(r"v([0-9]+\.[0-9]+\.[0-9]+)(-[0-9A-Za-z.-]+)?", tag or "")
    if not m:
        return f"tag {tag!r} is not v<major>.<minor>.<patch>[-suffix]"
    if m.group(1) != version:
        return f"tag {tag} does not match the engine version {version} (CMakeLists.txt project(AIVERSE VERSION))"
    return ""


def release_entry(version, releases):
    for entry in releases.get("releases", []):
        if entry.get("version") == version:
            return entry
    return None


def asset_lines(assets):
    names = sorted(os.listdir(assets)) if assets and os.path.isdir(assets) else []
    rows = []
    for name in names:
        kind = next((text for pattern, text in ASSET_KINDS if pattern.search(name)), None)
        if kind:
            rows.append(f"| `{name}` | {kind} |")
    if not rows:
        return []
    return ["**Packages**", "", "| File | What it is |", "|---|---|"] + rows + [
        "", "The engine zips hold the engine sources at this commit and `bin/` with Studio and the tools: "
        "unpack anywhere and run. The sample games are the skirmish template built with aiversebuild.", ""]


def notes(version, releases, commit="", assets=None):
    entry = release_entry(version, releases)
    lines = []
    if entry:
        if entry.get("summaryEn") or entry.get("summary"):
            lines += [entry.get("summaryEn") or entry["summary"], ""]
        for h in entry.get("highlights", []):
            title = h.get("titleEn") or h.get("title")
            text = h.get("textEn") or h.get("text")
            if title:
                lines += [f"**{title}**", ""]
            if text:
                lines += [text, ""]
    else:
        nxt = releases.get("next") or {}
        if nxt.get("version") == version and (nxt.get("summaryEn") or nxt.get("summary")):
            lines += [nxt.get("summaryEn") or nxt["summary"], ""]
        else:
            lines += [f"AIVERSE {version}.", ""]
    lines += asset_lines(assets)
    if commit:
        lines += [f"Packages are built from {commit[:10]}.", ""]
    lines += [f"[Release notes]({SITE})"]
    return "\n".join(lines) + "\n"


def scan(paths, roots):
    needles = set()
    home_roots = [("home", os.environ.get(v, "")) for v in ("HOME", "USERPROFILE")]
    for kind, path in [("build", r) for r in roots] + home_roots:
        path = os.path.abspath(path).rstrip("/\\") if path else ""
        if len(path.strip("/\\")) < 4:
            continue
        for spelling in {path, os.path.realpath(path), path.replace("\\", "/"), path.replace("/", "\\")}:
            needles.add((kind, spelling.encode("utf-8")))
            needles.add((kind, spelling.encode("utf-16-le")))
    package_engine.check_no_local_paths([os.path.abspath(p) for p in paths], sorted(needles))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    v = sub.add_parser("version")
    v.add_argument("--tag")
    n = sub.add_parser("notes")
    n.add_argument("--version", required=True)
    n.add_argument("--commit", default="")
    n.add_argument("--assets")
    n.add_argument("--releases", default=os.path.join(ROOT, "docs", "devlog", "releases.json"))
    s = sub.add_parser("scan-paths")
    s.add_argument("--root", action="append", default=[], help="a local directory whose path must not appear")
    s.add_argument("paths", nargs="+")
    a = ap.parse_args()
    if a.cmd == "version":
        version = engine_version()
        if a.tag:
            reason = check_tag(a.tag, version)
            if reason:
                sys.exit(reason)
        print(version)
    elif a.cmd == "notes":
        releases = json.load(open(a.releases, encoding="utf-8"))
        sys.stdout.write(notes(a.version, releases, a.commit, a.assets))
    else:
        scan(a.paths, a.root or [ROOT])
        print(f"no local paths in {len(a.paths)} release path(s)")


if __name__ == "__main__":
    main()
