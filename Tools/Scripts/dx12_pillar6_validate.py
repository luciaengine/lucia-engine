#!/usr/bin/env python3
"""Windows Pillar 6 validation and Release Vulkan-vs-DX12 benchmark harness.

Optionally configures with -DRENDERING_BUILD_DX12=ON -DVCPKG_MANIFEST_FEATURES=dx12,
builds the DirectX 12 test targets and Player/Editor on Windows, runs the DX12
functional suites with gtest XML output, and executes paired GE_GFX_API=vulkan vs
GE_GFX_API=dx12 Release captures/timings when a Player binary and benchmark scene
are provided.
"""

from __future__ import annotations

import argparse
import json
import os
import platform
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any


def parse_gtest_xml(path: Path) -> dict[str, Any]:
    if not path.exists():
        return {"present": False, "path": str(path)}
    root = ET.parse(path).getroot()
    ran = int(root.attrib.get("tests", 0))
    disabled = int(root.attrib.get("disabled", 0))
    failures = int(root.attrib.get("failures", 0))
    errors = int(root.attrib.get("errors", 0))
    skipped = sum(1 for tc in root.iter("testcase") if tc.find("skipped") is not None)
    return {
        "present": True,
        "path": str(path),
        "declared": ran + disabled,
        "ran": ran,
        "disabled": disabled,
        "passed": ran - failures - errors - skipped,
        "skipped": skipped,
        "failures": failures,
        "errors": errors,
    }


def run_cmd(cmd: list[str], cwd: Path, env: dict[str, str] | None = None) -> int:
    print(f"+ {' '.join(cmd)}", flush=True)
    proc = subprocess.run(cmd, cwd=str(cwd), env=env, check=False)
    return proc.returncode


def build_targets(repo_root: Path, preset: str, config: str, jobs: int, targets: list[str]) -> int:
    cmd = ["cmake", "--build", "--preset", preset, "--config", config, "--target", *targets, "-j", str(jobs)]
    return run_cmd(cmd, cwd=repo_root)


def run_suite(build_dir: Path, config: str, suite: str, xml_dir: Path, extra_env: dict[str, str]) -> dict[str, Any]:
    exe_name = f"{suite}.exe" if os.name == "nt" else suite
    exe = build_dir / "bin" / config / "Tests" / exe_name
    if not exe.exists():
        return {"suite": suite, "exitCode": -1, "error": f"missing executable: {exe}"}
    xml_path = xml_dir / f"{suite}.xml"
    env = os.environ.copy()
    env.update(extra_env)
    rc = run_cmd([str(exe), f"--gtest_output=xml:{xml_path.as_posix()}"], cwd=build_dir, env=env)
    summary = parse_gtest_xml(xml_path)
    summary["suite"] = suite
    summary["exitCode"] = rc
    return summary


def run_paired_benchmark(
    build_dir: Path,
    config: str,
    scene: str,
    frames: int,
    out_dir: Path,
) -> dict[str, Any]:
    exe_name = "Player.exe" if os.name == "nt" else "Player"
    player = build_dir / "bin" / config / exe_name
    if not player.exists():
        return {"ran": False, "reason": f"Player executable not found: {player}"}

    results: dict[str, Any] = {"ran": True, "scene": scene, "frames": frames, "arms": {}}
    for api in ("vulkan", "dx12"):
        arm_dir = out_dir / f"bench-{api}"
        arm_dir.mkdir(parents=True, exist_ok=True)
        metrics_json = arm_dir / "metrics.json"
        env = os.environ.copy()
        env["GE_GFX_API"] = api
        env["GE_DX12_DRED"] = "1"
        cmd = [
            str(player),
            "--project",
            scene,
            "--max-frames",
            str(frames),
            "--benchmark-json",
            metrics_json.as_posix(),
        ]
        rc = run_cmd(cmd, cwd=arm_dir, env=env)
        arm_data: dict[str, Any] = {"exitCode": rc, "metricsPath": str(metrics_json)}
        if metrics_json.exists():
            arm_data["metrics"] = json.loads(metrics_json.read_text(encoding="utf-8"))
        results["arms"][api] = arm_data
    return results


def write_markdown_report(report: dict[str, Any], out_path: Path) -> None:
    lines = [
        "# DirectX 12 Pillar 6 Validation Report",
        "",
        f"- Platform: `{report['platform']}`",
        f"- Preset: `{report['preset']}`",
        f"- Config: `{report['config']}`",
        "",
        "## Functional Test Suites",
        "",
        "| Suite | Declared | Ran | Passed | Skipped | Disabled | Failed | Errors | Exit |",
        "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    for s in report.get("suites", []):
        if s.get("present"):
            lines.append(
                f"| `{s['suite']}` | {s['declared']} | {s['ran']} | {s['passed']} | "
                f"{s['skipped']} | {s['disabled']} | {s['failures']} | {s['errors']} | {s['exitCode']} |"
            )
        else:
            lines.append(f"| `{s['suite']}` | - | - | - | - | - | - | - | {s['exitCode']} |")

    bench = report.get("benchmark")
    if bench:
        lines.extend(["", "## Paired Vulkan vs DX12 Benchmark", ""])
        if not bench.get("ran"):
            lines.append(f"Skipped: {bench.get('reason', 'unknown')}")
        else:
            for api, arm in bench.get("arms", {}).items():
                lines.append(f"- `{api}`: exit={arm['exitCode']} metrics=`{arm['metricsPath']}`")
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Run DX12 Pillar 6 validation and Vulkan-vs-DX12 comparison.")
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--preset", default="ninja-x64-local")
    parser.add_argument("--config", default="DebugFast")
    parser.add_argument("--bench-config", default="Release")
    parser.add_argument("--jobs", type=int, default=12)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--scene", default="", help="Optional isolated project path for paired Player benchmark.")
    parser.add_argument("--frames", type=int, default=300)
    parser.add_argument("--configure", action="store_true",
                        help="Configure the preset with -DRENDERING_BUILD_DX12=ON -DVCPKG_MANIFEST_FEATURES=dx12.")
    parser.add_argument("--skip-build", action="store_true")
    parser.add_argument("--enable-dred", action="store_true")
    args = parser.parse_args()

    if platform.system() != "Windows":
        print("Notice: running DX12 Pillar 6 harness outside Windows executes portable checks only.")

    repo_root: Path = args.repo_root.resolve()
    build_dir = repo_root / "build" / args.preset
    out_dir: Path = args.output_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    if args.configure:
        cfg_cmd = [
            "cmake",
            "--preset",
            args.preset,
            "-DBUILD_TESTING=ON",
            "-DRENDERING_BUILD_DX12=ON",
            "-DVCPKG_MANIFEST_FEATURES=dx12",
        ]
        rc = run_cmd(cfg_cmd, cwd=repo_root)
        if rc != 0:
            print(f"Configure failed with exit code {rc}", file=sys.stderr)
            return rc

    suites = ["DX12BackendTests", "RayTracingPipelineAndUpscalerTests", "EngineRenderServicesTests"]
    if not args.skip_build:
        rc = build_targets(repo_root, args.preset, args.config, args.jobs, suites)
        if rc != 0:
            print(f"Build failed with exit code {rc}", file=sys.stderr)
            return rc

    extra_env: dict[str, str] = {}
    if platform.system() == "Windows":
        extra_env["GE_GFX_API"] = "dx12"
    if args.enable_dred:
        extra_env["GE_DX12_DRED"] = "1"

    suite_results = [run_suite(build_dir, args.config, s, out_dir, extra_env) for s in suites]
    report: dict[str, Any] = {
        "platform": platform.platform(),
        "preset": args.preset,
        "config": args.config,
        "suites": suite_results,
    }

    if args.scene:
        if not args.skip_build:
            rc = build_targets(repo_root, args.preset, args.bench_config, args.jobs, ["Player"])
            if rc != 0:
                print(f"Release Player build failed with exit code {rc}", file=sys.stderr)
                return rc
        report["benchmark"] = run_paired_benchmark(build_dir, args.bench_config, args.scene, args.frames, out_dir)

    json_path = out_dir / "dx12-pillar6-report.json"
    md_path = out_dir / "dx12-pillar6-report.md"
    json_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    write_markdown_report(report, md_path)

    failed = any(s.get("exitCode", 1) != 0 or s.get("failures", 0) > 0 or s.get("errors", 0) > 0 for s in suite_results)
    print(f"Wrote {json_path} and {md_path}")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
