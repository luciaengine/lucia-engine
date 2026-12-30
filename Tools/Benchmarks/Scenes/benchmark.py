#!/usr/bin/env python3
"""Lucia's fixed performance benchmark: runs the Player on the benchmark scenes and compares results.

  benchmark.py run --player <Player executable> --out <result.json> [--scenes Forest,City] [--work <dir>]
  benchmark.py noise <result.json> <result.json> ... --out <noise.json>
  benchmark.py compare <base.json> <head.json> [--noise <noise.json>]
  benchmark.py matrix <result.json> <result.json> ... --out <report.md>
  benchmark.py report <result.json> [<other.json> ...] --out <report.html>

`run` prepares a work copy of Tests/Projects/PerformanceBenchmark (cooked cluster meshes, the crowd
model, render pipeline variants), then starts the Player once per scene with --benchmark, vsync off,
at the manifest's resolution. The Player holds the camera at each pose, warms up, records the frame
times with GPU profiling off and the per-pass GPU times with it on. The result holds the build SHA,
the GPU, the driver and every pose. docs/development/performance-benchmark.mdx is the guide.
Standard library only: the target machine has Python and no other tools.
"""

try:
    import fcntl
except ImportError:
    fcntl = None
import argparse
import base64
import ctypes
import datetime
import hashlib
import html
import contextlib
import json
import math
import os
import platform
import random
import re
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from functools import lru_cache
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parents[2]
PROJECT = REPO_ROOT / "Tests" / "Projects" / "PerformanceBenchmark"
FOX_SOURCE = REPO_ROOT / "Tests" / "EditorHarness" / "rg2-gate1-content" / "Assets" / "Models" / "Fox"
# The Player loads the default UI font from the project's Assets/Fonts.
FONT_SOURCE = REPO_ROOT / "Engine" / "Modules" / "UI" / "Examples" / "Resources" / "Fonts" / "Roboto-Regular.ttf"
# A Player log line that holds one of these tells that scene content did not load or a feature is off.
FEATURE_FAILURE_LINES = ("no registered type is named", "Asset file does not exist", "Cluster LOD fine pages")
RESULT_FORMAT = 1
# A comparison flags a metric when it is slower by more than the noise threshold. Without a noise
# file, or below it, this floor applies.
DEFAULT_THRESHOLD_PCT = 3.0
# A pass that takes less than this, in both runs, is never flagged. Passes this small have bimodal times
# between runs of one build (0.03 to 0.28 ms on the Steam Machine), so their relative change is noise.
# Their time still counts in the GPU total.
PASS_FLOOR_MS = 0.3
# The per-tile passes of one view render different tiles in each run, so they compare as one summed row.
TILE_PASS = re.compile(r"^(.*\.Tile)\d+$")
# The noise threshold of a metric is this many relative standard deviations of the repeat runs.
NOISE_SIGMAS = 3.0
# A scene is not valid when the 1-minute load average is above this when it ends. The Player's own
# threads raise the load, so this limit is above --max-load; other work on the machine passes it.
MAX_LOAD_BEFORE_RUN = 1.5
MAX_LOAD_AFTER_SCENE = 6.0
MAC_CPU_SAMPLE_SECONDS = 2.0
MAC_MAX_ACTIVE_CORES_BEFORE = 1.5
MAC_MAX_BACKGROUND_CORES_DURING = 2.0
DEFAULT_LOCK_FILE = Path(tempfile.gettempdir()) / "lucia-benchmark.lock"
# Compositor/background presentation stalls show up as frameMs.median sitting well above both CPU and GPU work.
MAX_STALL_MS = 3.0
MAX_STALL_RATIO = 0.15


# ---------------------------------------------------------------- statistics

def percentile(values, fraction):
    """The nearest-rank percentile: the smallest value with at least `fraction` of values at or below it."""
    if not values:
        return None
    ordered = sorted(values)
    rank = max(1, math.ceil(fraction * len(ordered)))
    return ordered[rank - 1]


def summarize(values):
    if not values:
        return None
    return {"median": statistics.median(values), "p95": percentile(values, 0.95), "p99": percentile(values, 0.99),
            "mean": statistics.fmean(values), "min": min(values), "max": max(values), "count": len(values)}


def reduce_pose(raw_pose, required_passes):
    """The statistics of one pose from the Player's raw frames."""
    profiled = raw_pose.get("profiledFrames", [])
    per_pass = {}
    for frame in profiled:
        for name, gpu_ms, counted in frame["passes"]:
            if counted:
                per_pass.setdefault(name, []).append(gpu_ms)
    passes = sorted(({"name": name, "medianMs": statistics.median(values), "frames": len(values)}
                     for name, values in per_pass.items()), key=lambda p: -p["medianMs"])
    missing = [token for token in required_passes if not any(token in name for name in per_pass)]
    return {"name": raw_pose["name"], "position": raw_pose["position"], "yawDeg": raw_pose["yawDeg"],
            "pitchDeg": raw_pose["pitchDeg"], "frameMs": summarize(raw_pose["frameMs"]),
            "cpuMs": summarize(raw_pose["cpuMs"]), "waitMs": summarize(raw_pose["waitMs"]),
            "gpuMs": summarize([f["distinctGpuMs"] for f in profiled]), "passes": passes,
            "missingPasses": missing, "monitorPeaks": raw_pose.get("monitorPeaks", {})}


def pose_stall_problem(pose):
    """Return a problem string when frameMs.median exceeds active CPU/GPU work by more than the stall margin."""
    frame, cpu, gpu = pose.get("frameMs"), pose.get("cpuMs"), pose.get("gpuMs")
    if not frame or not cpu:
        return None
    active = max(cpu["median"], gpu["median"] if gpu else 0.0)
    stall = frame["median"] - active
    limit = max(MAX_STALL_MS, MAX_STALL_RATIO * active)
    if stall <= limit:
        return None
    wait = pose.get("waitMs")
    wait_note = f", wait {wait['median']:.3f} ms" if wait else ""
    return (f"pose '{pose['name']}' stalled outside CPU/GPU work: "
            f"frame {frame['median']:.3f} ms vs max(cpu {cpu['median']:.3f}, gpu "
            f"{gpu['median'] if gpu else 0.0:.3f}) ms ({stall:.3f} ms idle gap > {limit:.3f} ms{wait_note})")


# ---------------------------------------------------------------- content

def building_gltf(index):
    """One unique procedural building as a glTF document: a tower of stacked, inset floor boxes."""
    rng = random.Random(9000 + index)
    width, depth = rng.uniform(10, 26), rng.uniform(10, 26)
    floors = rng.randint(10, 50)
    floor_height = rng.uniform(3.0, 4.2)
    columns = rng.randint(12, 32)
    positions, normals, indices = [], [], []

    def quad(corners, normal):
        base = len(positions)
        positions.extend(corners)
        normals.extend([normal] * 4)
        indices.extend([base, base + 1, base + 2, base, base + 2, base + 3])

    def box(x0, y0, z0, x1, y1, z1):
        quad([(x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (x1, y0, z0)], (0, 0, -1))
        quad([(x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (x0, y0, z1)], (0, 0, 1))
        quad([(x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (x0, y0, z0)], (-1, 0, 0))
        quad([(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)], (1, 0, 0))
        quad([(x0, y1, z0), (x0, y1, z1), (x1, y1, z1), (x1, y1, z0)], (0, 1, 0))

    for floor in range(floors):
        y0 = floor * floor_height
        inset = 0.25 * math.sin(floor * 0.7 + index)
        box(-width / 2 - inset, y0, -depth / 2 - inset, width / 2 + inset, y0 + 0.4, depth / 2 + inset)
        # Window mullions: thin columns around the floor, so each building has its own silhouette and detail.
        for c in range(columns):
            t = (c + 0.5) / columns
            for x, z in ((-width / 2 + t * width, -depth / 2), (-width / 2 + t * width, depth / 2),
                         (-width / 2, -depth / 2 + t * depth), (width / 2, -depth / 2 + t * depth)):
                box(x - 0.15, y0 + 0.4, z - 0.15, x + 0.15, y0 + floor_height, z + 0.15)
        box(-width / 2 + 0.4, y0 + 0.4, -depth / 2 + 0.4, width / 2 - 0.4, y0 + floor_height, depth / 2 - 0.4)

    position_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
    normal_bytes = b"".join(struct.pack("<3f", *n) for n in normals)
    index_bytes = b"".join(struct.pack("<I", i) for i in indices)
    data = position_bytes + normal_bytes + index_bytes
    lo = [min(p[axis] for p in positions) for axis in range(3)]
    hi = [max(p[axis] for p in positions) for axis in range(3)]
    return {
        "asset": {"version": "2.0", "generator": "Lucia benchmark.py"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": f"Building{index:02d}"}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2}]}],
        "buffers": [{"byteLength": len(data),
                     "uri": "data:application/octet-stream;base64," + base64.b64encode(data).decode("ascii")}],
        "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(position_bytes), "target": 34962},
                        {"buffer": 0, "byteOffset": len(position_bytes), "byteLength": len(normal_bytes), "target": 34962},
                        {"buffer": 0, "byteOffset": len(position_bytes) + len(normal_bytes),
                         "byteLength": len(index_bytes), "target": 34963}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(positions), "type": "VEC3", "min": lo, "max": hi},
                      {"bufferView": 1, "componentType": 5126, "count": len(normals), "type": "VEC3"},
                      {"bufferView": 2, "componentType": 5125, "count": len(indices), "type": "SCALAR"}],
    }


def find_tool(player, name):
    """A tool built beside the Player: <bin>/<config>/Tools/<name>."""
    for parent in player.parents:
        candidate = parent / "Tools" / name
        for path in (candidate, candidate.with_suffix(".exe")):
            if path.is_file():
                return path
    return None


def find_default_pipeline(player):
    for parent in list(player.parents)[:4]:
        found = sorted(parent.rglob("RenderPipelines/ForwardPlus.rendergraph"))
        if found:
            return found[0]
    return None


def prepare(project, work, manifest, scenes, player):
    """Stage everything the selected scenes need into the run-owned project."""
    shutil.copytree(PROJECT, project, dirs_exist_ok=True)
    (project / "Assets" / "Fonts").mkdir(parents=True, exist_ok=True)
    shutil.copy2(FONT_SOURCE, project / "Assets" / "Fonts" / FONT_SOURCE.name)
    needs = {item for name in scenes for item in manifest["scenes"][name].get("content", [])}
    if "fox" in needs:
        shutil.copytree(FOX_SOURCE, project / "Assets" / "Models" / "Fox")
    if "city" in needs:
        cook = find_tool(player, "MeshClusterCook")
        if not cook:
            sys.exit("benchmark: the City scene needs MeshClusterCook beside the Player. Build the "
                     "MeshClusterCook target (configure with -DBUILD_TOOLS=ON).")
        # The cache is per cook binary: a new cook can write a format the old files are not.
        cache = work / f"city-cache-{hashlib.sha256(cook.read_bytes()).hexdigest()[:16]}"
        cache.mkdir(parents=True, exist_ok=True)
        target = project / "Assets" / "Models" / "City"
        target.mkdir(parents=True, exist_ok=True)
        for index in range(manifest["city"]["uniqueBuildings"]):
            name = f"Building{index:02d}"
            cooked = cache / f"{name}.gecluster"
            if not cooked.exists():
                source = cache / f"{name}.gltf"
                source.write_text(json.dumps(building_gltf(index)), encoding="utf-8")
                result = subprocess.run([str(cook), "--input", str(source), "--output", str(cooked)],
                                        capture_output=True, text=True)
                if result.returncode != 0 or not cooked.exists():
                    sys.exit(f"benchmark: MeshClusterCook failed on {source} with exit {result.returncode}:\n"
                             f"{result.stdout[-2000:]}{result.stderr[-2000:]}")
            shutil.copy2(cooked, target / cooked.name)
            sidecar = cache / ".cluster"
            if sidecar.is_dir():
                shutil.copytree(sidecar, target / ".cluster", dirs_exist_ok=True)
    for name in scenes:
        options = manifest["scenes"][name].get("pipeline")
        if not options:
            continue
        default = find_default_pipeline(player)
        if not default:
            sys.exit("benchmark: no staged RenderPipelines/ForwardPlus.rendergraph beside the Player. "
                     "Build the Player target so that its assets are staged.")
        graph = json.loads(default.read_text(encoding="utf-8"))
        shadow_nodes = [n for n in graph.get("passes", []) if n.get("type") == "ShadowMap"]
        if not shadow_nodes:
            sys.exit(f"benchmark: {default} has no ShadowMap node to configure for {name}.")
        for node in shadow_nodes:
            node.update(options)
        out = project / "Assets" / "RenderPipelines" / f"Benchmark{name}.rendergraph"
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(graph, indent=2), encoding="utf-8")


# ---------------------------------------------------------------- machine

def build_sha(explicit):
    if explicit:
        return explicit
    try:
        return subprocess.run(["git", "-C", str(REPO_ROOT), "rev-parse", "HEAD"], capture_output=True,
                              text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        sys.exit("benchmark: no git checkout to read the build SHA from. Pass --build-sha <sha>.")


def native_macos_gpu():
    """Report the Metal-capable GPU and the macOS build that supplies its driver."""
    profiler = subprocess.run(["/usr/sbin/system_profiler", "-json", "SPDisplaysDataType"],
                              capture_output=True, text=True, timeout=30, check=True)
    devices = json.loads(profiler.stdout).get("SPDisplaysDataType", [])
    gpu = next((device for device in devices
                if device.get("spdisplays_device_type") == "spdisplays_gpu" or
                device.get("sppci_device_type") == "spdisplays_gpu" or device.get("spdisplays_metal")), None)
    if not gpu:
        return None
    os_build = subprocess.run(["/usr/bin/sw_vers", "-buildVersion"],
                              capture_output=True, text=True, timeout=10, check=True).stdout.strip()
    return {"name": gpu.get("spdisplays_model") or gpu.get("sppci_model") or gpu.get("_name"), "driver": "Apple Metal",
            "driverInfo": f"macOS build {os_build}", "apiVersion": None,
            "gpuCores": gpu.get("spdisplays_cores") or gpu.get("sppci_cores"), "source": "system_profiler"}


def gpu_info():
    """Probe the host's default native GPU without launching the Player."""
    unknown = {"name": None, "driver": None, "driverInfo": None, "apiVersion": None}
    if platform.system() == "Darwin":
        try:
            native = native_macos_gpu()
            if native and native["name"]:
                return native
        except (OSError, subprocess.SubprocessError, ValueError):
            pass
    try:
        text = subprocess.run(["vulkaninfo", "--summary"], capture_output=True, text=True,
                              timeout=60, check=True).stdout
    except (OSError, subprocess.SubprocessError):
        return unknown
    devices, current = [], {}
    for line in text.splitlines():
        key, _, value = line.strip().partition("=")
        key, value = key.strip(), value.strip()
        if key == "apiVersion" and "name" in current:
            devices.append(current)
            current = {}
        if key in ("apiVersion", "deviceName", "driverName", "driverInfo", "driverVersion"):
            current[{"deviceName": "name", "driverName": "driver"}.get(key, key)] = value
    if "name" in current:
        devices.append(current)
    hardware = [d for d in devices if d.get("driver") not in ("llvmpipe", None)]
    found = hardware or devices
    return {**found[0], "source": "vulkaninfo"} if found else unknown


def cpu_name():
    if platform.system() == "Darwin":
        try:
            chip = subprocess.run(["/usr/sbin/sysctl", "-n", "machdep.cpu.brand_string"],
                                  capture_output=True, text=True, timeout=10, check=True).stdout.strip()
            if chip:
                return chip
        except (OSError, subprocess.SubprocessError):
            pass
        try:
            profile = subprocess.run(["/usr/sbin/system_profiler", "-json", "SPHardwareDataType"],
                                     capture_output=True, text=True, timeout=30, check=True)
            hardware = json.loads(profile.stdout).get("SPHardwareDataType", [])
            if hardware:
                chip = hardware[0].get("chip_type") or hardware[0].get("cpu_type")
                if chip:
                    return chip
        except (OSError, subprocess.SubprocessError, ValueError):
            pass
    try:
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or platform.machine() or None


def load_average():
    try:
        return round(os.getloadavg()[0], 2)
    except (AttributeError, OSError):
        return None


@lru_cache(maxsize=1)
def mac_cpu_counter():
    kernel = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
    kernel.mach_host_self.restype = ctypes.c_uint
    host = kernel.mach_host_self()
    counter = kernel.host_statistics
    counter.argtypes = (ctypes.c_uint, ctypes.c_int, ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_uint))
    counter.restype = ctypes.c_int
    return host, counter


def mac_cpu_snapshot():
    import resource

    host, counter = mac_cpu_counter()
    # HOST_CPU_LOAD_INFO has four natural_t counters: user, system, idle, and nice.
    ticks = (ctypes.c_uint * 4)()
    count = ctypes.c_uint(len(ticks))
    status = counter(host, 3, ctypes.cast(ticks, ctypes.POINTER(ctypes.c_int)), ctypes.byref(count))
    if status != 0 or count.value != len(ticks):
        raise OSError(f"Mach host CPU query failed ({status}, {count.value} counters)")
    children = resource.getrusage(resource.RUSAGE_CHILDREN)
    return time.monotonic(), tuple(ticks), children.ru_utime + children.ru_stime


def mac_cpu_load(before, after, cores, exclude_player=False):
    seconds = after[0] - before[0]
    ticks = [end - start for start, end in zip(before[1], after[1])]
    total = sum(ticks)
    player_seconds = after[2] - before[2] if exclude_player else 0.0
    if not cores or seconds <= 0 or total <= 0 or min(ticks) < 0 or player_seconds < 0:
        raise OSError("the CPU counters did not provide a valid interval")
    busy_cores = cores * (total - ticks[2]) / total
    return {"seconds": seconds, "logicalCores": cores, "busyCores": busy_cores,
            "playerCpuSeconds": player_seconds, "backgroundCores": max(0.0, busy_cores - player_seconds / seconds)}


# ---------------------------------------------------------------- run

def feature_failures(log_text):
    """The first log line of each kind in FEATURE_FAILURE_LINES."""
    found = {}
    for line in log_text.splitlines():
        for token in FEATURE_FAILURE_LINES:
            if token in line and token not in found:
                found[token] = line.split("] ", 3)[-1].strip()
    return list(found.values())


def bundled_moltenvk_digest(player, icd_path):
    """Fingerprints the bundled driver only when the Player log selected that exact ICD."""
    if player is None or not icd_path:
        return None
    directory = Path(player).parent.parent / "Resources" / "vulkan" / "icd.d"
    manifest = directory / "MoltenVK_icd.json"
    library = directory / "libMoltenVK.dylib"
    if (not manifest.is_file() or manifest.resolve() != Path(icd_path).resolve() or
        library.resolve().parent != directory.resolve()):
        return None
    try:
        return hashlib.sha256(library.read_bytes()).hexdigest()
    except OSError:
        return None


def swapchain_details(log_text, player=None):
    """Read the actual output size, presentation mode and backend from the Player log."""
    result = None
    molten_version = None
    metal_device = None
    molten_icd = None
    for line in log_text.splitlines():
        output = re.search(r"Runtime: Offscreen output (\d+)x(\d+) backend=(Metal|Vulkan) format=BGRA8_UNORM\b", line)
        if output:
            if result is not None:
                return None
            result = {"width": int(output[1]), "height": int(output[2]), "backend": output[3],
                      "presentMode": "OFFSCREEN", "displayPaced": False}
        # Vulkan emits the extent and the present mode on successive lines. Metal
        # logs both at creation and can log a later display-sync change.
        created = re.search(r"(MetalSwapchain|VulkanDevice): Created window swapchain (\d+)x(\d+)\b", line)
        if created:
            if result and result["presentMode"] == "OFFSCREEN":
                return None
            device, width, height = created.groups()
            result = {"width": int(width), "height": int(height),
                      "backend": "Metal" if device == "MetalSwapchain" else "Vulkan",
                      "presentMode": None, "displayPaced": None}
        if result and f"{'MetalSwapchain' if result['backend'] == 'Metal' else 'VulkanDevice'}:" in line:
            if "presentMode=" in line:
                mode = re.search(r"presentMode=([A-Za-z_]+)", line)
                paced = re.search(r"displayPaced=(true|false)", line)
                result["presentMode"] = mode[1].removeprefix("VK_PRESENT_MODE_").removesuffix("_KHR") if mode else None
                result["displayPaced"] = paced[1] == "true" if paced else None
        match = re.search(r"MetalDevice: initialized on '([^']+)'", line)
        if match:
            metal_device = match[1]
        match = re.search(r"MoltenVK version\s+(\d+(?:\.\d+)+)", line, re.IGNORECASE)
        if match:
            molten_version = match[1]
        match = re.search(r"(?:macOS: using MoltenVK ICD:|with bundled MoltenVK ICD:)\s+([^\n]+)", line)
        if match:
            molten_icd = match[1].strip()
    if result and result["backend"] == "Vulkan" and (molten_icd or molten_version):
        result["backend"] = "MoltenVK"
        result["driverVersion"] = molten_version
        if not molten_version:
            result["driverSha256"] = bundled_moltenvk_digest(player, molten_icd)
    if result and result["backend"] == "Metal" and metal_device:
        result["gpuName"] = metal_device
    return result


def parse_swapchain(log_text):
    """(width, height, presentMode) from the device's swapchain line, or None."""
    details = swapchain_details(log_text)
    return (details["width"], details["height"], details["presentMode"]) if details else None


def run_scene(name, settings, manifest, project, player, out_dir, timeout, check_load, check_mac_cpu=False):
    width, height = manifest["resolution"]
    config = {"gameName": f"LuciaBenchmark{name}", "startupScene": settings["scene"],
              "window": {"width": width, "height": height, "vsync": False}}
    if settings.get("pipeline"):
        config["renderPipeline"] = f"RenderPipelines/Benchmark{name}.rendergraph"
    plan = {**manifest["run"], "poses": settings["poses"]}
    required_monitors = settings.get("requiredActiveMonitors", [])
    required_zero_monitors = settings.get("requiredZeroMonitors", [])
    monitors = list(dict.fromkeys(required_monitors + required_zero_monitors + settings.get("monitors", [])))
    if monitors:
        plan["activeMonitors"] = monitors
    config_path, plan_path = out_dir / f"{name}.game.config", out_dir / f"{name}.plan.json"
    raw_path, log_path = out_dir / f"{name}.raw.json", out_dir / f"{name}.log"
    config_path.write_text(json.dumps(config, indent=2), encoding="utf-8")
    plan_path.write_text(json.dumps(plan, indent=2), encoding="utf-8")
    raw_path.unlink(missing_ok=True)
    env = {**os.environ, **settings.get("environment", {})}
    command = [str(player), "--config", str(config_path), "--asset-root", str(project / "Assets"),
               "--silent-audio", "--benchmark", str(plan_path), "--benchmark-output", str(raw_path)]
    print(f"[{name}] {' '.join(command)}", flush=True)
    load_before = load_average()
    result = {"scene": settings["scene"], "description": settings.get("description"),
              "environment": settings.get("environment", {}), "pipeline": settings.get("pipeline"),
              "backend": None, "swapchain": None, "loadBefore": load_before, "loadAfter": None, "poses": []}
    cpu_problem = None
    with open(log_path, "w", encoding="utf-8") as log:
        if check_mac_cpu:
            cpu = {"beforeLimitCores": MAC_MAX_ACTIVE_CORES_BEFORE,
                   "duringLimitCores": MAC_MAX_BACKGROUND_CORES_DURING}
            result["cpuLoad"] = cpu
            try:
                cores = os.cpu_count()
                before = mac_cpu_snapshot()
                time.sleep(MAC_CPU_SAMPLE_SECONDS)
                start = mac_cpu_snapshot()
                cpu["before"] = mac_cpu_load(before, start, cores)
                active = cpu["before"]["backgroundCores"]
                if active > MAC_MAX_ACTIVE_CORES_BEFORE:
                    cpu_problem = f"background CPU averaged {active:.2f} active cores before launch, above {MAC_MAX_ACTIVE_CORES_BEFORE}"
            except OSError as error:
                cpu_problem = f"could not measure macOS CPU load before launch: {error}"
            if cpu_problem:
                result.update(valid=False, problems=[cpu_problem])
                return result
        try:
            exit_code = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, env=env, cwd=player.parent,
                                       timeout=timeout).returncode
        except subprocess.TimeoutExpired:
            exit_code = "timeout"
        if check_mac_cpu:
            try:
                # The synchronous Player is the only child reaped during this interval.
                cpu["during"] = mac_cpu_load(start, mac_cpu_snapshot(), cores, exclude_player=True)
                active = cpu["during"]["backgroundCores"]
                if active > MAC_MAX_BACKGROUND_CORES_DURING:
                    cpu_problem = f"background CPU averaged {active:.2f} active cores during the scene, above {MAC_MAX_BACKGROUND_CORES_DURING}"
            except OSError as error:
                cpu_problem = f"could not measure macOS CPU load during the scene: {error}"
    log_text = log_path.read_text(encoding="utf-8", errors="replace")
    problems = []
    if exit_code != 0:
        problems.append(f"the Player exited with {exit_code}; see {log_path}")
    offscreen = plan.get("offscreen", False)
    swapchain = swapchain_details(log_text, player)
    if not swapchain:
        problems.append("the log does not identify a consistent output target and resolution")
    else:
        if (swapchain["width"], swapchain["height"]) != (width, height):
            problems.append(f"the output is {swapchain['width']}x{swapchain['height']}, not {width}x{height}")
        if offscreen != (swapchain["presentMode"] == "OFFSCREEN"):
            problems.append("the actual output target differs from the requested presentation mode")
        elif swapchain["displayPaced"] or (swapchain["presentMode"] or "").startswith("FIFO"):
            problems.append("the swapchain presents with FIFO (vsync), so the frame times are display-paced")
        elif not offscreen and swapchain["presentMode"] not in ("IMMEDIATE", "MAILBOX"):
            problems.append("the log does not confirm an unpaced swapchain present mode")
    problems += [f"the log says: {line}" for line in feature_failures(log_text)]
    result.update(backend=swapchain["backend"] if swapchain else None, swapchain=swapchain, loadAfter=load_average())
    if cpu_problem:
        problems.append(cpu_problem)
    if raw_path.exists():
        raw = json.loads(raw_path.read_text(encoding="utf-8"))
        if raw.get("offscreen", False) is not offscreen:
            problems.append("the Player did not confirm the requested output mode")
        if not raw.get("poses"):
            problems.append("the Player recorded no poses")
        for raw_pose in raw.get("poses", []):
            pose = reduce_pose(raw_pose, settings.get("requiredPasses", []))
            if offscreen and any(not any(name == "FinalSRGBEncode" for name, _, _ in frame["passes"])
                                 for frame in raw_pose["profiledFrames"]):
                problems.append(f"pose '{pose['name']}' missed the terminal color encode in a profiled frame")
            if pose["missingPasses"]:
                problems.append(f"pose '{pose['name']}' ran without the passes {pose['missingPasses']}")
            if not pose["gpuMs"]:
                problems.append(f"pose '{pose['name']}' has no resolved GPU timings")
            stall_problem = pose_stall_problem(pose)
            if stall_problem:
                problems.append(stall_problem)
            result["poses"].append(pose)
        missing = [name for name in required_monitors
                   if not any(pose["monitorPeaks"].get(name, 0) > 0 for pose in result["poses"])]
        if missing:
            problems.append(f"no profiled pose reported activity for {missing}")
        for name in required_zero_monitors:
            for pose in result["poses"]:
                if name not in pose["monitorPeaks"]:
                    problems.append(f"pose '{pose['name']}' missed zero-overflow monitor '{name}'")
                    continue
                val = pose["monitorPeaks"][name]
                if val > 0.0:
                    problems.append(
                        f"pose '{pose['name']}' monitor '{name}' peaked at {val} "
                        "(expected 0; GPU queue overflow/clipping)"
                    )
    else:
        problems.append("the Player wrote no benchmark result")
    if check_load and result["loadAfter"] is not None and result["loadAfter"] > MAX_LOAD_AFTER_SCENE:
        problems.append(f"the 1-minute load average rose to {result['loadAfter']} during the scene, above "
                        f"{MAX_LOAD_AFTER_SCENE}: other work shared the machine")
    result["problems"] = problems
    result["valid"] = not problems
    return result


@contextlib.contextmanager
def acquire_benchmark_lock(lock_path, label=""):
    """Hold an exclusive non-blocking lock file while a benchmark run is active."""
    if not lock_path or str(lock_path).lower() == "none" or fcntl is None:
        yield
        return
    path = Path(lock_path)
    path.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(path, os.O_CREAT | os.O_RDWR, 0o644)
    try:
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            os.lseek(fd, 0, os.SEEK_SET)
            holder = os.read(fd, 512).decode("utf-8", errors="replace").strip() or "unknown"
            sys.exit(f"benchmark: another benchmark run holds {path} ({holder}); wait for it to finish or pass --lock-file none.")
        os.ftruncate(fd, 0)
        os.lseek(fd, 0, os.SEEK_SET)
        started = datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds")
        metadata = f"pid={os.getpid()} started={started} label={label or '-'}\n"
        os.write(fd, metadata.encode("utf-8"))
        try:
            yield
        finally:
            fcntl.flock(fd, fcntl.LOCK_UN)
    finally:
        os.close(fd)


def command_run(args):
    manifest = json.loads((PROJECT / "benchmark.json").read_text(encoding="utf-8"))
    if getattr(args, "offscreen", False):
        manifest["run"]["offscreen"] = True
    player = Path(args.player).resolve()
    if not player.is_file():
        sys.exit(f"benchmark: no Player at {player}. Build the Player target in Release first.")
    scenes = args.scenes.split(",") if args.scenes else list(manifest["scenes"])
    unknown = [s for s in scenes if s not in manifest["scenes"]]
    if unknown:
        sys.exit(f"benchmark: unknown scenes {unknown}; the manifest has {list(manifest['scenes'])}")
    lock_target = getattr(args, "lock_file", DEFAULT_LOCK_FILE)
    with acquire_benchmark_lock(lock_target, args.label):
        check_mac_cpu = sys.platform == "darwin" and args.max_load is None
        max_load = MAX_LOAD_BEFORE_RUN if args.max_load is None else args.max_load
        load = load_average()
        if not check_mac_cpu and load is not None and max_load and load > max_load:
            sys.exit(f"benchmark: the 1-minute load average is {load}, above --max-load {max_load}. "
                     "Stop the other work on this machine, or raise --max-load and say so with the result.")
        out_path = Path(args.out).resolve()
        work = Path(args.work).resolve() if args.work else out_path.parent / (out_path.stem + "-work")
        work.mkdir(parents=True, exist_ok=True)
        result = {"format": RESULT_FORMAT, "label": args.label, "buildSha": build_sha(args.build_sha),
                  "configuration": args.configuration,
                  "date": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds"),
                  "machine": {"gpu": gpu_info(), "cpu": cpu_name(), "cores": os.cpu_count(), "os": platform.platform(),
                              "device": getattr(args, "device", None)},
                  "profileSha256": hashlib.sha256(json.dumps(manifest, sort_keys=True).encode("utf-8")).hexdigest(),
                  "resolution": manifest["resolution"], "run": manifest["run"], "scenes": {}}
        # A kept project leaves the generated render graphs and configs inspectable and lets the
        # Player run against the work folder directly; a later kept run merges into the folder.
        if args.keep_project:
            project_context = contextlib.nullcontext(str(work / "project"))
        else:
            project_context = tempfile.TemporaryDirectory(prefix="project-", dir=work)
        with project_context as project_directory:
            project = Path(project_directory)
            prepare(project, work, manifest, scenes, player)
            for name in scenes:
                result["scenes"][name] = run_scene(name, manifest["scenes"][name], manifest, project, player, work,
                                                   args.timeout, bool(max_load) and not check_mac_cpu, check_mac_cpu)
                scene = result["scenes"][name]
                for pose in scene["poses"]:
                    frame, gpu = pose["frameMs"], pose["gpuMs"]
                    print(f"[{name}] {pose['name']:<10} frame median {frame['median']:7.3f} ms p99 {frame['p99']:7.3f} ms "
                          f"cpu {pose['cpuMs']['median']:7.3f} ms gpu {gpu['median'] if gpu else float('nan'):7.3f} ms",
                          flush=True)
                for problem in scene["problems"]:
                    print(f"[{name}] NOT VALID: {problem}", flush=True)
        measured_swapchains = [scene["swapchain"] for scene in result["scenes"].values() if scene.get("swapchain")]
        gpu = result["machine"]["gpu"]
        for swapchain in measured_swapchains:
            if swapchain.get("gpuName"):
                gpu["name"] = swapchain["gpuName"]
            if swapchain["backend"] == "MoltenVK":
                gpu["driver"] = "MoltenVK"
                gpu["driverVersion"] = swapchain.get("driverVersion")
                if not gpu["driverVersion"]:
                    # system_profiler identifies the Apple GPU and OS. It cannot identify this Vulkan driver.
                    digest = swapchain.get("driverSha256")
                    gpu["driverInfo"] = f"bundled libMoltenVK SHA-256 {digest}" if digest else None
        out_path.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
        print(f"wrote {out_path}")
        return 0 if all(s["valid"] for s in result["scenes"].values()) else 1


# ---------------------------------------------------------------- noise and compare

def metrics(result):
    """{(scene, pose, metric): value} of the valid scenes of one result."""
    values = {}
    for scene_name, scene in result["scenes"].items():
        if not scene.get("valid"):
            continue
        for pose in scene["poses"]:
            key = (scene_name, pose["name"])
            values[key + ("frameMs.median",)] = pose["frameMs"]["median"]
            values[key + ("frameMs.p99",)] = pose["frameMs"]["p99"]
            values[key + ("cpuMs.median",)] = pose["cpuMs"]["median"]
            if pose["gpuMs"]:
                values[key + ("gpuMs.median",)] = pose["gpuMs"]["median"]
            for p in pose["passes"]:
                tile = TILE_PASS.match(p["name"])
                metric = key + ("pass:" + (tile.group(1) + "*" if tile else p["name"]),)
                values[metric] = values.get(metric, 0.0) + p["medianMs"]
    return values


def read_result(path):
    result = json.loads(Path(path).read_text(encoding="utf-8"))
    telemetry = result.get("steamTelemetry")
    if telemetry and not telemetry["valid"]:
        sys.exit(f"benchmark: {path} has invalid Steam telemetry: {', '.join(telemetry['problems'])}")
    return result


def command_noise(args):
    results = [read_result(p) for p in args.results]
    if len(results) < 2:
        sys.exit("benchmark: noise needs at least 2 results of one build; 5 separate runs are the norm.")
    modes = {bool(r.get("run", {}).get("offscreen")) for r in results}
    if len(modes) != 1:
        sys.exit("benchmark: cannot estimate noise across windowed and offscreen runs")
    shas = {r["buildSha"] for r in results}
    if len(shas) != 1:
        sys.exit(f"benchmark: noise needs results of one build; these have {sorted(shas)}.")
    for path, r in zip(args.results, results):
        invalid = [(name, scene.get("problems", [])) for name, scene in r["scenes"].items() if not scene.get("valid")]
        if invalid:
            details = "; ".join(f"{name}: {', '.join(probs) or 'invalid'}" for name, probs in invalid)
            sys.exit(f"benchmark: {path} has invalid scene(s) ({details}); cannot compute noise.")
    per_run = [metrics(r) for r in results]
    keys = set.intersection(*(set(m) for m in per_run))
    thresholds = {}
    for key in sorted(keys):
        samples = [m[key] for m in per_run]
        mean = statistics.fmean(samples)
        if mean <= 0:
            continue
        relative = statistics.stdev(samples) / mean * 100.0
        thresholds["|".join(key)] = {"thresholdPct": max(DEFAULT_THRESHOLD_PCT, NOISE_SIGMAS * relative),
                                     "relativeStdevPct": relative, "mean": mean, "runs": len(samples)}
    noise = {"offscreen": modes.pop(), "buildSha": shas.pop(), "runs": len(results), "sigmas": NOISE_SIGMAS,
             "floorPct": DEFAULT_THRESHOLD_PCT, "metrics": thresholds}
    Path(args.out).write_text(json.dumps(noise, indent=2) + "\n", encoding="utf-8")
    worst = sorted(thresholds.items(), key=lambda kv: -kv[1]["relativeStdevPct"])[:5]
    for key, value in worst:
        print(f"noisiest {key}: {value['relativeStdevPct']:.2f}% stdev over {value['runs']} runs")
    print(f"wrote {args.out} ({len(thresholds)} metrics)")
    return 0


def compare(base, head, noise):
    """Return compared rows, regressions, and baseline poses without a valid comparison."""
    base_values, head_values = metrics(base), metrics(head)
    thresholds = (noise or {}).get("metrics", {})
    rows, regressions = [], []
    for key in sorted(set(base_values) & set(head_values)):
        before, after = base_values[key], head_values[key]
        if not math.isfinite(before) or not math.isfinite(after) or before <= 0:
            continue
        if key[2] == "frameMs.median" and after <= 0:
            continue
        delta_pct = (after - before) / before * 100.0
        threshold = thresholds.get("|".join(key), {}).get("thresholdPct", DEFAULT_THRESHOLD_PCT)
        is_pass = key[2].startswith("pass:")
        regressed = delta_pct > threshold and not (is_pass and max(before, after) < PASS_FLOOR_MS)
        row = {"scene": key[0], "pose": key[1], "metric": key[2], "base": before, "head": after,
               "deltaPct": delta_pct, "thresholdPct": threshold, "regressed": regressed}
        rows.append(row)
        if regressed:
            regressions.append(row)
    baseline_poses = {key[:2] for key in base_values if key[2] == "frameMs.median"}
    compared_poses = {(row["scene"], row["pose"]) for row in rows if row["metric"] == "frameMs.median"}
    missing = sorted(baseline_poses - compared_poses)
    return rows, regressions, missing


def command_compare(args):
    base = read_result(args.base)
    head = read_result(args.head)
    offscreen = bool(base.get("run", {}).get("offscreen"))
    if offscreen != bool(head.get("run", {}).get("offscreen")):
        sys.exit("benchmark: cannot compare offscreen and windowed results")
    noise = json.loads(Path(args.noise).read_text(encoding="utf-8")) if args.noise else None
    if noise and bool(noise.get("offscreen")) != offscreen:
        sys.exit("benchmark: noise profile uses a different output mode")
    if base["machine"]["gpu"] != head["machine"]["gpu"] or base["resolution"] != head["resolution"]:
        print("WARNING: the two results come from different GPUs, drivers or resolutions; they do not compare.")
    rows, regressions, missing = compare(base, head, noise)
    print(f"base {base['buildSha'][:12]}  head {head['buildSha'][:12]}  "
          f"noise {'from ' + args.noise if noise else f'floor {DEFAULT_THRESHOLD_PCT}%'}")
    for row in rows:
        if row["metric"].startswith("pass:") and not row["regressed"] and not args.all_passes:
            continue
        flag = "REGRESSION" if row["regressed"] else ""
        print(f"{row['scene']:<10} {row['pose']:<10} {row['metric']:<44} {row['base']:9.3f} -> {row['head']:9.3f} ms "
              f"{row['deltaPct']:+7.2f}% (limit {row['thresholdPct']:.1f}%) {flag}")
    for scene, pose in missing:
        print(f"{scene} / {pose}: no valid frame time comparison for this baseline pose")
    has_frame_comparison = any(row["metric"] == "frameMs.median" for row in rows)
    if not has_frame_comparison:
        print("benchmark: no valid frame time comparisons")
    print(f"{len(regressions)} regression(s)")
    return 1 if regressions or missing or not has_frame_comparison else 0



# ---------------------------------------------------------------- cross-device matrix

def finite_number(value):
    return type(value) in (int, float) and -sys.float_info.max <= value <= sys.float_info.max


def positive_number(value):
    return finite_number(value) and value > 0


def text_value(value):
    return isinstance(value, str) and bool(value.strip())


def matrix_scene_profile(path, name, scene, resolution, run):
    context = f"{path}: scene '{name}'"
    if not isinstance(scene, dict) or scene.get("valid") is not True or scene.get("problems"):
        problems = scene.get("problems", []) if isinstance(scene, dict) else []
        detail = "; ".join(str(problem) for problem in problems) if isinstance(problems, list) else str(problems)
        raise ValueError(f"{path}: invalid scene '{name}': {detail or 'the run did not validate the scene'}")
    swapchain = scene.get("swapchain")
    if not isinstance(swapchain, dict) or [swapchain.get("width"), swapchain.get("height")] != resolution:
        raise ValueError(f"{context}: swapchain resolution does not match the benchmark profile")
    mode = swapchain.get("presentMode")
    modes = ("OFFSCREEN",) if run.get("offscreen") is True else ("IMMEDIATE", "MAILBOX")
    if mode not in modes or swapchain.get("displayPaced") is True:
        raise ValueError(f"{context}: missing or display-paced presentation mode")
    if not text_value(scene.get("scene")) or not isinstance(scene.get("environment"), dict) or "pipeline" not in scene:
        raise ValueError(f"{context}: scene path, pipeline or environment profile is missing")
    if not text_value(scene.get("backend")):
        raise ValueError(f"{context}: the result does not identify the rendering backend")
    poses = scene.get("poses")
    if not isinstance(poses, list) or not poses:
        raise ValueError(f"{context}: no measured poses")
    camera_poses = []
    names = set()
    for pose in poses:
        pose_name = pose.get("name") if isinstance(pose, dict) else None
        if not text_value(pose_name) or pose_name in names:
            raise ValueError(f"{context}: pose name is missing or duplicated")
        names.add(pose_name)
        position = pose.get("position")
        angles = [pose.get("yawDeg"), pose.get("pitchDeg")]
        if (not isinstance(position, list) or len(position) != 3 or
            not all(finite_number(value) for value in position + angles)):
            raise ValueError(f"{context}: pose '{pose_name}' has no finite camera pose")
        if pose.get("missingPasses"):
            raise ValueError(f"{context}: pose '{pose_name}' did not run its required passes")
        for field in ("frameMs", "gpuMs"):
            summary = pose.get(field)
            if not isinstance(summary, dict) or not positive_number(summary.get("median")):
                raise ValueError(f"{context}: pose '{pose_name}' has no valid {field} median")
            if not positive_number(summary.get("p95")):
                raise ValueError(f"{context}: pose '{pose_name}' has no valid {field} p95; rerun with the current runner")
            if summary["p95"] < summary["median"]:
                raise ValueError(f"{context}: pose '{pose_name}' has {field} p95 below its median")
            count = summary.get("count")
            expected = run["timingFrames" if field == "frameMs" else "profiledFrames"]
            if type(count) is not int or count < 1 or count > expected or (field == "frameMs" and count != expected):
                raise ValueError(f"{context}: pose '{pose_name}' has an invalid {field} sample count")
        camera_poses.append((pose_name, position, *angles))
    return {"scene": scene["scene"], "environment": scene["environment"], "pipeline": scene["pipeline"],
            "presentMode": mode, "poses": camera_poses}


def read_matrix_entry(path):
    try:
        source = path.read_bytes()
        result = json.loads(source)
    except (OSError, ValueError) as error:
        raise ValueError(f"{path}: cannot read a benchmark result: {error}") from error
    if not isinstance(result, dict) or type(result.get("format")) is not int or result["format"] != RESULT_FORMAT:
        raise ValueError(f"{path}: unsupported benchmark result format")
    if result.get("configuration") != "Release":
        raise ValueError(f"{path}: matrix requires Release results")
    if not re.fullmatch(r"[a-f0-9]{40}|[a-f0-9]{64}", str(result.get("buildSha"))):
        raise ValueError(f"{path}: matrix requires the full build SHA")
    telemetry = result.get("steamTelemetry")
    if "steamTelemetry" in result and (not isinstance(telemetry, dict) or telemetry.get("valid") is not True):
        detail = telemetry.get("problems", []) if isinstance(telemetry, dict) else []
        raise ValueError(f"{path}: invalid Steam telemetry: {detail}")
    try:
        recorded = datetime.datetime.fromisoformat(result.get("date", "").replace("Z", "+00:00"))
        if recorded.utcoffset() is None:
            raise ValueError("timezone missing")
    except (AttributeError, ValueError) as error:
        raise ValueError(f"{path}: result needs a timestamp with a timezone") from error
    resolution, run, scenes = (result.get(key) for key in ("resolution", "run", "scenes"))
    if (not isinstance(resolution, list) or len(resolution) != 2 or
        not all(type(size) is int and size > 0 for size in resolution)):
        raise ValueError(f"{path}: invalid benchmark profile resolution")
    if (not isinstance(run, dict) or any(type(run.get(key)) is not int or run[key] < minimum for key, minimum in
        (("warmupFrames", 0), ("timingFrames", 1), ("profiledFrames", 1)))):
        raise ValueError(f"{path}: invalid benchmark profile frame counts")
    if not isinstance(scenes, dict) or not scenes:
        raise ValueError(f"{path}: no validated scenes")
    scene_profiles = {name: matrix_scene_profile(path, name, scene, resolution, run)
                      for name, scene in scenes.items()}
    profile_sha = result.get("profileSha256")
    if not re.fullmatch(r"[a-f0-9]{64}", str(profile_sha)):
        raise ValueError(f"{path}: missing benchmark manifest profile SHA-256; rerun with the current runner")

    machine = result.get("machine")
    gpu = machine.get("gpu") if isinstance(machine, dict) else None
    if (not isinstance(gpu, dict) or not text_value(gpu.get("name")) or not text_value(gpu.get("driver")) or
        not (text_value(gpu.get("driverInfo")) or text_value(gpu.get("driverVersion"))) or
        not text_value(machine.get("cpu")) or not text_value(machine.get("os")) or
        type(machine.get("cores")) is not int or machine["cores"] < 1):
        raise ValueError(f"{path}: matrix requires GPU, driver/version, CPU/core count and OS identifiers")
    device = machine.get("device")
    if device is not None and not text_value(device):
        raise ValueError(f"{path}: device label is empty")
    label = device or f"{gpu['name']} / {machine['cpu']} / {machine['os']}"
    return label, hashlib.sha256(source).hexdigest(), result, scene_profiles


def check_matrix_match(base, entry, path):
    _, _, baseline, profiles = base
    _, _, result, scene_profiles = entry
    if baseline["buildSha"] != result["buildSha"]:
        raise ValueError(f"{path}: build SHA differs from the first input")
    for field in ("resolution", "run"):
        if baseline[field] != result[field]:
            raise ValueError(f"{path}: mismatched benchmark profile ({field})")
    if profiles.keys() != scene_profiles.keys():
        missing = sorted(profiles.keys() - scene_profiles.keys())
        extra = sorted(scene_profiles.keys() - profiles.keys())
        raise ValueError(f"{path}: mismatched scene set (missing {missing}, extra {extra})")
    for name, expected in profiles.items():
        for field, value in expected.items():
            if scene_profiles[name][field] != value:
                raise ValueError(f"{path}: scene '{name}' has a mismatched benchmark profile ({field})")
    if baseline["profileSha256"] != result["profileSha256"]:
        raise ValueError(f"{path}: mismatched benchmark manifest profile SHA-256")


def markdown_cell(value):
    escaped = html.escape(" ".join(str(value).split()))
    return escaped.translate(str.maketrans({"|": "&#124;", chr(96): "&#96;", "*": "&#42;",
                                            "_": "&#95;", "[": "&#91;", "]": "&#93;", chr(92): "&#92;"}))


def matrix_markdown(entries):
    ordered = sorted(entries, key=lambda entry: (entry[0].casefold(), entry[0]))
    result = ordered[0][2]
    width, height = result["resolution"]
    run = result["run"]
    lines = ["# Release benchmark matrix", "", f"Build `{result['buildSha']}`. Resolution {width} × {height}.",
             "Offscreen rendering with terminal SDR encode, excluding display presentation." if run.get("offscreen")
             else "Windowed rendering with presentation.",
             f"Benchmark manifest SHA-256 `{result['profileSha256']}`.",
             f"Per pose, {run['warmupFrames']} warm-up frames, {run['timingFrames']} timing frames, "
             f"and {run['profiledFrames']} requested profiled frames.", "",
             "Frame times come from unprofiled frames. GPU times sum distinct render graph measurements "
             "in profiled frames. The 95th percentile uses nearest rank.", "",
             "## Devices", "",
             "| Device | CPU | GPU | Driver | OS | Backend | Run date | Result SHA-256 |",
             "|---|---|---|---|---|---|---|---|"]
    for label, digest, device_result, _ in ordered:
        machine = device_result["machine"]
        gpu = machine["gpu"]
        driver = " / ".join(dict.fromkeys(str(gpu[key]) for key in ("driver", "driverVersion", "driverInfo") if gpu.get(key)))
        backends = ", ".join(sorted({scene["backend"] for scene in device_result["scenes"].values()}))
        cells = (label, f"{machine['cpu']} ({machine['cores']} logical cores)", gpu["name"], driver,
                 machine["os"], backends, device_result["date"], digest)
        lines.append("| " + " | ".join(markdown_cell(value) for value in cells) + " |")
    lines += ["", "## Per-pose timings", "",
              "| Scene | Pose | Device | Frame median (ms) | Frame p95 (ms) | GPU median (ms) | GPU p95 (ms) | Samples (frame / GPU) |",
              "|---|---|---|---:|---:|---:|---:|---:|"]
    for scene in sorted(result["scenes"]):
        for index, baseline_pose in enumerate(result["scenes"][scene]["poses"]):
            for label, _, device_result, _ in ordered:
                pose = device_result["scenes"][scene]["poses"][index]
                frame, gpu = pose["frameMs"], pose["gpuMs"]
                description = " | ".join(markdown_cell(value) for value in (scene, baseline_pose["name"], label))
                lines.append(f"| {description} | {frame['median']:.3f} | {frame['p95']:.3f} | "
                             f"{gpu['median']:.3f} | {gpu['p95']:.3f} | {frame['count']} / {gpu['count']} |")
    return "\n".join(lines) + "\n"


def build_html_report(entries):
    """Render a self-contained HTML trace viewer for one or more benchmark result JSON payloads."""
    payload = []
    for label, data in entries:
        scenes_out = {}
        for scene_name, scene_data in sorted(data.get("scenes", {}).items()):
            poses_out = []
            for pose in scene_data.get("poses", []):
                poses_out.append({
                    "name": pose.get("name", ""),
                    "position": pose.get("position", [0, 0, 0]),
                    "yawDeg": pose.get("yawDeg", 0),
                    "pitchDeg": pose.get("pitchDeg", 0),
                    "frameMs": pose.get("frameMs"),
                    "cpuMs": pose.get("cpuMs"),
                    "gpuMs": pose.get("gpuMs"),
                    "passes": pose.get("passes", []),
                    "monitorPeaks": pose.get("monitorPeaks", {}),
                })
            scenes_out[scene_name] = {
                "valid": bool(scene_data.get("valid", False)),
                "backend": scene_data.get("backend"),
                "problems": scene_data.get("problems", []),
                "poses": poses_out,
            }
        payload.append({
            "label": label,
            "buildSha": data.get("buildSha", ""),
            "configuration": data.get("configuration", ""),
            "gpu": ((data.get("machine") or {}).get("gpu") or {}).get("name", ""),
            "resolution": data.get("resolution", []),
            "scenes": scenes_out,
        })
    embedded = json.dumps(payload, separators=(",", ":")).replace("</", "<\\/")
    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Lucia Benchmark Trace Report</title>
<style>
  body {{ font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif; margin: 20px; background: #10141a; color: #e6edf3; }}
  h1 {{ font-size: 20px; margin: 0 0 12px; }}
  .bar {{ display: flex; flex-wrap: wrap; gap: 12px; align-items: center; margin-bottom: 14px; }}
  select, button, input[type=range] {{ background: #1c222d; color: #e6edf3; border: 1px solid #303949; border-radius: 6px; padding: 6px 10px; }}
  .card {{ background: #161b24; border: 1px solid #262e3d; border-radius: 8px; padding: 14px; margin-bottom: 14px; }}
  .badge {{ display: inline-block; padding: 2px 8px; border-radius: 999px; font-size: 12px; font-weight: 600; }}
  .ok {{ background: #1a4731; color: #7ee787; }}
  .bad {{ background: #5a1e23; color: #ff7b72; }}
  table {{ width: 100%; border-collapse: collapse; font-size: 13px; }}
  th, td {{ text-align: left; padding: 6px 8px; border-bottom: 1px solid #262e3d; }}
  th.num, td.num {{ text-align: right; font-variant-numeric: tabular-nums; }}
  canvas {{ width: 100%; height: 220px; display: block; background: #0d1117; border-radius: 6px; }}
  .grid {{ display: grid; grid-template-columns: repeat(auto-fit, minmax(220px, 1fr)); gap: 10px; }}
  .kv {{ background: #0d1117; border: 1px solid #262e3d; border-radius: 6px; padding: 8px 10px; font-size: 12px; }}
  .kv strong {{ display: block; font-size: 15px; margin-top: 2px; color: #79c0ff; }}
</style>
</head>
<body>
<h1>Lucia Benchmark Trace Report</h1>
<div class="bar">
  <label>Scene <select id="sceneSel"></select></label>
  <label>Pose <input id="poseRange" type="range" min="0" max="0" value="0"> <span id="poseLabel"></span></label>
  <button id="copyPose">Copy Pose JSON</button>
</div>
<div class="card">
  <canvas id="chart" width="1100" height="220"></canvas>
</div>
<div class="card">
  <div id="poseMeta"></div>
  <div id="telemetryGrid" class="grid" style="margin-top:10px;"></div>
</div>
<div class="card">
  <table>
    <thead><tr><th>Run</th><th>Status</th><th class="num">Frame med (ms)</th><th class="num">Frame p95 (ms)</th><th class="num">CPU med (ms)</th><th class="num">GPU med (ms)</th><th class="num">Selected Tris</th><th class="num">Dropped</th></tr></thead>
    <tbody id="summaryBody"></tbody>
  </table>
</div>
<div class="card">
  <table>
    <thead><tr><th>Pass</th><th class="num">Run 0 median (ms)</th><th class="num">Compare median (ms)</th></tr></thead>
    <tbody id="passBody"></tbody>
  </table>
</div>
<script>
const RUNS = {embedded};
const COLORS = ["#58a6ff", "#f78166", "#7ee787", "#d2a8ff", "#ffa657"];
const sceneSel = document.getElementById("sceneSel");
const poseRange = document.getElementById("poseRange");
const poseLabel = document.getElementById("poseLabel");
const copyPose = document.getElementById("copyPose");
const canvas = document.getElementById("chart");
const ctx = canvas.getContext("2d");

const sceneNames = [...new Set(RUNS.flatMap(r => Object.keys(r.scenes)))].sort();
for (const s of sceneNames) {{
  const opt = document.createElement("option");
  opt.value = s; opt.textContent = s;
  sceneSel.appendChild(opt);
}}

function currentPoses() {{
  const s = sceneSel.value;
  return (RUNS[0]?.scenes[s]?.poses) || [];
}}

function draw() {{
  const s = sceneSel.value;
  const poses = currentPoses();
  poseRange.max = Math.max(0, poses.length - 1);
  const idx = Math.min(Number(poseRange.value) || 0, Math.max(0, poses.length - 1));
  const pose = poses[idx];
  poseLabel.textContent = pose ? `${{idx + 1}}/${{poses.length}} ${{pose.name}}` : "none";

  const w = canvas.width, h = canvas.height, pad = 34;
  ctx.clearRect(0, 0, w, h);
  let maxMs = 1;
  for (const r of RUNS) for (const p of (r.scenes[s]?.poses || [])) {{
    maxMs = Math.max(maxMs, p.frameMs?.median || 0, p.gpuMs?.median || 0);
  }}
  ctx.strokeStyle = "#303949";
  ctx.beginPath(); ctx.moveTo(pad, h - pad); ctx.lineTo(w - pad, h - pad); ctx.stroke();
  RUNS.forEach((r, ri) => {{
    const ps = r.scenes[s]?.poses || [];
    if (!ps.length) return;
    ctx.strokeStyle = COLORS[ri % COLORS.length];
    ctx.lineWidth = 2;
    ctx.beginPath();
    ps.forEach((p, pi) => {{
      const x = ps.length === 1 ? w / 2 : pad + (pi / (ps.length - 1)) * (w - 2 * pad);
      const y = h - pad - ((p.frameMs?.median || 0) / maxMs) * (h - 2 * pad);
      if (pi === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    }});
    ctx.stroke();
    const sel = ps[idx];
    if (sel) {{
      const x = ps.length === 1 ? w / 2 : pad + (idx / (ps.length - 1)) * (w - 2 * pad);
      const y = h - pad - ((sel.frameMs?.median || 0) / maxMs) * (h - 2 * pad);
      ctx.fillStyle = COLORS[ri % COLORS.length];
      ctx.beginPath(); ctx.arc(x, y, 5, 0, Math.PI * 2); ctx.fill();
    }}
  }});

  const summary = document.getElementById("summaryBody");
  summary.innerHTML = "";
  const grid = document.getElementById("telemetryGrid");
  grid.innerHTML = "";
  RUNS.forEach((r, ri) => {{
    const sc = r.scenes[s];
    const p = sc?.poses?.[idx];
    const mp = p?.monitorPeaks || {{}};
    const dropped = (mp["ClusterLOD.GpuDroppedClusters"] || 0) + (mp["ClusterLOD.GpuDagDropped"] || 0);
    const clipped = (mp["ClusterLOD.GpuClipped"] || 0) > 0 || dropped > 0;
    const badge = clipped ? '<span class="badge bad">CLIPPED</span>' : (sc?.valid ? '<span class="badge ok">OK</span>' : '<span class="badge bad">INVALID</span>');
    const tr = document.createElement("tr");
    tr.innerHTML = `<td>${{r.label}}</td><td>${{badge}}</td>` +
      `<td class="num">${{p?.frameMs?.median?.toFixed(3) ?? "-"}}</td>` +
      `<td class="num">${{p?.frameMs?.p95?.toFixed(3) ?? "-"}}</td>` +
      `<td class="num">${{p?.cpuMs?.median?.toFixed(3) ?? "-"}}</td>` +
      `<td class="num">${{p?.gpuMs?.median?.toFixed(3) ?? "-"}}</td>` +
      `<td class="num">${{Math.round(mp["ClusterLOD.GpuSelectedTriangles"] || 0).toLocaleString()}}</td>` +
      `<td class="num">${{Math.round(dropped)}}</td>`;
    summary.appendChild(tr);
    if (ri === 0 && p) {{
      document.getElementById("poseMeta").textContent = `Pose '${{p.name}}' pos=${{JSON.stringify(p.position)}} yaw=${{p.yawDeg}} pitch=${{p.pitchDeg}}`;
      for (const [k, v] of Object.entries(mp)) {{
        const div = document.createElement("div");
        div.className = "kv";
        div.innerHTML = `${{k}}<strong>${{Number(v).toLocaleString()}}</strong>`;
        grid.appendChild(div);
      }}
    }}
  }});

  const passBody = document.getElementById("passBody");
  passBody.innerHTML = "";
  const p0 = new Map((RUNS[0]?.scenes[s]?.poses?.[idx]?.passes || []).map(x => [x.name, x.medianMs]));
  const p1 = new Map((RUNS[1]?.scenes[s]?.poses?.[idx]?.passes || []).map(x => [x.name, x.medianMs]));
  for (const name of [...new Set([...p0.keys(), ...p1.keys()])]) {{
    const tr = document.createElement("tr");
    tr.innerHTML = `<td>${{name}}</td><td class="num">${{p0.has(name) ? p0.get(name).toFixed(3) : "-"}}</td><td class="num">${{p1.has(name) ? p1.get(name).toFixed(3) : "-"}}</td>`;
    passBody.appendChild(tr);
  }}
}}

sceneSel.addEventListener("change", () => {{ poseRange.value = 0; draw(); }});
poseRange.addEventListener("input", draw);
window.addEventListener("keydown", (e) => {{
  if (e.key === "ArrowRight") {{ poseRange.value = Math.min(Number(poseRange.max), Number(poseRange.value) + 1); draw(); }}
  if (e.key === "ArrowLeft") {{ poseRange.value = Math.max(0, Number(poseRange.value) - 1); draw(); }}
}});
copyPose.addEventListener("click", () => {{
  const p = currentPoses()[Number(poseRange.value) || 0];
  if (p && navigator.clipboard) navigator.clipboard.writeText(JSON.stringify(p, null, 2));
}});
draw();
</script>
</body>
</html>
"""


def command_report(args):
    entries = []
    for raw_path in args.results:
        path = Path(raw_path)
        data = json.loads(path.read_text(encoding="utf-8"))
        entries.append((data.get("label") or path.stem, data))
    out = Path(args.out).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(build_html_report(entries), encoding="utf-8")
    print(f"wrote {out} ({len(entries)} runs)")
    return 0


def command_matrix(args):
    paths = [Path(path) for path in args.results]
    if len(paths) < 2:
        sys.exit("benchmark: matrix needs at least two device results")
    output = Path(args.out).resolve()
    if any(path.resolve() == output for path in paths):
        sys.exit("benchmark: matrix output would overwrite an input result")
    try:
        entries = [read_matrix_entry(path) for path in paths]
        for path, entry in zip(paths[1:], entries[1:]):
            check_matrix_match(entries[0], entry, path)
        labels = [entry[0].casefold() for entry in entries]
        if len(set(labels)) != len(labels):
            raise ValueError("matrix needs one result per distinct device; use --device for otherwise identical hardware")
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n", dir=output.parent,
                                         prefix=f".{output.name}.", delete=False) as report:
            pending = Path(report.name)
            try:
                report.write(matrix_markdown(entries))
                report.close()
                pending.replace(output)
            finally:
                pending.unlink(missing_ok=True)
    except (OSError, ValueError) as error:
        sys.exit(f"benchmark: {error}")
    print(f"wrote {output} ({len(entries)} devices)")
    return 0

def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    run = sub.add_parser("run", help="run the Player on the benchmark scenes")
    run.add_argument("--player", required=True, help="the Release Player executable")
    run.add_argument("--out", required=True, help="the result JSON to write")
    run.add_argument("--scenes", help="comma-separated scene names; all by default")
    run.add_argument("--work", help="the work folder; default <out stem>-work beside --out")
    run.add_argument("--label", default="", help="a free label stored in the result")
    run.add_argument("--device", help="a publication label for this physical device")
    run.add_argument("--build-sha", help="the SHA of the build when the source is not a git checkout")
    run.add_argument("--configuration", default="Release", help="the build configuration, stored in the result")
    run.add_argument("--offscreen", action="store_true", help="render without display presentation at the profile resolution")
    run.add_argument("--max-load", type=float, help="use a specific 1-minute load limit in place of the platform default (0 disables load checks)")
    run.add_argument("--timeout", type=float, default=1800, help="seconds per scene before the Player is stopped")
    run.add_argument("--keep-project", action="store_true",
                     help="keep the run's project copy at <work>/project instead of deleting it")
    run.add_argument("--lock-file", default=str(DEFAULT_LOCK_FILE),
                     help="exclusive lock file held during a run; pass 'none' to disable")
    noise = sub.add_parser("noise", help="measure the noise threshold from repeat results of one build")
    noise.add_argument("results", nargs="+")
    noise.add_argument("--out", required=True)
    cmp = sub.add_parser("compare", help="compare two results and flag regressions")
    cmp.add_argument("base")
    cmp.add_argument("head")
    cmp.add_argument("--noise", help="a noise file from `noise`; without it the floor applies")
    cmp.add_argument("--all-passes", action="store_true", help="print every pass, not only regressed passes")
    matrix = sub.add_parser("matrix", help="publish matching Release results from multiple devices")
    matrix.add_argument("results", nargs="+", help="validated JSON results from the run command")
    matrix.add_argument("--out", required=True, help="the Markdown report to write")
    report = sub.add_parser("report", help="write a self-contained HTML trace viewer for benchmark results")
    report.add_argument("results", nargs="+", help="one or more benchmark JSON results")
    report.add_argument("--out", required=True, help="the HTML report path to write")
    args = parser.parse_args()
    return {"run": command_run, "noise": command_noise, "compare": command_compare,
            "matrix": command_matrix, "report": command_report}[args.command](args)


if __name__ == "__main__":
    sys.exit(main())
