<p align="center">
  <img src="Apps/Editor/Icon/AppIcon.png" width="128" alt="Lucia Engine flame logo">
</p>

# Lucia Engine

[![Release](https://img.shields.io/github/v/release/luciaengine/lucia-engine?include_prereleases&label=Release&color=7B5CD6)](https://github.com/luciaengine/lucia-engine/releases)
[![License](https://img.shields.io/github/license/luciaengine/lucia-engine?color=007ACC)](LICENSE)
[![Weekly Release](https://img.shields.io/github/actions/workflow/status/luciaengine/lucia-engine/weekly-release.yml?label=Weekly%20Release)](https://github.com/luciaengine/lucia-engine/actions/workflows/weekly-release.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![.NET 10](https://img.shields.io/badge/.NET-10-512BD4?logo=dotnet&logoColor=white)
![Vulkan | Metal](https://img.shields.io/badge/Vulkan%20%7C%20Metal-GPU%20Driven-AC162C?logo=vulkan&logoColor=white)

**Website:** [luciaengine.com](https://luciaengine.com/)

Lucia Engine is an open-source game engine sharing its foundations with [Open Engine](https://github.com/Game-Crafters-Guild/OpenEngine).

Written in C++20, it combines hot-reloadable C# scripting, an archetype ECS, and an editor whose UI is built from XML and CSS.

**Platforms:** Windows x64 and ARM64 (primary), macOS on Apple Silicon and Intel (native Metal, with a MoltenVK fallback), Linux, Steam Deck.

![Lucia Engine editor preview](docs/images/lucia-engine-editor.webp)

![Lucia Editor showing sunlight and fog over a rocky creek in the Nordic Forest scene](docs/images/lucia-engine-editor-nordic-forest.webp)

## Editor

Build scenes in the Scene View, organize entities in the Hierarchy, edit components in the Inspector, and test your game in the Game View. The editor supports multiple windows and saves [dockable panel layouts](docs/editor/panel-layouts.mdx) per project. Editor UI uses XML and CSS with live reload, and games can use the same UI runtime for flexbox layout and GPU text rendering.

- **Animation** has a dockable [Animation window](docs/editor/animation-window.mdx) with a timeline, Dope Sheet, and curve editor for keyframes and clips.
- **Lighting** previews [game camera exposure](docs/rendering/exposure.mdx#the-scene-views-exposure) in the Scene View by default. Edit [day-cycle profiles](docs/rendering/day-cycle-profiles.mdx), including the camera exposure curve. Startup and template scenes include authored [bloom](docs/Bloom.html) settings. The Bloom Effect has a separate depth veil opacity control.
- **Localization** has a dockable [Localization panel](docs/localization.html) for editing string catalogs and importing or exporting PO files.
- **Media authoring** on Apple Silicon includes [Editroom and Compositor](Packages/media-workspaces/README.md) in the default Editor build.

## Highlights

- **Renderer**: native Metal and Vulkan backends with GPU-driven rendering: a render graph with automatic barriers and resource aliasing, clustered Forward+ lighting, cascaded shadow maps, schema-driven materials with composed shader variants, physical light units with an HDR pipeline, instanced draw batching, camera-relative rendering for planet-scale coordinates, reverse-Z depth.
- **ECS**: archetype-based with chunked SoA storage: cache-coherent iteration, chunk-level change tracking, parallel queries, deferred commands, generational handles.
- **C# scripting**: CoreCLR (.NET 10) embedded in the engine. Save a script and it recompiles through a resident Roslyn compile server and hot-swaps into the running process, with no restart. Gameplay APIs cover `Audio`, `Assets`, `DebugDraw`, `Localization`, `Physics` queries/forces, `Input` rumble/touch, `GameCamera` raycasting/projection, `Navigation`, and dynamic UI trees.
- **Assets**: GUID-based identity, parsers for glTF, KTX, audio, scenes, materials and animations, dependency-graph hot reload, async priority streaming.
- **World systems**: Jolt, Box3D, and Box2D physics backends, Recast/Detour navigation, GPU-adaptive CBT terrain for large worlds, skeletal animation with humanoid retargeting.
- **AI-assisted development**: a bundled MCP server lets AI agents drive the running editor: query scenes and ECS state, read logs, take screenshots, inspect the render graph, trigger GPU captures, run tests. See [docs/MCP_SETUP.md](docs/MCP_SETUP.md).

## Platform support

| Platform | Deliverables | Graphics backend | Build preset / workflow |
| --- | --- | --- | --- |
| Windows x64 | Editor and Player | Vulkan (primary) | Weekly release, `vs2026-x64-local` |
| macOS (Apple Silicon and Intel) | Editor and Player | Native Metal, Vulkan via MoltenVK | Weekly release, `macos-arm64-ninja` / `macos-x64-ninja` |
| Linux x64 | Editor and Player | Vulkan (X11 / XWayland) | Weekly release, `linux-x64-local` |
| Steam Deck / SteamOS | Player (Steam Runtime 4) | Vulkan | Weekly release, `Tools/Scripts/build-steamdeck-docker.sh` |
| Android (`arm64-v8a`) | Player (`.apk` / `.aab`, C++ and C# NativeAOT) | Vulkan | Editor Build panel (`Tools/Mobile/build_player.py`, NDK r29+) |
| iOS (`arm64`) | Player (`.app` / `.ipa`, C++ and C# NativeAOT) | Native Metal | Editor Build panel on macOS (`Tools/Mobile/build_player.py`, Xcode) |
| Web | Managed Web Editor and WebAssembly Player | WebGPU | `wasm-release` |

## Build

### macOS (Apple Silicon)

Install full Xcode and finish its first-launch setup, then install the [.NET 10 SDK](https://dotnet.microsoft.com/en-us/download/dotnet/10.0) for macOS Arm64. With [Homebrew](https://brew.sh/) available:

```bash
brew install cmake ninja pkg-config autoconf autoconf-archive automake libtool molten-vk
git clone https://github.com/luciaengine/lucia-engine.git
cd lucia-engine
cmake --preset macos-arm64-ninja
cmake --build --preset macos-arm64-ninja --target Editor -j 8
open build/macos-arm64-ninja/bin/DebugFast/Apps/Editor/Editor.app
```

On an Intel Mac, use `macos-x64-ninja` in both commands and the output path, and install the macOS x64 .NET SDK. These presets build **DebugFast**. Native Metal is selected by default; MoltenVK is also required by the default app-bundle staging for the Vulkan fallback. An installed [Vulkan SDK](https://vulkan.lunarg.com/) can supply MoltenVK instead of Homebrew. See [macOS setup](BUILD.md#macos) for prerequisites and the optional Xcode workflow.

Install [sccache](https://github.com/mozilla/sccache) too (`brew install sccache`) if you build more than one tree, for example several `git worktree` checkouts: configure with `macos-arm64-ninja-sccache` instead of `macos-arm64-ninja`, and a fresh tree reuses the objects another tree already compiled. See [macOS platform notes](BUILD.md#macos-2).

### Windows

Prerequisites on Windows: Visual Studio 2026 with the *Desktop development with C++* workload (includes CMake, Ninja and Git), the .NET 10 SDK and a Vulkan-capable GPU driver.

```bat
cd /path/to/lucia-engine
cmake --preset vs2026-x64-local
cmake --build --preset vs2026-x64-local --config DebugFast --target Editor -j 12
build\vs2026-x64-local\bin\DebugFast\Apps\Editor\Editor.exe
```

### Linux (x64)

Install the [.NET 10 SDK for your distribution](https://learn.microsoft.com/en-us/dotnet/core/install/linux). Use a C++20 compiler, CMake 3.25 or newer, and Ninja. On Ubuntu 24.04 or newer, install the native build and windowing dependencies:

```bash
sudo apt update
sudo apt install build-essential cmake ninja-build pkg-config git curl zip unzip tar \
  autoconf autoconf-archive automake libtool \
  libxinerama-dev libxcursor-dev xorg-dev libglu1-mesa-dev libwayland-dev
```

Install a Vulkan-capable driver for your GPU. For Intel or AMD GPUs on Ubuntu, use `sudo apt install mesa-vulkan-drivers vulkan-tools`. NVIDIA GPUs need a compatible NVIDIA driver. The default windowing backend uses X11, so a Wayland desktop needs XWayland.

```bash
git clone https://github.com/luciaengine/lucia-engine.git
cd lucia-engine
cmake --preset linux-x64-local -DCMAKE_BUILD_TYPE=DebugFast
cmake --build --preset linux-x64-local --target Editor -j 8
./build/linux-x64-local/bin/DebugFast/Apps/Editor/Editor
```

Run the `Editor` launcher shown above. It starts the native executable with the supported runtime defaults. Other distributions can use the equivalent packages listed in [Linux setup](BUILD.md#linux).

The first configure bootstraps vcpkg and builds the third-party dependencies once (expect tens of minutes); every build after that is incremental. macOS and Linux build the same Editor through their own presets (`macos-arm64-ninja`, `linux-x64-local`); platform prerequisites, the Ninja fast build, Steam Deck, tests and troubleshooting are in [BUILD.md](BUILD.md). With the editor running, [Your first project](docs/first-project.html) creates a project, saves a scene and exports a game.

## Repository layout

```
Engine/               Core engine library
  Modules/            Subsystem libraries: Rendering, ECS, Physics, UI, AssetDatabase, JobSystem, ...
Apps/Editor/          The editor application (C++ with C# integration)
Apps/Player/          Standalone game player
Managed/              C# side: CoreBridge, HotReload, Scripting.ABI, CompileServerHost, ...
Examples/             Standalone demo applications
Tests/                Integration tests (module unit tests live next to each module)
mcp/                  MCP server for AI agent and editor integration
docs/                 Documentation (start at docs/index.html)
Tools/                Developer tools and scripts
dependencies/         Auto-provisioned vcpkg checkout (gitignored)
build/                Build trees, one per preset (gitignored)
```

## Contributing

APIs and file formats may change between releases.

The engine is yours as much as ours: open issues, send pull requests, and help shape it. [CONTRIBUTING.md](CONTRIBUTING.md) and [CodingStyle.md](CodingStyle.md) say how. See our [Code of Conduct](CODE_OF_CONDUCT.md), [Security Policy](SECURITY.md), and [Changelog](CHANGELOG.md).

Join us on Discord: https://discord.gg/rEKf7nUgM4

## A note on AI

AI tools were used in the development of Lucia Engine and of Open Engine, the base it shares. Every change draws on its developers' experience and passes human review before it lands, and the same review stands at the door for contributions. Pull requests are judged on design, correctness and evidence.

The team welcomes the responsible use of AI. The engine ships with built-in MCP tools and integrations to enable agentic workflows driven by human creativity and design.

## License

Lucia Engine is available under the [MIT License](LICENSE). See [third-party notices](THIRD_PARTY_NOTICES.md) for the Open Engine attribution and its preserved license notice. The people behind the engine are named in [AUTHORS.md](AUTHORS.md). Third-party code keeps its own license, stated next to it: the libraries under `Engine/Source/ThirdParty/` and `ThirdParty/`, the benchmark sources under `Tools/Benchmarks/ECS/third_party/`, and the dependencies installed through vcpkg.

## Tests

Tests are Google Test executables, one per module; [BUILD.md](BUILD.md) lists how to build and run them. Two package-manager tests clone a live git repository and are skipped unless `GE_GIT_E2E=1` is set: `PackageGitResolution.LiveEndToEndAgainstGameEnginePackagesRepo` and `PackageManagementLive.AddRepinCheckAgainstGameEnginePackagesRepo`.
