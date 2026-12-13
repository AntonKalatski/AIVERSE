#!/usr/bin/env python3
"""tools/layers/check_layers.py subsystem and engine-tier checks: inner layers (VIVID core < asset < runtime < authoring) and the facade.

Builds small source trees in a temporary folder and checks that each rule reports what it should, then checks the
real repository is clean. Run: python3 tests/layers_subsystems_test.py"""
import importlib.util, json, sys, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("check_layers", ROOT / "tools/layers/check_layers.py")
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

SUB = "engine/sub"


def tree(files, layers, facade=None, engine_free=("core",)):
    top = Path(tempfile.mkdtemp())
    for rel, text in files.items():
        (top / rel).parent.mkdir(parents=True, exist_ok=True)
        (top / rel).write_text(text)
    cfg = {SUB: {"order": ["core", "runtime", "authoring"], "engine_free": list(engine_free), "layers": layers}}
    if facade:
        cfg[SUB]["facade"] = facade
    (top / "tools/layers").mkdir(parents=True)
    (top / "tools/layers/subsystems.json").write_text(json.dumps(cfg))
    return top


class SubsystemLayers(unittest.TestCase):
    def test_clean_tree(self):
        top = tree({f"{SUB}/A.h": "", f"{SUB}/B.h": '#include "A.h"\n', "engine/other/X.h": ""},
                   {"core": ["A.h"], "runtime": ["B.h"]})
        self.assertEqual(check.subsystem_violations(top), [])

    def test_lower_layer_includes_higher(self):
        top = tree({f"{SUB}/A.h": '#include "B.h"\n', f"{SUB}/B.h": ""}, {"core": ["A.h"], "runtime": ["B.h"]})
        v = check.subsystem_violations(top)
        self.assertEqual(len(v), 1)
        self.assertIn("a lower layer includes a higher one", v[0])

    def test_engine_free_layer(self):
        top = tree({f"{SUB}/A.h": '#include "engine/other/X.h"\n', "engine/other/X.h": ""}, {"core": ["A.h"]})
        v = check.subsystem_violations(top)
        self.assertEqual(len(v), 1)
        self.assertIn("must not include anything outside", v[0])

    def test_unassigned_missing_and_duplicate_files(self):
        top = tree({f"{SUB}/A.h": "", f"{SUB}/New.cpp": ""}, {"core": ["A.h", "Gone.h"], "runtime": ["A.h"]})
        text = "\n".join(check.subsystem_violations(top))
        self.assertIn("New.cpp: not assigned", text)
        self.assertIn("Gone.h: listed in layer core but missing", text)
        self.assertIn("A.h: listed in layers core and runtime", text)

    def test_facade(self):
        files = {f"{SUB}/A.h": "", f"{SUB}/C.h": "",
                 "apps/s/Facade.cpp": f'#include "{SUB}/C.h"\n',
                 "apps/s/Other.cpp": f'#include "{SUB}/C.h"\n#include "{SUB}/A.h"\n',
                 "apps/s/tests/T.cpp": f'#include "{SUB}/C.h"\n'}
        facade = {"layer": "authoring", "scopes": ["apps/s/"], "exempt": ["apps/s/tests/"], "files": ["apps/s/Facade.cpp"]}
        v = check.subsystem_violations(tree(files, {"core": ["A.h"], "authoring": ["C.h"]}, facade))
        self.assertEqual(len(v), 1, v)
        self.assertTrue(v[0].startswith("apps/s/Other.cpp -> engine/sub/C.h"))

    def test_repository_is_clean(self):
        self.assertEqual(check.subsystem_violations(), [])


class EngineTiers(unittest.TestCase):
    def make(self, files, tiers):
        top = Path(tempfile.mkdtemp())
        for rel, text in files.items():
            (top / rel).parent.mkdir(parents=True, exist_ok=True)
            (top / rel).write_text(text)
        (top / "tools/layers").mkdir(parents=True)
        (top / "tools/layers/engine_tiers.json").write_text(json.dumps(
            {"tiers": [{"name": n, "dirs": d} for n, d in tiers], "debt": {}}))
        return top

    def test_inversion_and_unassigned(self):
        top = self.make({"engine/low/A.h": '#include "engine/high/B.h"\n', "engine/high/B.h": '#include "engine/low/A.h"\n',
                         "engine/loose/C.h": ""}, [("low", ["low"]), ("high", ["high", "gone"])])
        edges, problems = check.engine_tier_edges(top)
        self.assertEqual(edges, {"engine/low/A.h (low) -> engine/high/B.h (high)"})
        text = "\n".join(problems)
        self.assertIn("engine/loose: not assigned", text)
        self.assertIn("engine/gone: listed", text)

    def test_repository_matches_debt(self):
        edges, problems = check.engine_tier_edges()
        debt = json.loads((ROOT / "tools/layers/engine_tiers.json").read_text())["debt"]
        self.assertEqual(problems, [])
        self.assertEqual(edges, set(debt))


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
