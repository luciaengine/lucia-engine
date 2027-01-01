#!/usr/bin/env python3
"""Staged gameplay checks, independent receipt validation and fresh save profiles."""

import copy
import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).parent.resolve()))
import playtest_game as play


class GameplayRunnerTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.source = self.root / "Build"
        self.source.mkdir()
        self.player = self.source / "Player"
        self.player.write_bytes(b"Game")
        self.store = self.root / "Review"
        self.plan = self.root / "Check.json"
        self.steps = [{"action": "press", "key": "E"},
                      {"action": "expect_entity", "name": "Gate", "count": 0},
                      {"action": "expect_position", "name": "Key", "position": [1, 2, 3], "tolerance": 0.1}]
        self.plan.write_text(json.dumps({"steps": self.steps}))
        self.digest = hashlib.sha256(self.plan.read_bytes()).hexdigest()
        self.receipt = {
            "schemaVersion": 1, "planSha256": self.digest, "headless": True, "fixedFps": 60,
            "passed": True, "gameExitCode": 0, "playUpdates": 4, "checksPassed": 2, "stepsCompleted": 3,
            "events": [{"step": step, "update": update, "observed": value}
                       for step, update, value in zip(self.steps, [1, 3, 4],
                           ["E", 0, {"entityId": "8:1", "position": [1, 2, 3], "meters": 0}])],
        }

    def check(self, data):
        play.validate_receipt(data, self.steps, self.digest, headless=True)

    def test_detects_mismatched_results_even_when_the_player_reports_success(self):
        self.check(self.receipt)
        for key, value in (("schemaVersion", True), ("passed", 1), ("planSha256", "stale"),
                           ("checksPassed", 1), ("gameExitCode", False), ("stepsCompleted", 2),
                           ("headless", False), ("fixedFps", 30), ("playUpdates", 5),
                           ("events", self.receipt["events"][:-1])):
            with self.subTest(field=key), self.assertRaises(ValueError):
                self.check(dict(self.receipt, **{key: value}))
        for index, key, value in ((0, "observed", "X"), (1, "update", 2), (1, "observed", 1),
                                  (1, "observed", False), (2, "step", self.steps[0]),
                                  (2, "observed", {"entityId": "8:1", "position": [1, 2, 8], "meters": 0}),
                                  (2, "observed", {"entityId": "8:1", "position": [1, 2, 3], "meters": float("nan")})):
            data = copy.deepcopy(self.receipt)
            data["events"][index][key] = value
            with self.subTest(step=index, field=key), self.assertRaises(ValueError):
                self.check(data)

    def test_controller_steps_must_match_the_exact_player_and_button_without_sharing_an_update(self):
        self.steps[0] = {"action": "gamepad", "player": 1, "button": "DpadLeft"}
        event = self.receipt["events"][0]
        event.update(step=self.steps[0], observed={"player": 1, "button": "DpadLeft"})
        self.check(self.receipt)
        for key, value in (("player", 2), ("player", True), ("button", "DpadRight")):
            data = copy.deepcopy(self.receipt)
            data["events"][0]["observed"][key] = value
            with self.assertRaises(ValueError):
                self.check(data)
        self.receipt["events"][1]["update"] = 2
        with self.assertRaises(ValueError):
            self.check(self.receipt)

    def test_matched_run_uses_the_staged_program_and_frozen_plans_across_relaunches(self):
        calls = []

        def run(args, **kwargs):
            calls.append(args)
            self.assertNotEqual(Path(args[0]), self.player)
            self.assertTrue(Path(args[0]).is_relative_to(self.store / "candidates"))
            self.assertIn("--start-unfocused", args)
            self.assertIn("--silent-audio", args)
            self.assertIn("--unpaced", args)
            plan = Path(args[args.index("--playtest") + 1])
            target = Path(args[args.index("--playtest-output") + 1])
            self.assertFalse(target.exists())
            self.assertNotEqual(plan, self.plan)
            self.assertEqual(hashlib.sha256(plan.read_bytes()).hexdigest(), self.digest)
            self.assertTrue(Path(kwargs["env"]["HOME"]).is_relative_to(target.parent))
            self.plan.write_text("{}")
            target.write_text(json.dumps(self.receipt))
            return subprocess.CompletedProcess(args, 0)

        with patch.object(play.subprocess, "run", side_effect=run):
            report = play.run_game(self.store, self.source, self.player, [self.plan, self.plan], headless=True)
        self.assertTrue(report["passed"], report)
        self.assertEqual(len(calls), 2)
        results = [Path(c[c.index("--playtest-output") + 1]) for c in calls]
        self.assertEqual(results[0].parent, results[1].parent)
        self.assertNotEqual(results[0], results[1])
        self.assertEqual(report["checksPassed"], 4)
        self.assertFalse((self.store / "active_pointer.json").exists())
        self.assertTrue((Path(report["directory"]) / "summary.json").is_file())

    def test_missing_output_timeout_log_error_or_changed_artifact_stops_before_next_game(self):
        for fault in ("missing", "timeout", "error", "exit", "mutation", "digest", "mismatch"):
            with self.subTest(fault=fault):
                def run(args, **kwargs):
                    report = Path(args[args.index("--playtest-output") + 1])
                    if fault == "timeout":
                        raise subprocess.TimeoutExpired(args, 10)
                    if fault == "error":
                        kwargs["stdout"].write(b"[ERROR] could not bind a model\n")
                    if fault == "mutation":
                        Path(args[0]).write_bytes(b"Changed")
                    if fault != "missing":
                        data = dict(self.receipt)
                        if fault == "digest":
                            data["planSha256"] = "other"
                        if fault == "mismatch":
                            data.update(passed=False, failedStep=self.steps[1], observed=1, reason="Still locked")
                        report.write_text(json.dumps(data))
                    return subprocess.CompletedProcess(args, 3 if fault == "exit" else 0)

                with patch.object(play.subprocess, "run", side_effect=run) as launch:
                    result = play.run_game(self.store / fault, self.source, self.player,
                                           [self.plan, self.plan], headless=True)
                self.assertEqual(launch.call_count, 1)
                self.assertFalse(result["passed"])
                self.assertTrue(result["reason"])
                if fault == "mismatch":
                    self.assertEqual(result["observed"], 1)
                    self.assertEqual(result["failedStep"], self.steps[1])

    def test_refuses_unrelated_executables_or_vacuous_checks_before_starting(self):
        with patch.object(play.subprocess, "run") as launch:
            with self.assertRaises(ValueError):
                play.run_game(self.store, self.source, self.plan, [self.plan])
            for bad in ({"steps": []}, {"steps": [self.steps[0]]},
                        {"steps": [{"action": "expect_text", "id": "x", "value": "ok"}]}):
                self.plan.write_text(json.dumps(bad))
                with self.assertRaises(ValueError):
                    play.run_game(self.store, self.source, self.player, [self.plan], headless=True)
            launch.assert_not_called()


if __name__ == "__main__":
    unittest.main()
