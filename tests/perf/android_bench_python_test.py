"""tools/perf/android-bench.sh picks a Python 3 that runs (Windows: python3 missing or the Store stub).

Runs the bench with stub `python3` (exits 9009 like the Microsoft Store alias), `py` (exits 9009) and
`python` (logs its arguments and prints a template folder without skirmish/game.json), so the script stops
at the template check before adb or any build. Exit 77 = skipped (no usable bash).
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools/perf/android-bench.sh"


def stub(bin_dir, name, body):
    path = bin_dir / name
    with open(path, "w", newline="\n") as f:
        f.write("#!/usr/bin/env bash\n" + body)
    path.chmod(0o755)


def run(bash, tmp, python_body):
    bin_dir = tmp / "bin"
    shutil.rmtree(bin_dir, ignore_errors=True)
    bin_dir.mkdir()
    log = tmp / "python.log"
    log.write_text("")
    stub(bin_dir, "python3", "echo 'Python was not found' >&2\nexit 9009\n")
    stub(bin_dir, "py", "exit 9009\n")  # hide a real Windows launcher
    stub(bin_dir, "python", python_body)
    env = dict(os.environ)
    for name in ("PYTHON", "AIVERSE_TEMPLATES_DIR", "ANDROID_SERIAL"):
        env.pop(name, None)
    env["AIVERSE_BENCH_ROOT"] = str(ROOT)  # run the script in place, not a temp copy
    # Default project + full build: the script must fetch templates and stop at the missing game.json.
    cmd = [bash, "-c", 'PATH="$PWD/bin:$PATH" exec bash "$0" --out out', SCRIPT.as_posix()]
    p = subprocess.run(cmd, cwd=tmp, env=env, capture_output=True, text=True, timeout=60)
    return p, p.stdout + p.stderr, log.read_text()


def find_bash():
    candidates = [shutil.which("bash")]
    git = shutil.which("git")
    if os.name == "nt" and git:  # PATH may list the WSL bash first; Git Bash sits next to git
        candidates.append(str(Path(git).resolve().parents[1] / "bin" / "bash.exe"))
    for bash in filter(None, candidates):
        try:
            probe = subprocess.run([bash, "-c", 'test -f "$1"', "_", SCRIPT.as_posix()], capture_output=True, timeout=30)
        except (OSError, subprocess.TimeoutExpired):
            continue
        if probe.returncode == 0:
            return bash
    return None


def main():
    bash = find_bash()
    if bash is None:
        print("SKIP: no bash that can see the repository")
        return 77
    failures = []
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        # 1. python3 is the Store stub, python works: fetch_templates.py must run through python.
        p, out, log = run(bash, tmp, 'echo "$*" >> python.log\necho "$PWD/templates"\n')
        if "fetch_templates.py" not in log:
            failures.append(f"stub python3 + working python: fetch_templates.py not run through python: {out.strip()[-300:]}")
        if "cannot install the template packages" not in out:
            failures.append(f"stub python3 + working python: did not stop at the template check: {out.strip()[-300:]}")
        # 2. No interpreter runs: fail with a clear message.
        p, out, log = run(bash, tmp, "exit 9009\n")
        if p.returncode == 0 or "no working Python" not in out:
            failures.append(f"no working python: exit {p.returncode}, no clear message: {out.strip()[-300:]}")
    if failures:
        for f in failures:
            print("FAIL:", f)
        return 1
    print("android-bench python: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
