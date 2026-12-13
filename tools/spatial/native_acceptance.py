#!/usr/bin/env python3
"""Focused SPATIUM native acceptance. No skipped required test is a PASS.

Use a dedicated external build directory. This does not merge or replace the
mandatory merged-tree run-tests.sh --quick gate. Metal needs a real Mac GPU
and a built Studio bundle (or explicitly reduced --without-studio scope).
"""
import argparse
import datetime
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ["budgeted_buckets","candidate_mask","caverns","clip","dense_buckets","grid","migration","morton_bvh","morton_maintenance","performance_router","quantized_bvh","temporal_visibility","terrain_selection","terraweave","water_bvh","wide_bvh","morton_snapshot","morton_delta","morton_measured_route","legacy_clip_envelope","morton_batch_workload","morton_batch_trial_budget","device_background_budget","metal_icb_instance_rows","metal_icb_roster","metal_icb_reservations","metal_frame_cost","presentation_work_budget","ddgi_cell_range"]
CPU = {f"spatium_{n}": f"aiverse_spatium_{n}_tests" for n in FIXTURES}
CPU["spatium_morton_snapshot_policy"] = CPU.pop("spatium_morton_snapshot")
CPU.update({
    "spatium_base": "aiverse_spatium_base_tests",
    "spatium_collision": "aiverse_spatium_collision_tests",
    "spatium_gpu_contract": "aiverse_spatium_gpu_contract",
    "aiverse_tests": "aiverse_tests",
    "library_action_bots": "aiverse_library_action_bots_tests",
    "library_navmesh": "aiverse_library_navmesh_tests",
    "aiverse_replica_tests": "aiverse_replica_tests",
    "ecs_scene_streaming_cells_test": "aiverse_ecs_scene_streaming_cells_test",
    "spectrafx_functional_volume": "aiverse_spectrafx_functional_volume_test",
    "lighting_gi_gpu_bvh_validator": "aiverse_lighting_gi_gpu_bvh_validator_test",
    "lighting_gi_gpu_bvh_validation": "aiverse_lighting_gi_gpu_bvh_validation_test",
    "lumaweave_hybrid_ao_gpu_layout": "aiverse_lumaweave_hybrid_ao_gpu_layout_test",
    "editor_scene_picking": "aiverse_editor_scene_picking_tests",
    "markup_session": "aiverse_markup_session_tests",
})
STUDIO = {
    "studio_model_picking": "aiverse_studio_model_picking_tests",
    "studio_visual_picking": "aiverse_studio_visual_picking_tests",
}
METAL = {
    "spatium_gpu_metal": "aiverse_spatium_gpu_metal",
    "strata_metal_spatium_parity": "aiverse_strata_metal_parity",
    "strata_metal_spatium_icb_probe": "aiverse_strata_metal_parity",
    **{f"strata_metal_spatium_pbr_{n}": "aiverse_strata_metal_raster_parity"
       for n in ("probe", "multi", "batched", "mixed_generic", "cost")},
}
VULKAN = {
    "spatium_gpu_vulkan": "aiverse_spatium_gpu_vulkan",
    "spatium_gpu_gles": "aiverse_spatium_gpu_gles",
    "strata_vulkan_compile": "aiverse_strata_vulkan_kernel_tests",
    "strata_vulkan_spatium_owner": "aiverse_strata_vulkan_kernel_tests",
    "strata_vulkan_spatium_calibration": "aiverse_strata_vulkan_kernel_tests",
}
PERF = {"spatium_performance_bench": "aiverse_spatium_performance_bench"}

def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args], text=True).strip()

def checked_junit(path, required):
    rows = list(ET.parse(path).getroot().iter("testcase"))
    names = [row.get("name") for row in rows]
    if len(names) != len(set(names)) or set(names) != set(required):
        raise RuntimeError(f"JUnit test set mismatch: missing={sorted(set(required)-set(names))}")
    for row in rows:
        if row.find("skipped") is not None or row.find("failure") is not None or row.find("error") is not None:
            raise RuntimeError("required test did not pass: " + str(row.get("name")))
        if row.get("status", "run") not in ("run", "passed"):
            raise RuntimeError("unexpected test status: " + str(row.attrib))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build_dir", type=Path)
    parser.add_argument("--mode", choices=("cpu", "metal", "vulkan"), default="metal" if platform.system()=="Darwin" else "cpu")
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--studio-web-dist", type=Path)
    parser.add_argument("--without-studio", action="store_true", help="explicit reduced scope; no Studio picking claim")
    parser.add_argument("--no-benchmark", action="store_true", help="explicit reduced scope; no CPU performance evidence")
    parser.add_argument("--main-ref", help="probe integration using git merge-tree without altering checkout")
    parser.add_argument("--require-sha", help="refuse if checked out SHA differs")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.mode == "metal" and platform.system() != "Darwin":
        parser.error("Metal requires macOS")
    if args.mode == "vulkan" and platform.system() != "Linux":
        parser.error("this Vulkan/GLES gate requires Linux")
    build = args.build_dir.expanduser().resolve()
    if platform.system() == "Darwin":
        volume_env = os.environ.get("BUILD_VOLUME")
        if not volume_env:
            parser.error("set BUILD_VOLUME to the mounted Mac build volume")
        volume = Path(volume_env).resolve()
        if not volume.is_dir() or not volume.is_mount() or volume not in build.parents:
            parser.error("Mac build directory must be on the mounted BUILD_VOLUME ")
    head = git("rev-parse", "HEAD")
    if args.require_sha and head != git("rev-parse", args.require_sha):
        parser.error("HEAD differs from required SHA")
    if git("status", "--porcelain"):
        parser.error("use an exact clean checkout")
    build.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    report = build / "spatium-reports" / f"{head[:12]}-{stamp}-{os.getpid()}"
    report.mkdir(parents=True)
    result = {"sha": head, "mode": args.mode, "host": platform.platform(),
              "machine": platform.machine(), "jobs": args.jobs,
              "studio": not args.without_studio, "benchmark": not args.no_benchmark,
              "status": "incomplete", "stages": {}}
    def save():
        (report / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    def run(label, command):
        command = [str(x) for x in command]
        result["stages"][label] = {"command": command, "status": "running"}
        save()
        print(f"\n== {label} == {' '.join(command)}", flush=True)
        with (report / f"{label}.log").open("w") as log:
            proc = subprocess.Popen(command, cwd=ROOT, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, text=True, errors="replace")
            for line in proc.stdout:
                print(line, end="", flush=True)
                log.write(line)
            rc = proc.wait()
        result["stages"][label].update(status="pass" if rc==0 else "fail", exit_code=rc)
        save()
        if rc:
            raise RuntimeError(f"{label} exited {rc}")
    def test_group(label, test_map):
        regex = "^(" + "|".join(re.escape(n) for n in sorted(test_map)) + ")$"
        # Inventory without executing tests. CTest exit zero is insufficient
        # when only some requested names were registered.
        inventory = subprocess.check_output(
            ["ctest", "--test-dir", str(build), "-C", "Release", "-N", "-R", regex, "--show-only=json-v1"],
            cwd=ROOT, text=True)
        (report / f"{label}-inventory.json").write_text(inventory)
        registered = {t["name"] for t in json.loads(inventory)["tests"]}
        if registered != set(test_map):
            raise RuntimeError(f"{label}: missing required CTests: {sorted(set(test_map)-registered)}")
        run(label+"-build", ["cmake", "--build", build, "--config", "Release",
                            "--parallel", args.jobs, "--target", *sorted(set(test_map.values()))])
        junit = report / f"{label}.xml"
        run(label, ["ctest", "--test-dir", build, "-C", "Release", "--no-tests=error",
                    "-R", regex, "--output-on-failure", "-V", "--output-junit", junit])
        checked_junit(junit, test_map)
        result["stages"][label]["verified_test_count"] = len(test_map)
        save()
    try:
        # Catalog check is read-only. A stale catalog requires generate + commit
        # before rerunning, not a dirty-worktree acceptance receipt.
        run("inventory", [sys.executable, ROOT/"tools/spatial/audit_queries.py", "--json"])
        run("legacy-includes", [sys.executable, ROOT/"tools/spatial/audit_queries.py", "--check-legacy-includes"])
        run("catalog-check", [sys.executable, ROOT/"tools/skills/catalog.py", "check"])
        run("catalog-list", [sys.executable, ROOT/"tools/skills/catalog.py", "list"])
        if args.main_ref:
            main_sha = git("rev-parse", args.main_ref)
            result["main_sha"] = main_sha
            result["merge_base"] = git("merge-base", head, main_sha)
            result["main_branch_counts"] = git("rev-list", "--left-right", "--count", f"{main_sha}...{head}")
            save()
            # An ancestor needs no synthetic merge. This also supports Git
            # versions predating merge-tree --write-tree (Git 2.38).
            if result["merge_base"] == main_sha:
                run("merge-probe", ["git", "merge-base", "--is-ancestor", main_sha, head])
                result["stages"]["merge-probe"]["method"] = "main_is_ancestor"
                save()
            elif result["merge_base"] == head:
                run("merge-probe", ["git", "merge-base", "--is-ancestor", head, main_sha])
                result["stages"]["merge-probe"]["method"] = "head_is_ancestor"
                save()
            else:
                # Divergent histories require the real merge machinery.
                # Never substitute the legacy informational merge-tree output.
                run("merge-probe", ["git", "merge-tree", "--write-tree", head, main_sha])
        config = ["cmake", "-S", ROOT, "-B", build, "-DCMAKE_BUILD_TYPE=Release",
                  "-DAIVERSE_BUILD_TESTS=ON", "-DAIVERSE_BUILD_TOOLS=ON",
                  "-DAIVERSE_BUILD_STUDIO_HTML5="+("OFF" if args.without_studio else "ON")]
        if not args.without_studio and args.studio_web_dist:
            config.append("-DAIVERSE_STUDIO_WEB_DIST="+str(args.studio_web_dist.resolve()))
        if args.mode == "metal":
            config += ["-D"+name+"=ON" for name in (
                "AIVERSE_STRATA_METAL_GPU_TESTS", "AIVERSE_SPATIUM_METAL_GPU_TESTS",
                "AIVERSE_SPATIUM_METAL_ICB_PROBE_TESTS", "AIVERSE_SPATIUM_METAL_PBR_PROBE_TESTS",
                "AIVERSE_SPATIUM_METAL_PBR_COST_TESTS")]
        elif args.mode == "vulkan":
            config += ["-D"+name+"=ON" for name in (
                "AIVERSE_VULKAN", "AIVERSE_SPATIUM_VULKAN_OWNER_TESTS", "AIVERSE_SPATIUM_VULKAN_CALIBRATION_TESTS")]
        run("configure", config)
        test_group("cpu", CPU if args.without_studio else {**CPU, **STUDIO})
        if args.mode == "metal":
            test_group("metal", METAL)
        elif args.mode == "vulkan":
            test_group("vulkan", VULKAN)
        if not args.no_benchmark:
            test_group("benchmark", PERF)
        if git("rev-parse", "HEAD") != head or git("status", "--porcelain"):
            raise RuntimeError("source changed during acceptance")
        result["status"] = "passed_focused_scope"
        result["merged_tree_quick_gate"] = "not_run"
        save()
        print(f"PASS focused SPATIUM {args.mode} scope | {head} | {report}")
        return 0
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError, ET.ParseError) as exc:
        result["status"] = "failed"
        result["error"] = str(exc)
        save()
        print(f"FAIL SPATIUM | {exc} | {report}", file=sys.stderr)
        return 1

if __name__ == "__main__":
    sys.exit(main())
