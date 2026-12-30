#!/usr/bin/env python3
"""Unit tests for candidate_playtest_guard.py (stdlib unittest)."""

import sys
import tempfile
import unittest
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
                {"exitCode": 0, "errorCount": 0, "medianFrameMs": 14.5, "p95FrameMs": 16.2},
                temporal_sequence=self._clean_temporal_sequence(),
            )
            self.assertTrue(dec_a["promoted"], dec_a["reasons"])
            store.promote_candidate(d_a, dec_a)
            self.assertEqual(store.read_active_pointer()["activeDigest"], d_a)

            # Failing candidate (perf regression + runtime error) is refused.
            dec_bad = cpg.evaluate_candidate(
                store,
                d_bad,
                {"exitCode": 0, "errorCount": 2, "medianFrameMs": 22.0, "p95FrameMs": 30.0},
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
                {"exitCode": 0, "errorCount": 0, "medianFrameMs": 13.8, "p95FrameMs": 15.9},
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
                {"medianFrameMs": 14.5, "p95FrameMs": 16.2, "errorCount": 0},
                {"medianFrameMs": 13.8, "p95FrameMs": 15.9, "errorCount": 0},
            )
            self.assertEqual(ab["changedFiles"]["modified"], ["game.bin", "scene.json"])
            self.assertAlmostEqual(ab["metricDeltas"]["medianFrameMsDelta"], -0.7, places=4)

            rolled = store.rollback_active()
            self.assertEqual(rolled["activeDigest"], d_a)
            self.assertEqual(rolled["rolledBackFrom"], d_b)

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
                {"exitCode": 0, "errorCount": 0, "medianFrameMs": 12.0, "p95FrameMs": 14.0},
                temporal_sequence=flicker_seq,
            )
            self.assertFalse(dec["promoted"])
            self.assertTrue(any("temporal QA failed" in r for r in dec["reasons"]))


if __name__ == "__main__":
    unittest.main()
