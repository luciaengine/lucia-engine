#!/usr/bin/env python3
"""Unit tests for player_guard_runner.py (stdlib unittest)."""

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import candidate_playtest_guard as cpg  # noqa: E402
import player_guard_runner as pgr  # noqa: E402


class PlayerGuardRunnerTests(unittest.TestCase):
    def _sample_benchmark(self, frame_ms_list) -> dict:
        return {
            "offscreen": True,
            "warmupFrames": 10,
            "timingFrames": len(frame_ms_list),
            "profiledFrames": 1,
            "poses": [
                {
                    "name": "overview",
                    "position": [0.0, 2.0, -5.0],
                    "yawDeg": 0.0,
                    "pitchDeg": -10.0,
                    "frameMs": frame_ms_list,
                    "cpuMs": [x * 0.5 for x in frame_ms_list],
                    "waitMs": [x * 0.1 for x in frame_ms_list],
                    "profiledFrames": [{"distinctGpuMs": 9.5, "passes": []}],
                }
            ],
        }

    def test_parses_real_player_benchmark_schema(self) -> None:
        metrics = pgr.parse_player_benchmark_json(
            self._sample_benchmark([10.0, 12.0, 14.0, 16.0, 18.0])
        )
        self.assertEqual(metrics["poseCount"], 1)
        self.assertEqual(metrics["sampleCount"], 5)
        self.assertAlmostEqual(metrics["medianFrameMs"], 14.0, places=3)
        self.assertAlmostEqual(metrics["p95FrameMs"], 17.6, places=3)
        self.assertAlmostEqual(metrics["medianDistinctGpuMs"], 9.5, places=3)

    def test_pipeline_promotes_passing_candidate_and_emits_4_axis_report(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build_dir = root / "build"
            build_dir.mkdir()
            (build_dir / "game.pak").write_text("ok", encoding="utf-8")

            bench_path = root / "bench.json"
            bench_path.write_text(
                json.dumps(self._sample_benchmark([11.0, 12.5, 13.0, 14.0, 15.2])),
                encoding="utf-8",
            )

            seq_path = root / "seq.json"
            seq_path.write_text(
                json.dumps({
                    "sequenceName": "smoke",
                    "frames": [
                        {"frameIndex": 0, "meanLuminance": 0.45, "motionEnergy": 0.04},
                        {"frameIndex": 1, "meanLuminance": 0.46, "motionEnergy": 0.05},
                    ],
                }),
                encoding="utf-8",
            )

            result = pgr.run_candidate_guard_pipeline(
                root / "store",
                build_dir,
                lane="hybrid",
                player_cmd=[sys.executable, "-c", "print('[INFO] player ready')"],
                benchmark_json_path=bench_path,
                temporal_sequence_path=seq_path,
                promote=True,
                requirements_satisfied=3,
                requirements_total=3,
                blind_wins=4,
                blind_comparisons=5,
            )
            self.assertTrue(result["guardDecision"]["promoted"])
            self.assertIsNotNone(result["promotedPointer"])
            self.assertTrue(result["evalReport"]["unblended"])
            self.assertIn("hybrid", result["evalMarkdown"])
            self.assertTrue(result["evalReport"]["lanes"]["hybrid"]["axes"]["engineering"]["passed"])
            self.assertTrue(result["evalReport"]["lanes"]["hybrid"]["axes"]["real_device_perf"]["passed"])

    def test_pipeline_blocks_promotion_on_log_error_or_perf_regression(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build_dir = root / "build"
            build_dir.mkdir()
            (build_dir / "game.pak").write_text("bad", encoding="utf-8")

            bench_path = root / "bench.json"
            bench_path.write_text(
                json.dumps(self._sample_benchmark([22.0, 24.0, 26.0, 28.0])),
                encoding="utf-8",
            )

            result = pgr.run_candidate_guard_pipeline(
                root / "store",
                build_dir,
                lane="novel_code",
                player_cmd=[sys.executable, "-c", "print('[ERROR] shader failed')"],
                benchmark_json_path=bench_path,
                promote=True,
            )
            self.assertFalse(result["guardDecision"]["promoted"])
            self.assertIsNone(result["promotedPointer"])
            store = cpg.CandidateStore(root / "store")
            self.assertIsNone(store.read_active_pointer())
            self.assertFalse(result["evalReport"]["lanes"]["novel_code"]["axes"]["engineering"]["passed"])
            self.assertFalse(result["evalReport"]["lanes"]["novel_code"]["axes"]["real_device_perf"]["passed"])


if __name__ == "__main__":
    unittest.main()
