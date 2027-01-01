#!/usr/bin/env python3
"""Unit tests for candidate_playtest_guard.py (stdlib unittest)."""

import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import candidate_playtest_guard as cpg  # noqa: E402


class CandidatePlaytestGuardTests(unittest.TestCase):
    def _write_dir(self, root: Path, files: dict) -> Path:
        root.mkdir(parents=True, exist_ok=True)
        for rel, content in files.items():
            dst = root / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_text(content, encoding="utf-8")
        return root

    def _clean_temporal_sequence(self) -> dict:
        return {
            "sequenceName": "smoke",
            "frames": [
                {"frameIndex": 0, "meanLuminance": 0.40, "motionEnergy": 0.05},
                {"frameIndex": 1, "meanLuminance": 0.41, "motionEnergy": 0.06},
                {"frameIndex": 2, "meanLuminance": 0.42, "motionEnergy": 0.05},
            ],
        }

    def test_stage_does_not_mutate_active_pointer_and_verifies_sha256(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = self._write_dir(tmp_path / "build_a", {"app.bin": "alpha", "cfg/game.json": "{}"})
            store = cpg.CandidateStore(tmp_path / "store")

            manifest = store.stage_candidate(src, {"label": "baseline"})
            digest = manifest["artifactDigest"]

            self.assertIsNone(store.read_active_pointer())
            ok, problems = store.verify_manifest(digest)
            self.assertTrue(ok, problems)

            # Tampering is caught immediately.
            (store.candidate_dir(digest) / "app.bin").write_text("corrupted", encoding="utf-8")
            ok_after, problems_after = store.verify_manifest(digest)
            self.assertFalse(ok_after)
            self.assertTrue(any("sha256 mismatch" in p for p in problems_after))

    def test_evaluate_promote_reject_bad_and_rollback(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            store = cpg.CandidateStore(tmp_path / "store")

            src_a = self._write_dir(tmp_path / "a", {"game.bin": "v1", "scene.json": '{"sky":1}'})
            src_b = self._write_dir(tmp_path / "b", {"game.bin": "v2", "scene.json": '{"sky":2}'})
            src_bad = self._write_dir(tmp_path / "bad", {"game.bin": "v3"})

            d_a = store.stage_candidate(src_a)["artifactDigest"]
            d_b = store.stage_candidate(src_b)["artifactDigest"]
            d_bad = store.stage_candidate(src_bad)["artifactDigest"]

            dec_a = cpg.evaluate_candidate(
                store,
                d_a,
                {"artifactDigest": d_a, "exitCode": 0, "errorCount": 0, "medianFrameMs": 14.5, "p95FrameMs": 16.2},
                temporal_sequence=self._clean_temporal_sequence(),
            )
            self.assertTrue(dec_a["promoted"], dec_a["reasons"])
            store.promote_candidate(d_a, dec_a)
            self.assertEqual(store.read_active_pointer()["activeDigest"], d_a)

            # Failing candidate (perf regression + runtime error) is refused.
            dec_bad = cpg.evaluate_candidate(
                store,
                d_bad,
                {"artifactDigest": d_bad, "exitCode": 0, "errorCount": 2, "medianFrameMs": 22.0, "p95FrameMs": 30.0},
                temporal_sequence=self._clean_temporal_sequence(),
            )
            self.assertFalse(dec_bad["promoted"])
            with self.assertRaises(cpg.GuardError):
                store.promote_candidate(d_bad, dec_bad)
            self.assertEqual(store.read_active_pointer()["activeDigest"], d_a)

            # Passing candidate v2 promotes, then O(1) rollback restores v1.
            dec_b = cpg.evaluate_candidate(
                store,
                d_b,
                {"artifactDigest": d_b, "exitCode": 0, "errorCount": 0, "medianFrameMs": 13.8, "p95FrameMs": 15.9},
                temporal_sequence=self._clean_temporal_sequence(),
            )
            self.assertTrue(dec_b["promoted"])
            store.promote_candidate(d_b, dec_b)
            self.assertEqual(store.read_active_pointer()["activeDigest"], d_b)
            self.assertEqual(store.read_active_pointer()["previousDigest"], d_a)

            ab = cpg.compare_candidates(
                store,
                d_a,
                d_b,
                dict(medianFrameMs=14.5, p95FrameMs=16.2, p99FrameMs=17.5, maxFrameMs=21, errorCount=0),
                dict(medianFrameMs=13.8, p95FrameMs=15.9, p99FrameMs=19, maxFrameMs=30, errorCount=0),
            )
            self.assertEqual(ab["changedFiles"]["modified"], ["game.bin", "scene.json"])
            self.assertAlmostEqual(ab["metricDeltas"]["medianFrameMsDelta"], -0.7, places=4)
            self.assertEqual(ab["metricDeltas"]["p99FrameMsDelta"], 1.5)
            self.assertEqual(ab["metricDeltas"]["maxFrameMsDelta"], 9)

            rolled = store.rollback_active()
            self.assertEqual(rolled["activeDigest"], d_a)
            self.assertEqual(rolled["rolledBackFrom"], d_b)

    def test_direct_reports_reject_mismatched_nonfinite_and_nonpositive_values(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = cpg.CandidateStore(root / "store")
            digest = store.stage_candidate(self._write_dir(root / "build", {"game": "bytes"}))["artifactDigest"]
            passing = dict(artifactDigest=digest, exitCode=0, errorCount=0, medianFrameMs=7.0, p95FrameMs=8.0)
            for change in (dict(artifactDigest="different"), dict(artifactDigest=None), dict(errorCount=-1),
                           dict(exitCode=False), dict(p95FrameMs=float("nan")), dict(medianFrameMs=0),
                           dict(p95FrameMs=1), dict(medianFrameMs="-7"), dict(temporalQaPassed="false")):
                with self.subTest(change=change):
                    decision = cpg.evaluate_candidate(store, digest, dict(passing, **change))
                    self.assertFalse(decision["promoted"])
            with self.assertRaises(cpg.GuardError):
                store.candidate_dir("../escape")

    def test_recheck_file_set_and_current_generation_before_promotion(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = cpg.CandidateStore(root / "store")
            a, b = [store.stage_candidate(self._write_dir(root / k, {"game": k}))["artifactDigest"]
                    for k in ("a", "b")]

            def decision(key):
                return cpg.evaluate_candidate(store, key, dict(artifactDigest=key, exitCode=0, errorCount=0,
                                                               medianFrameMs=7, p95FrameMs=9))

            old = decision(a)
            store.promote_candidate(b, decision(b))
            with self.assertRaises(cpg.GuardError):
                store.promote_candidate(a, old)
            fresh = decision(a)
            (store.candidate_dir(a) / "extra.script").write_bytes(b"changed")
            with self.assertRaises(cpg.GuardError):
                store.promote_candidate(a, fresh)
            self.assertEqual(store.read_active_pointer()["activeDigest"], b)

    def test_tail_budgets_require_ordered_summary_times_in_api_and_cli(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = cpg.CandidateStore(root / "store")
            digest = store.stage_candidate(self._write_dir(root / "build", {"game": "fixture"}))["artifactDigest"]
            report = dict(artifactDigest=digest, exitCode=0, errorCount=0, medianFrameMs=7, p95FrameMs=8)
            self.assertTrue(cpg.evaluate_candidate(store, digest, report)["promoted"])
            self.assertFalse(cpg.evaluate_candidate(store, digest, report, budget_p99_ms=10)["promoted"])
            self.assertFalse(cpg.evaluate_candidate(store, digest, report, budget_max_ms=11)["promoted"])
            report.update(p99FrameMs=10, maxFrameMs=11)
            limits = dict(budget_p99_ms=10, budget_max_ms=11)
            self.assertTrue(cpg.evaluate_candidate(store, digest, report, **limits)["promoted"])
            for change in (dict(p99FrameMs=7), dict(maxFrameMs=9), dict(p99FrameMs=True),
                           dict(maxFrameMs=float("nan")), dict(maxFrameMs=12)):
                with self.subTest(change=change):
                    decision = cpg.evaluate_candidate(store, digest, dict(report, **change), **limits)
                    self.assertFalse(decision["promoted"])
                    json.dumps(decision, allow_nan=False)
                    with self.assertRaises(cpg.GuardError):
                        store.promote_candidate(digest, decision)
            for bad in (dict(budget_p99_ms=0), dict(budget_max_ms=float("inf"))):
                with self.assertRaises(cpg.GuardError):
                    cpg.evaluate_candidate(store, digest, report, **bad)
            path = root / "report.json"
            path.write_text(json.dumps(report))
            args = ["--store", str(store.root_dir), "evaluate", "--digest", digest, "--report", str(path)]
            with redirect_stdout(io.StringIO()):
                self.assertEqual(cpg.main(args + ["--budget-p99-ms", "9"]), 1)
                self.assertEqual(cpg.main(args + ["--budget-max-ms", "10"]), 1)
                self.assertEqual(cpg.main(args + ["--budget-p99-ms", "10", "--budget-max-ms", "11"]), 0)

    def test_temporal_qa_failure_blocks_promotion(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            store = cpg.CandidateStore(tmp_path / "store")
            d = store.stage_candidate(self._write_dir(tmp_path / "c", {"x": "1"}))["artifactDigest"]
            flicker_seq = {
                "sequenceName": "flicker",
                "frames": [
                    {"frameIndex": 0, "meanLuminance": 0.40, "motionEnergy": 0.05},
                    {"frameIndex": 1, "meanLuminance": 0.90, "motionEnergy": 0.05},
                    {"frameIndex": 2, "meanLuminance": 0.40, "motionEnergy": 0.05},
                ],
            }
            dec = cpg.evaluate_candidate(
                store,
                d,
                {"artifactDigest": d, "exitCode": 0, "errorCount": 0, "medianFrameMs": 12.0, "p95FrameMs": 14.0},
                temporal_sequence=flicker_seq,
            )
            self.assertFalse(dec["promoted"])
            self.assertTrue(any("temporal QA failed" in r for r in dec["reasons"]))


if __name__ == "__main__":
    unittest.main()
