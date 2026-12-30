#!/usr/bin/env python3
"""Unit tests for generation_eval.py (stdlib unittest)."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import generation_eval as ge  # noqa: E402


class GenerationEvalTests(unittest.TestCase):
    def _sample_config(self) -> dict:
        return {
            "suiteName": "baseline-check",
            "thresholds": {
                "budgetMedianMs": 16.67,
                "budgetP95Ms": 20.0,
                "minRequirementRate": 1.0,
                "minBlindWinRate": 0.5,
            },
            "runs": [
                {
                    "id": "r1",
                    "lane": "composed_capabilities",
                    "engineering": {
                        "buildPassed": True,
                        "crashFree": True,
                        "manifestOk": True,
                        "errorCount": 0,
                    },
                    "explicit_requirements": {"satisfied": 5, "total": 5},
                    "real_device_perf": {"medianFrameMs": 13.5, "p95FrameMs": 15.8},
                    "blind_preference": {"wins": 6, "comparisons": 10},
                },
                {
                    "id": "r2",
                    "lane": "novel_code",
                    "engineering": {
                        "buildPassed": True,
                        "crashFree": True,
                        "manifestOk": True,
                        "errorCount": 0,
                    },
                    "explicit_requirements": {"satisfied": 4, "total": 5},
                    "real_device_perf": {"medianFrameMs": 19.2, "p95FrameMs": 24.0},
                    "blind_preference": {"wins": 3, "comparisons": 10},
                },
            ],
        }

    def test_reports_four_unblended_axes_stratified_by_lane(self) -> None:
        report = ge.evaluate_runs(self._sample_config())
        self.assertTrue(report["unblended"])
        self.assertNotIn("overallScore", report)

        composed = report["lanes"]["composed_capabilities"]["axes"]
        self.assertTrue(composed["engineering"]["passed"])
        self.assertTrue(composed["explicit_requirements"]["passed"])
        self.assertTrue(composed["real_device_perf"]["passed"])
        self.assertTrue(composed["blind_preference"]["passed"])

        novel = report["lanes"]["novel_code"]["axes"]
        # Easy composed lane MUST NOT hide novel_code failures.
        self.assertTrue(novel["engineering"]["passed"])
        self.assertFalse(novel["explicit_requirements"]["passed"])
        self.assertFalse(novel["real_device_perf"]["passed"])
        self.assertFalse(novel["blind_preference"]["passed"])

        md = ge.render_markdown_report(report)
        self.assertIn("composed_capabilities", md)
        self.assertIn("novel_code", md)

    def test_rejects_blended_scoring_keys(self) -> None:
        cfg = self._sample_config()
        cfg["blended_score"] = 0.85
        with self.assertRaises(ValueError):
            ge.evaluate_runs(cfg)

        cfg2 = self._sample_config()
        cfg2["thresholds"]["axisWeights"] = {"engineering": 0.4, "blind_preference": 0.6}
        with self.assertRaises(ValueError):
            ge.evaluate_runs(cfg2)


if __name__ == "__main__":
    unittest.main()
