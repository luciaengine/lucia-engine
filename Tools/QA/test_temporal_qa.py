#!/usr/bin/env python3
"""Unit tests for Tools/QA/temporal_qa.py."""

import json
import sys
import tempfile
import unittest
from pathlib import Path

QA_DIR = Path(__file__).resolve().parent
if str(QA_DIR) not in sys.path:
    sys.path.insert(0, str(QA_DIR))

import temporal_qa  # noqa: E402


def _make_clean_sequence() -> dict:
    return {
        "sequenceName": "clean_shot",
        "frameRate": 24.0,
        "frames": [
            {
                "frameIndex": frame_index,
                "meanLuminance": 0.40 + 0.01 * frame_index,
                "motionEnergy": 0.10 + 0.02 * frame_index,
                "camera": {
                    "position": [0.0, 1.6, 6.0 - 0.1 * frame_index],
                    "nearClip": 0.1,
                },
                "entities": [
                    {
                        "id": "hero",
                        "aabbMin": [-0.5, 0.0, -0.5],
                        "aabbMax": [0.5, 1.8, 0.5],
                    },
                    {
                        "id": "crate",
                        "aabbMin": [0.5, 0.0, -0.5],  # Touching face only, zero penetration.
                        "aabbMax": [1.5, 1.0, 0.5],
                    },
                ],
            }
            for frame_index in range(5)
        ],
    }


class TemporalQaTests(unittest.TestCase):
    def test_clean_sequence_passes_with_zero_findings(self) -> None:
        report = temporal_qa.analyze_sequence(_make_clean_sequence())
        self.assertTrue(report["passed"])
        self.assertEqual(report["frameCount"], 5)
        self.assertEqual(report["summary"]["totalFindings"], 0)
        self.assertAlmostEqual(report["metrics"]["maxLuminanceDelta"], 0.01, places=5)
        self.assertAlmostEqual(report["metrics"]["maxMotionDelta"], 0.02, places=5)
        self.assertEqual(report["metrics"]["maxCameraPenetration"], 0.0)
        self.assertEqual(report["metrics"]["maxEntityOverlapIou"], 0.0)

    def test_detects_luminance_jump_and_single_frame_pop_spike(self) -> None:
        seq = _make_clean_sequence()
        seq["frames"][2]["meanLuminance"] = 0.85
        report = temporal_qa.analyze_sequence(seq)
        self.assertFalse(report["passed"])
        kinds = [item["kind"] for item in report["findings"]]
        self.assertIn("luminance_jump", kinds)
        self.assertIn("luminance_pop_spike", kinds)
        self.assertGreaterEqual(report["summary"]["luminanceSpikes"], 2)

    def test_detects_motion_pop_spike(self) -> None:
        seq = _make_clean_sequence()
        seq["frames"][3]["motionEnergy"] = 0.90
        report = temporal_qa.analyze_sequence(seq)
        self.assertFalse(report["passed"])
        self.assertEqual(report["summary"]["motionSpikes"], 2)
        self.assertTrue(any(item["kind"] == "motion_spike" for item in report["findings"]))

    def test_detects_camera_aabb_clipping_and_honors_allow_flag(self) -> None:
        seq = _make_clean_sequence()
        seq["frames"][1]["camera"] = {"position": [0.0, 1.0, 0.0], "nearClip": 0.2}
        report = temporal_qa.analyze_sequence(seq)
        self.assertFalse(report["passed"])
        self.assertEqual(report["summary"]["cameraClips"], 1)
        clip_finding = report["findings"][0]
        self.assertEqual(clip_finding["kind"], "camera_aabb_clip")
        self.assertEqual(clip_finding["entityId"], "hero")
        self.assertGreater(clip_finding["penetrationDepth"], 0.3)

        seq["frames"][1]["entities"][0]["allowCameraClip"] = True
        suppressed = temporal_qa.analyze_sequence(seq)
        self.assertEqual(suppressed["summary"]["cameraClips"], 0)

    def test_detects_entity_overlap_and_honors_ignore_and_allow_flags(self) -> None:
        seq = _make_clean_sequence()
        seq["frames"][2]["entities"][1]["aabbMin"] = [0.0, 0.0, -0.5]
        seq["frames"][2]["entities"][1]["aabbMax"] = [1.0, 1.0, 0.5]
        report = temporal_qa.analyze_sequence(seq)
        self.assertFalse(report["passed"])
        self.assertEqual(report["summary"]["entityOverlaps"], 1)
        overlap = report["findings"][0]
        self.assertEqual(overlap["kind"], "entity_overlap")
        self.assertGreater(overlap["iou3d"], 0.1)

        seq["frames"][2]["entities"][0]["ignoreOverlapWith"] = ["crate"]
        ignored = temporal_qa.analyze_sequence(seq)
        self.assertEqual(ignored["summary"]["entityOverlaps"], 0)

        seq["frames"][2]["entities"][0]["ignoreOverlapWith"] = []
        seq["frames"][2]["entities"][1]["allowOverlap"] = True
        allowed = temporal_qa.analyze_sequence(seq)
        self.assertEqual(allowed["summary"]["entityOverlaps"], 0)

    def test_detects_non_monotonic_frame_indices(self) -> None:
        seq = _make_clean_sequence()
        seq["frames"][3]["frameIndex"] = 2
        report = temporal_qa.analyze_sequence(seq)
        self.assertFalse(report["passed"])
        self.assertGreaterEqual(report["summary"]["sequenceErrors"], 1)

    def test_rejects_malformed_inputs(self) -> None:
        invalid_cases = [
            [],
            {"frames": []},
            {"frames": [{"frameIndex": 0, "meanLuminance": float("nan")}]},
            {
                "frames": [
                    {
                        "frameIndex": 0,
                        "entities": [{"id": "bad", "aabbMin": [2, 0, 0], "aabbMax": [1, 1, 1]}],
                    }
                ]
            },
            {
                "frames": [
                    {
                        "frameIndex": 0,
                        "entities": [
                            {"id": "dup", "aabbMin": [0, 0, 0], "aabbMax": [1, 1, 1]},
                            {"id": "dup", "aabbMin": [2, 0, 0], "aabbMax": [3, 1, 1]},
                        ],
                    }
                ]
            },
            {
                "frames": [
                    {
                        "frameIndex": 0,
                        "camera": {"position": [0, 0], "nearClip": 0.1},
                    }
                ]
            },
        ]
        for payload in invalid_cases:
            with self.assertRaises(temporal_qa.ValidationError):
                temporal_qa.analyze_sequence(payload)

    def test_cli_exit_codes_and_json_report_output(self) -> None:
        with tempfile.TemporaryDirectory() as tmp_dir:
            tmp_path = Path(tmp_dir)
            clean_in = tmp_path / "clean.json"
            clean_out = tmp_path / "clean_report.json"
            clean_in.write_text(json.dumps(_make_clean_sequence()), encoding="utf-8")
            self.assertEqual(temporal_qa.main(["--input", str(clean_in), "--output", str(clean_out)]), 0)
            self.assertTrue(json.loads(clean_out.read_text(encoding="utf-8"))["passed"])

            spike = _make_clean_sequence()
            spike["frames"][2]["meanLuminance"] = 0.99
            spike_in = tmp_path / "spike.json"
            spike_out = tmp_path / "spike_report.json"
            spike_in.write_text(json.dumps(spike), encoding="utf-8")
            self.assertEqual(temporal_qa.main(["--input", str(spike_in), "--output", str(spike_out)]), 1)
            self.assertFalse(json.loads(spike_out.read_text(encoding="utf-8"))["passed"])

            bad_in = tmp_path / "bad.json"
            bad_out = tmp_path / "bad_report.json"
            bad_in.write_text('{"frames": [{"meanLuminance": NaN}]}', encoding="utf-8")
            self.assertEqual(temporal_qa.main(["--input", str(bad_in), "--output", str(bad_out)]), 2)
            self.assertIn("error", json.loads(bad_out.read_text(encoding="utf-8")))

            missing_in = tmp_path / "missing.json"
            self.assertEqual(temporal_qa.main(["--input", str(missing_in)]), 2)


if __name__ == "__main__":
    unittest.main()
