#!/usr/bin/env python3
"""Honest 4-axis, lane-stratified generation evaluation harness.

Strictly reports four unblended axes separately:
  1. engineering           (build pass, crash-free, manifest integrity, zero errors)
  2. explicit_requirements (pinned IntentRecord criteria satisfied / total)
  3. real_device_perf      (median/p95 frame ms, optional p99 and single-frame limits)
  4. blind_preference      (blind A/B human/reviewer win rate)

Forbids collapsing these axes into a single blended/weighted score so strong
metrics on one axis cannot hide regressions on another.
"""

import argparse
import json
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

try:
    from . import candidate_playtest_guard as cpg
except ImportError:
    import candidate_playtest_guard as cpg


VALID_LANES = ("composed_capabilities", "hybrid", "novel_code")
REQUIRED_AXES = ("engineering", "explicit_requirements", "real_device_perf", "blind_preference")
FORBIDDEN_BLENDED_KEYS = frozenset(
    {
        "blended_score",
        "blendedScore",
        "combined_weight",
        "combinedWeight",
        "composite_score",
        "compositeScore",
        "overall_score",
        "overallScore",
        "axis_weights",
        "axisWeights",
    }
)


def _reject_blended_scoring(obj: Any, location: str = "root") -> None:
    if isinstance(obj, dict):
        for key, value in obj.items():
            if key in FORBIDDEN_BLENDED_KEYS:
                raise ValueError(
                    f"Forbidden blended scoring field '{key}' at {location}: "
                    "the 4 evaluation axes MUST be reported independently."
                )
            _reject_blended_scoring(value, f"{location}.{key}")
    elif isinstance(obj, list):
        for idx, item in enumerate(obj):
            _reject_blended_scoring(item, f"{location}[{idx}]")


def _legacy_number(value):
    """Existing median and p95 reports and thresholds also accept numeric strings."""
    return float(value) if isinstance(value, str) else value


def _performance_axis(runs, budgets):
    samples = []
    for run in runs:
        timings = run["real_device_perf"].copy()
        for key in ("medianFrameMs", "p95FrameMs"):
            timings[key] = _legacy_number(timings.get(key))
        samples.append(cpg.frame_times(timings, budgets))
    axis = {"passed": True}
    for metric, budget_key in cpg.FRAME_BUDGETS.items():
        if budget_key not in budgets:
            continue
        budget = budgets[budget_key]
        values = [sample[metric] for sample in samples]
        worst = max(values)
        axis[budget_key] = budget
        axis["worst" + metric[0].upper() + metric[1:]] = round(worst, 4)
        if worst > budget:
            axis["passed"] = False
        if metric == "medianFrameMs":
            axis["avgMedianFrameMs"] = round(sum(values) / len(values), 4)
    return axis


def evaluate_runs(config: Dict[str, Any]) -> Dict[str, Any]:
    """Aggregates evaluation runs into 4 unblended axes stratified by lane."""
    _reject_blended_scoring(config)

    runs = config.get("runs")
    if not isinstance(runs, list) or len(runs) == 0:
        raise ValueError("Evaluation config requires a non-empty 'runs' list.")

    thresholds = config.get("thresholds", {})
    for key in ("budgetP99Ms", "budgetMaxMs"):
        if key in thresholds and thresholds[key] is None:
            raise ValueError(f"Omit {key} or provide a finite positive limit.")
    budgets = cpg.frame_budgets(
        _legacy_number(thresholds.get("budgetMedianMs", 16.67)),
        _legacy_number(thresholds.get("budgetP95Ms", 20.0)),
        thresholds.get("budgetP99Ms"), thresholds.get("budgetMaxMs"),
    )
    min_req_rate = float(thresholds.get("minRequirementRate", 1.0))
    min_blind_win_rate = float(thresholds.get("minBlindWinRate", 0.5))

    by_lane: Dict[str, List[Dict[str, Any]]] = {lane: [] for lane in VALID_LANES}
    for run in runs:
        if not isinstance(run, dict):
            raise ValueError("Each run entry must be an object.")
        lane = run.get("lane")
        if lane not in VALID_LANES:
            raise ValueError(f"Invalid lane '{lane}'. Expected one of {VALID_LANES}.")
        for axis in REQUIRED_AXES:
            if axis not in run or not isinstance(run[axis], dict):
                raise ValueError(f"Run '{run.get('id', '?')}' is missing axis object '{axis}'.")
        by_lane[lane].append(run)

    lane_reports: Dict[str, Any] = {}
    for lane in VALID_LANES:
        lane_runs = by_lane[lane]
        if not lane_runs:
            lane_reports[lane] = {"runCount": 0, "axes": None}
            continue

        n = len(lane_runs)
        eng_build_ok = sum(1 for r in lane_runs if r["engineering"].get("buildPassed"))
        eng_crash_free = sum(1 for r in lane_runs if r["engineering"].get("crashFree"))
        eng_manifest_ok = sum(1 for r in lane_runs if r["engineering"].get("manifestOk"))
        eng_zero_err = sum(1 for r in lane_runs if int(r["engineering"].get("errorCount", 1)) == 0)
        eng_passed = (eng_build_ok == n and eng_crash_free == n and eng_manifest_ok == n and eng_zero_err == n)

        req_satisfied = sum(int(r["explicit_requirements"].get("satisfied", 0)) for r in lane_runs)
        req_total = sum(int(r["explicit_requirements"].get("total", 0)) for r in lane_runs)
        req_rate = (req_satisfied / req_total) if req_total > 0 else 0.0
        req_passed = req_total > 0 and req_rate >= min_req_rate

        wins = sum(int(r["blind_preference"].get("wins", 0)) for r in lane_runs)
        comparisons = sum(int(r["blind_preference"].get("comparisons", 0)) for r in lane_runs)
        win_rate = (wins / comparisons) if comparisons > 0 else None
        blind_passed = (win_rate >= min_blind_win_rate) if win_rate is not None else False

        lane_reports[lane] = {
            "runCount": n,
            "axes": {
                "engineering": {
                    "passed": eng_passed,
                    "buildPassRate": round(eng_build_ok / n, 4),
                    "crashFreeRate": round(eng_crash_free / n, 4),
                    "manifestIntegrityRate": round(eng_manifest_ok / n, 4),
                    "zeroErrorRate": round(eng_zero_err / n, 4),
                },
                "explicit_requirements": {
                    "passed": req_passed,
                    "satisfied": req_satisfied,
                    "total": req_total,
                    "satisfactionRate": round(req_rate, 4),
                },
                "real_device_perf": _performance_axis(lane_runs, budgets),
                "blind_preference": {
                    "passed": blind_passed,
                    "wins": wins,
                    "comparisons": comparisons,
                    "winRate": round(win_rate, 4) if win_rate is not None else None,
                    "minWinRate": min_blind_win_rate,
                },
            },
        }

    return {
        "schemaVersion": 1,
        "suiteName": str(config.get("suiteName", "unnamed")),
        "unblended": True,
        "lanes": lane_reports,
    }


def render_markdown_report(report: Dict[str, Any]) -> str:
    lines = [
        f"# Generation Evaluation Report — {report['suiteName']}",
        "",
        "Each axis is reported independently (no blended score).",
        "",
        "| Lane | Runs | Engineering | Explicit Req. | Real-Device Perf | Blind Preference |",
        "|---|---:|---|---|---|---|",
    ]
    for lane in VALID_LANES:
        entry = report["lanes"][lane]
        if entry["runCount"] == 0:
            lines.append(f"| `{lane}` | 0 | — | — | — | — |")
            continue
        ax = entry["axes"]
        eng = "PASS" if ax["engineering"]["passed"] else "FAIL"
        req = f"{'PASS' if ax['explicit_requirements']['passed'] else 'FAIL'} ({ax['explicit_requirements']['satisfied']}/{ax['explicit_requirements']['total']})"
        timings = ax["real_device_perf"]
        details = [f"med {timings['worstMedianFrameMs']} ms", f"p95 {timings['worstP95FrameMs']} ms"]
        for label in ("P99", "Max"):
            if f"budget{label}Ms" in timings:
                details.append(f"{label.lower()} {timings[f'worst{label}FrameMs']} / {timings[f'budget{label}Ms']} ms")
        perf = f"{'PASS' if timings['passed'] else 'FAIL'} ({', '.join(details)})"
        wr = ax["blind_preference"]["winRate"]
        wr_text = "n/a" if wr is None else f"{wr * 100:.1f}%"
        blind = f"{'PASS' if ax['blind_preference']['passed'] else 'FAIL'} ({wr_text})"
        lines.append(f"| `{lane}` | {entry['runCount']} | {eng} | {req} | {perf} | {blind} |")
    lines.append("")
    return "\n".join(lines)


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Honest 4-axis generation evaluation harness.")
    parser.add_argument("--input", required=True, help="Input JSON file containing evaluation runs.")
    parser.add_argument("--format", choices=("json", "markdown"), default="json")
    parser.add_argument("--output", default=None, help="Optional output file path.")
    args = parser.parse_args(argv)

    try:
        config = json.loads(Path(args.input).read_text(encoding="utf-8"))
        report = evaluate_runs(config)
    except (OSError, json.JSONDecodeError, ValueError, KeyError) as exc:
        sys.stderr.write(json.dumps({"error": str(exc)}, indent=2) + "\n")
        return 2

    text = json.dumps(report, indent=2) + "\n" if args.format == "json" else render_markdown_report(report)
    if args.output:
        out_path = Path(args.output)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)

    all_passed = all(
        all(entry["axes"][axis]["passed"] for axis in REQUIRED_AXES)
        for entry in report["lanes"].values()
        if entry["runCount"] > 0
    )
    return 0 if all_passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
