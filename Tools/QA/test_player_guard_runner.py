#!/usr/bin/env python3
"""Unit tests for player_guard_runner.py (stdlib unittest)."""

import io
import json
import sys
import tempfile
import unittest
from unittest.mock import patch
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

    def test_constant_frame_times_do_not_round_above_the_maximum(self) -> None:
        metrics = pgr.parse_player_benchmark_json(self._sample_benchmark([14.6] * 5))
        self.assertEqual(metrics["p95FrameMs"], 14.6)
        self.assertEqual(metrics["p99FrameMs"], 14.6)
        self.assertEqual(metrics["poses"][0]["maxFrameIndex"], 0)

    def test_bad_evidence_never_switches_the_active_candidate(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = cpg.CandidateStore(root / "store")
            build = root / "build"
            build.mkdir()
            (build / "game.bin").write_bytes(b"first")
            digest = store.stage_candidate(build)["artifactDigest"]
            report = root / "bench.json"

            def run(record):
                report.write_text(json.dumps(record), encoding="utf-8")
                return pgr.run_candidate_guard_pipeline(store.root_dir, build, benchmark_json_path=report, promote=True)

            samples = [10.0] * 600
            good = {"artifactDigest": digest, "timingFrames": len(samples),
                    "poses": [{"name": dock, "frameMs": samples} for dock in ("pier", "wreck", "light")]}
            self.assertTrue(run(good)["guardDecision"]["promoted"])
            previous = store.read_active_pointer()
            (build / "game.bin").write_bytes(b"second")
            current = store.stage_candidate(build)["artifactDigest"]
            other = dict(good, artifactDigest=current)
            broken = [good, dict(good, artifactDigest=None), dict(other, timingFrames=601),
                      dict(other, poses=good["poses"] * 2)]
            for values in ([], samples[:-1], samples[:540] + [40.0] * 60, [10.0] * 599 + [0.0],
                           [-1] * 600, [True] * 600, ["1"] * 600, [None] * 600, [float("inf")] * 600):
                broken.append(dict(other, poses=good["poses"][:2] + [{"name": "light", "frameMs": values}]))
            for index, record in enumerate(broken):
                with self.subTest(case=index):
                    try:
                        result = run(record)
                    except ValueError:
                        pass
                    else:
                        self.assertFalse(result["guardDecision"]["promoted"])
                    self.assertEqual(store.read_active_pointer(), previous)

    def test_each_pose_and_monitor_must_match_the_requested_run(self) -> None:
        sample = self._sample_benchmark([10.0, 11.0, 12.0])
        pose = sample["poses"][0]
        expected = {key: value for key, value in sample.items() if key != "poses"}
        expected.update(poses=[{key: pose[key] for key in ("name", "position", "yawDeg", "pitchDeg")}],
                        activeMonitors=["draws"])
        pose["monitorPeaks"] = {"draws": 2}
        self.assertEqual(pgr.parse_player_benchmark_json(sample, expected)["poseCount"], 1)
        for override in ({"monitorPeaks": {}}, {"monitorPeaks": {"draws": 0}}, {"name": "unrequested"},
                         {"position": [1, 2, 3]}, {"cpuMs": []}, {"profiledFrames": []}):
            with self.subTest(override=override), self.assertRaises(ValueError):
                pgr.parse_player_benchmark_json(dict(sample, poses=[dict(pose, **override)]), expected)
        with self.assertRaises(ValueError):
            pgr.parse_player_benchmark_json(sample, dict(expected, poses=expected["poses"] * 2))

    def test_tail_limits_block_a_slow_view_and_preserve_the_active_game(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = cpg.CandidateStore(root / "store")
            build = root / "export"
            build.mkdir()
            report = root / "bench.json"
            poses = [{"name": "pier", "frameMs": [10] * 200},
                     {"name": "turn", "frameMs": [10] * 40 + [25, 50, 25, 25] + [10] * 156}]

            def stage(content):
                (build / "player").write_bytes(content)
                digest = store.stage_candidate(build)["artifactDigest"]
                report.write_text(json.dumps(dict(artifactDigest=digest, timingFrames=200, poses=poses)))

            def run(**limits):
                return pgr.run_candidate_guard_pipeline(store.root_dir, build, benchmark_json_path=report,
                                                        promote=True, **limits)

            stage(b"first")
            previous = run()["promotedPointer"]
            self.assertIsNotNone(previous)
            stage(b"second")
            for limits, metric in (({"budget_p99_ms": 20}, "p99FrameMs"),
                                   ({"budget_max_ms": 40}, "maxFrameMs")):
                with self.subTest(limits=limits):
                    result = run(**limits)
                    decision = result["guardDecision"]
                    self.assertFalse(decision["promoted"])
                    self.assertIsNone(result["promotedPointer"])
                    self.assertEqual(store.read_active_pointer(), previous)
                    self.assertEqual(decision["poses"][1]["maxFrameIndex"], 41)
                    self.assertEqual(decision["poses"][1]["p95FrameMs"], 10)
                    self.assertEqual(len(decision["reasons"]), 1)
                    reason = decision["reasons"][0]
                    for part in ("turn", metric, str(next(iter(limits.values()))), "41", "50"):
                        self.assertIn(part, reason)
                    perf = result["evalReport"]["lanes"]["composed_capabilities"]["axes"]["real_device_perf"]
                    self.assertFalse(perf["passed"])
                    self.assertIn("FAIL (med", result["evalMarkdown"])
                    evidence = store.root_dir / "runs" / decision["runId"] / "evidence.json"
                    self.assertEqual(json.loads(evidence.read_bytes())["decision"], decision)

            args = ["--store", str(store.root_dir), "--source", str(build), "--benchmark-json", str(report), "--promote"]
            for flag, limit in (("--budget-p99-ms", "24"), ("--budget-max-ms", "49")):
                with patch("sys.stdout", new_callable=io.StringIO) as stdout:
                    self.assertEqual(pgr.main(args + [flag, limit]), 1)
                    self.assertFalse(json.loads(stdout.getvalue())["promoted"])
                    self.assertEqual(store.read_active_pointer(), previous)
            with patch("sys.stdout", new_callable=io.StringIO):
                self.assertEqual(pgr.main(args + ["--budget-p99-ms", "25", "--budget-max-ms", "50"]), 0)
            self.assertNotEqual(store.read_active_pointer(), previous)

    def test_invalid_tail_limits_are_rejected_before_staging(self) -> None:
        with patch.object(cpg.CandidateStore, "stage_candidate") as stage:
            for name in ("p99", "max"):
                for bad in (0, -1, True, "2", float("inf"), float("nan")):
                    with self.subTest(name=name, bad=bad), self.assertRaises(ValueError):
                        pgr.run_candidate_guard_pipeline(Path("store"), Path("source"), benchmark_json_path=Path("result"),
                                                         **{f"budget_{name}_ms": bad})
                args = ["--store", "store", "--source", "source", "--benchmark-json", "result"]
                with patch("sys.stderr", new_callable=io.StringIO):
                    self.assertEqual(pgr.main(args + [f"--budget-{name}-ms", "nan"]), 2)
            stage.assert_not_called()

    def test_executes_the_staged_player_with_a_frozen_plan_and_fresh_report(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            store = cpg.CandidateStore(root / "store")
            build = root / "export"
            build.mkdir()
            player = build / "game"
            player.write_bytes(b"fixture")
            digest = store.stage_candidate(build)["artifactDigest"]
            report = root / "result.json"
            plan = root / "plan.json"
            sample = self._sample_benchmark([10.0, 11.0, 12.0])
            plan.write_text(json.dumps(sample))

            def run(args, **kwargs):
                self.assertEqual(Path(args[0]), (store.candidate_dir(digest) / "game").resolve())
                frozen = Path(args[args.index("--benchmark") + 1])
                target = Path(args[args.index("--benchmark-output") + 1])
                self.assertEqual(frozen.read_bytes(), plan.read_bytes())
                self.assertNotEqual(frozen, plan)
                self.assertFalse(target.exists())
                self.assertEqual(target.parent, kwargs["cwd"])
                target.write_text(json.dumps(sample))
                return pgr.subprocess.CompletedProcess(args, 0, "started", "")

            def launch():
                return pgr.run_candidate_guard_pipeline(store.root_dir, build, benchmark_json_path=report,
                                                         benchmark_plan_path=plan, player_cmd=[str(player)], promote=True)

            with patch.object(pgr.subprocess, "run", side_effect=run):
                result = launch()
                self.assertTrue(result["guardDecision"]["promoted"])
                with self.assertRaises(ValueError):
                    launch()
            self.assertEqual(json.loads(report.read_bytes())["artifactDigest"], digest)
            self.assertTrue((store.root_dir / "runs" / result["guardDecision"]["runId"] / "evidence.json").is_file())
            previous = store.read_active_pointer()
            player.write_bytes(b"second")
            digest = store.stage_candidate(build)["artifactDigest"]
            sample = self._sample_benchmark([10] * 57 + [48] + [10] * 142)
            plan.write_text(json.dumps(sample))
            with patch.object(pgr.subprocess, "run", side_effect=run):
                rejected = pgr.run_candidate_guard_pipeline(
                    store.root_dir, build, benchmark_json_path=root / "second.json", benchmark_plan_path=plan,
                    player_cmd=[str(player)], budget_p99_ms=10, budget_max_ms=30, promote=True,
                )
            self.assertFalse(rejected["guardDecision"]["promoted"])
            self.assertIn("index 57", rejected["guardDecision"]["reasons"][0])
            self.assertEqual(store.read_active_pointer(), previous)
            with self.assertRaises(ValueError):
                pgr.run_candidate_guard_pipeline(store.root_dir, build, benchmark_json_path=root / "wrong.json",
                                                 benchmark_plan_path=plan, player_cmd=[sys.executable], promote=True)

    def test_a_legacy_report_without_a_build_id_remains_diagnostic(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "export"
            build.mkdir()
            (build / "game").write_bytes(b"fixture")
            report = root / "result.json"
            report.write_text(json.dumps(self._sample_benchmark([10.0, 11.0, 12.0])))
            result = pgr.run_candidate_guard_pipeline(root / "store", build, benchmark_json_path=report, promote=True)
            self.assertFalse(result["guardDecision"]["promoted"])
            self.assertIsNone(result["promotedPointer"])

    def test_pipeline_promotes_passing_candidate_and_emits_4_axis_report(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build_dir = root / "build"
            build_dir.mkdir()
            (build_dir / "game.pak").write_text("ok", encoding="utf-8")

            bench_path = root / "bench.json"
            bench_path.write_text(
                json.dumps(dict(self._sample_benchmark([11.0, 12.5, 13.0, 14.0, 15.2]),
                                artifactDigest=cpg.CandidateStore(root / "store").stage_candidate(build_dir)["artifactDigest"])),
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
                json.dumps(dict(self._sample_benchmark([22.0, 24.0, 26.0, 28.0]),
                                artifactDigest=cpg.CandidateStore(root / "store").stage_candidate(build_dir)["artifactDigest"],
                                errorCount=pgr.count_log_errors("[ERROR] shader failed"))),
                encoding="utf-8",
            )

            result = pgr.run_candidate_guard_pipeline(
                root / "store",
                build_dir,
                lane="novel_code",
                benchmark_json_path=bench_path,
                promote=True,
            )
            self.assertFalse(result["guardDecision"]["promoted"])
            self.assertIsNone(result["promotedPointer"])
            store = cpg.CandidateStore(root / "store")
            self.assertIsNone(store.read_active_pointer())
            reasons = result["guardDecision"]["reasons"]
            self.assertEqual(len(reasons), 3)  # One log error and two missed budgets.
            self.assertTrue(any("overview" in reason and "index 3" in reason for reason in reasons))
            self.assertFalse(result["evalReport"]["lanes"]["novel_code"]["axes"]["engineering"]["passed"])
            self.assertFalse(result["evalReport"]["lanes"]["novel_code"]["axes"]["real_device_perf"]["passed"])


if __name__ == "__main__":
    unittest.main()
