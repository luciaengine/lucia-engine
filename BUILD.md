# Build Guide

How to build the editor from a fresh clone on **Windows** (primary), **macOS** and **Linux**, and the Player for **Steam Deck**. Third-party C/C++ dependencies come from vcpkg in manifest mode: the first configure bootstraps vcpkg into `dependencies/vcpkg/` and fills a per-user binary cache that every clone on the machine shares. You never run vcpkg by hand.

## Contents

- [Quick start](#quick-start)
  - [Windows (Visual Studio)](#windows-visual-studio)
  - [Windows (Ninja)](#windows-ninja)
  - [macOS](#macos)
  - [Linux](#linux)
- [Prerequisites](#prerequisites)
- [Platform notes](#platform-notes)
- [Steam Deck](#steam-deck)
- [Build configurations](#build-configurations)
- [Disk footprint](#disk-footprint)
- [Tests](#tests)
- [Standalone CLI (gameenginecli)](#standalone-cli-gameenginecli)
- [AddressSanitizer](#addresssanitizer)
- [Build options](#build-options)
- [vcpkg manifest features](#vcpkg-manifest-features)
- [Troubleshooting](#troubleshooting)

## Quick start

Install the [prerequisites](#prerequisites) first, then copy the block for your platform. The `Editor` target also builds `Player`, the standalone game runtime the editor exports games from, so no block has a separate Player step. `McpServer` builds the `mcp/` server that `node mcp/ge.mjs` and AI tools use to drive the editor; it exists only when Node.js (npm) was on PATH at configure, so skip that line without it. The same tool set is also a terminal command, built with the optional `GameEngineCli` target ([Standalone CLI](#standalone-cli-gameenginecli), [docs/MCP_SETUP.md](docs/MCP_SETUP.md)). On first launch the editor asks you to create or open a project: see [Your first project](docs/first-project.html).

The first configure compiles about 60 third-party libraries (tens of minutes) unless it can restore them from the binary cache; every configure after that takes about a minute. When a dependency version moves (a `git pull` that changes `vcpkg.json`, `cmake/VcpkgPin.cmake` or `cmake/ports/`, or a Visual Studio update), delete `build/<preset>` and reconfigure; the configure stops and says so when it detects this.

### Windows (Visual Studio)

Run in a **Developer Command Prompt for VS 2026** (or Developer PowerShell), which puts the CMake and Ninja that ship with Visual Studio on PATH; a plain shell finds `cmake` only if a standalone CMake 3.25 or newer is installed. `-j 12` runs twelve compile jobs in parallel; set it to your core count or lower.

The Developer Command Prompt opens inside the Visual Studio installation folder; move to where the clone should live before cloning. `C:\Dev` below is an example: any folder works whose path has no spaces and is outside `Program Files`.

```bat
rem C:\Dev is an example: any folder works whose path has no spaces and is outside Program Files
mkdir C:\Dev
cd /d C:\Dev
git clone https://github.com/Game-Crafters-Guild/OpenEngine.git
cd OpenEngine
cmake --preset vs2026-x64-local
cmake --build --preset vs2026-x64-local --config DebugFast --target Editor -j 12
cmake --build --preset vs2026-x64-local --target McpServer
build\vs2026-x64-local\bin\DebugFast\Apps\Editor\Editor.exe
```

To use the IDE, open `build\vs2026-x64-local\GameEngine.slnx` and set **Editor** as the startup project.

### Windows (Ninja)

Faster no-op and incremental builds than MSBuild; the compiler is the same. `cl.exe` must be on PATH, so run in an **x64 Native Tools Command Prompt for VS 2026**. The tree is separate from the Visual Studio one and can live beside it.

```bat
rem C:\Dev is an example: any folder works whose path has no spaces and is outside Program Files
mkdir C:\Dev
cd /d C:\Dev
git clone https://github.com/Game-Crafters-Guild/OpenEngine.git
cd OpenEngine
cmake --preset ninja-x64-local
cmake --build --preset ninja-x64-local --config DebugFast --target Editor -j 12
cmake --build --preset ninja-x64-local --target McpServer
build\ninja-x64-local\bin\DebugFast\Apps\Editor\Editor.exe
```

### macOS

The Ninja presets build **DebugFast** for command-line development. Install the [macOS prerequisites](#macos-1) first. The first configure bootstraps the pinned vcpkg checkout and restores or builds the dependencies; this can take tens of minutes with an empty cache. The `Editor` target also packages the Player template used when exporting games.

```bash
git clone https://github.com/luciaengine/lucia-engine.git
cd lucia-engine
cmake --preset macos-arm64-ninja
cmake --build --preset macos-arm64-ninja --target Editor -j 8
open build/macos-arm64-ninja/bin/DebugFast/Apps/Editor/Editor.app
```

On an Intel Mac, replace `macos-arm64-ninja` with `macos-x64-ninja` in both commands and the output path. Use native Arm64 tools on Apple Silicon and native x64 tools on Intel. Reduce `-j 8` if memory is limited.

For the Xcode IDE, use `cmake --preset macos-arm64-local`, then `cmake --build --preset macos-arm64-local --config DebugFast --target Editor -j 8`. Its bundle is `build/macos-arm64-local/bin/DebugFast/Apps/Editor/Editor.app`; the Intel preset is `macos-x64-local`.

With Node.js and npm installed before configure, the optional MCP server is built with `cmake --build --preset macos-arm64-ninja --target McpServer`.

#### macOS editor updates

Release builds can enable **Check for Updates…** in the Lucia Engine application menu. Configure with `-DGE_ENABLE_EDITOR_UPDATES=ON` and `-DGE_SPARKLE_FRAMEWORK=/path/to/Sparkle.framework`. For a test feed, override `GE_EDITOR_UPDATE_FEED_URL` and `GE_EDITOR_UPDATE_PUBLIC_KEY`. Use the framework from an official Sparkle 2.10.1 or newer distribution. The updater checks for releases in the background and asks before installing.

Publish a Developer ID-signed, notarized Editor bundle and keep its bundle ID and signing identity consistent across releases. Increase `VERSION` for each update so the next bundle has a higher `CFBundleVersion`. On the release-signing Mac, run `bin/generate_keys --account lucia-engine` from the Sparkle distribution. Use the public key it prints for `GE_EDITOR_UPDATE_PUBLIC_KEY` and keep the private key in the release signer’s Keychain. Run `bin/generate_appcast --account lucia-engine` on the release archive directory to sign the appcast and archive. Publish the appcast at a stable HTTPS URL and its archives at the HTTPS URLs listed in the feed. Verify with two staged versions using a test feed before updating the production feed. [Sparkle publishing guide](https://sparkle-project.org/documentation/publishing/)

For a hardened Editor release with C# scripting, set `GE_EDITOR_DOTNET_ROOT`
to a prepared .NET 10 runtime directory with `host/fxr` and
`shared/Microsoft.NETCore.App`. Include the .NET license and third-party
notices. The Editor uses this private runtime when present. Sign its native
binaries with the Editor's Developer ID before sealing the bundle, then sign
the Editor with `Apps/Editor/cmake/EditorCoreClr.entitlements` and hardened
runtime enabled. The entitlement permits CoreCLR's JIT with library validation
enabled.

### Linux

Use the prerequisites below, including a C++20 compiler, CMake 3.25 or newer, Ninja, and the .NET 10 SDK. Ninja sets the configuration at configure time.

```bash
git clone https://github.com/luciaengine/lucia-engine.git
cd lucia-engine
cmake --preset linux-x64-local -DCMAKE_BUILD_TYPE=DebugFast
cmake --build --preset linux-x64-local --target Editor -j 8
./build/linux-x64-local/bin/DebugFast/Apps/Editor/Editor
```

Run the `Editor` launcher rather than `Editor.bin` so the supported runtime defaults are applied. With Node.js and npm installed before configure, the optional MCP server is built with `cmake --build --preset linux-x64-local --target McpServer`.

## Prerequisites

The engine hosts .NET 10: the managed assemblies target `net10.0` and run on the newest installed 10.0 patch. Other .NET SDKs installed beside the .NET 10 SDK are fine (`dotnet --list-sdks`). An older SDK alone cannot build the managed assemblies (error `NETSDK1045`), and without any `dotnet` configure stops and names the fix.

### Windows

| Requirement | Notes | Where |
|---|---|---|
| **A clone path with no spaces, outside `Program Files`** (for example `C:\Dev\GameEngine`) | vcpkg builds about 60 third-party libraries inside the checkout; several of their build systems (meson, autotools) break on a space in the path, and `Program Files` is write-protected. A clone under `C:\Program Files\...\GameEngine` fails in the first configure while building harfbuzz (`ninja install`, error 1181). | — |
| **Visual Studio 2026** with the *Desktop development with C++* workload | Includes MSVC, **CMake 3.25 or newer**, **Ninja** and Git; nothing else to install for CMake. A standalone CMake 3.25+ and Ninja on PATH also work. Visual Studio 2022 also works: swap `vs2026-` for `vs2022-` in preset names. | [visualstudio.microsoft.com/downloads](https://visualstudio.microsoft.com/downloads/) |
| **.NET 10 SDK** | C# scripting host and managed assemblies. | `winget install Microsoft.DotNet.SDK.10` |
| **Vulkan-capable GPU driver** | Runtime requirement (Vulkan 1.3). | GPU vendor |
| **Microsoft GameInput runtime** | Runtime requirement for gamepads on Windows. Without it the editor and the Player run with gamepads off and log the fix. | `winget install Microsoft.GameInput` |
| **Vulkan SDK** *(recommended)* | Not needed to compile. Supplies the validation layers Debug builds enable, and `spirv-val`. | [vulkan.lunarg.com](https://vulkan.lunarg.com/) |
| **Node.js 20 or newer** *(optional)* | Builds the `McpServer` and `GameEngineCli` targets; without it configure omits both, and `node mcp/ge.mjs` and `publish_game.py build` cannot drive the editor. | [nodejs.org](https://nodejs.org/) |
| **Rust toolchain** | vcpkg builds the sculta port, the polyhedral modeling CLI and its MCP server, during configure; cargo must be on PATH. | [rustup.rs](https://rustup.rs/) |
| **Python 3.10 or newer** *(optional)* | Runs `Tools/Scripts/publish_game.py` and `build_deck.py`. Without it, `GamePublishingTests` is not registered. | [python.org](https://www.python.org/downloads/) |

### macOS

| Requirement | Notes | Where |
|---|---|---|
| **Xcode**, full install | The presets use ad-hoc signing; no developer account needed. | Mac App Store |
| **CMake 3.25 or newer**, **Ninja** and **pkg-config** | Used by the command-line presets; vcpkg needs `pkg-config` to build ports such as `clipper2`. | `brew install cmake ninja pkg-config` |
| **MoltenVK** | Required by the default Editor/Player bundle staging (`libMoltenVK.dylib`) for the Vulkan fallback, even though native Metal is selected by default. Homebrew's `molten-vk` is enough to build. The Vulkan SDK for macOS also includes MoltenVK and adds the validation layers; it is detected under `~/VulkanSDK/<version>/macOS`, or set `VULKAN_SDK` if it is elsewhere. | `brew install molten-vk`, or [Vulkan SDK](https://vulkan.lunarg.com/) |
| **Dependency build tools** | Used by vcpkg ports on a fresh build. | `brew install pkg-config autoconf autoconf-archive automake libtool` |
| **.NET 10 SDK** | C# scripting host and managed assemblies; the arm64 build on Apple Silicon. Not needed with `-DENABLE_SCRIPTING=OFF`. | `brew install --cask dotnet-sdk@10` (the unversioned `dotnet-sdk` cask is the newest major version), or [dotnet.microsoft.com](https://dotnet.microsoft.com/download/dotnet/10.0) |
| **Node.js 20 or newer** *(optional)* | Same use as on Windows. `GameEngineCli` needs the nodejs.org installer: Homebrew's `node` uses a shared libnode, which cannot build a single executable. With both installed, configure with `-DGE_NODE_EXECUTABLE=/usr/local/bin/node`. | [nodejs.org](https://nodejs.org/), or `brew install node` without `GameEngineCli` |
| **Rust toolchain** | vcpkg builds the sculta port, the polyhedral modeling CLI and its MCP server, during configure; cargo must be on PATH. | [rustup.rs](https://rustup.rs/), or `brew install rust` |
| **sccache** *(optional)* | Compiler cache for the `macos-arm64-ninja-sccache` preset: a fresh worktree reuses objects other trees compiled. Run `./Tools/Scripts/sccache-worktrees.sh` after `git worktree add`. | `brew install sccache` |
| **Python 3.10 or newer** | Required on `PATH` for Meson-based vcpkg ports when building dependencies from source. Also used by the macOS editor's Steam Deck export. The `python3` that ships with Xcode is 3.9, which is too old; use Homebrew Python. | `brew install python` |

Open Xcode once to finish installing its tools. `xcode-select -p` should point at the selected full Xcode installation. The Vulkan SDK is discovered under `~/VulkanSDK/<version>/macOS`; set `VULKAN_SDK` to that SDK directory if installed elsewhere.

Homebrew installs into `/opt/homebrew` on Apple Silicon; add `eval "$(/opt/homebrew/bin/brew shellenv)"` to `~/.zprofile` so new shells find its tools. To check:

```bash
xcode-select -p && cmake --version && ninja --version && pkg-config --version && dotnet --list-sdks
python3 --version
node --version    # optional
cargo --version
```

### Linux

| Requirement | Notes | Where |
|---|---|---|
| **C++20 toolchain** (recent GCC or Clang), **CMake 3.25 or newer**, **Ninja**, **pkg-config**, **Git** | | your distribution's packages |
| **Dependency build tools** | Required or recommended by [vcpkg](https://learn.microsoft.com/en-us/vcpkg/concepts/supported-hosts). | `sudo apt install build-essential cmake ninja-build pkg-config git curl zip unzip tar autoconf autoconf-archive automake libtool nasm` (nasm builds openh264, the Linux H.264 video encoder) |
| **Windowing packages** | X11 windowing and Vulkan surface headers. | `sudo apt install libxinerama-dev libxcursor-dev xorg-dev libglu1-mesa-dev libwayland-dev` |
| **Vulkan driver and tools** | Runtime requirement, plus the validation layers. | `sudo apt install mesa-vulkan-drivers vulkan-tools vulkan-validationlayers` |
| **.NET 10 SDK** | C# scripting host and managed assemblies. | [Linux installation guide](https://learn.microsoft.com/en-us/dotnet/core/install/linux) |
| **Node.js 20 or newer** *(optional)* | Same use as on Windows. | your distribution's `nodejs` package, or [nodejs.org](https://nodejs.org/) |
| **Rust toolchain** | vcpkg builds the sculta port, the polyhedral modeling CLI and its MCP server, during configure; cargo must be on PATH. | your distribution's `cargo` package, or [rustup.rs](https://rustup.rs/) |
| **Python 3.10 or newer** | Required on `PATH` for Meson-based vcpkg ports when building dependencies from source. Also runs the publishing scripts. | your distribution's `python3` package |

If a port needs another system package, the vcpkg configure error prints the install command. `vcpkg.json` builds the Vulkan loader with X11 and Wayland surface support; GLFW is built for X11, so a Wayland session needs XWayland. For a pure Wayland session, add the `wayland` feature to `glfw3` in `vcpkg.json` and install your distribution's Wayland development packages.

## Platform notes

On every platform (`cmake --list-presets` lists every configuration):

- After a `git pull` that touched `mcp/`, build `McpServer` again.
- Skip a heavy optional dependency through a [manifest feature](#vcpkg-manifest-features), for example FFmpeg: `-DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON -DVCPKG_MANIFEST_FEATURES="physics;nav;ui-extras;tests"`.
- On an offline machine, prime the binary cache by hand with `./Tools/Scripts/fetch-vcpkg-cache.ps1` (`.sh` on macOS and Linux). Online, the configure fetches the prebuilt archives itself when GitHub CLI is logged in; `GE_NO_CACHE_FETCH=1` turns that off.

The Apple Silicon desktop Editor bundles Editroom, Compositor, and offline OpenPencil by default. The first OpenPencil build needs network access to fetch the pinned sources and tools. Use `GE_OPENPENCIL_WEB_ROOT` to stage a prebuilt web app, or run `Tools/Scripts/build-openpencil-web.sh <output-directory>` with Bun 1.3.14 and Node.js 24 to prepare one for other supported desktop builds. The bundled tab can open and save designs offline.

Windows requires the Microsoft Edge WebView2 Runtime. Linux requires WebKitGTK 4.1 version 2.40 or newer and GTK 3 with X11 support. Install `libwebkit2gtk-4.1-dev` and `libgtk-3-dev` on Debian or Ubuntu to build the Linux Editor with the tab. Linux packages need the corresponding runtime libraries and an X11 or XWayland session.

### Windows

- `vs2026-x64-local` has no unity build, so an edit recompiles only the files it touched; `vs2026-x64-local-unity` compiles faster cold and slower per edit.
- Windows ARM64: `vs2026-arm64-local` (Visual Studio 2026 only).
- The Ninja tree emits `build/<preset>/compile_commands.json` for clangd and VS Code. `ninja-x64-sccache` adds sccache, and needs an external vcpkg checkout (`VCPKG_ROOT`) and `sccache` installed.

### macOS

- To open a project directly: `build/macos-arm64-ninja/bin/DebugFast/Apps/Editor/Editor.app/Contents/MacOS/Editor --project ~/GameProjects/MyGame`.
- IDE: `open build/macos-arm64-local/*.xcodeproj`, select the **Editor** scheme, press **⌘R**.
- The Ninja presets (`macos-arm64-ninja`, `macos-x64-ninja`) are faster for command-line iteration and emit `compile_commands.json`. If you delete the `.app` in a Ninja tree, configure again to regenerate its `Info.plist`.
- Every macOS build targets macOS 15.0, whichever SDK compiles it: the Editor and the Player run on macOS 15 or later. The engine sets it in the root `CMakeLists.txt` (`CMAKE_OSX_DEPLOYMENT_TARGET`; an existing build tree picks it up on its next configure) and the vcpkg ports in `cmake/triplets/arm64-osx.cmake` and `x64-osx.cmake`. A call to an API newer than macOS 15 needs an `@available` (Objective-C) or `__builtin_available` (C++) check and a fallback.
- `macos-arm64-ninja-sccache` adds sccache (`brew install sccache`). Run `./Tools/Scripts/sccache-worktrees.sh` after `git worktree add`: it restarts the sccache server with every worktree as a base directory, so a fresh worktree reuses the objects another one compiled. It turns sccache's direct mode off, because with base directories direct mode can return another branch's object.
- The Editor and Player builds stage MoltenVK by searching Homebrew first, then `VULKAN_SDK`, `~/VulkanSDK`, and vcpkg, and require the `MoltenVK_icd.json` manifest from the same install. To stage your own build, configure with `-DGE_MOLTENVK_SOURCE_LIB=<path>/libMoltenVK.dylib -DGE_MOLTENVK_SOURCE_ICD=<path>/MoltenVK_icd.json`.

### Linux

- Pass `RelWithDebInfo` or `Release` as `CMAKE_BUILD_TYPE` for an optimized build. `linux-x64-local-unity` compiles faster cold.
- From Windows without a Linux machine, `.\Tools\Scripts\run-linux-build.ps1` (Docker Desktop running) builds the `Editor` inside a container from `Tools/Docker/Dockerfile.linux-dev`, in `build-linux-docker`, with scripting off.

## Steam Deck

Linux x64, Player only (`BUILD_EDITOR=OFF`, `ENABLE_SCRIPTING=OFF`, `RelWithDebInfo`):

```bash
cmake --preset steamdeck-x64-local
cmake --build --preset player-steamdeck -j 8
# output: build/steamdeck-x64-local/bin/RelWithDebInfo/Apps/Player/
```

From a Mac, `./Tools/Scripts/build-steamdeck-docker.sh` produces the same build through Docker (`--unity` for a faster cold build) and packages a tarball to copy onto the Deck. To build with scripting on the Deck, add `-DENABLE_SCRIPTING=ON` with the .NET 10 SDK installed.

## C# gameplay on mobile

Open **Build** in the macOS Editor and select **Android** or **iOS**. Install the .NET 10 SDK for projects with C# gameplay. The first export needs NuGet access to restore the ARM64 NativeAOT runtime. The export can include C++ and C# in the same game. Packaged scripts run as native code, with hot reload available during development in the Editor.

## Build configurations

- **Debug**: `/Od /Zi /MDd /RTC1`, iterator debugging, every libc++ hardening check (debug mode; a failed check is logged before the abort), static analysis as warnings, Vulkan validation layers on. The slowest (10 to 30 fps in the editor is expected); use it when you want every check firing.
- **DebugFast**: the default and the daily configuration. Same source-level debugging as Debug without the debug CRT (`/MD`, no `/RTC1`, no static analysis), validation layers off by default, asserts and standard-library precondition checks live (an out-of-range `operator[]` stops the process; libc++ runs its fast checks, which trap without a message), compiler warnings treated as errors by default on MSVC, GCC and Clang (including AppleClang).
- **RelWithDebInfo**: `/O2` with symbols, asserts compiled out. For performance checks with usable crash stacks.
- **Release**: optimized; the shipping configuration, and the only one a performance number comes from, on both arms of a comparison: `/Od` changes which side of a frame is the bottleneck, so a Debug delta can have the wrong sign.

Choosing one:

- Visual Studio, Xcode and Ninja Multi-Config trees list DebugFast first, so the IDE opens on it and `cmake --build --preset <preset>` builds it. Pass `--config Debug`, `--config Release` or another configuration to build that one instead.
- A build that names neither a preset nor `--config` (`cmake --build build/<preset>`) builds Debug in a Visual Studio tree: CMake picks Debug there, not the project.
- Single-configuration trees (Ninja: Linux, `macos-arm64-ninja`, `macos-x64-ninja`) fix the configuration at configure time: DebugFast unless `-DCMAKE_BUILD_TYPE=Debug`, `Release` or another one is passed.
- `vs2026-x64-local-asan` and `macos-arm64-local-asan` build Debug, the configuration AddressSanitizer instruments. `macos-arm64-local-tsan` builds Debug, the configuration ThreadSanitizer instruments. `wasm-debug` builds Debug, `wasm-release` Release and the `steamdeck` presets RelWithDebInfo.

`GE_VK_VALIDATION=1` forces the Vulkan validation layers on in any configuration, `GE_VK_NO_VALIDATION=1` forces them off, and `GE_VK_VALIDATION_VERBOSE=1` turns on the verbose messenger.

## Disk footprint

Plan for about 20 GB free before a first Editor build on Windows or macOS, and about 35 GB on macOS if you also build every test target.

| Windows x64, fresh clone and DebugFast Editor build | Size |
|---|---|
| Clone | ~0.9 GB |
| `dependencies/vcpkg` after configure | ~1.3 GB |
| `build/<preset>/vcpkg_installed` | ~2.9 GB |
| Per-user binary cache | ~0.6 GB |
| `build/<preset>` after the Editor build | ~10.7 GB |

| macOS arm64 | Size |
|---|---|
| `build/macos-arm64-local` after a Debug Editor build, no tests | ~13 GB |
| A Ninja Debug unity tree after the Editor, the Player and every test target | ~28 GB |

- Each additional configuration adds its own objects and staged runtime, about 6-9 GB on Windows. Build only the one you use.
- Test targets add the most: build only the suites you run.
- `git clone --filter=blob:none <url>` halves the clone; history is fetched on demand.
- Safe to delete at any time: `build/<preset>/` (third-party libraries come back from the binary cache), the per-user vcpkg downloads folder (`%LOCALAPPDATA%\vcpkg\downloads`), and `dependencies/vcpkg/downloads/`.

## Tests

Tests are off by default. Configure with `-DBUILD_TESTING=ON`, build the test targets you need, and run each test executable directly: one process runs the whole suite. Executables land in `bin/<Config>/Tests/` and run from the build tree.

Windows:

```bat
cmake --preset vs2026-x64-local -DBUILD_TESTING=ON
cmake --build --preset vs2026-x64-local --config DebugFast --target ECSCoreTests -j 12
build\vs2026-x64-local\bin\DebugFast\Tests\ECSCoreTests.exe
build\vs2026-x64-local\bin\DebugFast\Tests\ECSCoreTests.exe --gtest_filter="ECSCoreTest.*"
```

macOS (the Xcode presets need `PRE_TEST` discovery: Xcode signs a test executable only after its post-build steps, and macOS kills an unsigned one, which fails the build with `Subprocess killed`; the Ninja presets do not need it):

```bash
cmake --preset macos-arm64-local -DBUILD_TESTING=ON -DCMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE=PRE_TEST
cmake --build --preset macos-arm64-local --config Debug --target ECSCoreTests
build/macos-arm64-local/bin/Debug/Tests/ECSCoreTests
```

Linux:

```bash
cmake --preset linux-x64-local -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build --preset linux-x64-local --target ECSCoreTests
./build/linux-x64-local/bin/Debug/Tests/ECSCoreTests
```

On a machine with OBS Studio installed, set `DISABLE_VULKAN_OBS_CAPTURE=1` before you run a GPU suite directly, so that OBS's Vulkan layer stays out of the test process; ctest sets it for every test it runs.

On Windows, a test process that ends on a fault that no handler takes writes `[CRASH]` lines to stderr: the fault, the thread, and the frames as module and offset, then again with symbol names. It also writes a minidump, `<executable>-<process id>.dmp`, to the folder that `GE_TEST_CRASH_DUMP_DIR` names, or else to TEMP. A dump holds the thread stacks and the memory they point to, in every configuration; it is some tens of megabytes (about 10 to 60 MB), and nothing removes it. A thread whose stack is used up gets its frames and no dump. The test framework reports a fault inside a test body on the main thread as a failed test instead. Every test executable that links Logger, directly or through a module, gets the report; one that does not link the Logger library (some data and math suites, child programs of tests, and `LoggerModuleLifetimeTests`, which builds its own copy of Logger) does not.

Through ctest: `ctest --test-dir build/<preset> -C <Config> -R "^ECSCoreTest\." --output-on-failure`. Some suites register under their executable's name and others register each test case (`ECSCoreTest.SomeCase`), so `ctest --test-dir build/<preset> -C <Config> -N -R <pattern>` first lists what a filter matches; a filter that lists nothing runs nothing.

**Which suites to run.** The suites that compile or exercise the code you changed. The full suite set is not a per-pull-request gate: it runs as the pre-release validation and as one batched run on main each day. Test targets are declared in the `CMakeLists.txt` beside their sources (`Engine/Modules/<Module>/Tests/`, `Tests/`, `Engine/Tests/`, `Apps/Editor/Tests/`). `git grep -l <TypeOrFunction> -- Tests Engine/Tests "Engine/Modules/*/Tests" Apps/Editor/Tests` lists the test sources that use what you changed; the `CMakeLists.txt` in the same folder names their target. Name the suites you ran, and their results, in the pull request.

## Standalone CLI (gameenginecli)

The editor's tool surface as a native executable: every MCP tool is a command, with no Node.js needed at run time. Node.js is needed to build it. Each platform builds its own.

```bat
cmake --build --preset vs2026-x64-local --config DebugFast --target GameEngineCli
build\vs2026-x64-local\bin\DebugFast\gameenginecli.exe list
build\vs2026-x64-local\bin\DebugFast\gameenginecli.exe get_editor_state
build\vs2026-x64-local\bin\DebugFast\gameenginecli.exe get_log --count 50 --min-level warning
```

Usage, argument shapes and exit codes: [docs/MCP_SETUP.md](docs/MCP_SETUP.md).

## AddressSanitizer

For memory bugs (use-after-free, heap corruption, shutdown-order crashes), a separate tree with `/fsanitize=address` on the **Debug** configuration; tests are on in this preset and the ASan runtime DLLs are staged beside the executables:

```bat
cmake --preset vs2026-x64-local-asan
cmake --build --preset vs2026-x64-local-asan --config Debug --target <Target> -j 12
```

On macOS, a separate Ninja tree with `-fsanitize=address` on the **Debug** configuration; tests are on in this preset:

```bash
cmake --preset macos-arm64-local-asan
cmake --build --preset macos-arm64-local-asan --target <Target> -j 12
./build/macos-arm64-local-asan/bin/Debug/Tests/<Suite>
```

The preset uses the `arm64-osx-asan` triplet (`cmake/triplets/arm64-osx-asan.cmake`), which compiles every vcpkg port with AddressSanitizer, so the first configure builds all ports. The ports must be instrumented: dyld binds a weak template instantiation such as `std::vector` code to the copy in the executable, and an uninstrumented copy from a static library gives false container-overflow reports in engine code.

Run the test executables from `build/<preset>/bin/Debug/Tests/` as usual; a sanitizer report goes to stderr and fails the run. In a sanitizer tree, ctest lists the tests of each executable when ctest starts, not when the build links the executable. A Visual Studio sanitizer tree needs `ctest -C Debug` to read that list. In an AddressSanitizer tree built with clang or gcc, test executables start with `detect_container_overflow=0:allocator_may_return_null=1` (`Tests/AddressSanitizerOptions.cpp`). The MSVC build turns the container marks off at compile time instead. A test that asks for more memory than the process holds expects `std::bad_alloc`. A value in `ASAN_OPTIONS` overrides both options.

## ThreadSanitizer

For data races on macOS, a separate Ninja tree with `-fsanitize=thread` on the **Debug** configuration; tests are on in this preset:

```bash
cmake --preset macos-arm64-local-tsan
cmake --build --preset macos-arm64-local-tsan --target <Target> -j 12
```

Run one suite from the build directory. The runtime options and the suppressions for the system libraries are compiled into each test executable (`Tests/ThreadSanitizerOptions.cpp`).

On macOS a ThreadSanitizer tree builds without the WebGPU backend (`RENDERING_BUILD_WEBGPU` OFF). With ThreadSanitizer, wgpu-native adds a fourth personality routine to libEngine, and the Apple linker cannot encode more than three in the compact unwind table. So a macOS ThreadSanitizer tree does not check the WebGPU backend's code for races.

## Build options

| Option | Default | Effect |
|---|---|---|
| `BUILD_TESTING` | OFF | Test targets and ctest registration |
| `BUILD_EDITOR` | ON | Editor application target |
| `BUILD_EXAMPLES` | OFF | Standalone demos (`Examples/`, UI module examples) |
| `BUILD_TOOLS` | OFF | Developer tools |
| `BUILD_BENCHMARKS` | OFF | Benchmark executables |
| `ENABLE_SCRIPTING` | ON | CoreCLR hosting and C# integration |
| `PLAYER_MOVIE_RECORDER` | OFF | `--write-movie` capture and encode in the Player |
| `ENABLE_ASAN` | OFF | AddressSanitizer (Debug configuration) |
| `ENABLE_TSAN` | OFF | ThreadSanitizer (Debug configuration; clang or gcc, not with `ENABLE_ASAN`; on macOS it sets `RENDERING_BUILD_WEBGPU` OFF) |
| `RENDERING_ENABLE_GPU_CULLING` | OFF | GPU culling examples and tests |

Example: `cmake --preset vs2026-x64-local -DBUILD_TESTING=ON -DBUILD_EXAMPLES=ON`. `cmake --fresh` resets cached variables, so pass your `-D` options again.

## vcpkg manifest features

The heavier optional dependencies are manifest features, all on by default except `docs`:

| Feature | Ports | Without it |
|---|---|---|
| `video` | `ffmpeg` | `VideoPlayerNull`; FFmpeg is the heaviest port (~8 min cold) |
| `physics` | `joltphysics` | Physics compiles as a stub backend |
| `nav` | `recastnavigation` | Pathfinding compiles as a stub backend |
| `ui-extras` | `lexbor`, `thorvg` | No HTML parsing or SVG rasterization; degrades gracefully |
| `tests` | `gtest`, `benchmark` | Pair with `BUILD_TESTING` / `BUILD_BENCHMARKS` |
| `editor-workspaces` | Editroom and Compositor hosts (Apple Silicon) | Omit the native media hosts and the default OpenPencil web build |
| `docs` | `graphviz` | Off by default |

Set `VCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON` to skip the defaults. List the features to keep in `VCPKG_MANIFEST_FEATURES`.

## Troubleshooting

- **`cmake` is not recognized** (Windows): the shell is not a Visual Studio developer environment. Open the Developer Command Prompt for VS 2026, or install a standalone CMake.
- **Ninja: `cl` not found**: open the *x64 Native Tools Command Prompt for VS 2026*, or run `vcvars64.bat` first.
- **`McpServer` or `GameEngineCli` target not found**: npm was not on PATH at configure. Install Node.js 20 or newer and configure again.
- **"Target not found"** for a test or example: the option gating it is off; configure again with `-DBUILD_TESTING=ON`, `-DBUILD_EXAMPLES=ON` and so on.
- **Configure stops because dependencies moved, or a link fails with `LNK1104: cannot open ...lib`** after a pull: a dependency version moved; see the note in [Quick start](#quick-start).
- **Export in a configuration of the other CRT flavor fails with "the vcpkg installed tree has no ... runtime DLLs"**: a Debug export from a release-CRT editor (or the reverse) takes that flavor's runtime DLLs from the engine build's vcpkg tree, which an editor outside its build tree cannot find. Run it from `build/<preset>/bin/<Config>/`, set `build.vcpkgInstalledDir` in the project's `.Editor/ProjectSettings.json` to that tree's `vcpkg_installed` folder, or export in a configuration of the editor's own flavor.
- **`C1083: Cannot open compiler generated file: ''`**: the clone sits too deep and object paths overflow Windows' 260-character limit. Clone near a drive root (for example `C:\Dev\OpenEngine`).
- **Editor misbehaves after a build**: a build overwrites the staged runtime in place; restart any editor that was running from that build directory.
- **Example window opens then closes**: run it from `build/<preset>/bin/<Config>/Demos`; shaders resolve relative to the working directory.
- **`Failed to create window surface! Error: -7`**: the Vulkan instance has no window-surface extension. On macOS, install the Vulkan SDK and configure again (set `VULKAN_SDK` if it is not under `~/VulkanSDK/<version>`). On Linux, install the windowing packages from *Prerequisites*; for a pure Wayland session see the note there.
- **macOS: `[PipeTransport] Socket path too long` or `Timeout waiting for CompileServerHost`**: the C# compile server's socket path is too long for macOS. Before launching the editor: `export GE_PIPE_PATH=/tmp/gameengine-compile-server`.
