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

    def test_tail_limits_require_each_run_and_report_the_worst_values(self) -> None:
        cfg = self._sample_config()
        cfg["thresholds"].update(budgetP99Ms=22, budgetMaxMs=40)
        first, second = cfg["runs"]
        second["lane"] = first["lane"]
        first["real_device_perf"].update(p99FrameMs=20, maxFrameMs=41)
        second["real_device_perf"] = dict(medianFrameMs=11, p95FrameMs=14, p99FrameMs=23, maxFrameMs=29)
        report = ge.evaluate_runs(cfg)
        perf = report["lanes"][first["lane"]]["axes"]["real_device_perf"]
        self.assertFalse(perf["passed"])
        self.assertEqual(perf["worstP99FrameMs"], 23)
        self.assertEqual(perf["worstMaxFrameMs"], 41)
        self.assertEqual(perf["budgetP99Ms"], 22)
        self.assertEqual(perf["budgetMaxMs"], 40)
        text = ge.render_markdown_report(report)
        self.assertIn("p99 23", text)
        self.assertIn("max 41", text)
        for key, threshold in (("p99FrameMs", "budgetP99Ms"), ("maxFrameMs", "budgetMaxMs")):
            with self.assertRaises(ValueError):
                second["real_device_perf"].pop(key)
                ge.evaluate_runs(cfg)
            for bad in (None, float("nan"), 0, False):
                with self.subTest(key=key, bad=bad), self.assertRaises(ValueError):
                    second["real_device_perf"][key] = bad
                    ge.evaluate_runs(cfg)
            second["real_device_perf"][key] = 23
            with self.assertRaises(ValueError):
                ge.evaluate_runs(dict(cfg, thresholds={threshold: float("inf")}))

    def test_validate_order_in_each_run_before_aggregating_and_keep_numeric_imports(self) -> None:
        cfg = self._sample_config()
        cfg["thresholds"].update(budgetP99Ms=25, budgetMaxMs=30)
        first, second = cfg["runs"]
        second["lane"] = first["lane"]
        first["real_device_perf"] = dict(medianFrameMs=15, p95FrameMs=18, p99FrameMs=24, maxFrameMs=29)
        second["real_device_perf"] = dict(medianFrameMs=8, p95FrameMs=12, p99FrameMs=16, maxFrameMs=20)
        for change in (dict(p95FrameMs=7), dict(p99FrameMs=11), dict(maxFrameMs=15)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                bad = dict(second, real_device_perf=dict(second["real_device_perf"], **change))
                ge.evaluate_runs(dict(cfg, runs=[first, bad]))
        second["real_device_perf"].update(medianFrameMs="8", p95FrameMs="12")
        cfg["thresholds"].update(budgetMedianMs="16.67", budgetP95Ms="20")
        self.assertTrue(ge.evaluate_runs(cfg)["lanes"][first["lane"]]["axes"]["real_device_perf"]["passed"])
        for bad in ("25", None):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                ge.evaluate_runs(dict(cfg, thresholds={"budgetP99Ms": bad}))


if __name__ == "__main__":
    unittest.main()
