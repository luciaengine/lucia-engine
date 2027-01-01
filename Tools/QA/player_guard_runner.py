#!/usr/bin/env python3
"""One-command Player benchmark wrapper for candidate_playtest_guard and generation_eval.

Reads Lucia's real PlayerBenchmark JSON format:
  {
    "offscreen": bool,
    "warmupFrames": int,
    "timingFrames": int,
    "poses": [
      {
        "name": "...",
        "frameMs": [...],
        "cpuMs": [...],
        "waitMs": [...],
        "profiledFrames": [{"distinctGpuMs": float, "passes": [...]}]
      }
    ]
  }

Stages a candidate into an immutable CAS store, executes a Player command (or
ingests an existing benchmark JSON), evaluates frame budgets + error count +
optional temporal QA sequence, optionally promotes atomically, and optionally
emits an unblended 4-axis generation_eval report.
"""

import argparse
import json
import math
import subprocess
import tempfile
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence

try:
    import candidate_playtest_guard as cpg  # type: ignore
    import generation_eval as ge  # type: ignore
except ImportError:  # pragma: no cover
    from . import candidate_playtest_guard as cpg  # type: ignore
    from . import generation_eval as ge  # type: ignore


def _percentile(sorted_values: Sequence[float], pct: float) -> float:
    if not sorted_values:
        return float("inf")
    if len(sorted_values) == 1:
        return float(sorted_values[0])
    rank = (pct / 100.0) * (len(sorted_values) - 1)
    lo = int(math.floor(rank))
    hi = int(math.ceil(rank))
    frac = rank - lo
    return float(sorted_values[lo] * (1.0 - frac) + sorted_values[hi] * frac)


def _camera(pose):
    position = pose.get("position")
    if not isinstance(position, list) or len(position) != 3:
        raise ValueError("A camera trace needs all three coordinates.")
    values = position + [pose.get("yawDeg"), pose.get("pitchDeg")]
    if not all(cpg.valid_number(v) for v in values):
        raise ValueError("A camera trace contains an invalid pose.")
    return values


def _match_plan(payload, plan):
    poses = payload["poses"]
    if not isinstance(plan, dict) or not isinstance(plan.get("poses"), list) or len(plan["poses"]) != len(poses):
        raise ValueError("Pose count differs from the requested plan.")
    for key, default in (("timingFrames", 600), ("warmupFrames", 300), ("profiledFrames", 120), ("offscreen", False)):
        expected = plan.get(key, default)
        if type(payload.get(key)) is not type(default) or type(expected) is not type(default) or payload[key] != expected:
            raise ValueError(f"{key} differs from the requested plan.")
    monitors = plan.get("activeMonitors", [])
    if not isinstance(monitors, list) or any(not isinstance(m, str) or not m for m in monitors):
        raise ValueError("Malformed activeMonitors.")
    for index, (pose, expected) in enumerate(zip(poses, plan["poses"])):
        if not isinstance(expected, dict) or pose["name"] != expected.get("name", f"pose{index}") or _camera(pose) != _camera(expected):
            raise ValueError(f"Pose {index} differs from the requested plan.")
        for monitor in monitors:
            peaks = pose.get("monitorPeaks")
            if not isinstance(peaks, dict) or not cpg.valid_number(peaks.get(monitor), positive=True):
                raise ValueError(f"Pose {pose['name']} did not exercise {monitor}.")
    if "timingPath" in plan or "timingPath" in payload:
        for record in (payload, plan):
            path = record.get("timingPath")
            if (not isinstance(path, list) or len(path) != payload["timingFrames"] or len(poses) != 1
                    or any(not isinstance(frame, dict) for frame in path)):
                raise ValueError("Truncated or missing timing path.")
        if (list(map(_camera, plan["timingPath"])) != list(map(_camera, payload["timingPath"]))
                or _camera(payload.get("profiledPose", {})) != _camera(plan["timingPath"][-1])):
            raise ValueError("Camera trace differs from the requested plan.")


def parse_player_benchmark_json(payload: Dict[str, Any], expected_plan: Optional[dict] = None) -> Dict[str, Any]:
    """Gate on the worst view for each metric. Never drop a bad sample or pool a slow view away."""
    poses = payload.get("poses") if isinstance(payload, dict) else None
    if not isinstance(poses, list) or not poses:
        raise ValueError("Player benchmark JSON requires a non-empty poses array.")
    count = payload.get("timingFrames")
    if type(count) is not int or count < 2:
        raise ValueError("Require the Player's timingFrames count (at least two).")
    profiles = payload.get("profiledFrames")
    if "profiledFrames" in payload and (type(profiles) is not int or profiles <= 0):
        raise ValueError("Malformed profiledFrames count.")
    seen = set()
    views = []
    for pose in poses:
        name = pose.get("name") if isinstance(pose, dict) else None
        if not isinstance(name, str) or not name.strip() or name in seen:
            raise ValueError("Every pose needs a unique non-empty name.")
        seen.add(name)
        samples = pose.get("frameMs")
        if (not isinstance(samples, list) or len(samples) != count
                or not all(cpg.valid_number(value, positive=True) for value in samples)):
            raise ValueError(f"{name} needs exactly {count} positive, finite frameMs samples.")
        for key in ("cpuMs", "waitMs"):
            if key in pose or expected_plan is not None:
                series = pose.get(key)
                if (not isinstance(series, list) or len(series) != count
                        or not all(cpg.valid_number(value) and value >= 0 for value in series)):
                    raise ValueError(f"{name} has malformed or missing {key} samples.")
        times = sorted(samples)
        view = {"name": name, "medianFrameMs": _percentile(times, 50), "p95FrameMs": _percentile(times, 95),
                "p99FrameMs": _percentile(times, 99), "maxFrameMs": times[-1]}
        if profiles is not None or "profiledFrames" in pose:
            profiled = pose.get("profiledFrames")
            if not isinstance(profiled, list) or len(profiled) != profiles:
                raise ValueError(f"{name} has a missing or incomplete profile.")
            gpu = [frame.get("distinctGpuMs") if isinstance(frame, dict) else None for frame in profiled]
            if not all(cpg.valid_number(value) and value >= 0 for value in gpu):
                raise ValueError(f"{name} has an invalid GPU sample.")
            view["medianDistinctGpuMs"] = _percentile(sorted(gpu), 50)
        views.append(view)
    if expected_plan is not None:
        _match_plan(payload, expected_plan)
    result = {"poseCount": len(poses), "sampleCount": len(poses) * count, "poses": views}
    for key in ("medianFrameMs", "p95FrameMs", "p99FrameMs", "maxFrameMs", "medianDistinctGpuMs"):
        if key in views[0]:
            result[key] = max(view[key] for view in views)
    return result


def count_log_errors(log_text: str) -> int:
    """Counts [ERROR] / [FATAL] lines in Player stdout/stderr logs."""
    count = 0
    for line in log_text.splitlines():
        if "[ERROR]" in line or "[FATAL]" in line:
            count += 1
    return count


def _run_benchmark(command, source, staged, run_dir, plan_path, report):
    args = list(command)
    executable = Path(args.pop(0)).resolve(strict=True)
    if not executable.is_relative_to(source.resolve()):
        raise ValueError("The Player executable must belong to the supplied game folder.")
    player = staged / executable.relative_to(source.resolve())
    if not player.is_file():
        raise ValueError("The staged game does not contain this Player.")
    if "--benchmark" in args:
        index = args.index("--benchmark")
        if plan_path is not None or len(args) <= index + 1:
            raise ValueError("Provide the benchmark plan once.")
        plan_path = Path(args[index + 1])
        del args[index:index + 2]
    if "--benchmark-output" in args:
        index = args.index("--benchmark-output")
        if len(args) <= index + 1 or Path(args[index + 1]).resolve() != report.resolve():
            raise ValueError("Use --benchmark-json for the new benchmark result.")
        del args[index:index + 2]
    if not plan_path or report.exists() or report.is_symlink() or report.resolve().is_relative_to(staged.resolve()):
        raise ValueError("Supply a benchmark plan and a fresh output path outside the staged game.")
    if any(arg not in ("--start-unfocused", "--silent-audio") for arg in args):
        raise ValueError("Only --start-unfocused and --silent-audio may accompany the benchmark flags.")

    frozen = run_dir / "plan.json"
    frozen.write_bytes(Path(plan_path).read_bytes())
    plan = json.loads(frozen.read_bytes())
    raw = run_dir / "result.json"
    cmd = [str(player.resolve()), *args, "--benchmark", str(frozen), "--benchmark-output", str(raw)]
    result = subprocess.run(cmd, cwd=run_dir, capture_output=True, text=True, errors="replace", timeout=1800)
    log = (result.stdout or "") + "\n" + (result.stderr or "")
    (run_dir / "player.log").write_text(log, encoding="utf-8")
    if not raw.is_file() or raw.is_symlink():
        raise ValueError(f"No fresh benchmark output. See {run_dir / 'player.log'}.")
    data = json.loads(raw.read_bytes())
    if not isinstance(data, dict) or data.get("artifactDigest", staged.name) != staged.name:
        raise ValueError("Benchmark identified another build.")
    data.update(artifactDigest=staged.name, exitCode=result.returncode, errorCount=count_log_errors(log),
                runId=run_dir.name, planSha256=cpg._sha256_file(frozen), playerSha256=cpg._sha256_file(player))
    report.parent.mkdir(parents=True, exist_ok=True)
    with report.open("x", encoding="utf-8") as file:
        json.dump(data, file, allow_nan=False)
    return data, plan


def run_candidate_guard_pipeline(
    store_dir: Path,
    source_dir: Path,
    *,
    lane: str = "composed_capabilities",
    player_cmd: Optional[Sequence[str]] = None,
    benchmark_plan_path: Optional[Path] = None,
    benchmark_json_path: Optional[Path] = None,
    temporal_sequence_path: Optional[Path] = None,
    budget_median_ms: float = 16.67,
    budget_p95_ms: float = 20.0,
    promote: bool = False,
    metadata: Optional[Dict[str, Any]] = None,
    requirements_satisfied: int = 0,
    requirements_total: int = 0,
    blind_wins: int = 0,
    blind_comparisons: int = 0,
    suite_name: str = "player-guard",
) -> Dict[str, Any]:
    """Executes stage -> benchmark/run -> evaluate -> optional promote -> optional 4-axis report."""
    if benchmark_json_path is None:
        raise ValueError("Provide --benchmark-json pointing to the PlayerBenchmark output file.")
    store = cpg.CandidateStore(Path(store_dir))
    generation = store.generation()
    manifest = store.stage_candidate(Path(source_dir), metadata or {"lane": lane})
    digest = manifest["artifactDigest"]
    runs = store.root_dir / "runs"
    runs.mkdir(exist_ok=True, parents=True)
    run_dir = Path(tempfile.mkdtemp(dir=runs, prefix="benchmark-")).resolve()
    report = Path(benchmark_json_path)
    if player_cmd:
        bench_payload, plan = _run_benchmark(player_cmd, Path(source_dir), store.candidate_dir(digest),
                                             run_dir, benchmark_plan_path, report)
    else:
        bench_payload = json.loads(report.read_bytes())
        plan = json.loads(Path(benchmark_plan_path).read_bytes()) if benchmark_plan_path else None

    bench_metrics = parse_player_benchmark_json(bench_payload, plan)
    exit_code = bench_payload.get("exitCode", 0)
    error_count = bench_payload.get("errorCount", 0)
    if type(error_count) is not int or error_count < 0 or type(exit_code) is not int:
        raise ValueError("Expected integer process status and nonnegative error count.")
    playtest_report = {
        "artifactDigest": bench_payload.get("artifactDigest"),
        "exitCode": exit_code,
        "errorCount": error_count,
        "medianFrameMs": bench_metrics["medianFrameMs"],
        "p95FrameMs": bench_metrics["p95FrameMs"],
    }
    for key in ("passed", "temporalQaPassed"):
        if key in bench_payload:
            playtest_report[key] = bench_payload[key]

    temporal_seq = None
    if temporal_sequence_path is not None:
        temporal_seq = json.loads(Path(temporal_sequence_path).read_text(encoding="utf-8"))

    decision = cpg.evaluate_candidate(
        store,
        digest,
        playtest_report,
        budget_median_ms=budget_median_ms,
        budget_p95_ms=budget_p95_ms,
        temporal_sequence=temporal_seq,
    )

    if decision["baseGeneration"] != generation:
        decision["promoted"] = False
        decision["reasons"].append("The active game changed during the run.")
    for pose in bench_metrics["poses"]:
        if pose["medianFrameMs"] > budget_median_ms or pose["p95FrameMs"] > budget_p95_ms:
            decision["reasons"].append(f"Over budget at pose {pose['name']}.")
    decision["runId"] = run_dir.name
    decision["poses"] = bench_metrics["poses"]

    eval_config = {
        "suiteName": suite_name,
        "thresholds": {
            "budgetMedianMs": budget_median_ms,
            "budgetP95Ms": budget_p95_ms,
            "minRequirementRate": 1.0,
            "minBlindWinRate": 0.5,
        },
        "runs": [
            {
                "id": digest[:12],
                "lane": lane,
                "engineering": {
                    "buildPassed": exit_code == 0,
                    "crashFree": exit_code == 0,
                    "manifestOk": bool(decision["metrics"]["manifestOk"]),
                    "errorCount": error_count,
                },
                "explicit_requirements": {
                    "satisfied": requirements_satisfied,
                    "total": requirements_total,
                },
                "real_device_perf": {
                    "medianFrameMs": bench_metrics["medianFrameMs"],
                    "p95FrameMs": bench_metrics["p95FrameMs"],
                },
                "blind_preference": {
                    "wins": blind_wins,
                    "comparisons": blind_comparisons,
                },
            }
        ],
    }
    eval_report = ge.evaluate_runs(eval_config)

    cpg._atomic_write_json(run_dir / "evidence.json", {
        "artifactDigest": digest, "baseGeneration": generation, "plan": plan, "report": bench_payload,
        "temporalSequence": temporal_seq, "metadata": metadata or {}, "decision": decision,
    })
    pointer = None
    if promote and decision["promoted"]:
        if cpg.build_inventory(Path(source_dir)) != manifest["files"]:
            raise cpg.GuardError("The export changed during testing. The existing game stays active.")
        pointer = store.promote_candidate(digest, decision)

    return {
        "schemaVersion": 1,
        "artifactDigest": digest,
        "benchmarkMetrics": bench_metrics,
        "guardDecision": decision,
        "promotedPointer": pointer,
        "evalReport": eval_report,
        "evalMarkdown": ge.render_markdown_report(eval_report),
    }


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Run Player benchmark output through candidate_playtest_guard and generation_eval."
    )
    parser.add_argument("--store", required=True, help="Candidate store root directory.")
    parser.add_argument("--source", required=True, help="Candidate build directory to stage.")
    parser.add_argument("--lane", choices=ge.VALID_LANES, default="composed_capabilities")
    parser.add_argument("--benchmark-plan", help="Expected camera plan. Required to launch a new benchmark.")
    parser.add_argument("--benchmark-json", required=True, help="Path to PlayerBenchmark output JSON.")
    parser.add_argument("--temporal-sequence", default=None, help="Optional temporal_qa sequence JSON.")
    parser.add_argument("--player-cmd", nargs=argparse.REMAINDER, default=None, help="Optional Player command to run after '--player-cmd'.")
    parser.add_argument("--budget-median-ms", type=float, default=16.67)
    parser.add_argument("--budget-p95-ms", type=float, default=20.0)
    parser.add_argument("--promote", action="store_true", help="Promote candidate atomically when guard passes.")
    parser.add_argument("--requirements-satisfied", type=int, default=0)
    parser.add_argument("--requirements-total", type=int, default=0)
    parser.add_argument("--blind-wins", type=int, default=0)
    parser.add_argument("--blind-comparisons", type=int, default=0)
    parser.add_argument("--suite-name", default="player-guard")
    parser.add_argument("--eval-out", default=None, help="Optional output path for JSON eval summary.")
    parser.add_argument("--eval-md-out", default=None, help="Optional output path for Markdown eval table.")
    args = parser.parse_args(argv)

    try:
        result = run_candidate_guard_pipeline(
            Path(args.store),
            Path(args.source),
            lane=args.lane,
            player_cmd=args.player_cmd,
            benchmark_plan_path=Path(args.benchmark_plan) if args.benchmark_plan else None,
            benchmark_json_path=Path(args.benchmark_json),
            temporal_sequence_path=Path(args.temporal_sequence) if args.temporal_sequence else None,
            budget_median_ms=args.budget_median_ms,
            budget_p95_ms=args.budget_p95_ms,
            promote=args.promote,
            requirements_satisfied=args.requirements_satisfied,
            requirements_total=args.requirements_total,
            blind_wins=args.blind_wins,
            blind_comparisons=args.blind_comparisons,
            suite_name=args.suite_name,
        )
    except (OSError, ValueError, subprocess.TimeoutExpired) as exc:
        sys.stderr.write(json.dumps({"error": str(exc)}, indent=2) + "\n")
        return 2

    if args.eval_out:
        out_path = Path(args.eval_out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(result["evalReport"], indent=2) + "\n", encoding="utf-8")
    if args.eval_md_out:
        md_path = Path(args.eval_md_out)
        md_path.parent.mkdir(parents=True, exist_ok=True)
        md_path.write_text(result["evalMarkdown"], encoding="utf-8")

    sys.stdout.write(json.dumps(result["guardDecision"], indent=2) + "\n")
    return 0 if result["guardDecision"]["promoted"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
