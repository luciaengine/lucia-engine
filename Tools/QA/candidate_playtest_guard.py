#!/usr/bin/env python3
"""Isolated candidate staging, automated playtest guard, A/B compare, and rollback.

Python 3.9+ standard library only. Stages candidate build artifacts into an
immutable content-addressed store (CAS) with per-file SHA-256 verification so
failed agent or build turns never overwrite the active playable stage.
"""

import argparse
import hashlib
import json
import math
import os
import shutil
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

try:
    import temporal_qa  # type: ignore
except ImportError:  # pragma: no cover - fallback when imported as Tools.QA.candidate_playtest_guard
    from . import temporal_qa  # type: ignore


MANIFEST_FILENAME = "manifest.json"
ACTIVE_POINTER_FILENAME = "active_pointer.json"
FRAME_BUDGETS = {
    "medianFrameMs": "budgetMedianMs",
    "p95FrameMs": "budgetP95Ms",
    "p99FrameMs": "budgetP99Ms",
    "maxFrameMs": "budgetMaxMs",
}


class GuardError(ValueError):
    """Raised when candidate staging, verification, or promotion fails validation."""


def _sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        while True:
            chunk = handle.read(65536)
            if not chunk:
                break
            digest.update(chunk)
    return digest.hexdigest()


def _compute_artifact_digest(files: Dict[str, Dict[str, Any]]) -> str:
    hasher = hashlib.sha256()
    for rel_path in sorted(files.keys()):
        meta = files[rel_path]
        hasher.update(rel_path.encode("utf-8"))
        hasher.update(b"\0")
        hasher.update(meta["sha256"].encode("ascii"))
        hasher.update(b"\0")
        hasher.update(str(meta["size"]).encode("ascii"))
        hasher.update(b"\n")
    return hasher.hexdigest()


def _atomic_write_json(path: Path, payload: Dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    data = json.dumps(payload, indent=2, sort_keys=True, allow_nan=False) + "\n"
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False, mode="w", encoding="utf-8") as file:
        temporary = Path(file.name)
        file.write(data)
    try:
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


@contextmanager
def _pointer_lock(root: Path):
    # Serialize the generation check with the replace, including rollback.
    root.mkdir(exist_ok=True, parents=True)
    with (root / ".active.lock").open("a+b") as lock:
        if os.name == "nt":
            import msvcrt
            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_LOCK, 1)
        else:
            import fcntl
            fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def build_inventory(root: Path, *, staged: bool = False) -> Dict[str, Dict[str, Any]]:
    if root.is_symlink() or not root.is_dir():
        raise GuardError(f"Expected a build folder at {root}")
    files = {}
    for item in sorted(root.rglob("*")):
        rel = item.relative_to(root).as_posix()
        if item.is_symlink():
            raise GuardError(f"Build contains an unsupported symbolic link: {rel}")
        if item.is_dir():
            continue
        if not item.is_file():
            raise GuardError(f"Expected a regular file: {rel}")
        if rel == MANIFEST_FILENAME:
            if staged:
                continue
            raise GuardError(f"The store reserves {rel}. Stage the enclosing build folder.")
        files[rel] = {"sha256": _sha256_file(item), "size": item.stat().st_size}
    if not files:
        raise GuardError("Cannot verify an empty build.")
    return files


def valid_number(value: object, *, positive: bool = False) -> bool:
    if type(value) not in (int, float):
        return False
    try:
        return math.isfinite(value) and (not positive or value > 0)
    except OverflowError:
        return False


def add_frame_budget_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--budget-median-ms", type=float, default=16.67)
    parser.add_argument("--budget-p95-ms", type=float, default=20.0)
    parser.add_argument("--budget-p99-ms", type=float, help="Optional p99 frame time limit in ms.")
    parser.add_argument("--budget-max-ms", type=float, help="Optional single-frame time limit in ms.")


def frame_budgets(median, p95, p99, maximum):
    budgets = {"budgetMedianMs": median, "budgetP95Ms": p95}
    if p99 is not None:
        budgets["budgetP99Ms"] = p99
    if maximum is not None:
        budgets["budgetMaxMs"] = maximum
    for key, limit in budgets.items():
        if not valid_number(limit, positive=True):
            raise GuardError(f"{key} must be finite and positive.")
    return budgets


def frame_times(report, budgets):
    """Validate the requested times in percentile order before combining runs."""
    times = {}
    previous = None
    for metric, key in FRAME_BUDGETS.items():
        if key not in budgets:
            continue
        value = report.get(metric)
        if not valid_number(value, positive=True):
            raise GuardError(f"{metric} must be finite and positive.")
        if previous and value < times[previous]:
            raise GuardError(f"{metric} cannot be below {previous}.")
        times[metric] = value
        previous = metric
    return times


class CandidateStore:
    """Content-addressed candidate store with atomic active pointer and O(1) rollback."""

    def __init__(self, root_dir: Path) -> None:
        self.root_dir = Path(root_dir)
        self.candidates_dir = self.root_dir / "candidates"
        self.pointer_path = self.root_dir / ACTIVE_POINTER_FILENAME

    def candidate_dir(self, digest: str) -> Path:
        if not isinstance(digest, str) or len(digest) != 64 or any(c not in "0123456789abcdef" for c in digest):
            raise GuardError("Expected a candidate SHA-256 digest.")
        return self.candidates_dir / digest

    def stage_candidate(
        self,
        source_dir: Path,
        metadata: Optional[Dict[str, Any]] = None,
    ) -> Dict[str, Any]:
        source_dir = Path(source_dir)
        if self.root_dir.resolve().is_relative_to(source_dir.resolve()):
            raise GuardError("Keep the candidate store outside the source build.")
        files = build_inventory(source_dir)
        artifact_digest = _compute_artifact_digest(files)
        target_dir = self.candidate_dir(artifact_digest)

        manifest: Dict[str, Any] = {
            "schemaVersion": 1,
            "artifactDigest": artifact_digest,
            "files": files,
            "metadata": metadata or {},
        }

        if not target_dir.exists():
            self.candidates_dir.mkdir(exist_ok=True, parents=True)
            with tempfile.TemporaryDirectory(dir=self.candidates_dir, prefix=".staging-") as scratch:
                staging_tmp = Path(scratch) / "build"
                for rel in files:
                    dst = staging_tmp / rel
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(source_dir / rel, dst)
                if build_inventory(staging_tmp) != files:
                    raise GuardError("Build changed while staging. Retry after the export finishes.")
                _atomic_write_json(staging_tmp / MANIFEST_FILENAME, manifest)
                try:
                    staging_tmp.rename(target_dir)
                    return manifest
                except OSError:
                    if not target_dir.exists():
                        raise
        # Another run may have staged the same bytes. Never repair a changed build
        # by issuing a new manifest over what is now in the store.
        ok, problems = self.verify_manifest(artifact_digest)
        if not ok:
            raise GuardError("; ".join(problems))
        return self.load_manifest(artifact_digest)

    def load_manifest(self, digest: str) -> Dict[str, Any]:
        manifest_path = self.candidate_dir(digest) / MANIFEST_FILENAME
        if manifest_path.is_symlink() or manifest_path.parent.is_symlink() or not manifest_path.is_file():
            raise GuardError(f"Candidate manifest not found for digest: {digest}")
        return json.loads(manifest_path.read_text(encoding="utf-8"))

    def verify_manifest(self, digest: str) -> Tuple[bool, List[str]]:
        try:
            manifest = self.load_manifest(digest)
            if not isinstance(manifest, dict) or not isinstance(manifest.get("files"), dict):
                return False, ["malformed candidate manifest"]
            files = manifest["files"]
            actual = build_inventory(self.candidate_dir(digest), staged=True)
        except (ValueError, OSError) as exc:
            return False, [str(exc)]
        problems = []
        for rel in sorted(files.keys() - actual.keys()):
            problems.append(f"missing file: {rel}")
        for rel in sorted(actual.keys() - files.keys()):
            problems.append(f"unexpected file: {rel}")
        for rel in sorted(files.keys() & actual.keys()):
            if files[rel] != actual[rel]:
                problems.append(f"size or sha256 mismatch: {rel}")
        if _compute_artifact_digest(actual) != digest or manifest.get("artifactDigest") != digest:
            problems.append("artifactDigest mismatch against staged files")
        return not problems, problems

    def generation(self) -> int:
        return (self.read_active_pointer() or {}).get("generation", 0)

    def read_active_pointer(self) -> Optional[Dict[str, Any]]:
        if not self.pointer_path.is_file():
            return None
        return json.loads(self.pointer_path.read_text(encoding="utf-8"))

    def promote_candidate(
        self,
        digest: str,
        guard_decision: Dict[str, Any],
    ) -> Dict[str, Any]:
        with _pointer_lock(self.root_dir):
            return self._promote(digest, guard_decision)

    def _promote(self, digest: str, guard_decision: Dict[str, Any]) -> Dict[str, Any]:
        if guard_decision.get("promoted") is not True:
            reasons = ", ".join(guard_decision.get("reasons", [])) or "guard did not pass"
            raise GuardError(f"Refused to promote candidate {digest}: {reasons}")
        if guard_decision.get("artifactDigest") != digest:
            raise GuardError("Guard decision artifactDigest does not match target digest")

        generation = self.generation()
        if guard_decision.get("baseGeneration") != generation:
            raise GuardError("The active game changed after testing began. Retest against the current version.")
        ok, problems = self.verify_manifest(digest)
        if not ok:
            raise GuardError(f"Refused to promote corrupted candidate {digest}: {'; '.join(problems)}")

        current = self.read_active_pointer()
        previous_digest = current["activeDigest"] if current else None
        history = list(current.get("history", [])) if current else []
        if previous_digest == digest:
            return current
        if previous_digest is not None:
            history.append(previous_digest)

        pointer = {
            "schemaVersion": 1,
            "generation": generation + 1,
            "activeDigest": digest,
            "previousDigest": previous_digest,
            "history": history,
            "lastGuardDecision": guard_decision,
        }
        _atomic_write_json(self.pointer_path, pointer)
        return pointer

    def rollback_active(self) -> Dict[str, Any]:
        with _pointer_lock(self.root_dir):
            return self._rollback()

    def _rollback(self) -> Dict[str, Any]:
        current = self.read_active_pointer()
        if not current:
            raise GuardError("Cannot rollback: no active pointer exists")
        previous_digest = current.get("previousDigest")
        if not previous_digest:
            raise GuardError("Cannot rollback: no previousDigest recorded")

        ok, problems = self.verify_manifest(previous_digest)
        if not ok:
            raise GuardError(
                f"Cannot rollback to {previous_digest}: integrity failed ({'; '.join(problems)})"
            )

        history = list(current.get("history", []))
        if history and history[-1] == previous_digest:
            history.pop()
        new_previous = history[-1] if history else None

        pointer = {
            "schemaVersion": 1,
            "generation": current.get("generation", 0) + 1,
            "activeDigest": previous_digest,
            "previousDigest": new_previous,
            "rolledBackFrom": current.get("activeDigest"),
            "history": history,
        }
        _atomic_write_json(self.pointer_path, pointer)
        return pointer


def evaluate_candidate(
    store: CandidateStore,
    digest: str,
    playtest_report: Dict[str, Any],
    *,
    budget_median_ms: float = 16.67,
    budget_p95_ms: float = 20.0,
    budget_p99_ms: Optional[float] = None,
    budget_max_ms: Optional[float] = None,
    pose_metrics: Optional[List[Dict[str, Any]]] = None,
    temporal_sequence: Optional[Dict[str, Any]] = None,
    temporal_thresholds: Optional[Dict[str, float]] = None,
) -> Dict[str, Any]:
    """Evaluates a staged candidate against integrity, stability, perf, and temporal QA gates."""
    reasons: List[str] = []
    budgets = frame_budgets(budget_median_ms, budget_p95_ms, budget_p99_ms, budget_max_ms)

    base_generation = store.generation()
    manifest_ok, manifest_problems = store.verify_manifest(digest)
    if not manifest_ok:
        reasons.extend(manifest_problems)

    if not isinstance(playtest_report, dict):
        raise GuardError("A playtest report must be an object.")
    if playtest_report.get("artifactDigest") != digest:
        reasons.append("Report does not identify this exact staged build.")
    if "passed" in playtest_report and playtest_report["passed"] is not True:
        reasons.append("The playtest failed.")
    exit_code = playtest_report.get("exitCode")
    error_count = playtest_report.get("errorCount")
    if type(exit_code) is not int or exit_code != 0:
        reasons.append(f"invalid or non-zero exitCode: {exit_code}")
    if type(error_count) is not int or error_count != 0:
        reasons.append(f"invalid runtime error count or runtime errors detected: {error_count}")

    try:
        times = frame_times(playtest_report, budgets)
    except GuardError as exc:
        reasons.append(str(exc))
        times = {metric: None for metric, key in FRAME_BUDGETS.items() if key in budgets}
    else:
        for metric, value in times.items():
            limit = budgets[FRAME_BUDGETS[metric]]
            if value <= limit:
                continue
            # The runner supplies worst-view aggregates and the individual offending frames.
            failed = [pose for pose in pose_metrics or () if pose[metric] > limit]
            if not failed:
                reasons.append(f"{metric} {value} ms exceeds budget {limit} ms.")
            for pose in failed:
                reasons.append(
                    f"Pose {pose['name']} {metric} {pose[metric]} ms exceeds {limit} ms "
                    f"(worst frame {pose['maxFrameMs']} ms at index {pose['maxFrameIndex']})."
                )

    temporal_report: Optional[Dict[str, Any]] = None
    if temporal_sequence is not None:
        temporal_report = temporal_qa.analyze_sequence(temporal_sequence, temporal_thresholds)
        if not temporal_report["passed"]:
            total = temporal_report["summary"]["totalFindings"]
            reasons.append(f"temporal QA failed with {total} finding(s)")
    if "temporalQaPassed" in playtest_report and playtest_report["temporalQaPassed"] is not True:
        reasons.append("temporalQaPassed is false")

    return {
        "schemaVersion": 1,
        "artifactDigest": digest,
        "baseGeneration": base_generation,
        "promoted": len(reasons) == 0,
        "reasons": reasons,
        "metrics": {
            "manifestOk": manifest_ok,
            "exitCode": exit_code,
            "errorCount": error_count,
            **times,
            **budgets,
            "temporalQaPassed": temporal_report["passed"] if temporal_report is not None else playtest_report.get("temporalQaPassed"),
        },
        "temporalQaReport": temporal_report,
    }


def compare_candidates(
    store: CandidateStore,
    baseline_digest: str,
    candidate_digest: str,
    baseline_report: Optional[Dict[str, Any]] = None,
    candidate_report: Optional[Dict[str, Any]] = None,
) -> Dict[str, Any]:
    """Produces a structured A/B comparison between two staged candidates."""
    base_manifest = store.load_manifest(baseline_digest)
    cand_manifest = store.load_manifest(candidate_digest)

    base_files = base_manifest.get("files", {})
    cand_files = cand_manifest.get("files", {})

    added = sorted(set(cand_files) - set(base_files))
    removed = sorted(set(base_files) - set(cand_files))
    modified = sorted(
        path for path in (set(base_files) & set(cand_files))
        if base_files[path].get("sha256") != cand_files[path].get("sha256")
    )

    deltas: Dict[str, Any] = {}
    if baseline_report is not None and candidate_report is not None:
        for metric in FRAME_BUDGETS:
            if metric in baseline_report and metric in candidate_report:
                deltas[metric + "Delta"] = round(float(candidate_report[metric]) - float(baseline_report[metric]), 4)
        if "errorCount" in baseline_report and "errorCount" in candidate_report:
            deltas["errorCountDelta"] = int(candidate_report["errorCount"]) - int(baseline_report["errorCount"])
        if "temporalQaPassed" in baseline_report or "temporalQaPassed" in candidate_report:
            deltas["baselineTemporalQaPassed"] = baseline_report.get("temporalQaPassed")
            deltas["candidateTemporalQaPassed"] = candidate_report.get("temporalQaPassed")

    return {
        "schemaVersion": 1,
        "baselineDigest": baseline_digest,
        "candidateDigest": candidate_digest,
        "changedFiles": {
            "added": added,
            "removed": removed,
            "modified": modified,
        },
        "metricDeltas": deltas,
    }


def _load_json(path: str) -> Dict[str, Any]:
    return json.loads(Path(path).read_text(encoding="utf-8"))


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Isolated candidate staging, playtest guard, and rollback tool.")
    parser.add_argument("--store", required=True, help="Root directory for the candidate store.")
    sub = parser.add_subparsers(dest="command", required=True)

    p_stage = sub.add_parser("stage", help="Stage a directory into the immutable CAS.")
    p_stage.add_argument("--source", required=True)
    p_stage.add_argument("--metadata", default=None)

    p_eval = sub.add_parser("evaluate", help="Evaluate a staged candidate against guard gates.")
    p_eval.add_argument("--digest", required=True)
    p_eval.add_argument("--report", required=True)
    p_eval.add_argument("--temporal-sequence", default=None)
    add_frame_budget_args(p_eval)

    p_promote = sub.add_parser("promote", help="Promote a passing candidate atomically.")
    p_promote.add_argument("--digest", required=True)
    p_promote.add_argument("--decision", required=True)

    sub.add_parser("rollback", help="Rollback active pointer to the previous candidate.")

    p_compare = sub.add_parser("compare", help="Compare two staged candidates A/B.")
    p_compare.add_argument("--baseline", required=True)
    p_compare.add_argument("--candidate", required=True)
    p_compare.add_argument("--baseline-report", default=None)
    p_compare.add_argument("--candidate-report", default=None)

    args = parser.parse_args(argv)
    store = CandidateStore(Path(args.store))

    try:
        if args.command == "stage":
            meta = _load_json(args.metadata) if args.metadata else {}
            result = store.stage_candidate(Path(args.source), meta)
        elif args.command == "evaluate":
            seq = _load_json(args.temporal_sequence) if args.temporal_sequence else None
            result = evaluate_candidate(
                store,
                args.digest,
                _load_json(args.report),
                budget_median_ms=args.budget_median_ms,
                budget_p95_ms=args.budget_p95_ms,
                budget_p99_ms=args.budget_p99_ms,
                budget_max_ms=args.budget_max_ms,
                temporal_sequence=seq,
            )
            sys.stdout.write(json.dumps(result, indent=2) + "\n")
            return 0 if result["promoted"] else 1
        elif args.command == "promote":
            result = store.promote_candidate(args.digest, _load_json(args.decision))
        elif args.command == "rollback":
            result = store.rollback_active()
        elif args.command == "compare":
            base_r = _load_json(args.baseline_report) if args.baseline_report else None
            cand_r = _load_json(args.candidate_report) if args.candidate_report else None
            result = compare_candidates(store, args.baseline, args.candidate, base_r, cand_r)
        else:
            raise GuardError(f"Unknown command: {args.command}")
    except (OSError, json.JSONDecodeError, GuardError, temporal_qa.ValidationError) as exc:
        sys.stderr.write(json.dumps({"error": str(exc)}, indent=2) + "\n")
        return 2

    sys.stdout.write(json.dumps(result, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
