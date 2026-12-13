#!/usr/bin/env python3
"""Focused MACRO acceptance, not release sign-off. Never pulls or merges."""
import argparse
import datetime
import json
import os
import platform
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path
from verify_ctest import evaluate

ROOT = Path(__file__).resolve().parents[2]
CORE = {
    "macro_reference": "aiverse_macro_tests",
    "macro_material": "aiverse_macro_material_tests",
    "macro_scene": "aiverse_macro_scene_tests",
    "macro_virtual_points": "aiverse_macro_virtual_points_tests",
    "macro_screen": "aiverse_macro_screen_tests",
    "macro_appearance": "aiverse_macro_appearance_tests",
    "macro_appearance_shaders": "aiverse_macro_appearance_shaders_tests",
    "macro_analytic": "aiverse_macro_analytic_tests",
    "macro_gpu_screen": "aiverse_macro_gpu_screen_tests",
    "view_appearance_authoring": "aiverse_appearance_authoring_tests",
    "strata_portable": "aiverse_strata_portable_tests",
}
STUDIO = {
    "studio_macro_material_patch": "aiverse_studio_macro_material_patch_tests",
    "studio_pbr_adapter": "aiverse_studio_pbr_adapter_tests",
    "studio_session": "aiverse_studio_session_tests",
    "studio_material_schema": None,
}
SKILLS = ("skill_catalog", "skill_routing", "skill_audit", "skill_audit_parser", "genre_free_engine")


def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args], text=True).strip()


class Run:
    def __init__(self, build, revision, args):
        self.build, self.args = build, args
        stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        self.folder = Path(tempfile.mkdtemp(prefix=f"macro-{revision[:12]}-{stamp}-", dir=build))
        self.report = {"schema": 1, "revision": revision, "backend": args.backend,
                       "platform": platform.platform(), "config": args.config,
                       "studio_requested": args.studio, "gallery_requested": args.gallery, "stages": {},
                       "release_ready": False,
                       "pending_release_gates": [
                           "production selected-geometry PBR raster replay and visual capture",
                           "measured GPU performance and stability across views/zoom",
                           "other required platform runs and feature merge audit"]}
        self.save()

    def save(self):
        path = self.folder / "report.json"
        tmp = path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.report, indent=2) + "\n")
        tmp.replace(path)

    def record(self, name, status, **fields):
        self.report["stages"][name] = {"status": status, **fields}
        self.save()
        print(f"[macro] {name}: {status}", flush=True)

    def stage(self, name, argv, cwd=ROOT):
        log = self.folder / f"{name}.log"
        command = list(map(str, argv))
        self.record(name, "RUNNING", log=log.name, argv=command)
        try:
            with log.open("w", encoding="utf-8") as file:
                with subprocess.Popen(command, cwd=cwd, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, text=True,
                                      errors="replace", bufsize=1) as proc:
                    for line in proc.stdout:
                        file.write(line)
                        print(line, end="", flush=True)
                    code = proc.wait()
        except OSError as exc:
            with log.open("a", encoding="utf-8") as file:
                file.write(str(exc) + "\n")
            code = 127
        self.record(name, "PASS" if code == 0 else "FAIL", exit=code, log=log.name,
                    argv=command)
        return code == 0

    def tests(self, name, names, jobs=None):
        junit = self.folder / f"{name}.xml"
        pattern = "^(" + "|".join(re.escape(n) for n in names) + ")$"
        executed = self.stage(name, ["ctest", "--test-dir", self.build, "-C", self.args.config,
                                     "-R", pattern, "--parallel", jobs or self.args.jobs,
                                     "--timeout", "900", "--no-tests=error", "--output-on-failure",
                                     "--output-junit", junit])
        try:
            evidence = evaluate(junit, names)
        except (OSError, ValueError, ET.ParseError) as exc:
            evidence = {"passed": False, "error": str(exc)}
        passed = executed and evidence["passed"]
        self.record(name + "_evidence", "PASS" if passed else "FAIL", **evidence)
        return passed

    def compile(self, name, targets):
        return self.stage(name, ["cmake", "--build", self.build, "--config", self.args.config,
                                 "--parallel", self.args.jobs, "--target", *targets])

    def finish(self):
        source_ok = git("rev-parse", "HEAD") == self.report["revision"] and not git("status", "--porcelain")
        self.record("source_identity", "PASS" if source_ok else "FAIL")
        passed = all(row["status"] == "PASS" for row in self.report["stages"].values())
        self.report["focused_acceptance"] = "PASS" if passed else "FAIL"
        self.save()
        print(f"[macro] focused acceptance: {self.report['focused_acceptance']}")
        print("[macro] release_ready=false (visual/performance/merge gates remain)")
        print(f"[macro] evidence: {self.folder}")
        return 0 if passed else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    host = platform.system()
    parser.add_argument("build_dir", nargs="?", type=Path)
    parser.add_argument("--backend", choices=("cpu", "metal", "vulkan"),
                        default="metal" if host == "Darwin" else "vulkan")
    parser.add_argument("--config", choices=("Debug", "Release", "RelWithDebInfo"), default="Release")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--studio", dest="studio", action="store_true", default=None)
    parser.add_argument("--no-studio", dest="studio", action="store_false")
    parser.add_argument("--gallery", action="store_true", help="include full-HD native material review fixture (GPU only)")
    args = parser.parse_args()
    if not 1 <= args.jobs <= 64:
        parser.error("--jobs must be 1..64")
    if args.gallery and args.backend == "cpu":
        parser.error("--gallery requires a native GPU backend")
    if args.backend == "metal" and host != "Darwin":
        parser.error("Metal requires macOS")
    if args.studio is None:
        args.studio = host == "Darwin"
    if args.studio and host != "Darwin":
        parser.error("this Studio fixture set requires macOS")
    if args.build_dir is None:
        sys.path.insert(0, str(ROOT / "tools" / "env"))
        from build_volume import build_volume
        volume = build_volume() if host == "Darwin" else None
        if volume is None or not os.path.ismount(volume):
            parser.error("specify an external build_dir (default only on the mounted build volume, BUILD_VOLUME)")
        args.build_dir = volume / "AIVERSE-builds" / "macro"
    build = args.build_dir.expanduser().resolve()
    if build == ROOT or ROOT in build.parents:
        parser.error("build_dir must be outside the source checkout")
    if git("status", "--porcelain"):
        parser.error("clean checkout required for attributable acceptance evidence")
    revision = git("rev-parse", "HEAD")
    build.mkdir(parents=True, exist_ok=True)
    run = Run(build, revision, args)
    print(f"[macro] revision={revision} backend={args.backend} logs={run.folder}", flush=True)
    if not run.stage("evidence_reader_tests", [sys.executable, ROOT / "tools/macro/test_verify_ctest.py"]):
        return run.finish()
    options = ["cmake", "-S", ROOT, "-B", build,
               "-DCMAKE_BUILD_TYPE=" + args.config,
               "-DAIVERSE_BUILD_TESTS=ON", "-DAIVERSE_BUILD_TOOLS=ON",
               "-DAIVERSE_BUILD_CLIENT=ON", "-DAIVERSE_BUILD_EDITOR=OFF",
               "-DAIVERSE_MACRO_GPU_TESTS=" + ("OFF" if args.backend == "cpu" else "ON"),
               "-DAIVERSE_BUILD_STUDIO_HTML5=" + ("ON" if args.studio else "OFF")]
    if args.backend == "vulkan":
        options.append("-DAIVERSE_VULKAN=ON")
    if args.studio:
        web = ROOT / "apps/studio-web"
        dist = build / "macro-studio-web"
        # No tracked package-lock.json; avoid creating one.
        if not run.stage("studio_dependencies", ["npm", "install", "--no-audit",
                          "--no-fund", "--package-lock=false"], cwd=web):
            return run.finish()
        if not run.stage("studio_web_build", ["npm", "run", "build", "--",
                          "--outDir", dist], cwd=web):
            return run.finish()
        options.append("-DAIVERSE_STUDIO_WEB_DIST=" + str(dist))
    if not run.stage("configure", options):
        return run.finish()
    if run.compile("core_build", CORE.values()):
        run.tests("core_ctest", tuple(CORE))
    if run.compile("runtime_build", ["aiverse_runtime", "aiverse_game_view", "aiversemcp"]):
        # An OBJECT library can compile with unresolved evaluator references.
        # Require the actual game client link even when Studio is disabled.
        run.compile("runtime_client_link", ["aiverse_client"])
    else:
        run.record("runtime_client_link", "BLOCKED", reason="runtime_build failed")
    run.tests("skills_ctest", SKILLS)
    if args.backend != "cpu":
        name = "macro_gpu_screen_" + args.backend
        if run.compile("native_build", ["aiverse_" + name]):
            run.tests("native_ctest", (name,), jobs=1)
    # Keep production raster acceptance separate from the compute fixture.
    if args.backend == "metal":
        if run.compile("scene_native_build", ["aiverse_macro_renderer_metal"]):
            run.tests("scene_native_ctest", ("macro_renderer_metal",), jobs=1)
        if run.compile("multiview_native_build", ["aiverse_macro_renderer_multiview_metal"]):
            run.tests("multiview_native_ctest", ("macro_renderer_multiview_metal",), jobs=1)
        if run.compile("materials_native_build", ["aiverse_macro_renderer_materials_metal"]):
            run.tests("materials_native_ctest", ("macro_renderer_materials_metal", "macro_renderer_materials_pooled_metal"), jobs=1)
            if args.gallery:
                run.tests("gallery_native_ctest", ("macro_renderer_gallery_metal",), jobs=1)
    elif args.backend == "vulkan":
        if run.compile("scene_native_build", ["aiverse_macro_renderer_vulkan"]):
            run.tests("scene_native_ctest", ("macro_renderer_vulkan",), jobs=1)
        if run.compile("materials_native_build", ["aiverse_macro_renderer_materials_vulkan"]):
            run.tests("materials_native_ctest", ("macro_renderer_materials_vulkan",), jobs=1)
            if args.gallery:
                run.tests("gallery_native_ctest", ("macro_renderer_gallery_vulkan",), jobs=1)
    if args.studio:
        if run.compile("studio_native_build", ["aiverse_studio", *filter(None, STUDIO.values())]):
            run.tests("studio_ctest", tuple(STUDIO))
    return run.finish()


if __name__ == "__main__":
    sys.exit(main())
