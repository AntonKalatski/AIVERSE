#!/usr/bin/env python3
"""The LIQUA native GPU gate must not pass with missing or partial results."""
import contextlib
import io
import json
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "compute"))
import check_liqua_gpu as gate  # noqa: E402

SAMPLE = """LIQUA flood fixed 385 exact masks
LIQUA flood float 385 exact masks
D3Q19 24 steps, 105 cells with smoke, bit-exact, max error 0
D3Q19 6 steps, 105 cells with smoke, float, max error 2.48e-07
LIQUA mesh 184 edges, exact topology, max error 5.62e-06
FLIP 12 steps, 288 particles, bit-exact, max error 0
APIC 12 steps, 288 particles, bit-exact, max error 0
FLIP 4 steps, 288 particles, float, max error 3.8e-07
APIC 4 steps, 288 particles, float, max error 5.6e-07
COMPUTE GPU liqua-5 PASS vulkan"""


class GateTest(unittest.TestCase):
    def test_device_evidence(self):
        path = Path(__file__).resolve().parents[2] / "docs/evidence/liqua-gpu-f22-device.json"
        records = json.loads(path.read_text(encoding="utf-8"))["measurements"]
        self.assertEqual({row["api"] for row in records}, {"vulkan", "gles", "metal"})
        for row in records:
            self.assertRegex(row["binary_sha256"], r"^[0-9a-f]{64}$")
            self.assertEqual(row["exit_code"], 0)
            self.assertEqual(gate.verify(row["api"], "\n".join(row["rows"])), row["rows"])

    def test_complete(self):
        for api in ("gles", "vulkan", "metal"):
            self.assertEqual(len(gate.verify(api, SAMPLE.replace("vulkan", api))), 10)

    def test_each_row_required(self):
        rows = SAMPLE.splitlines()
        for i in range(len(rows)):
            with self.subTest(i=i), self.assertRaises(ValueError):
                gate.verify("vulkan", "\n".join(rows[:i] + rows[i + 1:]))

    def test_wrong_backend_repetitions_or_generic_pass(self):
        for log in (SAMPLE.replace("vulkan", "gles"), SAMPLE + "\n" + SAMPLE,
                    SAMPLE.replace(" with smoke", ""), "COMPUTE GPU twins PASS",
                    SAMPLE + "\nCOMPUTE GPU liqua SKIP"):
            with self.assertRaises(ValueError):
                gate.verify("vulkan", log)

    def test_reject_invalid_or_out_of_tolerance(self):
        for old, new in (("2.48e-07", "nan"), ("3.8e-07", "inf"), ("5.62e-06", "-1"),
                         ("5.62e-06", "0.000201"), ("error 0", "error 1e-10"),
                         ("5.6e-07", "2.1e-05"), ("3.8e-07", "")):
            with self.assertRaises(ValueError):
                gate.verify("vulkan", SAMPLE.replace(old, new))

    @patch.object(subprocess, "run")
    def test_linux_runs_both_even_on_failure(self, run):
        for code in (0, 1, 77):
            run.reset_mock()
            run.side_effect = [subprocess.CompletedProcess([], code, SAMPLE),
                               subprocess.CompletedProcess([], 0, SAMPLE.replace("vulkan", "gles"))]
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(gate.main(["."]), int(code != 0))
            self.assertEqual(run.call_count, 2)
            for call, api in zip(run.call_args_list, ("vulkan", "gles")):
                args = call.args[0]
                self.assertEqual(Path(args[0]).name, "aiverse_compute_gpu_" + api)
                self.assertEqual(args[1:], ["--liqua-5"])
            self.assertEqual(run.call_args.kwargs["env"]["EGL_PLATFORM"], "surfaceless")

    @patch.object(subprocess, "run")
    def test_private_diagnostics_not_printed(self, run):
        run.side_effect = [FileNotFoundError("sensitive"), subprocess.TimeoutExpired("sensitive", 600)]
        with contextlib.redirect_stderr(io.StringIO()) as err:
            self.assertEqual(gate.main(["."]), 1)
        self.assertNotIn("sensitive", err.getvalue())
        self.assertIn("vulkan FAIL", err.getvalue())
        self.assertIn("gles FAIL", err.getvalue())


if __name__ == "__main__":
    unittest.main()
