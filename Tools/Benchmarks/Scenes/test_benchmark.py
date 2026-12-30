#!/usr/bin/env python3
"""Tests of benchmark.py's reduction and comparison: python3 -m unittest Tools/Benchmarks/Scenes/test_benchmark.py"""

import hashlib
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
        self.assertEqual(benchmark.summarize(values)["p95"], 95)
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

    def test_offscreen_requires_the_actual_target_and_terminal_encode(self):
        manifest = {"resolution": [1920, 1080], "run": {"offscreen": True}}
        settings = {"scene": "Interior.scene", "poses": []}
        pose = raw_pose([5.0], [[["FinalSRGBEncode", 4.0, True]] for _ in range(2)])
        raw = {"poses": [pose], "offscreen": True}
        line = "Runtime: Offscreen output 1920x1080 backend=Metal format=BGRA8_UNORM"

        def run_player(command, stdout, **_):
            stdout.write(line)
            Path(command[-1]).write_text(json.dumps(raw))
            return SimpleNamespace(returncode=0)

        with tempfile.TemporaryDirectory() as folder, patch.object(benchmark.subprocess, "run", run_player):
            work = Path(folder)
            args = ("Interior", settings, manifest, work, work / "Player", work, 10, False)
            self.assertTrue(benchmark.run_scene(*args)["valid"])
            raw["offscreen"] = False
            self.assertFalse(benchmark.run_scene(*args)["valid"])
            raw["offscreen"] = True
            pose["profiledFrames"][0]["passes"][0][0] = "Unrelated"
            self.assertFalse(benchmark.run_scene(*args)["valid"])
            pose["profiledFrames"][0]["passes"][0][0] = "FinalSRGBEncode"
            line = "MetalSwapchain: Created window swapchain 1920x1080, presentMode=IMMEDIATE"
            self.assertFalse(benchmark.run_scene(*args)["valid"])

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


class MacCpuLoadTests(unittest.TestCase):
    def test_removes_player_cpu_from_host_busy_time(self):
        before = (5.0, (200, 300, 1000, 0), 40.0)
        after = (7.0, (700, 500, 2290, 10), 46.5)
        sample = benchmark.mac_cpu_load(before, after, 10, exclude_player=True)
        self.assertAlmostEqual(sample["backgroundCores"], 0.3)
        self.assertEqual(sample["playerCpuSeconds"], 6.5)
        self.assertEqual(sample["seconds"], 2.0)

    def test_rejects_missing_or_backwards_tick_counters(self):
        before = (5.0, (200, 300, 1000, 0), 40.0)
        for ticks in ((200, 300, 1000, 0), (199, 300, 2000, 0)):
            with self.subTest(ticks=ticks), self.assertRaises(OSError):
                benchmark.mac_cpu_load(before, (7.0, ticks, 40.0), 10)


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


    def test_vulkan_moltenvk_records_separate_presentation_line(self):
        log = "\n".join([
            "[mvk-info] MoltenVK version 1.4.0, supporting Vulkan version 1.4.0.",
            "[1] [INFO] [T:1] macOS: using MoltenVK ICD: Contents/Frameworks/MoltenVK_icd.json",
            "[1] [INFO] [T:1] VulkanDevice: Created window swapchain 1920x1080, VkFormat=50",
            "[1] [INFO] [T:1] VulkanDevice: Swapchain images=3 presentMode=FIFO_RELAXED displayPaced=true",
            "[1] [INFO] [T:1] another subsystem requested presentMode=IMMEDIATE",
        ])
        details = benchmark.swapchain_details(log)
        self.assertEqual(details["backend"], "MoltenVK")
        self.assertEqual(details["driverVersion"], "1.4.0")
        self.assertEqual(benchmark.parse_swapchain(log), (1920, 1080, "FIFO_RELAXED"))
        self.assertTrue(details["displayPaced"])

    def test_moltenvk_bundle_can_identify_its_driver_without_a_version_line(self):
        with tempfile.TemporaryDirectory() as folder:
            contents = Path(folder) / "Player.app" / "Contents"
            player = contents / "MacOS" / "Player"
            icd = contents / "Resources" / "vulkan" / "icd.d" / "MoltenVK_icd.json"
            icd.parent.mkdir(parents=True)
            icd.write_text("{}", encoding="utf-8")
            fixture = b"driver fixture"
            icd.with_name("libMoltenVK.dylib").write_bytes(fixture)
            log = f"[info] macOS: using MoltenVK ICD: {icd}\n" \
                  "[info] VulkanDevice: Created window swapchain 1920x1080, VkFormat=50\n" \
                  "[info] VulkanDevice: Swapchain images=3 presentMode=IMMEDIATE displayPaced=false"
            details = benchmark.swapchain_details(log, player)
            self.assertEqual(details["backend"], "MoltenVK")
            self.assertEqual(details["driverSha256"], hashlib.sha256(fixture).hexdigest())
            different_icd = benchmark.swapchain_details(log.replace(str(icd), str(icd) + ".external"), player)
            self.assertIsNone(different_icd["driverSha256"])

    def test_macos_gpu_discovery_supports_pci_keys_without_metal_capability(self):
        profile = {"SPDisplaysDataType": [{"sppci_model": "Apple test chip",
                   "sppci_device_type": "spdisplays_gpu", "sppci_cores": "64"}]}
        with patch.object(benchmark.subprocess, "run", side_effect=[
                SimpleNamespace(stdout=json.dumps(profile)), SimpleNamespace(stdout="26B131")]):
            gpu = benchmark.native_macos_gpu()
        self.assertEqual(gpu["name"], "Apple test chip")
        self.assertEqual(gpu["gpuCores"], "64")
        self.assertEqual(gpu["driverInfo"], "macOS build 26B131")

    def test_darwin_native_gpu_discovery_does_not_need_vulkaninfo(self):
        def probe(command, **_):
            if command[-1] == "SPDisplaysDataType":
                return SimpleNamespace(stdout=json.dumps({"SPDisplaysDataType": [{
                    "spdisplays_model": "Apple test chip", "spdisplays_device_type": "spdisplays_gpu",
                    "spdisplays_cores": "32",
                }]}))
            if command[-1] == "-buildVersion":
                return SimpleNamespace(stdout="25A100\n")
            raise FileNotFoundError(command[0])

        with patch.object(benchmark.platform, "system", return_value="Darwin"), \
                patch.object(benchmark.subprocess, "run", side_effect=probe):
            gpu = benchmark.gpu_info()
        self.assertEqual(gpu["name"], "Apple test chip")
        self.assertEqual(gpu["driver"], "Apple Metal")
        self.assertEqual(gpu["driverInfo"], "macOS build 25A100")
        self.assertEqual(gpu["source"], "system_profiler")


class MatrixTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def release(self, device, backend):
        data = result("a" * 40, 10.0, pass_ms=4.0)
        data.update(format=benchmark.RESULT_FORMAT, configuration="Release", profileSha256="b" * 64,
                    date="2026-01-02T03:04:05+00:00",
                    run={"warmupFrames": 5, "timingFrames": 10, "profiledFrames": 4})
        data["machine"] = {"device": device, "gpu": {"name": f"{backend} fixture GPU", "driver": backend,
                           "driverInfo": "driver fixture 1"}, "cpu": "test CPU", "cores": 4, "os": "fixture OS"}
        data["scenes"]["Forest"].update(scene="Scenes/Forest.scene", backend=backend, environment={}, pipeline=None,
                                        swapchain={"width": 1920, "height": 1080, "presentMode": "IMMEDIATE"})
        return data

    def write(self, name, data):
        path = self.root / name
        path.write_text(json.dumps(data), encoding="utf-8")
        return path

    def matrix(self, first, second, output="matrix.md"):
        target = self.root / output
        benchmark.command_matrix(SimpleNamespace(results=[first, second], out=target))
        return target.read_text(encoding="utf-8")

    def test_report_is_reproducible_across_input_orders_and_preserves_input_evidence(self):
        first = self.write("first.json", self.release("GPU | B", "Metal"))
        second_data = self.release("GPU A", "Vulkan")
        pose = benchmark.reduce_pose(raw_pose(list(range(10, 20)), [[["World", 5.0, True]]] * 4), [])
        second_data["scenes"]["Forest"]["poses"] = [pose]
        second = self.write("second.json", second_data)
        forward = self.matrix(first, second)
        self.assertEqual(forward, self.matrix(second, first, "reversed.md"))
        self.assertIn("GPU &#124; B", forward)
        self.assertIn("fixture OS", forward)
        self.assertIn(hashlib.sha256(first.read_bytes()).hexdigest(), forward)
        self.assertIn("| Forest | a | GPU A | 14.500 | 19.000 | 5.000 | 5.000 | 10 / 4 |", forward)

    def test_nonrelease_invalid_scene_and_telemetry_are_refused(self):
        first = self.write("base.json", self.release("base", "Metal"))
        existing = self.root / "matrix.md"
        existing.write_text("keep prior publication", encoding="utf-8")
        other = self.release("head", "Vulkan")
        other["configuration"] = "DebugFast"
        with self.assertRaisesRegex(SystemExit, "requires Release"):
            self.matrix(first, self.write("debug.json", other))
        other["configuration"] = "Release"
        other["scenes"]["Forest"].update(valid=False, problems=["Ocean did not render"])
        with self.assertRaisesRegex(SystemExit, "invalid scene 'Forest': Ocean did not render"):
            self.matrix(first, self.write("bad_scene.json", other))
        other["scenes"]["Forest"].update(valid=True, problems=[])
        other["steamTelemetry"] = {"valid": False, "problems": ["thermal limit"]}
        with self.assertRaisesRegex(SystemExit, "invalid Steam telemetry.*thermal limit"):
            self.matrix(first, self.write("bad_telemetry.json", other))
        self.assertEqual(existing.read_text(encoding="utf-8"), "keep prior publication")

    def test_mismatched_sha_profile_scene_set_pose_and_pacing_are_refused(self):
        first = self.write("base.json", self.release("base", "Metal"))
        for field in ("buildSha", "profileSha256", "pipeline", "yawDeg", "presentMode", "missing scene"):
            with self.subTest(field=field):
                other = self.release("head", "Vulkan")
                forest = other["scenes"]["Forest"]
                if field in ("buildSha", "profileSha256"):
                    other[field] = "c" * len(other[field])
                elif field == "pipeline":
                    forest[field] = {"virtualShadows": False}
                elif field == "yawDeg":
                    forest["poses"][0][field] = 15
                elif field == "presentMode":
                    forest["swapchain"][field] = "MAILBOX"
                else:
                    other["scenes"]["City"] = other["scenes"].pop("Forest")
                with self.assertRaisesRegex(SystemExit, "build SHA differs|mismatched"):
                    self.matrix(first, self.write("head.json", other))

    def test_missing_p95_or_duplicate_device_is_refused(self):
        first = self.write("base.json", self.release("base", "Metal"))
        other = self.release("head", "Vulkan")
        del other["scenes"]["Forest"]["poses"][0]["frameMs"]["p95"]
        with self.assertRaisesRegex(SystemExit, "no valid frameMs p95"):
            self.matrix(first, self.write("legacy.json", other))
        with self.assertRaisesRegex(SystemExit, "distinct device"):
            self.matrix(first, first)


class CompareTests(unittest.TestCase):
    def test_comparison_and_noise_reject_mixed_output_modes(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder) / "base.json"
            head = Path(folder) / "head.json"
            base.write_text(json.dumps(result("a", 10.0)))
            head.write_text(json.dumps(dict(result("a", 10.0), run={"offscreen": True})))
            with self.assertRaisesRegex(SystemExit, "offscreen"):
                benchmark.command_compare(SimpleNamespace(base=base, head=head))
            with self.assertRaisesRegex(SystemExit, "offscreen"):
                benchmark.command_noise(SimpleNamespace(results=[base, head]))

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

    def test_required_zero_monitors_rejects_overflow_and_missing(self):
        poses = [raw_pose([10.0], [[["World", 2.0, True]]])]
        settings = {
            "scene": "City.scene",
            "poses": [],
            "requiredZeroMonitors": ["ClusterLOD.GpuDroppedClusters", "ClusterLOD.GpuClipped"],
        }
        manifest = {"resolution": [1920, 1080], "run": {}}

        def run_player(command, stdout, **_):
            stdout.write("VulkanDevice: Created window swapchain 1920x1080, presentMode=IMMEDIATE\n")
            Path(command[-1]).write_text(json.dumps({"poses": poses}))
            return SimpleNamespace(returncode=0)

        with tempfile.TemporaryDirectory() as folder, patch.object(benchmark.subprocess, "run", run_player):
            work = Path(folder)
            args = ("City", settings, manifest, work, work / "Player", work, 10, False)
            poses[0]["monitorPeaks"] = {"ClusterLOD.GpuDroppedClusters": 0.0}
            missing = benchmark.run_scene(*args)
            self.assertFalse(missing["valid"])
            self.assertTrue(any("missed zero-overflow monitor" in p for p in missing["problems"]))

            poses[0]["monitorPeaks"] = {"ClusterLOD.GpuDroppedClusters": 3.0, "ClusterLOD.GpuClipped": 1.0}
            overflow = benchmark.run_scene(*args)
            self.assertFalse(overflow["valid"])
            self.assertTrue(any("overflow/clipping" in p for p in overflow["problems"]))

            poses[0]["monitorPeaks"] = {"ClusterLOD.GpuDroppedClusters": 0.0, "ClusterLOD.GpuClipped": 0.0}
            clean = benchmark.run_scene(*args)
            self.assertTrue(clean["valid"])

    def test_report_writes_self_contained_html_with_multi_run_data(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            base_path = root / "base.json"
            head_path = root / "head.json"
            out_path = root / "report.html"
            base = result("abc123", 10.0)
            base["label"] = "baseline"
            base["scenes"]["Forest"]["poses"][0]["monitorPeaks"] = {"ClusterLOD.GpuSelectedTriangles": 12345}
            head = result("def456", 8.5)
            head["label"] = "candidate"
            base_path.write_text(json.dumps(base), encoding="utf-8")
            head_path.write_text(json.dumps(head), encoding="utf-8")

            rc = benchmark.command_report(SimpleNamespace(results=[str(base_path), str(head_path)], out=str(out_path)))
            self.assertEqual(rc, 0)
            html_text = out_path.read_text(encoding="utf-8")
            self.assertIn("Lucia Benchmark Trace Report", html_text)
            self.assertIn("baseline", html_text)
            self.assertIn("candidate", html_text)
            self.assertIn("12345", html_text)
            self.assertIn("Forest", html_text)


if __name__ == "__main__":
    unittest.main()
