---
paths:
  - "vcpkg.json"
  - "vcpkg-configuration.json"
  - "cmake/ports/**"
  - "cmake/macos-ports/**"
  - "cmake/ios-ports/**"
  - "Managed/**/*.csproj"
  - "**/package.json"
  - "**/package-lock.json"
  - "Tools/Scripts/build-openpencil-web.sh"
  - "Tools/Scripts/openpencil-*.patch"
---

# Dependencies and upstream patch updates

- **Always favor upgrading over holding back.** Upgrade vcpkg ports and overlays, NuGet/Roslyn packages, npm packages, and bundled upstream workspaces/tools to the latest compatible upstream release, and fix integration or API breaks in Lucia rather than pinning to an older version. Hold back a package only for a hard blocker (MIT license incompatibility, an unavailable toolchain/SDK major version, or an upstream regression with no clean workaround), and document the concrete blocker.
- **Preserve all custom Lucia changes when rebasing patches or overlay ports.**
  - Never drop custom Lucia behavior, hosted guards (`#if LUCIA_HOSTED`), preference/suite isolation, UI/input hooks, performance optimizations, or regression tests.
  - Drop or narrow a patch hunk only after inspecting the **clean, unpatched** upstream source (never a partially patched working tree) and confirming upstream merged the exact equivalent behavior.
  - Preserve upstream's own new features and fixes alongside Lucia's customizations instead of overwriting upstream additions with stale copied blocks.
  - Before committing, run a line-by-line diff audit comparing every modified or removed patch against the pre-upgrade commit (`git show <base>:<patch>`) to account for every removed `+` line, and verify all patches apply cleanly sequentially from scratch with zero fuzz (`patch -p1 --fuzz=0` or `git apply`).
- **Keep backwards-compatible fallbacks where cheap.** When an upstream package splits or moves module entry points (for example, `three/tsl` moving from `build/three.webgpu.js` to `build/three.tsl.js`), resolve the new path first and fall back to the previous path so user projects on older installs keep working.
- **Verify end-to-end.** Every upgrade must build and pass its focused test suite or full packaging script (vcpkg configure plus `xcodebuild`/`swiftc`/`codesign` for macOS workspaces, `Tools/Scripts/build-openpencil-web.sh` plus affected unit tests for OpenPencil, `tsc` plus `ThreeJsRuntimeTests` for Three.js, `dotnet build`/`test` plus `ManagedBindingTests` for NuGet/Roslyn), and pass `python3 Tools/CleanupGate/cleanup_gate.py`.
- **License check.** Verify MIT license compatibility and update `THIRD_PARTY_NOTICES.md` or bundled notices as required by `AGENTS.md`.
