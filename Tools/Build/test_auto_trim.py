#!/usr/bin/env python3
"""Unit tests for Tools/Build/auto_trim.py."""

from __future__ import annotations

import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import auto_trim


def _write_file(path: Path, content: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")
    return path


def _sample_manifest() -> dict:
    return {
        "modules": {
            "Types": {
                "core": True,
                "depends_on": [],
            },
            "Rendering": {
                "core": True,
                "depends_on": ["Types"],
                "shaders": ["Shaders/base_lit.shaderpkg"],
            },
            "Physics": {
                "depends_on": ["Types"],
                "component_prefixes": ["Rigidbody", "Collider"],
                "script_tokens": ["PhysicsWorld"],
            },
            "PhysicsECS": {
                "depends_on": ["Physics", "Types"],
                "component_prefixes": ["Rigidbody"],
            },
            "Audio": {
                "depends_on": ["Types"],
                "asset_extensions": [".wav"],
                "component_prefixes": ["AudioSource"],
                "permissions": ["audio_playback"],
            },
            "Networking": {
                "depends_on": ["Types"],
                "component_prefixes": ["NetworkIdentity"],
                "permissions": ["network"],
                "script_tokens": ["HttpClient"],
            },
            "Ocean": {
                "depends_on": ["Rendering"],
                "render_pass_types": ["OceanRender"],
                "shaders": ["Shaders/ocean.shaderpkg"],
            },
            "Terrain": {
                "depends_on": ["Rendering"],
                "component_prefixes": ["Terrain"],
                "render_pass_types": ["TerrainUpload"],
                "shaders": ["Shaders/terrain.shaderpkg"],
            },
            "DebugTools": {
                "depends_on": ["Types"],
                "always_for_targets": ["desktop"],
            },
        },
        "shaders": [
            "Shaders/base_lit.shaderpkg",
            "Shaders/ocean.shaderpkg",
            "Shaders/terrain.shaderpkg",
            "Shaders/unused_fx.shaderpkg",
        ],
    }


class AutoTrimTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp_dir = tempfile.TemporaryDirectory()
        self.root = Path(self.temp_dir.name)
        self.manifest_path = _write_file(
            self.root / "manifest.json",
            json.dumps(_sample_manifest(), indent=2),
        )
        self.graph = auto_trim.load_manifest_graph(self.manifest_path)

    def tearDown(self) -> None:
        self.temp_dir.cleanup()

    def _create_basic_project(self) -> Path:
        project_dir = self.root / "project"
        _write_file(
            project_dir / "game.config",
            json.dumps(
                {
                    "gameName": "TrimSample",
                    "startupScene": "Assets/Scenes/Main.scene",
                    "renderPipeline": "Assets/RenderPipelines/Main.rendergraph",
                }
            ),
        )
        _write_file(
            project_dir / "Assets/Scenes/Main.scene",
            "\n".join(
                [
                    '[scene name="Main" version=1]',
                    "; NetworkIdentity.ignored = true",
                    '[entity id="player"]',
                    "Rigidbody.mass = 2.0",
                    'Name.value = "Player"',
                ]
            ),
        )
        _write_file(
            project_dir / "Assets/RenderPipelines/Main.rendergraph",
            json.dumps(
                {
                    "passes": [
                        {
                            "id": "MainOpaque",
                            "type": "ForwardOpaque",
                            "enabled": True,
                            "shaderPkg": "Shaders/custom_opaque.shaderpkg",
                        },
                        {
                            "id": "DisabledOcean",
                            "type": "OceanRender",
                            "enabled": False,
                            "shaderPkg": "Shaders/ocean.shaderpkg",
                        },
                    ]
                }
            ),
        )
        _write_file(
            project_dir / "Assets/Materials/Rock.material",
            json.dumps(
                {
                    "materialName": "Rock",
                    "surfaceShader": "Surfaces/standard_pbr.glsl",
                    "textures": {"albedo": "Textures/rock.png"},
                }
            ),
        )
        _write_file(
            project_dir / "Assets/Scripts/Controller.cs",
            "\n".join(
                [
                    "// HttpClient ignored in comment",
                    "using Lucia.Audio;",
                    "class Controller {",
                    '    string fx = "Shaders/hud_overlay.shaderpkg";',
                    "    void Capture() { Microphone.Start(); }",
                    "}",
                ]
            ),
        )
        return project_dir

    def test_transitive_closure_disabled_pass_and_why_kept_chains(self) -> None:
        project_dir = self._create_basic_project()
        report = auto_trim.analyze_project(project_dir, self.graph, target="web")

        self.assertEqual(
            report["required_modules"],
            ["Audio", "Physics", "PhysicsECS", "Rendering", "Types"],
        )
        removable_names = [entry["module"] for entry in report["removable_modules"]]
        self.assertEqual(removable_names, ["DebugTools", "Networking", "Ocean", "Terrain"])

        self.assertIn("Shaders/base_lit.shaderpkg", report["required_shaders"])
        self.assertIn("Shaders/custom_opaque.shaderpkg", report["required_shaders"])
        self.assertIn("Shaders/hud_overlay.shaderpkg", report["required_shaders"])
        self.assertNotIn("Shaders/ocean.shaderpkg", report["required_shaders"])

        removable_shader_map = {
            entry["shader"]: entry["reason"] for entry in report["removable_shaders"]
        }
        self.assertIn("disabled rendergraph pass DisabledOcean", removable_shader_map["Shaders/ocean.shaderpkg"])
        self.assertIn("Shaders/terrain.shaderpkg", removable_shader_map)
        self.assertIn("Shaders/unused_fx.shaderpkg", removable_shader_map)

        physics_chain = report["why_kept"]["modules"]["Physics"]
        self.assertTrue(physics_chain[0].startswith("scene:Assets/Scenes/Main.scene:Rigidbody.mass"))
        self.assertEqual(
            report["why_kept"]["modules"]["PhysicsECS"],
            ["scene:Assets/Scenes/Main.scene:Rigidbody.mass"],
        )

        audio_chain = report["why_kept"]["modules"]["Audio"]
        self.assertEqual(audio_chain, ["script:Assets/Scripts/Controller.cs:using Lucia.Audio"])

        capabilities = {entry["capability"]: entry["platform_name"] for entry in report["permissions"]}
        self.assertEqual(capabilities, {"audio_capture": "microphone", "audio_playback": "audio-playback"})

    def test_target_specific_always_modules_and_permission_names(self) -> None:
        project_dir = self.root / "net_project"
        _write_file(
            project_dir / "Assets/Scripts/Net.cs",
            "class Net { void Start() { HttpClient client; CameraCapture cam; } }\n",
        )

        desktop_report = auto_trim.analyze_project(project_dir, self.graph, target="desktop")
        self.assertIn("DebugTools", desktop_report["required_modules"])
        self.assertIn("Networking", desktop_report["required_modules"])

        android_report = auto_trim.analyze_project(project_dir, self.graph, target="android")
        self.assertNotIn("DebugTools", android_report["required_modules"])
        android_perms = {entry["platform_name"] for entry in android_report["permissions"]}
        self.assertEqual(
            android_perms,
            {"android.permission.CAMERA", "android.permission.INTERNET"},
        )

        ios_report = auto_trim.analyze_project(project_dir, self.graph, target="ios")
        ios_perms = {entry["platform_name"] for entry in ios_report["permissions"]}
        self.assertEqual(
            ios_perms,
            {"NSCameraUsageDescription", "NSLocalNetworkUsageDescription"},
        )

    def test_deterministic_json_and_cmake_emission(self) -> None:
        project_dir = self._create_basic_project()
        json_first = self.root / "out1.json"
        json_second = self.root / "out2.json"
        cmake_out = self.root / "trim.cmake"

        first_exit = auto_trim.main(
            [
                "--project",
                str(project_dir),
                "--manifest",
                str(self.manifest_path),
                "--target",
                "android",
                "--emit-json",
                str(json_first),
                "--emit-cmake",
                str(cmake_out),
            ]
        )
        second_exit = auto_trim.main(
            [
                "--project",
                str(project_dir),
                "--manifest",
                str(self.manifest_path),
                "--target",
                "android",
                "--emit-json",
                str(json_second),
            ]
        )
        self.assertEqual(first_exit, 0)
        self.assertEqual(second_exit, 0)
        self.assertEqual(json_first.read_text(encoding="utf-8"), json_second.read_text(encoding="utf-8"))

        cmake_text = cmake_out.read_text(encoding="utf-8")
        self.assertIn('set(GE_TRIM_TARGET "android"', cmake_text)
        self.assertIn("GE_TRIM_ENABLE_PHYSICS ON", cmake_text)
        self.assertIn("GE_TRIM_ENABLE_NETWORKING OFF", cmake_text)
        self.assertIn('set(GE_TRIM_STRIPPED_MODULES "DebugTools" "Networking" "Ocean" "Terrain")', cmake_text)

    def test_json_scene_prefab_and_loose_asset_detection(self) -> None:
        project_dir = self.root / "json_project"
        _write_file(
            project_dir / "Assets/Prefabs/Bot.prefab",
            json.dumps(
                {
                    "entities": [
                        {
                            "components": {
                                "Terrain": {},
                                "AudioSource": {},
                            }
                        }
                    ]
                }
            ),
        )
        report = auto_trim.analyze_project(project_dir, self.graph, target="web")
        self.assertIn("Terrain", report["required_modules"])
        self.assertIn("Audio", report["required_modules"])
        self.assertIn("Shaders/terrain.shaderpkg", report["required_shaders"])

    def test_strip_conflict_returns_nonzero(self) -> None:
        project_dir = self.root / "conflict_project"
        _write_file(
            project_dir / "game.config",
            json.dumps(
                {
                    "modules": ["Networking"],
                    "stripModules": ["Networking"],
                }
            ),
        )
        exit_code = auto_trim.main(
            [
                "--project",
                str(project_dir),
                "--manifest",
                str(self.manifest_path),
                "--target",
                "web",
            ]
        )
        self.assertEqual(exit_code, 1)

    def test_cmake_discovery_maps_multi_target_and_ignores_test_targets(self) -> None:
        engine_root = self.root / "engine"
        _write_file(
            engine_root / "Engine/Modules/Types/CMakeLists.txt",
            "add_library(Types INTERFACE)\n",
        )
        _write_file(
            engine_root / "Engine/Modules/Rendering/CMakeLists.txt",
            "\n".join(
                [
                    "add_library(GameEngineRendering OBJECT Source/Renderer.cpp)",
                    "target_link_libraries(GameEngineRendering PUBLIC Types)",
                    "if(BUILD_TESTING)",
                    "    add_library(RenderingTestSupport STATIC Test.cpp)",
                    "    target_link_libraries(RenderingTestSupport PUBLIC FakeOnlyInTests)",
                    "endif()",
                ]
            ),
        )
        _write_file(
            engine_root / "Engine/Modules/Physics/CMakeLists.txt",
            "\n".join(
                [
                    "add_library(Physics OBJECT Source/World.cpp)",
                    "# target_link_libraries(Physics PUBLIC Rendering)",
                    "target_link_libraries(Physics PUBLIC Types)",
                ]
            ),
        )
        _write_file(
            engine_root / "Engine/Modules/Ocean/CMakeLists.txt",
            "\n".join(
                [
                    "add_library(Ocean OBJECT Source/Ocean.cpp)",
                    "target_link_libraries(Ocean PUBLIC GameEngineRendering)",
                ]
            ),
        )
        graph = auto_trim.discover_cmake_graph(engine_root)
        self.assertEqual(graph.modules["Rendering"].depends_on, ("Types",))
        self.assertEqual(graph.modules["Physics"].depends_on, ("Types",))
        self.assertEqual(graph.modules["Ocean"].depends_on, ("Rendering",))

    def test_manifest_rejects_unknown_dependency_and_bad_target(self) -> None:
        bad_dep = _write_file(
            self.root / "bad_dep.json",
            json.dumps({"modules": {"Only": {"depends_on": ["Missing"]}}}),
        )
        with self.assertRaises(auto_trim.AutoTrimError):
            auto_trim.load_manifest_graph(bad_dep)

        bad_target = _write_file(
            self.root / "bad_target.json",
            json.dumps({"modules": {"Only": {"always_for_targets": ["toaster"]}}}),
        )
        with self.assertRaises(auto_trim.AutoTrimError):
            auto_trim.load_manifest_graph(bad_target)

    def test_path_traversal_rejected_for_refs_and_symlinks(self) -> None:
        for bad_path in (
            "../secret.shaderpkg",
            "Assets/../../etc/passwd",
            "/etc/passwd",
            "C:/Windows/system32.shaderpkg",
            "Shaders/bad\x00.shaderpkg",
        ):
            with self.assertRaises(auto_trim.PathTraversalError):
                auto_trim.normalize_relative_path(bad_path)

        project_dir = self.root / "bad_ref_project"
        _write_file(
            project_dir / "game.config",
            json.dumps({"startupScene": "../../escape.scene"}),
        )
        with self.assertRaises(auto_trim.PathTraversalError):
            auto_trim.analyze_project(project_dir, self.graph, target="web")

        symlink_project = self.root / "symlink_project"
        symlink_project.mkdir(parents=True)
        outside = _write_file(self.root / "outside.scene", '[entity id="out"]\n')
        (symlink_project / "escape.scene").symlink_to(outside)
        with self.assertRaises(auto_trim.PathTraversalError):
            auto_trim.analyze_project(symlink_project, self.graph, target="web")

    def test_verify_cooked_soundness_gate_passes_and_catches_violations(self) -> None:
        project_dir = self._create_basic_project()
        report = auto_trim.analyze_project(project_dir, self.graph, target="web")

        clean_cooked = self.root / "cooked_clean"
        for shader in report["required_shaders"]:
            _write_file(clean_cooked / shader, "stub")
        _write_file(
            clean_cooked / "trim_manifest.json",
            json.dumps(
                {
                    "modules": report["required_modules"],
                    "shaders": report["required_shaders"],
                    "permissions": [entry["platform_name"] for entry in report["permissions"]],
                }
            ),
        )
        clean_result = auto_trim.verify_cooked_bundle(clean_cooked, report, self.graph)
        self.assertTrue(clean_result["ok"])
        self.assertEqual(clean_result["violation_count"], 0)

        broken_cooked = self.root / "cooked_broken"
        _write_file(broken_cooked / "Shaders/base_lit.shaderpkg", "stub")
        _write_file(broken_cooked / "Shaders/ocean.shaderpkg", "stub")
        _write_file(
            broken_cooked / "Assets/Scenes/Leaked.scene",
            "NetworkIdentity.port = 9000\n",
        )
        _write_file(
            broken_cooked / "trim_manifest.json",
            json.dumps(
                {
                    "modules": ["Types", "Rendering", "Ocean"],
                    "shaders": ["Shaders/base_lit.shaderpkg", "Shaders/ocean.shaderpkg"],
                    "permissions": [],
                    "references": ["Shaders/terrain.shaderpkg"],
                }
            ),
        )
        broken_result = auto_trim.verify_cooked_bundle(broken_cooked, report, self.graph)
        self.assertFalse(broken_result["ok"])
        violation_kinds = {entry["kind"] for entry in broken_result["violations"]}
        self.assertIn("stripped_module_included", violation_kinds)
        self.assertIn("stripped_module_referenced", violation_kinds)
        self.assertIn("missing_required_module", violation_kinds)
        self.assertIn("stripped_shader_included", violation_kinds)
        self.assertIn("stripped_shader_referenced", violation_kinds)
        self.assertIn("missing_required_shader", violation_kinds)
        self.assertIn("missing_required_permission", violation_kinds)

        cli_exit = auto_trim.main(
            [
                "--project",
                str(project_dir),
                "--manifest",
                str(self.manifest_path),
                "--target",
                "web",
                "--verify-cooked",
                str(broken_cooked),
            ]
        )
        self.assertEqual(cli_exit, 1)

    def test_verify_cooked_rejects_traversal_in_manifest(self) -> None:
        project_dir = self._create_basic_project()
        report = auto_trim.analyze_project(project_dir, self.graph, target="web")
        bad_cooked = self.root / "cooked_traversal"
        _write_file(
            bad_cooked / "trim_manifest.json",
            json.dumps({"shaders": ["../outside.shaderpkg"]}),
        )
        with self.assertRaises(auto_trim.PathTraversalError):
            auto_trim.verify_cooked_bundle(bad_cooked, report, self.graph)

    def test_real_repository_smoke_project_analysis(self) -> None:
        repo_root = Path(__file__).resolve().parents[2]
        smoke_project = repo_root / "Tools" / "Web" / "smoke-project"
        if not (repo_root / "Engine" / "Modules").is_dir() or not smoke_project.is_dir():
            self.skipTest("Repository smoke-project or Engine/Modules unavailable")
        graph = auto_trim.discover_cmake_graph(repo_root)
        report = auto_trim.analyze_project(smoke_project, graph, target="web")
        self.assertIn("Rendering", report["required_modules"])
        self.assertIn("Audio", report["required_modules"])
        self.assertIn("Particles", report["required_modules"])
        self.assertIn("GaussianSplatting", report["required_modules"])
        self.assertTrue(
            any(
                "Web.rendergraph:pass:GaussianSplatting" in step
                for step in report["why_kept"]["modules"]["GaussianSplatting"]
            )
        )
        self.assertIn("Physics", report["required_modules"])
        self.assertIn(
            "module:TerrainECS", report["why_kept"]["modules"]["Physics"]
        )
        removable = {entry["module"] for entry in report["removable_modules"]}
        for expected_removable in (
            "AI",
            "Networking",
            "Ocean",
            "Pathfinding",
            "Scripting",
            "TileMap",
            "VCSIntegration",
        ):
            self.assertIn(expected_removable, removable)
        self.assertEqual(report["strip_conflicts"], [])


if __name__ == "__main__":
    unittest.main()
