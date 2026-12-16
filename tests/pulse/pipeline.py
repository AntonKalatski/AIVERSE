"""Exercise the same native capture through the CLI and the actual agent surface."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
RECORDER = sys.argv.pop(1)
SERVER = sys.argv.pop(1) if len(sys.argv) > 1 else None


class Pipeline(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.trace = Path(tmp.name) / "trace with spaces.jsonl"
        data = subprocess.check_output([RECORDER, "--emit"], timeout=15)
        self.trace.write_bytes(data)
        self.digest = hashlib.sha256(data).hexdigest()
        self.env = dict(os.environ, AIVERSE_PULSE_CAPTURE=str(self.trace),
                        AIVERSE_PULSE_BASELINE=str(self.trace), AIVERSE_PYTHON=sys.executable)

    def experiment(self):
        file = self.trace.with_name("report.json")
        data = {"schema": 1, "order": "ABBA", "setting": "shadows", "a": "high", "b": "off",
                "confidence": "descriptive", "sameObservedRoute": True,
                "runs": [{"file": "ignored", "variant": variant,
                          "summary": {"frames": 32, "p95Ms": ms, "gpuSamples": 0}}
                         for variant, ms in zip("ABBA", [24, 21, 20, 23])]}
        file.write_text(json.dumps(data))
        self.env["AIVERSE_PULSE_EXPERIMENT"] = str(file)
        return file

    def test_experiment_snapshot(self):
        file = self.experiment()
        del self.env["AIVERSE_PULSE_CAPTURE"]
        command = [sys.executable, "-I", "-B", ROOT / "tools/pulse/query.py", "experiment", "60", "16", "5"]
        report = json.loads(subprocess.check_output(command, env=self.env, timeout=15))
        self.assertNotIn("ignored", json.dumps(report))
        self.assertEqual(report["summary"]["control"]["aDeltaP95Ms"], -1)
        self.assertEqual(report["summary"]["pairs"][1]["deltaP95Ms"], -3)
        self.assertIsNone(report["summary"]["pairs"][1]["deltaGpuP95Ms"])
        detail = dict(json.loads(file.read_text()), setting="textures", b="low",
                      visual=dict(threshold=16, pairRatios=[.01, .02], controlRatios=[0, 0], path="ignored"))
        file.write_text(json.dumps(detail))
        summary = json.loads(subprocess.check_output(command, env=self.env, timeout=15))["summary"]
        self.assertEqual(summary["visual"], dict(pairRatios=[.01, .02], controlRatios=[0, 0]))
        detail["visual"]["pairRatios"][0] = 2
        for bad in (detail, {"setting": "ignored"}, {"sameObservedRoute": False}, {"runs": [{}]*4}):
            file.write_text(json.dumps({**json.loads(self.experiment().read_text()), **bad}))
            run = subprocess.run(command, env=self.env, capture_output=True, timeout=15)
            self.assertNotEqual(run.returncode, 0)
            self.assertEqual(run.stdout + run.stderr, b"")

    def verify(self, report):
        self.assertEqual(report["summary"]["frames"], 4)
        self.assertEqual(report["summary"]["worstFrame"], 3)
        self.assertEqual(report["coverage"]["triggerFrames"], [3])
        self.assertEqual(report["hotspots"][0]["region"], "river")
        self.assertEqual(report["hotspots"][0]["cell"], [0, 0, 0])
        self.assertEqual(report["situations"][0]["events"], ["rain"])
        self.assertEqual(report["situations"][0]["confidence"], "association")
        self.assertEqual(report["worst"]["s"]["sim"], 37)
        self.assertIsNone(report["worst"]["gpu"])
        self.assertEqual(report["contrast"]["inBudgetPeers"], 3)
        self.assertEqual(report["contrast"]["increases"][0]["deltaMs"], 34)

    def test_native_to_cli(self):
        reply = subprocess.check_output([sys.executable, "-B", ROOT / "tools/pulse/analyze.py",
                                         self.trace], timeout=15)
        self.verify(json.loads(reply))
        command = [sys.executable, "-I", "-B", ROOT / "tools/pulse/query.py", "summary", "60", "16", "5"]
        report = json.loads(subprocess.check_output(command, env=self.env, timeout=15))
        self.verify(report)
        self.assertEqual(report["captureSha256"], self.digest)
        self.trace.write_text("\n" * 32769)
        bad = subprocess.run(command, env=self.env, timeout=15, capture_output=True)
        self.assertNotEqual(bad.returncode, 0)
        self.assertEqual(bad.stdout + bad.stderr, b"")

    @unittest.skipUnless(SERVER, "native MCP target not selected")
    def test_mcp(self):
        experiment = self.experiment()
        survey = self.trace.with_name("survey.json")
        survey.write_text(json.dumps({"schema": 1, "view": "survey", "fps": 60, "lanes": [
            {"row": 0, "startX": 1, "endX": 2, "z": 4, "frames": 120, "p95Ms": 11,
             "peakMs": 24, "worstFrame": 33, "overBudget": 1, "lostMs": 7,
             "captureSha256": self.digest, "private": "do not forward"}]}))
        self.env["AIVERSE_PULSE_SURVEY"] = str(survey)
        reproduction = self.trace.with_name("reproduction.json")
        data = dict(schema=1, view="reproduction", replaySha256=None, gpuMode="isolated",
                    summary=dict(row=0, frame=33, tick=10, ms=25, frames=120, budgetMs=16,
                                 sameBuild=True, sameObservedRoute=True, mode="camera", status="reproduced"),
                    runs=[dict(variant=c, frame=33, ms=22, p95Ms=11, peakMs=25,
                               captureSha256=str(i)*64, private="ignored") for i,c in enumerate("ABBA")])
        data.update({key+"Sha256": self.digest for key in ("client", "candidate", "route", "gameJson", "profile", "capture")})
        reproduction.write_text(json.dumps(data))
        self.env["AIVERSE_PULSE_REPRODUCTION"] = str(reproduction)
        calls = [("summary", {}), ("hotspots", {"cellSize": 5}), ("situations", {}),
                 ("frame", {"frame": 3}), ("compare", {}), ("experiment_report", {}),
                 ("survey_report", {}), ("reproduction_report", {}), ("reproduction_report", {"path":"ignored"}), ("survey_report", {"limit": 1}),
                 ("experiment_report", {"path": "ignored"}), ("frame", {"frame": 99}),
                 ("summary", {"path": "ignored"}), ("frame", {}), ("hotspots", {"limit": 0}),
                 ("frame", {"frame": "3"}), ("summary", {"fps": 2.5})]
        requests = [{"jsonrpc":"2.0", "id":0, "method":"initialize", "params":{
            "protocolVersion":"2024-11-05", "capabilities":{}, "clientInfo":{"name":"pulse","version":"1"}}}]
        for i, (view, params) in enumerate(calls, 1):
            requests.append({"jsonrpc":"2.0", "id":i, "method":"tools/call",
                             "params":{"name":"pulse_" + view, "arguments":params}})
        run = subprocess.run([SERVER, "--engine", ROOT, "--no-editor", "--port", "0"], env=self.env,
                             input="".join(json.dumps(r)+"\n" for r in requests), text=True, capture_output=True,
                             check=True, timeout=60)
        responses = {r["id"]:r for r in map(json.loads, run.stdout.splitlines()) if "id" in r}
        reports = []
        for i, (view, _) in enumerate(calls, 1):
            reply = responses[i]
            result = reply.get("result", {})
            failed = "error" in reply or bool(result.get("isError"))
            self.assertEqual(failed, i > 8, (i, view))
            if not failed:
                report = json.loads(result["content"][0]["text"])
                if view == "reproduction_report":
                    self.assertEqual(report["summary"]["status"], "reproduced")
                    self.assertEqual(report["gpuMode"], "isolated")
                    self.assertEqual(report["pairs"][1]["deltaMs"], 0)
                    self.assertNotIn("private", report["runs"][0])
                    continue
                if view == "survey_report":
                    self.assertEqual(report["view"], "survey")
                    self.assertEqual(report["summary"]["frames"], 120)
                    self.assertNotIn("private", report["lanes"][0])
                    self.assertEqual(report["reportSha256"], hashlib.sha256(survey.read_bytes()).hexdigest())
                    continue
                if view == "experiment_report":
                    self.assertEqual(report["view"], "experiment")
                    self.assertEqual(report["reportSha256"], hashlib.sha256(experiment.read_bytes()).hexdigest())
                    self.assertEqual(report["summary"]["pairs"][0]["deltaP95Ms"], -3)
                    continue
                self.assertEqual(report["view"], view)
                self.assertEqual(report["captureSha256"], self.digest)
                reports.append(report)
        self.verify(reports[0])
        self.assertEqual(reports[1]["hotspots"][0]["cell"], [2, 0, 1])
        self.assertEqual(reports[2]["situations"][0]["events"], ["rain"])
        self.assertEqual(reports[3]["frame"]["trigger"], "threshold")
        self.assertEqual(reports[4]["compare"]["deltaP95Ms"], 0)
        self.assertEqual(hashlib.sha256(self.trace.read_bytes()).hexdigest(), self.digest)


if __name__ == "__main__":
    unittest.main()
