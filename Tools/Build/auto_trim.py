#!/usr/bin/env python3
"""Static auto-trim analyzer for Lucia Engine projects and cooked bundles.

Scans project assets (config, render graphs, scenes, prefabs, materials, and
scripts) against an engine module dependency graph derived from CMakeLists.txt
files or an explicit JSON manifest. Produces deterministic JSON and CMake trim
outputs with dependency explanation chains and verifies cooked bundle soundness.
"""

from __future__ import annotations

import argparse
from collections import deque
from dataclasses import dataclass
import json
from pathlib import Path, PurePosixPath
import re
import sys
from typing import Dict, Iterable, List, Mapping, Optional, Sequence, Set, Tuple

kValidTargets = ("web", "android", "ios", "desktop")
kSkipDirNames = frozenset({".git", ".cache", "build", "node_modules", "__pycache__"})
kConfigExtensions = frozenset({".config"})
kConfigFilenames = frozenset({"game.config", "project.json"})
kRenderGraphExtensions = frozenset({".rendergraph"})
kSceneExtensions = frozenset({".scene", ".prefab"})
kMaterialExtensions = frozenset({".material", ".mat"})
kScriptExtensions = frozenset({".cs", ".csproj", ".lua", ".py", ".h", ".hpp", ".cpp"})
kShaderPackageExtension = ".shaderpkg"
kCookedManifestNames = ("trim_manifest.json", "bundle_manifest.json", "manifest.json")

kWindowsDrivePattern = re.compile(r"^[A-Za-z]:")
kIniEntityPattern = re.compile(r"^\s*\[(?:entity|scene|prefab)\b", re.IGNORECASE)
kIniFieldPattern = re.compile(r"^\s*([A-Za-z_][A-Za-z0-9_]*)\.([A-Za-z_][A-Za-z0-9_]*)\s*=")
kQuotedStringPattern = re.compile(r'"([^"\\]*(?:\\.[^"\\]*)*)"|\'([^\'\\]*(?:\\.[^\'\\]*)*)\'')
kAssetPathPattern = re.compile(
    r"([A-Za-z0-9_./\\-]+\.(?:shaderpkg|material|mat|rendergraph|scene|prefab|glsl|wgsl|wav|ogg|mp3|flac|particlestack|pmat|splat|ply|cs|csproj))"
)
kUsingNamespacePattern = re.compile(r"\busing\s+Lucia\.([A-Za-z_][A-Za-z0-9_.]*)\s*;")
kWordTokenPattern = re.compile(r"\b[A-Za-z_][A-Za-z0-9_]*\b")
kCmakeCommentPattern = re.compile(r"#[^\n]*")
kCmakeAddLibraryPattern = re.compile(
    r"add_library\s*\(\s*([A-Za-z0-9_:-]+)\s+(.*?)\)",
    re.DOTALL | re.IGNORECASE,
)
kCmakeLinkLibrariesPattern = re.compile(
    r"target_link_libraries\s*\(\s*([A-Za-z0-9_:-]+)\s+(.*?)\)",
    re.DOTALL | re.IGNORECASE,
)
kCmakeLinkKeywords = frozenset(
    {"PUBLIC", "PRIVATE", "INTERFACE", "OPTIMIZED", "DEBUG", "GENERAL"}
)
kIgnoredLibrarySuffixes = ("Tests", "Test", "TestSupport", "GTestMain", "Benchmark")
kIgnoredLibraryNames = frozenset({"GTest", "lexbor"})

kPermissionNamesByTarget: Dict[str, Dict[str, str]] = {
    "android": {
        "audio_capture": "android.permission.RECORD_AUDIO",
        "audio_playback": "android.permission.MODIFY_AUDIO_SETTINGS",
        "bluetooth": "android.permission.BLUETOOTH_CONNECT",
        "camera": "android.permission.CAMERA",
        "haptics": "android.permission.VIBRATE",
        "location": "android.permission.ACCESS_FINE_LOCATION",
        "network": "android.permission.INTERNET",
        "storage": "android.permission.READ_EXTERNAL_STORAGE",
    },
    "ios": {
        "audio_capture": "NSMicrophoneUsageDescription",
        "audio_playback": "AVAudioSessionCategoryPlayback",
        "bluetooth": "NSBluetoothAlwaysUsageDescription",
        "camera": "NSCameraUsageDescription",
        "haptics": "CoreHaptics",
        "location": "NSLocationWhenInUseUsageDescription",
        "network": "NSLocalNetworkUsageDescription",
        "storage": "LSSupportsOpeningDocumentsInPlace",
    },
    "web": {
        "audio_capture": "microphone",
        "audio_playback": "audio-playback",
        "bluetooth": "bluetooth",
        "camera": "camera",
        "haptics": "vibration",
        "location": "geolocation",
        "network": "network",
        "storage": "opfs-storage",
    },
    "desktop": {
        "audio_capture": "audio_capture",
        "audio_playback": "audio_playback",
        "bluetooth": "bluetooth",
        "camera": "camera",
        "haptics": "haptics",
        "location": "location",
        "network": "network",
        "storage": "storage",
    },
}

kPermissionTokens: Dict[str, Tuple[str, ...]] = {
    "audio_capture": ("AudioCapture", "Microphone", "MicInput", "VoiceChat"),
    "bluetooth": ("Bluetooth", "BleDevice", "BleScanner"),
    "camera": ("CameraCapture", "Webcam", "VideoCapture", "DeviceCamera"),
    "haptics": ("Haptics", "Vibration", "Vibrate"),
    "location": ("GeoLocation", "LocationService", "GpsCoordinate"),
    "network": (
        "HttpClient",
        "TcpClient",
        "UdpClient",
        "WebSocket",
        "NetworkSocket",
        "NetworkIdentity",
        "Multiplayer",
    ),
    "storage": ("ExternalStorage", "DocumentPicker"),
}

kCoreModuleNames = frozenset(
    {
        "AssetCore",
        "AssetRuntime",
        "Components",
        "ECS",
        "Events",
        "FileSystem",
        "GenerationalVector",
        "Image",
        "Input",
        "JobSystem",
        "Localization",
        "Logger",
        "Mathematics",
        "Memory",
        "NumericExpression",
        "Platform",
        "PluginAPI",
        "Rendering",
        "Scene",
        "SceneLoadTracker",
        "Scheduler",
        "Serialization",
        "Text",
        "Types",
        "UI",
    }
)

kDefaultModuleRules: Dict[str, Dict[str, object]] = {
    "AI": {
        "component_prefixes": ("BehaviorTree", "AIAgent", "Blackboard", "UtilityAI", "AiOptionSet"),
        "script_tokens": ("BehaviorTree", "AIAgent", "Blackboard", "UtilityAI", "MotionSearch"),
    },
    "AIECS": {
        "component_prefixes": ("BehaviorTree", "AIAgent", "Blackboard", "UtilityAI", "AiOptionSet"),
        "depends_on": ("AI", "ECS"),
    },
    "Animation": {
        "asset_extensions": (".anim",),
        "component_prefixes": ("Animator", "AnimationController", "Skeleton", "SkinnedMesh", "BlendTree"),
        "script_tokens": ("Animator", "AnimationGraph", "SkeletonPose", "BlendTree"),
    },
    "AssetDatabase": {
        "script_tokens": ("AssetDatabase",),
    },
    "Audio": {
        "asset_extensions": (".wav", ".ogg", ".mp3", ".flac"),
        "component_prefixes": ("AudioSource", "AudioListener", "AudioMixer", "ReverbZone", "AcousticScene", "AdaptiveMusic"),
        "permissions": ("audio_playback",),
        "script_tokens": ("AudioSource", "AudioListener", "AudioSystem", "ReverbZone", "AdaptiveMusic"),
    },
    "BlockCompression": {
        "script_tokens": ("BlockCompression", "Bc7Codec", "Bc4Codec"),
    },
    "CBTTerrain": {
        "render_pass_types": ("CBTRender", "CBTTerrain"),
        "script_tokens": ("CBTTerrain",),
    },
    "CBTTerrainECS": {
        "component_prefixes": ("CBTTerrain",),
        "depends_on": ("CBTTerrain", "ECS"),
        "render_pass_types": ("CBTRender", "CBTTerrain"),
    },
    "FileWatcher": {
        "script_tokens": ("FileWatcher",),
    },
    "GPUFogParticles": {
        "render_pass_types": ("GPUFogParticles",),
        "component_prefixes": ("GPUFogParticles", "FogParticles"),
        "script_tokens": ("GPUFogParticles",),
    },
    "GaussianSplatting": {
        "asset_extensions": (".splat", ".ply"),
        "component_prefixes": ("GaussianSplat", "SplatRenderer"),
        "render_pass_types": ("GaussianSplatting", "SplatRender"),
        "script_tokens": ("GaussianSplat", "SplatRenderer"),
    },
    "Graph": {
        "script_tokens": ("GraphAsset", "GraphModel"),
    },
    "HeightFog": {
        "component_prefixes": ("HeightFog",),
        "render_pass_types": ("HeightFogParamsUpload", "HeightFog"),
        "script_tokens": ("HeightFog",),
    },
    "LevelDesign": {
        "component_prefixes": ("LevelDesign", "Graybox", "BrushVolume"),
        "script_tokens": ("LevelDesign",),
    },
    "MarkupECS": {
        "component_prefixes": ("Markup", "RichTextMarkup"),
        "script_tokens": ("MarkupECS",),
    },
    "MeshPicking": {
        "component_prefixes": ("MeshPicking", "RaycastTarget", "Pickable"),
        "script_tokens": ("MeshPicking", "RaycastBvh"),
    },
    "NativeScripting": {
        "component_prefixes": ("NativeScript",),
        "script_tokens": ("NativeScript", "NativePlugin"),
    },
    "Networking": {
        "component_prefixes": ("NetworkIdentity", "NetworkTransform", "NetworkBehaviour", "Replication"),
        "permissions": ("network",),
        "script_tokens": ("HttpClient", "TcpClient", "UdpClient", "WebSocket", "NetworkSocket", "NetworkIdentity", "Multiplayer"),
    },
    "NetworkingECS": {
        "component_prefixes": ("NetworkIdentity", "NetworkTransform", "NetworkBehaviour", "Replication"),
        "depends_on": ("Networking", "ECS"),
        "permissions": ("network",),
    },
    "Noise": {
        "script_tokens": ("NoiseSampler", "PerlinNoise", "SimplexNoise"),
    },
    "Ocean": {
        "component_prefixes": ("Ocean", "WaterSurface", "OceanBuoyancy", "WaveSpectrum"),
        "render_pass_types": ("Ocean", "OceanRender"),
        "script_tokens": ("Ocean", "OceanBuoyancy", "WaveSpectrum"),
    },
    "PageStreaming": {
        "component_prefixes": ("PageStreaming",),
        "script_tokens": ("PageStreaming",),
    },
    "Particles": {
        "asset_extensions": (".particlestack",),
        "component_prefixes": ("ParticleEmitter", "ParticleSystem", "Particles"),
        "render_pass_types": ("Particles", "ParticleRender"),
        "script_tokens": ("ParticleEmitter", "ParticleSystem"),
    },
    "Pathfinding": {
        "component_prefixes": ("NavMesh", "NavMeshAgent", "Pathfinder", "Pathfinding"),
        "script_tokens": ("NavMesh", "NavMeshAgent", "Pathfinder", "Pathfinding"),
    },
    "PathfindingECS": {
        "component_prefixes": ("NavMesh", "NavMeshAgent", "Pathfinder"),
        "depends_on": ("Pathfinding", "ECS"),
    },
    "Physics": {
        "component_prefixes": (
            "Rigidbody",
            "Collider",
            "BoxCollider",
            "SphereCollider",
            "CapsuleCollider",
            "MeshCollider",
            "CharacterController",
            "Cloth",
            "Joint",
            "HeightField",
            "PhysicsWorld",
        ),
        "script_tokens": ("Rigidbody", "PhysicsWorld", "Collider", "CharacterController", "ClothSimulation"),
    },
    "PhysicsECS": {
        "component_prefixes": (
            "Rigidbody",
            "Collider",
            "BoxCollider",
            "SphereCollider",
            "CapsuleCollider",
            "MeshCollider",
            "CharacterController",
            "Joint",
        ),
        "depends_on": ("Physics", "ECS"),
    },
    "PlatformServices": {
        "component_prefixes": ("Achievements", "CloudSave", "Leaderboard", "PlatformAccount"),
        "script_tokens": ("Achievements", "CloudSave", "Leaderboard", "PlatformServices"),
    },
    "ProceduralMaterial": {
        "asset_extensions": (".pmat",),
        "component_prefixes": ("ProceduralMaterial",),
        "script_tokens": ("ProceduralMaterial",),
    },
    "SceneBvh": {
        "render_pass_types": ("RayTracing", "PathTracing", "DDGI"),
        "script_tokens": ("SceneBvh", "PathTracing", "RayTracing"),
    },
    "Scripting": {
        "asset_extensions": (".cs", ".csproj"),
        "component_prefixes": ("ScriptComponent", "ManagedScript"),
        "script_tokens": ("ScriptComponent", "ManagedScript"),
    },
    "SpatialGrid": {
        "component_prefixes": ("SpatialGrid",),
        "script_tokens": ("SpatialGrid",),
    },
    "SpatialGridECS": {
        "component_prefixes": ("SpatialGrid",),
        "depends_on": ("SpatialGrid", "ECS"),
    },
    "Spline": {
        "component_prefixes": ("Spline", "SplineMesh", "SplineFollower"),
        "script_tokens": ("Spline",),
    },
    "SplineECS": {
        "component_prefixes": ("Spline", "SplineFollower"),
        "depends_on": ("Spline", "ECS"),
    },
    "SplineGeometry": {
        "component_prefixes": ("SplineMesh", "SplineGeometry"),
        "depends_on": ("Spline",),
    },
    "SplineLayout": {
        "component_prefixes": ("SplineLayout",),
        "depends_on": ("Spline",),
    },
    "SplineRecipes": {
        "component_prefixes": ("SplineRecipe", "SplineRecipes"),
        "depends_on": ("Spline",),
    },
    "Sprite2D": {
        "component_prefixes": ("Sprite", "SpriteRenderer", "SpriteAnimator", "Flipbook"),
        "script_tokens": ("Sprite2D", "SpriteRenderer", "Flipbook"),
    },
    "SurfaceAging": {
        "component_prefixes": ("SurfaceAging", "Weathering"),
        "script_tokens": ("SurfaceAging",),
    },
    "Terrain": {
        "component_prefixes": ("Terrain", "TerrainCollider", "TerrainLayer"),
        "render_pass_types": ("TerrainUpload",),
        "script_tokens": ("Terrain", "TerrainLayer"),
    },
    "TerrainECS": {
        "component_prefixes": ("Terrain", "TerrainCollider", "TerrainLayer"),
        "depends_on": ("Terrain", "ECS"),
        "render_pass_types": ("TerrainUpload",),
    },
    "TerrainGrass": {
        "component_prefixes": ("TerrainGrass", "GrassField"),
        "render_pass_types": ("TerrainGrass",),
        "script_tokens": ("TerrainGrass",),
    },
    "TileMap": {
        "component_prefixes": ("TileMap", "TileSet", "TileLayer"),
        "script_tokens": ("TileMap", "TileSet"),
    },
    "TileMapECS": {
        "component_prefixes": ("TileMap", "TileSet", "TileLayer"),
        "depends_on": ("TileMap", "ECS"),
    },
    "VCSIntegration": {
        "script_tokens": ("VCSIntegration",),
    },
    "VolumetricClouds": {
        "component_prefixes": ("VolumetricClouds", "CloudParams"),
        "render_pass_types": ("VolumetricCloudsParamsUpload", "VolumetricCloudsVolume", "VolumetricCloudsWorldCoupling"),
        "script_tokens": ("VolumetricClouds",),
    },
    "VolumetricFog": {
        "component_prefixes": ("VolumetricFog", "FogVolume"),
        "render_pass_types": ("VolumetricFog", "VolumetricFogPass"),
        "script_tokens": ("VolumetricFog",),
    },
    "Wind": {
        "component_prefixes": ("WindZone", "WindField", "WindVolume"),
        "script_tokens": ("WindZone", "WindField"),
    },
    "WindECS": {
        "component_prefixes": ("WindZone", "WindField", "WindVolume"),
        "depends_on": ("Wind", "ECS"),
    },
}


class AutoTrimError(ValueError):
    """Base error for invalid manifests, project inputs, or configuration."""


class PathTraversalError(AutoTrimError):
    """Raised when a relative path or symlink escapes its allowed root."""


@dataclass(frozen=True)
class ModuleNode:
    name: str
    depends_on: Tuple[str, ...] = ()
    core: bool = False
    always_for_targets: Tuple[str, ...] = ()
    shaders: Tuple[str, ...] = ()
    permissions: Tuple[str, ...] = ()
    cmake_option: str = ""
    component_prefixes: Tuple[str, ...] = ()
    script_tokens: Tuple[str, ...] = ()
    render_pass_types: Tuple[str, ...] = ()
    asset_extensions: Tuple[str, ...] = ()


@dataclass(frozen=True)
class ModuleGraph:
    modules: Dict[str, ModuleNode]
    source: str
    known_shaders: Tuple[str, ...] = ()


@dataclass
class ProjectScan:
    module_triggers: Dict[str, List[str]]
    shader_triggers: Dict[str, List[str]]
    permission_triggers: Dict[str, List[str]]
    discovered_shaders: Set[str]
    disabled_pass_shaders: Dict[str, List[str]]
    explicit_strip_modules: Set[str]
    files_scanned: int


def default_cmake_option(module_name: str) -> str:
    sanitized = re.sub(r"[^A-Za-z0-9]+", "_", module_name).strip("_").upper()
    return f"GE_TRIM_ENABLE_{sanitized}"


def normalize_relative_path(raw_path: str, label: str = "path") -> str:
    if "\x00" in raw_path:
        raise PathTraversalError(f"Null byte rejected in {label}: {raw_path!r}")
    text = raw_path.strip().replace("\\", "/")
    if not text:
        raise PathTraversalError(f"Empty path rejected in {label}")
    if text.startswith("/") or kWindowsDrivePattern.match(text):
        raise PathTraversalError(f"Absolute path rejected in {label}: {raw_path!r}")
    parts: List[str] = []
    for segment in text.split("/"):
        if not segment or segment == ".":
            continue
        if segment == "..":
            raise PathTraversalError(f"Path traversal rejected in {label}: {raw_path!r}")
        parts.append(segment)
    if not parts:
        raise PathTraversalError(f"Path resolves to empty relative path in {label}: {raw_path!r}")
    return PurePosixPath(*parts).as_posix()


def ensure_within_root(root_dir: Path, candidate: Path, label: str = "path") -> Path:
    root_resolved = root_dir.resolve()
    candidate_resolved = candidate.resolve()
    try:
        candidate_resolved.relative_to(root_resolved)
    except ValueError as error:
        raise PathTraversalError(
            f"Resolved {label} escapes root {root_resolved}: {candidate}"
        ) from error
    return candidate_resolved


def _as_string_tuple(value: object, field_name: str) -> Tuple[str, ...]:
    if value is None:
        return ()
    if not isinstance(value, list) or not all(isinstance(item, str) for item in value):
        raise AutoTrimError(f"Field '{field_name}' must be a list of strings")
    return tuple(sorted(set(value)))


def _normalize_shader_tuple(values: Iterable[str], label: str) -> Tuple[str, ...]:
    return tuple(sorted({normalize_relative_path(item, label=label) for item in values}))


def _infer_engine_root() -> Optional[Path]:
    candidate = Path(__file__).resolve().parents[2]
    if (candidate / "Engine" / "Modules").is_dir():
        return candidate
    return None


def _strip_cmake_comments(text: str) -> str:
    return kCmakeCommentPattern.sub("", text)


def _strip_cmake_test_blocks(text: str) -> str:
    lines = text.splitlines()
    filtered: List[str] = []
    skip_depth = 0
    for line in lines:
        stripped = line.strip()
        if skip_depth > 0:
            if re.match(r"if\s*\(", stripped, re.IGNORECASE):
                skip_depth += 1
            elif re.match(r"endif\s*\(", stripped, re.IGNORECASE):
                skip_depth -= 1
            continue
        if re.match(r"if\s*\([^)]*(?:BUILD_TESTING|BUILD_TESTS|BUILD_EXAMPLES)", stripped, re.IGNORECASE):
            skip_depth = 1
            continue
        filtered.append(line)
    return "\n".join(filtered)


def _is_ignored_library_target(target_name: str) -> bool:
    if target_name in kIgnoredLibraryNames:
        return True
    return any(target_name.endswith(suffix) for suffix in kIgnoredLibrarySuffixes)


def _parse_cmake_targets(cmake_text: str) -> List[str]:
    targets: List[str] = []
    for match in kCmakeAddLibraryPattern.finditer(cmake_text):
        target_name = match.group(1)
        body = match.group(2)
        if _is_ignored_library_target(target_name):
            continue
        if "ALIAS" in body.split():
            continue
        targets.append(target_name)
    return targets


def _parse_cmake_link_deps(cmake_text: str) -> List[str]:
    deps: List[str] = []
    for match in kCmakeLinkLibrariesPattern.finditer(cmake_text):
        target_name = match.group(1)
        if _is_ignored_library_target(target_name):
            continue
        body = match.group(2)
        for token in body.split():
            cleaned = token.strip()
            if not cleaned or cleaned.upper() in kCmakeLinkKeywords:
                continue
            if cleaned.startswith("$") or cleaned.startswith("-"):
                continue
            deps.append(cleaned)
    return deps


def load_manifest_graph(manifest_path: Path) -> ModuleGraph:
    raw_data = json.loads(manifest_path.read_text(encoding="utf-8"))
    if not isinstance(raw_data, dict):
        raise AutoTrimError("Module manifest root must be a JSON object")
    raw_modules = raw_data.get("modules")
    if not isinstance(raw_modules, dict) or not raw_modules:
        raise AutoTrimError("Module manifest must contain a non-empty 'modules' object")

    modules: Dict[str, ModuleNode] = {}
    for module_name in sorted(raw_modules):
        entry = raw_modules[module_name]
        if not isinstance(entry, dict):
            raise AutoTrimError(f"Module entry '{module_name}' must be a JSON object")
        core = entry.get("core", False)
        if not isinstance(core, bool):
            raise AutoTrimError(f"Module '{module_name}' field 'core' must be a boolean")
        cmake_option = entry.get("cmake_option", default_cmake_option(module_name))
        if not isinstance(cmake_option, str):
            raise AutoTrimError(f"Module '{module_name}' field 'cmake_option' must be a string")
        always_targets = _as_string_tuple(
            entry.get("always_for_targets"), f"modules.{module_name}.always_for_targets"
        )
        for target_name in always_targets:
            if target_name not in kValidTargets:
                raise AutoTrimError(
                    f"Module '{module_name}' has unknown target '{target_name}' in always_for_targets"
                )
        shaders = _normalize_shader_tuple(
            _as_string_tuple(entry.get("shaders"), f"modules.{module_name}.shaders"),
            label=f"modules.{module_name}.shaders",
        )
        modules[module_name] = ModuleNode(
            name=module_name,
            depends_on=_as_string_tuple(
                entry.get("depends_on"), f"modules.{module_name}.depends_on"
            ),
            core=core,
            always_for_targets=always_targets,
            shaders=shaders,
            permissions=_as_string_tuple(
                entry.get("permissions"), f"modules.{module_name}.permissions"
            ),
            cmake_option=cmake_option,
            component_prefixes=_as_string_tuple(
                entry.get("component_prefixes"), f"modules.{module_name}.component_prefixes"
            ),
            script_tokens=_as_string_tuple(
                entry.get("script_tokens"), f"modules.{module_name}.script_tokens"
            ),
            render_pass_types=_as_string_tuple(
                entry.get("render_pass_types"), f"modules.{module_name}.render_pass_types"
            ),
            asset_extensions=tuple(
                ext.lower()
                for ext in _as_string_tuple(
                    entry.get("asset_extensions"), f"modules.{module_name}.asset_extensions"
                )
            ),
        )

    for module_name, node in modules.items():
        for dep_name in node.depends_on:
            if dep_name not in modules:
                raise AutoTrimError(
                    f"Module '{module_name}' depends on unknown module '{dep_name}'"
                )

    known_shaders = _normalize_shader_tuple(
        _as_string_tuple(raw_data.get("shaders"), "shaders"),
        label="shaders",
    )
    return ModuleGraph(
        modules=modules,
        source=f"manifest:{manifest_path.as_posix()}",
        known_shaders=known_shaders,
    )


def discover_cmake_graph(engine_root: Path) -> ModuleGraph:
    modules_dir = engine_root / "Engine" / "Modules"
    if not modules_dir.is_dir():
        raise AutoTrimError(f"Engine modules directory not found: {modules_dir}")

    module_dirs: List[Tuple[str, Path]] = []
    for child in sorted(modules_dir.iterdir()):
        if child.is_dir() and not child.name.startswith("."):
            if child.name == "PlatformProviders":
                continue
            module_dirs.append((child.name, child))

    components_dir = engine_root / "Engine" / "ECSModules" / "Components"
    if components_dir.is_dir():
        module_dirs.append(("Components", components_dir))

    target_to_module: Dict[str, str] = {}
    raw_link_deps: Dict[str, List[str]] = {}

    for module_name, module_path in sorted(module_dirs):
        target_to_module[module_name] = module_name
        cmake_file = module_path / "CMakeLists.txt"
        if not cmake_file.is_file():
            raw_link_deps[module_name] = []
            continue
        cleaned = _strip_cmake_test_blocks(
            _strip_cmake_comments(cmake_file.read_text(encoding="utf-8", errors="replace"))
        )
        for target_name in _parse_cmake_targets(cleaned):
            target_to_module.setdefault(target_name, module_name)
        raw_link_deps[module_name] = _parse_cmake_link_deps(cleaned)

    modules: Dict[str, ModuleNode] = {}
    discovered_names = {name for name, _ in module_dirs}
    for module_name in sorted(discovered_names):
        deps: Set[str] = set()
        for raw_dep in raw_link_deps.get(module_name, ()):
            owner = target_to_module.get(raw_dep)
            if owner and owner != module_name:
                deps.add(owner)
        rules = kDefaultModuleRules.get(module_name, {})
        for rule_dep in rules.get("depends_on", ()):
            if isinstance(rule_dep, str) and rule_dep in discovered_names and rule_dep != module_name:
                deps.add(rule_dep)
        modules[module_name] = ModuleNode(
            name=module_name,
            depends_on=tuple(sorted(deps)),
            core=module_name in kCoreModuleNames,
            always_for_targets=(),
            shaders=_as_tuple_of_strings(rules.get("shaders")),
            permissions=_as_tuple_of_strings(rules.get("permissions")),
            cmake_option=default_cmake_option(module_name),
            component_prefixes=_as_tuple_of_strings(rules.get("component_prefixes")),
            script_tokens=_as_tuple_of_strings(rules.get("script_tokens")),
            render_pass_types=_as_tuple_of_strings(rules.get("render_pass_types")),
            asset_extensions=tuple(
                ext.lower() for ext in _as_tuple_of_strings(rules.get("asset_extensions"))
            ),
        )

    return ModuleGraph(modules=modules, source=f"cmake:{engine_root.as_posix()}")


def _as_tuple_of_strings(value: object) -> Tuple[str, ...]:
    if not value:
        return ()
    if isinstance(value, (list, tuple)):
        return tuple(sorted({item for item in value if isinstance(item, str)}))
    return ()


def _record_trigger(bucket: Dict[str, List[str]], key: str, reason: str) -> None:
    entries = bucket.setdefault(key, [])
    if reason not in entries:
        entries.append(reason)


def _iter_safe_files(root_dir: Path) -> List[Tuple[str, Path]]:
    results: List[Tuple[str, Path]] = []
    root_resolved = root_dir.resolve()
    stack: List[Path] = [root_resolved]
    while stack:
        current = stack.pop()
        for entry in sorted(current.iterdir()):
            if entry.name in kSkipDirNames:
                continue
            if entry.is_symlink():
                ensure_within_root(root_resolved, entry, label=entry.name)
            if entry.is_dir():
                stack.append(entry)
                continue
            if entry.is_file():
                resolved = ensure_within_root(root_resolved, entry, label=entry.name)
                relative = resolved.relative_to(root_resolved).as_posix()
                results.append((relative, resolved))
    results.sort(key=lambda pair: pair[0])
    return results


def _build_rule_indexes(
    graph: ModuleGraph,
) -> Tuple[
    Dict[str, List[str]],
    Dict[str, List[str]],
    Dict[str, List[str]],
    Dict[str, List[str]],
]:
    component_index: Dict[str, List[str]] = {}
    token_index: Dict[str, List[str]] = {}
    pass_index: Dict[str, List[str]] = {}
    ext_index: Dict[str, List[str]] = {}
    for module_name in sorted(graph.modules):
        node = graph.modules[module_name]
        for prefix in node.component_prefixes:
            component_index.setdefault(prefix, []).append(module_name)
        for token in node.script_tokens:
            token_index.setdefault(token, []).append(module_name)
        for pass_type in node.render_pass_types:
            pass_index.setdefault(pass_type, []).append(module_name)
        for extension in node.asset_extensions:
            ext_index.setdefault(extension.lower(), []).append(module_name)
    return component_index, token_index, pass_index, ext_index


def _extract_shader_and_asset_refs(
    raw_value: str,
    source_label: str,
    validate_paths: bool = True,
) -> Tuple[List[str], List[str]]:
    shader_refs: List[str] = []
    asset_refs: List[str] = []
    for match in kAssetPathPattern.finditer(raw_value):
        candidate = match.group(1)
        if validate_paths:
            normalized = normalize_relative_path(candidate, label=source_label)
        else:
            normalized = candidate.replace("\\", "/")
        if normalized.lower().endswith(kShaderPackageExtension):
            shader_refs.append(normalized)
        else:
            asset_refs.append(normalized)
    return shader_refs, asset_refs


def _scan_json_refs(
    data: object,
    relative_path: str,
    graph: ModuleGraph,
    component_index: Mapping[str, Sequence[str]],
    pass_index: Mapping[str, Sequence[str]],
    ext_index: Mapping[str, Sequence[str]],
    scan: ProjectScan,
    kind: str,
) -> None:
    if isinstance(data, dict):
        for key, value in sorted(data.items()):
            if key in ("startupScene", "renderPipeline", "surfaceShader", "shaderPkg", "shader", "material"):
                if isinstance(value, str) and value.strip():
                    normalized = normalize_relative_path(value, label=f"{relative_path}:{key}")
                    if normalized.lower().endswith(kShaderPackageExtension):
                        scan.discovered_shaders.add(normalized)
                        _record_trigger(scan.shader_triggers, normalized, f"{kind}:{relative_path}:{key}")
                    extension = PurePosixPath(normalized).suffix.lower()
                    for module_name in ext_index.get(extension, ()):
                        _record_trigger(scan.module_triggers, module_name, f"{kind}:{relative_path}:{key}:{normalized}")
                continue
            if key in ("shaders", "shaderPackages") and isinstance(value, list):
                for entry in value:
                    if isinstance(entry, str) and entry.strip():
                        normalized = normalize_relative_path(entry, label=f"{relative_path}:{key}")
                        scan.discovered_shaders.add(normalized)
                        _record_trigger(scan.shader_triggers, normalized, f"{kind}:{relative_path}:{key}")
                continue
            if key == "textures" and isinstance(value, dict):
                for tex_key, tex_value in sorted(value.items()):
                    if isinstance(tex_value, str) and tex_value.strip():
                        normalize_relative_path(tex_value, label=f"{relative_path}:textures.{tex_key}")
                continue
            if key in ("modules", "requiredModules") and isinstance(value, list):
                for module_name in value:
                    if isinstance(module_name, str) and module_name in graph.modules:
                        _record_trigger(scan.module_triggers, module_name, f"config:{relative_path}:{key}")
                continue
            if key == "stripModules" and isinstance(value, list):
                for module_name in value:
                    if isinstance(module_name, str):
                        scan.explicit_strip_modules.add(module_name)
                continue
            if key == "permissions" and isinstance(value, list):
                for perm_name in value:
                    if isinstance(perm_name, str) and perm_name.strip():
                        _record_trigger(scan.permission_triggers, perm_name.strip(), f"config:{relative_path}:permissions")
                continue
            if key in ("component", "type") and isinstance(value, str):
                for module_name in component_index.get(value, ()):
                    _record_trigger(scan.module_triggers, module_name, f"{kind}:{relative_path}:{key}:{value}")
                for module_name in pass_index.get(value, ()):
                    _record_trigger(scan.module_triggers, module_name, f"{kind}:{relative_path}:{key}:{value}")
                continue
            if key == "lightingModel" and isinstance(value, str):
                for module_name in component_index.get(value, ()):
                    _record_trigger(scan.module_triggers, module_name, f"{kind}:{relative_path}:lightingModel:{value}")
                continue
            if key == "components" and isinstance(value, dict):
                for comp_name in sorted(value):
                    for module_name in component_index.get(comp_name, ()):
                        _record_trigger(scan.module_triggers, module_name, f"{kind}:{relative_path}:component:{comp_name}")
            _scan_json_refs(
                value,
                relative_path,
                graph,
                component_index,
                pass_index,
                ext_index,
                scan,
                kind,
            )
    elif isinstance(data, list):
        for item in data:
            _scan_json_refs(
                item,
                relative_path,
                graph,
                component_index,
                pass_index,
                ext_index,
                scan,
                kind,
            )
    elif isinstance(data, str):
        shader_refs, asset_refs = _extract_shader_and_asset_refs(data, source_label=relative_path)
        for shader_ref in shader_refs:
            scan.discovered_shaders.add(shader_ref)
            _record_trigger(scan.shader_triggers, shader_ref, f"{kind}:{relative_path}:ref")
        for asset_ref in asset_refs:
            extension = PurePosixPath(asset_ref).suffix.lower()
            for module_name in ext_index.get(extension, ()):
                _record_trigger(scan.module_triggers, module_name, f"{kind}:{relative_path}:ref:{asset_ref}")


def _scan_rendergraph_file(
    relative_path: str,
    file_path: Path,
    graph: ModuleGraph,
    component_index: Mapping[str, Sequence[str]],
    pass_index: Mapping[str, Sequence[str]],
    ext_index: Mapping[str, Sequence[str]],
    scan: ProjectScan,
) -> None:
    data = json.loads(file_path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        return
    passes = data.get("passes")
    if not isinstance(passes, list):
        _scan_json_refs(data, relative_path, graph, component_index, pass_index, ext_index, scan, "rendergraph")
        return
    for pass_entry in passes:
        if not isinstance(pass_entry, dict):
            continue
        pass_id = str(pass_entry.get("id", ""))
        pass_type = str(pass_entry.get("type", ""))
        enabled = pass_entry.get("enabled", True)
        shader_pkg = pass_entry.get("shaderPkg")
        normalized_shader = ""
        if isinstance(shader_pkg, str) and shader_pkg.strip():
            normalized_shader = normalize_relative_path(
                shader_pkg, label=f"{relative_path}:pass:{pass_id or pass_type}"
            )
            scan.discovered_shaders.add(normalized_shader)
        if enabled is False:
            if normalized_shader:
                _record_trigger(
                    scan.disabled_pass_shaders,
                    normalized_shader,
                    f"disabled rendergraph pass {pass_id or pass_type} in {relative_path}",
                )
            continue
        if normalized_shader:
            _record_trigger(
                scan.shader_triggers,
                normalized_shader,
                f"rendergraph:{relative_path}:pass:{pass_id or pass_type}",
            )
        for module_name in pass_index.get(pass_type, ()):
            _record_trigger(
                scan.module_triggers,
                module_name,
                f"rendergraph:{relative_path}:pass:{pass_type}",
            )
        for key in ("shader", "material"):
            raw_ref = pass_entry.get(key)
            if isinstance(raw_ref, str) and raw_ref.strip():
                normalized_ref = normalize_relative_path(raw_ref, label=f"{relative_path}:{key}")
                if normalized_ref.lower().endswith(kShaderPackageExtension):
                    scan.discovered_shaders.add(normalized_ref)
                    _record_trigger(
                        scan.shader_triggers,
                        normalized_ref,
                        f"rendergraph:{relative_path}:pass:{pass_id or pass_type}:{key}",
                    )
        shaders_field = pass_entry.get("shaders")
        if isinstance(shaders_field, list):
            for entry in shaders_field:
                if isinstance(entry, str) and entry.strip():
                    normalized_ref = normalize_relative_path(entry, label=f"{relative_path}:shaders")
                    scan.discovered_shaders.add(normalized_ref)
                    _record_trigger(
                        scan.shader_triggers,
                        normalized_ref,
                        f"rendergraph:{relative_path}:pass:{pass_id or pass_type}:shaders",
                    )


def _scan_scene_or_prefab_file(
    relative_path: str,
    file_path: Path,
    graph: ModuleGraph,
    component_index: Mapping[str, Sequence[str]],
    pass_index: Mapping[str, Sequence[str]],
    ext_index: Mapping[str, Sequence[str]],
    scan: ProjectScan,
) -> None:
    text = file_path.read_text(encoding="utf-8", errors="replace")
    stripped = text.lstrip()
    if stripped.startswith("{") or (
        stripped.startswith("[") and not kIniEntityPattern.match(stripped)
    ):
        data = json.loads(text)
        _scan_json_refs(data, relative_path, graph, component_index, pass_index, ext_index, scan, "scene")
        return

    for line in text.splitlines():
        trimmed = line.strip()
        if not trimmed or trimmed.startswith(";"):
            continue
        if kIniEntityPattern.match(trimmed):
            continue
        field_match = kIniFieldPattern.match(trimmed)
        if field_match:
            component_name = field_match.group(1)
            field_name = field_match.group(2)
            for module_name in component_index.get(component_name, ()):
                _record_trigger(
                    scan.module_triggers,
                    module_name,
                    f"scene:{relative_path}:{component_name}.{field_name}",
                )
            for perm_name, tokens in kPermissionTokens.items():
                if component_name in tokens:
                    _record_trigger(
                        scan.permission_triggers,
                        perm_name,
                        f"scene:{relative_path}:{component_name}.{field_name}",
                    )
        for quote_match in kQuotedStringPattern.finditer(trimmed):
            quoted = quote_match.group(1) if quote_match.group(1) is not None else quote_match.group(2)
            shader_refs, asset_refs = _extract_shader_and_asset_refs(quoted, source_label=relative_path)
            for shader_ref in shader_refs:
                scan.discovered_shaders.add(shader_ref)
                _record_trigger(scan.shader_triggers, shader_ref, f"scene:{relative_path}:shader")
            for asset_ref in asset_refs:
                extension = PurePosixPath(asset_ref).suffix.lower()
                for module_name in ext_index.get(extension, ()):
                    _record_trigger(scan.module_triggers, module_name, f"scene:{relative_path}:asset:{asset_ref}")


def _strip_script_comments(text: str, suffix: str) -> str:
    if suffix in (".py",):
        return re.sub(r"#[^\n]*", "", text)
    if suffix in (".lua",):
        text = re.sub(r"--\[\[.*?\]\]", "", text, flags=re.DOTALL)
        return re.sub(r"--[^\n]*", "", text)
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", text)


def _scan_script_file(
    relative_path: str,
    file_path: Path,
    graph: ModuleGraph,
    token_index: Mapping[str, Sequence[str]],
    ext_index: Mapping[str, Sequence[str]],
    scan: ProjectScan,
) -> None:
    suffix = file_path.suffix.lower()
    raw_text = file_path.read_text(encoding="utf-8", errors="replace")
    cleaned = _strip_script_comments(raw_text, suffix)

    for ns_match in kUsingNamespacePattern.finditer(cleaned):
        ns_root = ns_match.group(1).split(".", 1)[0]
        if ns_root in graph.modules:
            _record_trigger(scan.module_triggers, ns_root, f"script:{relative_path}:using Lucia.{ns_root}")

    words = set(kWordTokenPattern.findall(cleaned))
    for word in sorted(words):
        for module_name in token_index.get(word, ()):
            _record_trigger(scan.module_triggers, module_name, f"script:{relative_path}:token:{word}")
        for perm_name, tokens in kPermissionTokens.items():
            if word in tokens:
                _record_trigger(scan.permission_triggers, perm_name, f"script:{relative_path}:token:{word}")

    for quote_match in kQuotedStringPattern.finditer(cleaned):
        quoted = quote_match.group(1) if quote_match.group(1) is not None else quote_match.group(2)
        shader_refs, asset_refs = _extract_shader_and_asset_refs(quoted, source_label=relative_path)
        for shader_ref in shader_refs:
            scan.discovered_shaders.add(shader_ref)
            _record_trigger(scan.shader_triggers, shader_ref, f"script:{relative_path}:shader")
        for asset_ref in asset_refs:
            extension = PurePosixPath(asset_ref).suffix.lower()
            for module_name in ext_index.get(extension, ()):
                _record_trigger(scan.module_triggers, module_name, f"script:{relative_path}:asset:{asset_ref}")


def scan_project(project_dir: Path, graph: ModuleGraph) -> ProjectScan:
    if not project_dir.is_dir():
        raise AutoTrimError(f"Project directory not found: {project_dir}")
    component_index, token_index, pass_index, ext_index = _build_rule_indexes(graph)
    scan = ProjectScan(
        module_triggers={},
        shader_triggers={},
        permission_triggers={},
        discovered_shaders=set(),
        disabled_pass_shaders={},
        explicit_strip_modules=set(),
        files_scanned=0,
    )

    for relative_path, file_path in _iter_safe_files(project_dir):
        scan.files_scanned += 1
        lower_name = file_path.name.lower()
        suffix = file_path.suffix.lower()

        if suffix == kShaderPackageExtension:
            normalized = normalize_relative_path(relative_path, label=relative_path)
            scan.discovered_shaders.add(normalized)
            continue

        for module_name in ext_index.get(suffix, ()):
            _record_trigger(scan.module_triggers, module_name, f"asset:{relative_path}")

        if lower_name in kConfigFilenames or suffix in kConfigExtensions:
            data = json.loads(file_path.read_text(encoding="utf-8"))
            _scan_json_refs(data, relative_path, graph, component_index, pass_index, ext_index, scan, "config")
        elif suffix in kRenderGraphExtensions:
            _scan_rendergraph_file(relative_path, file_path, graph, component_index, pass_index, ext_index, scan)
        elif suffix in kSceneExtensions:
            _scan_scene_or_prefab_file(relative_path, file_path, graph, component_index, pass_index, ext_index, scan)
        elif suffix in kMaterialExtensions:
            data = json.loads(file_path.read_text(encoding="utf-8"))
            _scan_json_refs(data, relative_path, graph, component_index, pass_index, ext_index, scan, "material")
        elif suffix in kScriptExtensions:
            _scan_script_file(relative_path, file_path, graph, token_index, ext_index, scan)

    return scan


def _collect_extra_shaders(shader_dir: Optional[Path]) -> Set[str]:
    if shader_dir is None:
        return set()
    if not shader_dir.is_dir():
        raise AutoTrimError(f"Engine shaders directory not found: {shader_dir}")
    discovered: Set[str] = set()
    for relative_path, _ in _iter_safe_files(shader_dir):
        if relative_path.lower().endswith(kShaderPackageExtension):
            discovered.add(normalize_relative_path(relative_path, label=relative_path))
    return discovered


def _resolve_required_modules(
    graph: ModuleGraph,
    target: str,
    scan: ProjectScan,
) -> Tuple[Dict[str, List[str]], List[str]]:
    direct_roots: Dict[str, List[str]] = {}
    for module_name in sorted(graph.modules):
        node = graph.modules[module_name]
        if node.core:
            _record_trigger(direct_roots, module_name, f"core:{target}")
        if target in node.always_for_targets:
            _record_trigger(direct_roots, module_name, f"target:{target}")
    for module_name in sorted(scan.module_triggers):
        if module_name not in graph.modules:
            continue
        for reason in sorted(scan.module_triggers[module_name]):
            _record_trigger(direct_roots, module_name, reason)

    why_kept: Dict[str, List[str]] = {}
    queue: deque[str] = deque()
    for module_name in sorted(direct_roots):
        root_reason = sorted(direct_roots[module_name])[0]
        why_kept[module_name] = [root_reason]
        queue.append(module_name)

    while queue:
        current = queue.popleft()
        current_chain = why_kept[current]
        for dep_name in sorted(graph.modules[current].depends_on):
            if dep_name in why_kept:
                continue
            why_kept[dep_name] = [*current_chain, f"module:{current}"]
            queue.append(dep_name)

    conflicts = sorted(name for name in scan.explicit_strip_modules if name in why_kept)
    return why_kept, conflicts


def analyze_project(
    project_dir: Path,
    graph: ModuleGraph,
    target: str,
    engine_shaders_dir: Optional[Path] = None,
) -> Dict[str, object]:
    if target not in kValidTargets:
        raise AutoTrimError(f"Unsupported target '{target}'. Expected one of: {', '.join(kValidTargets)}")

    scan = scan_project(project_dir, graph)
    why_kept_modules, strip_conflicts = _resolve_required_modules(graph, target, scan)
    required_modules = sorted(why_kept_modules)
    removable_modules = sorted(name for name in graph.modules if name not in why_kept_modules)

    extra_shaders = _collect_extra_shaders(engine_shaders_dir)
    all_shaders: Set[str] = set(graph.known_shaders) | scan.discovered_shaders | extra_shaders
    why_kept_shaders: Dict[str, List[str]] = {}

    for shader_name in sorted(scan.shader_triggers):
        all_shaders.add(shader_name)
        why_kept_shaders[shader_name] = [sorted(scan.shader_triggers[shader_name])[0]]

    for module_name in required_modules:
        for shader_name in graph.modules[module_name].shaders:
            all_shaders.add(shader_name)
            if shader_name not in why_kept_shaders:
                why_kept_shaders[shader_name] = [*why_kept_modules[module_name], f"module:{module_name}"]

    required_shaders = sorted(why_kept_shaders)
    removable_shaders = sorted(shader_name for shader_name in all_shaders if shader_name not in why_kept_shaders)

    why_kept_permissions: Dict[str, List[str]] = {}
    for perm_name in sorted(scan.permission_triggers):
        why_kept_permissions[perm_name] = [sorted(scan.permission_triggers[perm_name])[0]]
    for module_name in required_modules:
        for perm_name in graph.modules[module_name].permissions:
            if perm_name not in why_kept_permissions:
                why_kept_permissions[perm_name] = [*why_kept_modules[module_name], f"module:{module_name}"]

    target_permission_map = kPermissionNamesByTarget[target]
    permissions_entries = []
    for perm_name in sorted(why_kept_permissions):
        permissions_entries.append(
            {
                "capability": perm_name,
                "platform_name": target_permission_map.get(perm_name, perm_name),
                "why_kept": why_kept_permissions[perm_name],
            }
        )

    removable_module_entries = []
    for module_name in removable_modules:
        node = graph.modules[module_name]
        reason = "not referenced by project files or required modules"
        if module_name in scan.explicit_strip_modules:
            reason = "explicitly listed in stripModules and unreferenced"
        removable_module_entries.append(
            {
                "module": module_name,
                "cmake_option": node.cmake_option,
                "reason": reason,
            }
        )

    removable_shader_entries = []
    for shader_name in removable_shaders:
        disabled_reasons = scan.disabled_pass_shaders.get(shader_name)
        if disabled_reasons:
            reason = f"only referenced by {sorted(disabled_reasons)[0]}"
        else:
            reason = "not referenced by active project assets or required modules"
        removable_shader_entries.append(
            {
                "shader": shader_name,
                "reason": reason,
            }
        )

    cmake_options = {
        graph.modules[name].cmake_option: ("ON" if name in why_kept_modules else "OFF")
        for name in sorted(graph.modules)
    }

    return {
        "schema_version": 1,
        "target": target,
        "project": project_dir.resolve().as_posix(),
        "graph_source": graph.source,
        "files_scanned": scan.files_scanned,
        "required_modules": required_modules,
        "removable_modules": removable_module_entries,
        "required_shaders": required_shaders,
        "removable_shaders": removable_shader_entries,
        "permissions": permissions_entries,
        "why_kept": {
            "modules": {name: why_kept_modules[name] for name in required_modules},
            "shaders": {name: why_kept_shaders[name] for name in required_shaders},
            "permissions": {name: why_kept_permissions[name] for name in sorted(why_kept_permissions)},
        },
        "cmake_options": dict(sorted(cmake_options.items())),
        "strip_conflicts": strip_conflicts,
    }


def _cmake_escape(value: str) -> str:
    if any(ch in value for ch in (";", "\n", "\r", "\x00")):
        raise AutoTrimError(f"Unsafe character in CMake value: {value!r}")
    return value.replace("\\", "/").replace('"', '\\"')


def render_cmake_fragment(report: Mapping[str, object]) -> str:
    lines = [
        "# Generated by Tools/Build/auto_trim.py",
        f'set(GE_TRIM_TARGET "{_cmake_escape(str(report["target"]))}" CACHE STRING "Auto-trim target platform" FORCE)',
        "",
    ]
    cmake_options = report["cmake_options"]
    assert isinstance(cmake_options, dict)
    for option_name, option_value in sorted(cmake_options.items()):
        lines.append(
            f'option({_cmake_escape(option_name)} "Auto-trim module toggle" {option_value})'
        )
        lines.append(
            f'set({_cmake_escape(option_name)} {option_value} CACHE BOOL "Auto-trim module toggle" FORCE)'
        )

    lines.append("")
    for variable_name, items in (
        ("GE_TRIM_REQUIRED_MODULES", report["required_modules"]),
        ("GE_TRIM_STRIPPED_MODULES", [entry["module"] for entry in report["removable_modules"]]),
        ("GE_TRIM_REQUIRED_SHADERS", report["required_shaders"]),
        ("GE_TRIM_STRIPPED_SHADERS", [entry["shader"] for entry in report["removable_shaders"]]),
        ("GE_TRIM_PERMISSIONS", [entry["platform_name"] for entry in report["permissions"]]),
    ):
        assert isinstance(items, list)
        if not items:
            lines.append(f"set({variable_name} \"\")")
        else:
            quoted = " ".join(f'"{_cmake_escape(str(item))}"' for item in items)
            lines.append(f"set({variable_name} {quoted})")
    lines.append("")
    return "\n".join(lines)


def _read_cooked_manifest(cooked_dir: Path) -> Tuple[Optional[Path], Dict[str, object]]:
    for filename in kCookedManifestNames:
        candidate = cooked_dir / filename
        if candidate.is_file():
            ensure_within_root(cooked_dir, candidate, label=filename)
            data = json.loads(candidate.read_text(encoding="utf-8"))
            if not isinstance(data, dict):
                raise AutoTrimError(f"Cooked manifest must be a JSON object: {candidate}")
            return candidate, data
    return None, {}


def _shader_matches_cooked(expected_shader: str, cooked_shaders: Set[str]) -> bool:
    if expected_shader in cooked_shaders:
        return True
    if expected_shader.startswith("Assets/"):
        trimmed = expected_shader[len("Assets/"):]
        return trimmed in cooked_shaders
    return f"Assets/{expected_shader}" in cooked_shaders


def verify_cooked_bundle(
    cooked_dir: Path,
    report: Mapping[str, object],
    graph: ModuleGraph,
) -> Dict[str, object]:
    if not cooked_dir.is_dir():
        raise AutoTrimError(f"Cooked bundle directory not found: {cooked_dir}")

    required_modules = set(report["required_modules"])
    removable_modules = {entry["module"] for entry in report["removable_modules"]}
    required_shaders = {
        normalize_relative_path(item, label="required_shaders")
        for item in report["required_shaders"]
    }
    removable_shaders = {
        normalize_relative_path(entry["shader"], label="removable_shaders")
        for entry in report["removable_shaders"]
    }
    required_permissions = {
        entry["platform_name"] for entry in report["permissions"]
    }

    violations: List[Dict[str, str]] = []
    manifest_path, manifest_data = _read_cooked_manifest(cooked_dir)

    cooked_scan = scan_project(cooked_dir, graph)
    cooked_shader_files: Set[str] = set()
    for relative_path, _ in _iter_safe_files(cooked_dir):
        if relative_path.lower().endswith(kShaderPackageExtension):
            cooked_shader_files.add(normalize_relative_path(relative_path, label=relative_path))

    manifest_modules: Optional[Set[str]] = None
    if "modules" in manifest_data:
        raw_modules = manifest_data["modules"]
        if not isinstance(raw_modules, list) or not all(isinstance(item, str) for item in raw_modules):
            raise AutoTrimError("Cooked manifest field 'modules' must be a list of strings")
        manifest_modules = set(raw_modules)

    manifest_shaders: Optional[Set[str]] = None
    if "shaders" in manifest_data:
        raw_shaders = manifest_data["shaders"]
        if not isinstance(raw_shaders, list) or not all(isinstance(item, str) for item in raw_shaders):
            raise AutoTrimError("Cooked manifest field 'shaders' must be a list of strings")
        manifest_shaders = {
            normalize_relative_path(item, label="cooked_manifest.shaders")
            for item in raw_shaders
        }

    manifest_permissions: Optional[Set[str]] = None
    if "permissions" in manifest_data:
        raw_permissions = manifest_data["permissions"]
        if not isinstance(raw_permissions, list) or not all(isinstance(item, str) for item in raw_permissions):
            raise AutoTrimError("Cooked manifest field 'permissions' must be a list of strings")
        manifest_permissions = set(raw_permissions)

    if "references" in manifest_data:
        raw_refs = manifest_data["references"]
        if not isinstance(raw_refs, list) or not all(isinstance(item, str) for item in raw_refs):
            raise AutoTrimError("Cooked manifest field 'references' must be a list of strings")
        for ref_item in raw_refs:
            normalized_ref = normalize_relative_path(ref_item, label="cooked_manifest.references")
            if normalized_ref.lower().endswith(kShaderPackageExtension):
                if _shader_matches_cooked(normalized_ref, removable_shaders):
                    violations.append(
                        {
                            "kind": "stripped_shader_referenced",
                            "item": normalized_ref,
                            "detail": "cooked manifest references a stripped shader package",
                        }
                    )

    if manifest_modules is not None:
        for stripped_mod in sorted(manifest_modules & removable_modules):
            violations.append(
                {
                    "kind": "stripped_module_included",
                    "item": stripped_mod,
                    "detail": "cooked manifest includes a stripped module",
                }
            )
        for missing_mod in sorted(required_modules - manifest_modules):
            violations.append(
                {
                    "kind": "missing_required_module",
                    "item": missing_mod,
                    "detail": "cooked manifest omits a required module",
                }
            )

    for triggered_mod in sorted(cooked_scan.module_triggers):
        if triggered_mod in removable_modules:
            violations.append(
                {
                    "kind": "stripped_module_referenced",
                    "item": triggered_mod,
                    "detail": sorted(cooked_scan.module_triggers[triggered_mod])[0],
                }
            )

    present_shaders = set(cooked_shader_files)
    if manifest_shaders is not None:
        present_shaders |= manifest_shaders

    for stripped_shader in sorted(removable_shaders):
        if _shader_matches_cooked(stripped_shader, present_shaders):
            violations.append(
                {
                    "kind": "stripped_shader_included",
                    "item": stripped_shader,
                    "detail": "cooked bundle contains a stripped shader package",
                }
            )

    for ref_shader in sorted(cooked_scan.shader_triggers):
        if _shader_matches_cooked(ref_shader, removable_shaders):
            violations.append(
                {
                    "kind": "stripped_shader_referenced",
                    "item": ref_shader,
                    "detail": sorted(cooked_scan.shader_triggers[ref_shader])[0],
                }
            )
        elif not _shader_matches_cooked(ref_shader, required_shaders):
            violations.append(
                {
                    "kind": "untracked_shader_referenced",
                    "item": ref_shader,
                    "detail": sorted(cooked_scan.shader_triggers[ref_shader])[0],
                }
            )

    for required_shader in sorted(required_shaders):
        if not _shader_matches_cooked(required_shader, present_shaders):
            violations.append(
                {
                    "kind": "missing_required_shader",
                    "item": required_shader,
                    "detail": "cooked bundle omits a required shader package",
                }
            )

    if manifest_permissions is not None:
        for missing_perm in sorted(required_permissions - manifest_permissions):
            violations.append(
                {
                    "kind": "missing_required_permission",
                    "item": missing_perm,
                    "detail": "cooked manifest omits a required platform permission",
                }
            )

    violations.sort(key=lambda entry: (entry["kind"], entry["item"], entry["detail"]))
    return {
        "ok": len(violations) == 0,
        "cooked_dir": cooked_dir.resolve().as_posix(),
        "manifest": manifest_path.as_posix() if manifest_path else None,
        "violation_count": len(violations),
        "violations": violations,
    }


def _write_text_file(output_path: Path, content: str) -> None:
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text(content, encoding="utf-8")


def _format_summary(report: Mapping[str, object]) -> str:
    lines = [
        f"Target: {report['target']}",
        f"Files scanned: {report['files_scanned']}",
        f"Required modules ({len(report['required_modules'])}): {', '.join(report['required_modules'])}",
        f"Removable modules ({len(report['removable_modules'])})",
        f"Required shaders ({len(report['required_shaders'])})",
        f"Removable shaders ({len(report['removable_shaders'])})",
        f"Permissions ({len(report['permissions'])}): {', '.join(entry['platform_name'] for entry in report['permissions'])}",
    ]
    if report["strip_conflicts"]:
        lines.append(f"Strip conflicts: {', '.join(report['strip_conflicts'])}")
    return "\n".join(lines)


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Static auto-trim analyzer for Lucia Engine projects and cooked bundles."
    )
    parser.add_argument("--project", required=True, type=Path, help="Project directory to scan.")
    parser.add_argument(
        "--target",
        choices=kValidTargets,
        default="desktop",
        help="Target platform for core rules and permission mapping.",
    )
    parser.add_argument(
        "--engine-root",
        type=Path,
        default=None,
        help="Repository root containing Engine/Modules for CMake graph discovery.",
    )
    parser.add_argument(
        "--manifest",
        type=Path,
        default=None,
        help="Explicit JSON module manifest overriding CMake discovery.",
    )
    parser.add_argument(
        "--engine-shaders-dir",
        type=Path,
        default=None,
        help="Optional directory of available .shaderpkg files.",
    )
    parser.add_argument(
        "--emit-json",
        type=Path,
        default=None,
        help="Write the deterministic JSON trim report to this path.",
    )
    parser.add_argument(
        "--emit-cmake",
        type=Path,
        default=None,
        help="Write the deterministic CMake trim fragment to this path.",
    )
    parser.add_argument(
        "--verify-cooked",
        type=Path,
        default=None,
        help="Verify soundness of a cooked bundle directory against the trim report.",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Print the JSON report (or verification report) to stdout.",
    )
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    try:
        if args.manifest is not None:
            graph = load_manifest_graph(args.manifest)
        else:
            engine_root = args.engine_root or _infer_engine_root()
            if engine_root is None:
                raise AutoTrimError("Provide --manifest or --engine-root pointing to Engine/Modules.")
            graph = discover_cmake_graph(engine_root)

        report = analyze_project(
            project_dir=args.project,
            graph=graph,
            target=args.target,
            engine_shaders_dir=args.engine_shaders_dir,
        )

        if args.emit_json is not None:
            _write_text_file(args.emit_json, json.dumps(report, indent=2, sort_keys=True) + "\n")
        if args.emit_cmake is not None:
            _write_text_file(args.emit_cmake, render_cmake_fragment(report))

        if args.verify_cooked is not None:
            verification = verify_cooked_bundle(args.verify_cooked, report, graph)
            if args.json:
                print(json.dumps(verification, indent=2, sort_keys=True))
            elif verification["ok"]:
                print(f"Cooked bundle verification passed: {verification['cooked_dir']}")
            else:
                print(
                    f"Cooked bundle verification failed ({verification['violation_count']} violations):",
                    file=sys.stderr,
                )
                for violation in verification["violations"]:
                    print(
                        f"  [{violation['kind']}] {violation['item']}: {violation['detail']}",
                        file=sys.stderr,
                    )
            return 0 if verification["ok"] else 1

        if report["strip_conflicts"]:
            if args.json:
                print(json.dumps(report, indent=2, sort_keys=True))
            else:
                print(
                    f"Auto-trim strip conflicts: {', '.join(report['strip_conflicts'])}",
                    file=sys.stderr,
                )
            return 1

        if args.json:
            print(json.dumps(report, indent=2, sort_keys=True))
        elif args.emit_json is None and args.emit_cmake is None:
            print(_format_summary(report))
        return 0
    except (AutoTrimError, json.JSONDecodeError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
