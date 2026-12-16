"""Focused 5.0 checks. Set AIVERSE_TEST_MCP and AIVERSE_TEST_RECORDER to local built targets."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def main():
    mcp = Path(os.environ["AIVERSE_TEST_MCP"]).resolve(strict=True)
    recorder = Path(os.environ["AIVERSE_TEST_RECORDER"]).resolve(strict=True)
    py = [sys.executable, "-B"]
    with tempfile.TemporaryDirectory() as work:
        def run(label, *args):
            result = subprocess.run(args, cwd=work, capture_output=True, timeout=300)
            if result.returncode:
                raise RuntimeError(f"{label} exited with {result.returncode}. Rerun the focused command for local diagnostics.")
            counts = [s for s in result.stderr.decode(errors="replace").splitlines() if s.startswith("Ran ")]
            print("PASS", label, *counts)

        run("difficulty fitting", *py, ROOT / "tools/balance/test_curve.py")
        run("PULSE Python", *py, "-m", "unittest", "discover", "-s", ROOT / "tests/pulse", "-p", "test_*.py")
        run("native recorder", recorder)
        if os.environ.get("AIVERSE_TEST_POLICY"):
            run("native difficulty policies", Path(os.environ["AIVERSE_TEST_POLICY"]).resolve(strict=True))
        run("PULSE capture, CLI and MCP", *py, ROOT / "tests/pulse/pipeline.py", recorder, mcp)
        run("Workspace curve, rules, history and conflicts", *py, ROOT / "tests/difficulty_curve_mcp.py", mcp, ROOT, "--full")
        run("MCP registry", *py, ROOT / "tools/mcp/audit_registry.py", mcp, "--engine", ROOT)
        for suite in ("difficulty", "pulse"):
            run("Studio " + suite, "node", "--experimental-strip-types", "--test",
                ROOT / f"apps/studio-web/tests/{suite}.test.mjs")


if __name__ == "__main__":
    main()
