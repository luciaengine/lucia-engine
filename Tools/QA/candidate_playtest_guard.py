#!/usr/bin/env python3
"""Isolated candidate staging, automated playtest guard, A/B compare, and rollback.

Python 3.9+ standard library only. Stages candidate build artifacts into an
immutable content-addressed store (CAS) with per-file SHA-256 verification so
failed agent or build turns never overwrite the active playable stage.
"""

import argparse
import hashlib
import json
import os
import shutil
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

try:
    import temporal_qa  # type: ignore
except ImportError:  # pragma: no cover - fallback when imported as Tools.QA.candidate_playtest_guard
    from . import temporal_qa  # type: ignore


MANIFEST_FILENAME = "manifest.json"
ACTIVE_POINTER_FILENAME = "active_pointer.json"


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
    tmp_path = path.with_suffix(path.suffix + ".tmp")
    tmp_path.write_text(json.dumps(payload, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    os.replace(tmp_path, path)


class CandidateStore:
    """Content-addressed candidate store with atomic active pointer and O(1) rollback."""

    def __init__(self, root_dir: Path) -> None:
        self.root_dir = Path(root_dir)
        self.candidates_dir = self.root_dir / "candidates"
        self.pointer_path = self.root_dir / ACTIVE_POINTER_FILENAME

    def candidate_dir(self, digest: str) -> Path:
        return self.candidates_dir / digest

    def stage_candidate(
        self,
        source_dir: Path,
        metadata: Optional[Dict[str, Any]] = None,
    ) -> Dict[str, Any]:
        source_dir = Path(source_dir)
        if not source_dir.is_dir():
            raise GuardError(f"Source directory does not exist: {source_dir}")

        files: Dict[str, Dict[str, Any]] = {}
        for item in sorted(source_dir.rglob("*")):
            if not item.is_file():
                continue
            rel = item.relative_to(source_dir).as_posix()
            if rel == MANIFEST_FILENAME:
                continue
            files[rel] = {
                "sha256": _sha256_file(item),
                "size": item.stat().st_size,
            }

        artifact_digest = _compute_artifact_digest(files)
        target_dir = self.candidate_dir(artifact_digest)
        manifest_path = target_dir / MANIFEST_FILENAME

        manifest: Dict[str, Any] = {
            "schemaVersion": 1,
            "artifactDigest": artifact_digest,
            "files": files,
            "metadata": metadata or {},
        }

        if not target_dir.exists():
            staging_tmp = self.candidates_dir / f".staging-{artifact_digest}"
            if staging_tmp.exists():
                shutil.rmtree(staging_tmp)
            staging_tmp.mkdir(parents=True, exist_ok=True)
            for rel in files:
                src = source_dir / rel
                dst = staging_tmp / rel
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, dst)
            _atomic_write_json(staging_tmp / MANIFEST_FILENAME, manifest)
            os.replace(staging_tmp, target_dir)
        elif not manifest_path.exists():
            _atomic_write_json(manifest_path, manifest)

        return manifest

    def load_manifest(self, digest: str) -> Dict[str, Any]:
        manifest_path = self.candidate_dir(digest) / MANIFEST_FILENAME
        if not manifest_path.is_file():
            raise GuardError(f"Candidate manifest not found for digest: {digest}")
        return json.loads(manifest_path.read_text(encoding="utf-8"))

    def verify_manifest(self, digest: str) -> Tuple[bool, List[str]]:
        target_dir = self.candidate_dir(digest)
        manifest_path = target_dir / MANIFEST_FILENAME
        if not manifest_path.is_file():
            return False, [f"missing manifest for candidate {digest}"]

        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        files = manifest.get("files", {})
        problems: List[str] = []

        if not isinstance(files, dict):
            return False, ["manifest files field must be an object"]

        for rel, meta in sorted(files.items()):
            file_path = target_dir / rel
            if not file_path.is_file():
                problems.append(f"missing file: {rel}")
                continue
            actual_sha = _sha256_file(file_path)
            if actual_sha != meta.get("sha256"):
                problems.append(f"sha256 mismatch: {rel}")
            if file_path.stat().st_size != meta.get("size"):
                problems.append(f"size mismatch: {rel}")

        recomputed = _compute_artifact_digest(files)
        if recomputed != manifest.get("artifactDigest") or recomputed != digest:
            problems.append("artifactDigest mismatch against file table")

        return len(problems) == 0, problems

    def read_active_pointer(self) -> Optional[Dict[str, Any]]:
        if not self.pointer_path.is_file():
            return None
        return json.loads(self.pointer_path.read_text(encoding="utf-8"))

    def promote_candidate(
        self,
        digest: str,
        guard_decision: Dict[str, Any],
    ) -> Dict[str, Any]:
        if not guard_decision.get("promoted", False):
            reasons = ", ".join(guard_decision.get("reasons", [])) or "guard did not pass"
            raise GuardError(f"Refused to promote candidate {digest}: {reasons}")
        if guard_decision.get("artifactDigest") != digest:
            raise GuardError("Guard decision artifactDigest does not match target digest")

        ok, problems = self.verify_manifest(digest)
        if not ok:
            raise GuardError(f"Refused to promote corrupted candidate {digest}: {'; '.join(problems)}")

        current = self.read_active_pointer()
        previous_digest = current["activeDigest"] if current else None
        history = list(current.get("history", [])) if current else []
        if previous_digest is not None:
            history.append(previous_digest)

        pointer = {
            "schemaVersion": 1,
            "activeDigest": digest,
            "previousDigest": previous_digest,
            "history": history,
            "lastGuardDecision": guard_decision,
        }
        _atomic_write_json(self.pointer_path, pointer)
        return pointer

    def rollback_active(self) -> Dict[str, Any]:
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
    temporal_sequence: Optional[Dict[str, Any]] = None,
    temporal_thresholds: Optional[Dict[str, float]] = None,
) -> Dict[str, Any]:
    """Evaluates a staged candidate against integrity, stability, perf, and temporal QA gates."""
    reasons: List[str] = []

    manifest_ok, manifest_problems = store.verify_manifest(digest)
    if not manifest_ok:
        reasons.extend(manifest_problems)

    exit_code = int(playtest_report.get("exitCode", -1))
    error_count = int(playtest_report.get("errorCount", 0))
    median_frame_ms = float(playtest_report.get("medianFrameMs", float("inf")))
    p95_frame_ms = float(playtest_report.get("p95FrameMs", float("inf")))

    if exit_code != 0:
        reasons.append(f"non-zero exitCode: {exit_code}")
    if error_count > 0:
        reasons.append(f"runtime errors detected: {error_count}")
    if median_frame_ms > budget_median_ms:
        reasons.append(f"medianFrameMs {median_frame_ms:.2f} exceeds budget {budget_median_ms:.2f}")
    if p95_frame_ms > budget_p95_ms:
        reasons.append(f"p95FrameMs {p95_frame_ms:.2f} exceeds budget {budget_p95_ms:.2f}")

    temporal_report: Optional[Dict[str, Any]] = None
    if temporal_sequence is not None:
        temporal_report = temporal_qa.analyze_sequence(temporal_sequence, temporal_thresholds)
        if not temporal_report["passed"]:
            total = temporal_report["summary"]["totalFindings"]
            reasons.append(f"temporal QA failed with {total} finding(s)")
    elif "temporalQaPassed" in playtest_report and not bool(playtest_report["temporalQaPassed"]):
        reasons.append("temporalQaPassed is false")

    return {
        "schemaVersion": 1,
        "artifactDigest": digest,
        "promoted": len(reasons) == 0,
        "reasons": reasons,
        "metrics": {
            "manifestOk": manifest_ok,
            "exitCode": exit_code,
            "errorCount": error_count,
            "medianFrameMs": median_frame_ms,
            "p95FrameMs": p95_frame_ms,
            "budgetMedianMs": budget_median_ms,
            "budgetP95Ms": budget_p95_ms,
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
        if "medianFrameMs" in baseline_report and "medianFrameMs" in candidate_report:
            deltas["medianFrameMsDelta"] = round(
                float(candidate_report["medianFrameMs"]) - float(baseline_report["medianFrameMs"]), 4
            )
        if "p95FrameMs" in baseline_report and "p95FrameMs" in candidate_report:
            deltas["p95FrameMsDelta"] = round(
                float(candidate_report["p95FrameMs"]) - float(baseline_report["p95FrameMs"]), 4
            )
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
    p_eval.add_argument("--budget-median-ms", type=float, default=16.67)
    p_eval.add_argument("--budget-p95-ms", type=float, default=20.0)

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
