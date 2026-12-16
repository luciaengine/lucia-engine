#!/usr/bin/env python3
"""Tests of benchmark.py's reduction and comparison: python3 -m unittest Tools/Benchmarks/Scenes/test_benchmark.py"""

import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import benchmark  # noqa: E402
import prepare_rockfield_lod  # noqa: E402


def raw_pose(frames, gpu_frames):
    return {"name": "a", "position": [0, 0, 0], "yawDeg": 0, "pitchDeg": 0, "frameMs": frames, "cpuMs": frames,
            "waitMs": [0.0] * len(frames),
            "profiledFrames": [{"distinctGpuMs": sum(p[1] for p in passes if p[2]), "passes": passes}
                               for passes in gpu_frames]}


def result(sha, frame_ms, pass_ms=1.0, valid=True):
    pose = benchmark.reduce_pose(raw_pose([frame_ms] * 10, [[["Shadow.Cascade0", pass_ms, True]]] * 4), [])
    return {"buildSha": sha, "machine": {"gpu": {"name": "gpu"}}, "resolution": [1920, 1080],
            "scenes": {"Forest": {"valid": valid, "poses": [pose]}}}


class RockfieldLodTests(unittest.TestCase):
    def test_prepare_keeps_the_control_and_changes_only_rock_bias(self):
        fixed = ('[scene name="Rockfield" version=1]\n'
                 '[entity id="rock_0"]\nLODGroup.Bias = 16\n'
                 '[entity id="other"]\nLODGroup.Bias = 16\n')
        config = {"startupScene": "Scenes/Rockfield.scene", "window": {"vsync": False}}
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source"
            output = Path(directory) / "output"
            scenes = source / "Assets/Scenes"
            scenes.mkdir(parents=True)
            fixed_scene = scenes / "Rockfield.scene"
            fixed_scene.write_text(fixed, encoding="utf-8")
            (source / "game.config").write_text(json.dumps(config), encoding="utf-8")

            with patch.object(prepare_rockfield_lod, "ROCK_COUNT", 1):
                prepare_rockfield_lod.prepare(source, output)

            self.assertEqual(fixed_scene.read_text(encoding="utf-8"), fixed)
            self.assertEqual((output / "Assets/Scenes/Rockfield.scene").read_text(encoding="utf-8"), fixed)
            detail_scene = output / "Assets/Scenes/RockfieldAutoLOD.scene"
            self.assertEqual(detail_scene.read_text(encoding="utf-8"),
                             fixed.replace("LODGroup.Bias = 16", "LODGroup.Bias = 1", 1))
            self.assertEqual(json.loads((output / "game-fixed-lod0.config").read_text(encoding="utf-8")), config)
            self.assertEqual(json.loads((output / "game.config").read_text(encoding="utf-8")),
                             {**config, "startupScene": "Scenes/RockfieldAutoLOD.scene"})

            no_prepass = Path(directory) / "no-prepass"
            material = scenes.parent / "Rock.material"
            material.write_text('{"lightingModel":"PBR"}', encoding="utf-8")
            with patch.object(prepare_rockfield_lod, "ROCK_COUNT", 1):
                prepare_rockfield_lod.prepare(source, no_prepass, no_prepass=True)

            default_config = json.loads((no_prepass / "game.config").read_text(encoding="utf-8"))
            graph = no_prepass / "Assets" / default_config.pop("renderPipeline")
            prepass_config = no_prepass / "game-with-prepass.config"
            self.assertEqual(default_config, json.loads(prepass_config.read_text(encoding="utf-8")))
            self.assertEqual(material.read_bytes(), (no_prepass / "Assets/Rock.material").read_bytes())
            edited_graph = json.loads(graph.read_text(encoding="utf-8"))
            prepass = next(node for node in edited_graph["passes"] if node["type"] == "DepthPrepass")
            self.assertIs(prepass["enabled"], False)
            prepass["enabled"] = True
            stock = prepare_rockfield_lod.REPO_ROOT / "Engine/Assets" / prepare_rockfield_lod.FORWARD_PLUS
            self.assertEqual(edited_graph, json.loads(stock.read_text(encoding="utf-8")))

    def test_no_prepass_requires_the_stock_graph(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(ValueError, "requires the stock ForwardPlus"):
                prepare_rockfield_lod.rockfield_no_prepass(
                    {"renderPipeline": "RenderPipelines/Custom.rendergraph"}, Path(directory)
                )

    def test_rejects_duplicate_rock_entity(self):
        row = '[entity id="rock_0"]\nLODGroup.Bias = 16\n'
        with self.assertRaisesRegex(ValueError, "Duplicate rock entity rock_0"):
            prepare_rockfield_lod.rockfield_detail_scene(row * 2)


class ReduceTests(unittest.TestCase):
    def test_percentile_is_nearest_rank(self):
        values = list(range(1, 101))
        self.assertEqual(benchmark.percentile(values, 0.99), 99)
        self.assertEqual(benchmark.percentile(values, 0.5), 50)
        self.assertEqual(benchmark.percentile([7.0], 0.99), 7.0)

    def test_pose_counts_each_gpu_measurement_once_and_names_missing_passes(self):
        frames = [[["DDGI.Trace", 2.0, True], ["Shared", 5.0, False], ["Shadow", 1.0, True]]] * 3
        pose = benchmark.reduce_pose(raw_pose([10.0, 12.0, 30.0], frames), ["DDGI", "Ocean"])
        self.assertEqual(pose["frameMs"]["median"], 12.0)
        self.assertEqual(pose["frameMs"]["p99"], 30.0)
        self.assertEqual(pose["gpuMs"]["median"], 3.0)
        self.assertEqual([p["name"] for p in pose["passes"]], ["DDGI.Trace", "Shadow"])
        self.assertEqual(pose["missingPasses"], ["Ocean"])

    def test_city_requires_at_least_one_profiled_pose_with_cluster_splits(self):
        monitor = "ClusterLOD.SplitInstances"
        poses = [raw_pose([10.0], [[["World", 2.0, True]]]) for _ in range(2)]
        settings = {"scene": "City.scene", "poses": [], "requiredActiveMonitors": [monitor]}
        manifest = {"resolution": [1920, 1080], "run": {}}

        def run_player(command, stdout, **_):
            stdout.write("VulkanDevice: Created window swapchain 1920x1080, presentMode=IMMEDIATE\n")
            Path(command[-1]).write_text(json.dumps({"poses": poses}))
            return SimpleNamespace(returncode=0)

        with tempfile.TemporaryDirectory() as folder, patch.object(benchmark.subprocess, "run", run_player):
            work = Path(folder)
            poses[1]["monitorPeaks"] = {monitor: 0}
            inactive = benchmark.run_scene("City", settings, manifest, work, work / "Player", work, 10, False)
            self.assertFalse(inactive["valid"])
            self.assertIn(monitor, inactive["problems"][0])
            poses[1]["monitorPeaks"] = {monitor: 12}
            active = benchmark.run_scene("City", settings, manifest, work, work / "Player", work, 10, False)
            self.assertTrue(active["valid"])
            self.assertEqual(active["poses"][1]["monitorPeaks"], {monitor: 12})

    def test_stalled_pose_with_large_idle_wait_gap_marks_scene_invalid(self):
        pose = raw_pose([30.659], [[["World", 10.752, True]]])
        pose["cpuMs"] = [3.724]
        pose["waitMs"] = [25.0]
        settings = {"scene": "OpenWorld.scene", "poses": []}
        manifest = {"resolution": [1920, 1080], "run": {}}

        def run_player(command, stdout, **_):
            stdout.write("VulkanDevice: Created window swapchain 1920x1080, presentMode=IMMEDIATE\n")
            Path(command[-1]).write_text(json.dumps({"poses": [pose]}))
            return SimpleNamespace(returncode=0)

        with tempfile.TemporaryDirectory() as folder, patch.object(benchmark.subprocess, "run", run_player):
            work = Path(folder)
            stalled = benchmark.run_scene("OpenWorld", settings, manifest, work, work / "Player", work, 10, False)
            self.assertFalse(stalled["valid"])
            self.assertTrue(any("stalled outside CPU/GPU work" in problem for problem in stalled["problems"]))
            pose["frameMs"] = [11.2]
            clean = benchmark.run_scene("OpenWorld", settings, manifest, work, work / "Player", work, 10, False)
            self.assertTrue(clean["valid"])


class LogTests(unittest.TestCase):
    def test_a_missing_component_type_is_reported_once(self):
        log = "\n".join(["[1] [WARN] [T:1] Scene: no registered type is named 'EZTree' (on 'a')"] * 3 +
                         ["[2] [INFO] [T:1] VulkanDevice: Created window swapchain 1920x1080, VkFormat=50"])
        self.assertEqual(benchmark.feature_failures(log), ["Scene: no registered type is named 'EZTree' (on 'a')"])
        self.assertEqual(benchmark.parse_swapchain(log)[:2], (1920, 1080))

    def test_the_metal_swapchain_line_gives_the_size_and_present_mode(self):
        log = "\n".join([
            "[1] [INFO] [T:1] MetalSwapchain: Created window swapchain 1920x1080, MTLPixelFormat=80 TextureFormat=5 "
            "images=3 presentMode=IMMEDIATE displayPaced=false",
            "[2] [INFO] [T:1] [Startup] Swapchain: 0.3ms"])
        self.assertEqual(benchmark.parse_swapchain(log), (1920, 1080, "IMMEDIATE"))
        log += "\n[3] [INFO] [T:1] MetalSwapchain: presentMode=FIFO displayPaced=true"
        self.assertEqual(benchmark.parse_swapchain(log), (1920, 1080, "FIFO"))


class CompareTests(unittest.TestCase):
    def test_an_invalid_steam_run_cannot_be_compared_or_used_for_noise(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "result.json"
            hot = result("a", 10.0)
            hot["steamTelemetry"] = {"valid": False, "problems": ["GPU was throttled"]}
            path.write_text(json.dumps(hot))
            with self.assertRaisesRegex(SystemExit, "GPU was throttled"):
                benchmark.command_compare(SimpleNamespace(base=path, head=path))
            with self.assertRaisesRegex(SystemExit, "GPU was throttled"):
                benchmark.command_noise(SimpleNamespace(results=[path, path]))

    def test_an_invalid_scene_cannot_be_used_for_noise(self):
        with tempfile.TemporaryDirectory() as folder:
            good = Path(folder) / "good.json"
            bad = Path(folder) / "bad.json"
            good.write_text(json.dumps(result("a", 10.0)))
            stalled = result("a", 30.659, valid=False)
            stalled["scenes"]["Forest"]["problems"] = ["pose 'shore' stalled outside CPU/GPU work"]
            bad.write_text(json.dumps(stalled))
            with self.assertRaisesRegex(SystemExit, "invalid scene"):
                benchmark.command_noise(SimpleNamespace(results=[str(good), str(bad)], out=str(Path(folder) / "noise.json")))

    def test_a_slowdown_beyond_the_threshold_is_a_regression_and_within_it_is_not(self):
        _, regressions, _ = benchmark.compare(result("a", 10.0), result("b", 10.2), None)
        self.assertEqual(regressions, [])
        _, regressions, _ = benchmark.compare(result("a", 10.0), result("b", 11.0), None)
        self.assertIn("frameMs.median", [r["metric"] for r in regressions])

    def test_a_tiny_pass_is_never_flagged(self):
        _, regressions, _ = benchmark.compare(result("a", 10.0, pass_ms=0.04), result("b", 10.0, pass_ms=0.28), None)
        self.assertEqual([r for r in regressions if r["metric"].startswith("pass:")], [])

    def test_tile_passes_compare_as_one_sum(self):
        base, head = result("a", 10.0), result("b", 10.0)
        base["scenes"]["Forest"]["poses"][0]["passes"] = [{"name": "Depth.View2.Tile3", "medianMs": 2.0},
                                                          {"name": "Depth.View2.Tile9", "medianMs": 2.0}]
        head["scenes"]["Forest"]["poses"][0]["passes"] = [{"name": "Depth.View2.Tile4", "medianMs": 2.0},
                                                          {"name": "Depth.View2.Tile9", "medianMs": 2.0}]
        rows, regressions, _ = benchmark.compare(base, head, None)
        self.assertEqual([r["metric"] for r in rows if r["metric"].startswith("pass:")], ["pass:Depth.View2.Tile*"])
        self.assertEqual(regressions, [])

    def test_comparison_with_no_valid_pose_returns_failure(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder) / "base.json"
            head = Path(folder) / "head.json"
            base.write_text(json.dumps(result("a", 10.0, valid=False)))
            head.write_text(json.dumps(result("b", 10.0, valid=False)))
            args = SimpleNamespace(base=base, head=head, noise=None, all_passes=False)
            self.assertEqual(benchmark.command_compare(args), 1)

    def test_a_missing_pose_is_reported_when_its_scene_still_compares(self):
        base, head = result("a", 10.0), result("b", 10.0)
        poses = base["scenes"]["Forest"]["poses"]
        poses.append(dict(poses[0], name="edge"))
        rows, regressions, missing = benchmark.compare(base, head, None)
        self.assertTrue(rows)
        self.assertFalse(regressions)
        self.assertEqual(missing, [("Forest", "edge")])

    def test_a_scene_that_became_invalid_is_reported(self):
        _, _, missing = benchmark.compare(result("a", 10.0), result("b", 10.0, valid=False), None)
        self.assertEqual(missing, [("Forest", "a")])

    def test_noise_raises_the_threshold_of_a_noisy_metric(self):
        with tempfile.TemporaryDirectory() as folder:
            paths = []
            for i, frame_ms in enumerate([10.0, 10.8, 9.2, 10.4, 9.6]):
                path = Path(folder) / f"r{i}.json"
                path.write_text(json.dumps(result("a", frame_ms)))
                paths.append(str(path))
            out = Path(folder) / "noise.json"
            benchmark.command_noise(SimpleNamespace(results=paths, out=str(out)))
            noise = json.loads(out.read_text())
        threshold = noise["metrics"]["Forest|a|frameMs.median"]["thresholdPct"]
        self.assertGreater(threshold, benchmark.DEFAULT_THRESHOLD_PCT)
        _, regressions, _ = benchmark.compare(result("a", 10.0), result("b", 10.5), noise)
        self.assertNotIn("frameMs.median", [r["metric"] for r in regressions])


class ContentTests(unittest.TestCase):
    def test_benchmark_preserves_existing_work_and_releases_its_project(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            source = root / "source"
            source.mkdir()
            (source / "benchmark.json").write_text(json.dumps({
                "scenes": {"Forest": {}}, "resolution": [1920, 1080], "run": {},
            }))
            font = root / "font.ttf"
            font.write_bytes(b"font")
            player = root / "Player"
            player.touch()
            work = root / "work"
            existing = work / "project"
            existing.mkdir(parents=True)
            sentinel = existing / "personal-file.txt"
            sentinel.write_text("keep this")
            args = SimpleNamespace(
                player=player, scenes="Forest", max_load=0, out=root / "result.json", work=work,
                label="", build_sha="a", configuration="Release", timeout=1.0, keep_project=False,
                lock_file=str(root / "bench.lock"),
            )

            projects = []

            def run_scene(name, scene_config, manifest, project, *unused):
                self.assertNotEqual(project, existing)
                self.assertEqual((project / "Assets/Fonts/font.ttf").read_bytes(), b"font")
                projects.append(project)
                if len(projects) == 2:
                    raise RuntimeError("test scene failed")
                return {"valid": True, "poses": [], "problems": []}

            with patch.object(benchmark, "PROJECT", source), patch.object(benchmark, "FONT_SOURCE", font), \
                    patch.object(benchmark, "gpu_info", return_value={}), patch.object(benchmark, "run_scene", run_scene):
                self.assertEqual(benchmark.command_run(args), 0)
                with self.assertRaisesRegex(RuntimeError, "test scene failed"):
                    benchmark.command_run(args)

            self.assertEqual(sentinel.read_text(), "keep this")
            self.assertEqual(len(projects), 2)
            self.assertNotEqual(projects[0], projects[1])
            self.assertFalse(any(project.exists() for project in projects))

    def test_every_building_is_unique_and_valid_gltf(self):
        first, second = benchmark.building_gltf(0), benchmark.building_gltf(1)
        self.assertNotEqual(first["accessors"][0]["count"], second["accessors"][0]["count"])
        self.assertEqual(first["accessors"][2]["count"] % 3, 0)

    def test_benchmark_lock_blocks_concurrent_run_until_released(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            source = root / "source"
            source.mkdir()
            (source / "benchmark.json").write_text(json.dumps({
                "scenes": {"Forest": {}}, "resolution": [1920, 1080], "run": {},
            }))
            player = root / "Player"
            player.touch()
            lock = root / "bench.lock"
            args = SimpleNamespace(
                player=player, scenes="Forest", max_load=0, out=root / "result.json", work=root / "work",
                label="second", build_sha="a", configuration="Release", timeout=1.0, keep_project=False,
                lock_file=str(lock),
            )
            with benchmark.acquire_benchmark_lock(lock, label="holder-a"):
                with self.assertRaisesRegex(SystemExit, "holder-a"):
                    with benchmark.acquire_benchmark_lock(lock, label="holder-b"):
                        pass
                with self.assertRaisesRegex(SystemExit, "holder-a"):
                    with patch.object(benchmark, "PROJECT", source):
                        benchmark.command_run(args)
            with benchmark.acquire_benchmark_lock(lock, label="holder-b"):
                self.assertIn("holder-b", lock.read_text(encoding="utf-8"))

    def test_benchmark_lock_can_be_disabled(self):
        with tempfile.TemporaryDirectory() as folder:
            lock = Path(folder) / "bench.lock"
            with benchmark.acquire_benchmark_lock("none", label="a"):
                with benchmark.acquire_benchmark_lock("none", label="b"):
                    pass
            self.assertFalse(lock.exists())


if __name__ == "__main__":
    unittest.main()
