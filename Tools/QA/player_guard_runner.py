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


def parse_player_benchmark_json(payload: Dict[str, Any]) -> Dict[str, Any]:
    """Aggregates Lucia PlayerBenchmark JSON output into guard metrics."""
    poses = payload.get("poses")
    if not isinstance(poses, list) or not poses:
        raise ValueError("Player benchmark JSON requires a non-empty 'poses' array.")

    all_frame_ms: List[float] = []
    all_distinct_gpu_ms: List[float] = []
    for pose in poses:
        if not isinstance(pose, dict):
            continue
        for sample in pose.get("frameMs", []):
            if isinstance(sample, (int, float)) and not isinstance(sample, bool) and math.isfinite(sample):
                all_frame_ms.append(float(sample))
        for pframe in pose.get("profiledFrames", []):
            if isinstance(pframe, dict):
                gpu_ms = pframe.get("distinctGpuMs")
                if isinstance(gpu_ms, (int, float)) and not isinstance(gpu_ms, bool) and math.isfinite(gpu_ms):
                    all_distinct_gpu_ms.append(float(gpu_ms))

    if not all_frame_ms:
        raise ValueError("Player benchmark JSON contained no finite frameMs samples.")

    all_frame_ms.sort()
    result: Dict[str, Any] = {
        "poseCount": len(poses),
        "sampleCount": len(all_frame_ms),
        "medianFrameMs": round(_percentile(all_frame_ms, 50.0), 4),
        "p95FrameMs": round(_percentile(all_frame_ms, 95.0), 4),
        "maxFrameMs": round(all_frame_ms[-1], 4),
    }
    if all_distinct_gpu_ms:
        all_distinct_gpu_ms.sort()
        result["medianDistinctGpuMs"] = round(_percentile(all_distinct_gpu_ms, 50.0), 4)
    return result


def count_log_errors(log_text: str) -> int:
    """Counts [ERROR] / [FATAL] lines in Player stdout/stderr logs."""
    count = 0
    for line in log_text.splitlines():
        if "[ERROR]" in line or "[FATAL]" in line:
            count += 1
    return count


def run_candidate_guard_pipeline(
    store_dir: Path,
    source_dir: Path,
    *,
    lane: str = "composed_capabilities",
    player_cmd: Optional[Sequence[str]] = None,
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
    store = cpg.CandidateStore(Path(store_dir))
    manifest = store.stage_candidate(Path(source_dir), metadata or {"lane": lane})
    digest = manifest["artifactDigest"]

    exit_code = 0
    error_count = 0
    combined_log = ""
    if player_cmd:
        proc = subprocess.run(
            list(player_cmd),
            capture_output=True,
            text=True,
            check=False,
        )
        exit_code = proc.returncode
        combined_log = (proc.stdout or "") + "\n" + (proc.stderr or "")
        error_count = count_log_errors(combined_log)

    if benchmark_json_path is None:
        raise ValueError("Provide --benchmark-json pointing to the PlayerBenchmark output file.")

    bench_payload = json.loads(Path(benchmark_json_path).read_text(encoding="utf-8"))
    bench_metrics = parse_player_benchmark_json(bench_payload)

    playtest_report: Dict[str, Any] = {
        "exitCode": exit_code,
        "errorCount": error_count,
        "medianFrameMs": bench_metrics["medianFrameMs"],
        "p95FrameMs": bench_metrics["p95FrameMs"],
    }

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

    pointer = None
    if promote and decision["promoted"]:
        pointer = store.promote_candidate(digest, decision)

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
    except (OSError, json.JSONDecodeError, ValueError, cpg.GuardError) as exc:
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
