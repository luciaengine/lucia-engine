#!/usr/bin/env python3
"""Unit tests for Tools/Build/build_profiles.py."""

from __future__ import annotations

import io
from contextlib import redirect_stderr, redirect_stdout
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_profiles


def _write_json(path: Path, payload: object) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    return path


class BuildProfilesTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp_dir = tempfile.TemporaryDirectory()
        self.root = Path(self.temp_dir.name)

    def tearDown(self) -> None:
        self.temp_dir.cleanup()

    def test_default_catalog_validates_against_repo_cmake_presets(self) -> None:
        catalog = build_profiles.load_catalog(build_profiles.kDefaultProfilesPath)
        presets_path = Path(__file__).resolve().parents[2] / "CMakePresets.json"
        result = build_profiles.validate_catalog(catalog, cmake_presets_path=presets_path)
        self.assertTrue(result["ok"])
        for expected in (
            "desktop-debugfast",
            "desktop-release",
            "low-spec-editor",
            "mobile-high",
            "mobile-low-spec",
            "web-compact",
            "web-threaded",
        ):
            self.assertIn(expected, result["concrete_profiles"])

    def test_resolve_inheritance_targets_and_cmake_args(self) -> None:
        catalog = build_profiles.load_catalog(build_profiles.kDefaultProfilesPath)
        resolved = build_profiles.resolve_profile(
            catalog, "desktop-release", target="macos"
        )
        self.assertEqual(
            resolved["inheritance_chain"],
            ["base-common", "desktop-debugfast", "desktop-release"],
        )
        self.assertEqual(resolved["build_type"], "Release")
        self.assertEqual(resolved["cmake_preset"], "macos-arm64-ninja")
        self.assertEqual(resolved["cmake_flags"]["BUILD_EDITOR"], "OFF")
        self.assertEqual(resolved["cmake_flags"]["BUILD_PLAYER"], "ON")
        self.assertEqual(resolved["cmake_flags"]["RENDERING_BUILD_METAL"], "ON")
        self.assertTrue(resolved["auto_trim"]["enabled"])

        args = build_profiles.format_cmake_args(resolved, include_preset=True)
        self.assertEqual(args[:2], ["--preset", "macos-arm64-ninja"])
        self.assertIn("-DCMAKE_BUILD_TYPE=Release", args)
        self.assertIn("-DENABLE_PROFILING=OFF", args)
        flag_args = args[2:]
        self.assertEqual(flag_args, sorted(flag_args))

    def test_web_compact_and_mobile_low_spec_profiles(self) -> None:
        catalog = build_profiles.load_catalog(build_profiles.kDefaultProfilesPath)
        web = build_profiles.resolve_profile(catalog, "web-compact", target="web")
        self.assertEqual(web["cmake_preset"], "wasm-release-singlethread")
        self.assertEqual(web["cmake_flags"]["GE_WASM"], "ON")
        self.assertEqual(web["cmake_flags"]["GE_WASM_SINGLE_THREAD"], "ON")
        self.assertEqual(web["cmake_flags"]["RENDERING_BUILD_WEBGPU"], "ON")
        self.assertEqual(web["cmake_flags"]["RENDERING_BUILD_VULKAN"], "OFF")

        mobile = build_profiles.resolve_profile(catalog, "mobile-low-spec", target="android")
        self.assertEqual(mobile["build_type"], "MinSizeRel")
        self.assertEqual(mobile["cmake_flags"]["VCPKG_TARGET_TRIPLET"], "arm64-android")
        self.assertEqual(mobile["cmake_flags"]["GE_PATHFINDING_BACKEND_DETOUR"], "OFF")
        self.assertEqual(mobile["cmake_flags"]["RENDERING_BUILD_METAL"], "OFF")

        ios = build_profiles.resolve_profile(catalog, "mobile-high", target="ios")
        self.assertEqual(ios["cmake_flags"]["VCPKG_TARGET_TRIPLET"], "arm64-ios")
        self.assertEqual(ios["cmake_flags"]["RENDERING_BUILD_METAL"], "ON")
        self.assertEqual(ios["cmake_flags"]["RENDERING_BUILD_VULKAN"], "OFF")

    def test_multiple_inheritance_and_diamond_merge_order(self) -> None:
        catalog_path = _write_json(
            self.root / "diamond.json",
            {
                "schema_version": 1,
                "feature_flags": {
                    "alpha": "GE_ALPHA",
                    "beta": "GE_BETA",
                },
                "profiles": {
                    "root": {
                        "abstract": True,
                        "features": {"alpha": False, "beta": False},
                        "cmake_flags": {"ROOT_FLAG": "1"},
                    },
                    "left": {
                        "extends": "root",
                        "features": {"alpha": True},
                        "cmake_flags": {"SHARED": "left"},
                    },
                    "right": {
                        "extends": "root",
                        "features": {"beta": True},
                        "cmake_flags": {"SHARED": "right"},
                    },
                    "leaf": {
                        "extends": ["left", "right"],
                        "cmake_flags": {"LEAF_FLAG": "yes"},
                    },
                },
            },
        )
        catalog = build_profiles.load_catalog(catalog_path)
        resolved = build_profiles.resolve_profile(catalog, "leaf")
        self.assertEqual(resolved["inheritance_chain"], ["root", "left", "right", "leaf"])
        self.assertEqual(resolved["cmake_flags"]["GE_ALPHA"], "ON")
        self.assertEqual(resolved["cmake_flags"]["GE_BETA"], "ON")
        self.assertEqual(resolved["cmake_flags"]["SHARED"], "right")
        self.assertEqual(resolved["cmake_flags"]["ROOT_FLAG"], "1")
        self.assertEqual(resolved["cmake_flags"]["LEAF_FLAG"], "yes")

    def test_cycle_detection_reports_cycle_path(self) -> None:
        catalog_path = _write_json(
            self.root / "cycle.json",
            {
                "schema_version": 1,
                "feature_flags": {"alpha": "GE_ALPHA"},
                "profiles": {
                    "first": {"extends": "second"},
                    "second": {"extends": "third"},
                    "third": {"extends": "first"},
                },
            },
        )
        catalog = build_profiles.load_catalog(catalog_path)
        with self.assertRaises(build_profiles.BuildProfileError) as context:
            build_profiles.validate_catalog(catalog)
        self.assertIn("Inheritance cycle detected", str(context.exception))
        self.assertIn("first -> second -> third -> first", str(context.exception))

    def test_override_validation_guards(self) -> None:
        catalog_path = _write_json(
            self.root / "guards.json",
            {
                "schema_version": 1,
                "feature_flags": {"alpha": "GE_ALPHA", "beta": "GE_BETA"},
                "profiles": {
                    "guarded": {
                        "features": {"alpha": True, "beta": False},
                        "cmake_flags": {"PINNED": "yes"},
                        "locked_features": ["alpha"],
                        "locked_flags": ["PINNED"],
                        "allowed_overrides": ["alpha", "beta", "PINNED", "EXTRA"],
                    }
                },
            },
        )
        catalog = build_profiles.load_catalog(catalog_path)
        ok = build_profiles.resolve_profile(
            catalog, "guarded", overrides=["beta=ON", "EXTRA=value"]
        )
        self.assertEqual(ok["cmake_flags"]["GE_BETA"], "ON")
        self.assertEqual(ok["cmake_flags"]["EXTRA"], "value")

        with self.assertRaises(build_profiles.BuildProfileError):
            build_profiles.resolve_profile(catalog, "guarded", overrides=["alpha=OFF"])
        with self.assertRaises(build_profiles.BuildProfileError):
            build_profiles.resolve_profile(catalog, "guarded", overrides=["PINNED=no"])
        with self.assertRaises(build_profiles.BuildProfileError):
            build_profiles.resolve_profile(catalog, "guarded", overrides=["FORBIDDEN=1"])
        with self.assertRaises(build_profiles.BuildProfileError):
            build_profiles.resolve_profile(catalog, "guarded", overrides=["beta=maybe"])
        with self.assertRaises(build_profiles.BuildProfileError):
            build_profiles.resolve_profile(catalog, "guarded", overrides=["MISSING_EQUALS"])

    def test_unknown_preset_and_abstract_profile_rejected(self) -> None:
        catalog = build_profiles.load_catalog(build_profiles.kDefaultProfilesPath)
        with self.assertRaises(build_profiles.BuildProfileError):
            build_profiles.resolve_profile(catalog, "base-common")

        abstract_ok = build_profiles.resolve_profile(
            catalog, "base-common", allow_abstract=True
        )
        self.assertTrue(abstract_ok["abstract"])

        bad_presets = _write_json(
            self.root / "presets.json",
            {"configurePresets": [{"name": "only-one"}]},
        )
        with self.assertRaises(build_profiles.BuildProfileError):
            build_profiles.validate_catalog(catalog, cmake_presets_path=bad_presets)

    def test_cli_subcommands(self) -> None:
        stdout_buffer = io.StringIO()
        with redirect_stdout(stdout_buffer):
            exit_code = build_profiles.main(["list", "--json"])
        self.assertEqual(exit_code, 0)
        listed = json.loads(stdout_buffer.getvalue())
        names = [entry["name"] for entry in listed]
        self.assertNotIn("base-common", names)
        self.assertIn("low-spec-editor", names)

        stdout_buffer = io.StringIO()
        with redirect_stdout(stdout_buffer):
            exit_code = build_profiles.main(["validate", "--json"])
        self.assertEqual(exit_code, 0)
        self.assertTrue(json.loads(stdout_buffer.getvalue())["ok"])

        stdout_buffer = io.StringIO()
        with redirect_stdout(stdout_buffer):
            exit_code = build_profiles.main(
                ["resolve", "low-spec-editor", "--target", "windows"]
            )
        self.assertEqual(exit_code, 0)
        resolved = json.loads(stdout_buffer.getvalue())
        self.assertEqual(resolved["cmake_preset"], "vs2026-x64-local")
        self.assertEqual(resolved["cmake_flags"]["BUILD_PLAYER"], "OFF")
        self.assertEqual(resolved["cmake_flags"]["ENABLE_PROFILING"], "OFF")
        self.assertEqual(resolved["cmake_flags"]["ENABLE_CPU_PROFILING"], "OFF")
        self.assertEqual(resolved["cmake_flags"]["ENABLE_GPU_PROFILING"], "OFF")

        stdout_buffer = io.StringIO()
        with redirect_stdout(stdout_buffer):
            exit_code = build_profiles.main(
                [
                    "cmake-args",
                    "web-threaded",
                    "--target",
                    "web",
                    "--include-preset",
                    "--format",
                    "json",
                ]
            )
        self.assertEqual(exit_code, 0)
        args = json.loads(stdout_buffer.getvalue())
        self.assertEqual(args[:2], ["--preset", "wasm-release"])

        stderr_buffer = io.StringIO()
        with redirect_stderr(stderr_buffer):
            exit_code = build_profiles.main(["resolve", "does-not-exist"])
        self.assertEqual(exit_code, 2)
        self.assertIn("Unknown build profile", stderr_buffer.getvalue())


if __name__ == "__main__":
    unittest.main()
