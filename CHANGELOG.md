# Changelog

All notable changes to Lucia Engine are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Lucia Engine is in pre-release development. Weekly builds are published on the [GitHub Releases](https://github.com/luciaengine/lucia-engine/releases) page.

## [Unreleased]

### Added

- **C# gameplay scripting APIs** generated from `Engine/Scripting/engine-api/*.json` manifests:
  - `Audio` runtime API for 2D/3D playback, voice control, mixer bus volume and metering, master mute, low-pass occlusion cutoff, live stereo reverb, and output latency.
  - `Assets` runtime API for path-to-GUID lookup, metadata existence checks, residency polling, and async load/unload requests.
  - `DebugDraw` thread-safe 3D wireframe API (`DrawLine`, `DrawRay`, `DrawBox`, `DrawSphere`, `DrawCross`, `Clear`, `GetLineCount`) with editor gizmo rendering.
  - `Localization` runtime API for loading JSON string tables, switching locales, resolving strings by `StringId` or key name, and querying language display names.
  - `Physics` shape queries (`SphereOverlap`, `SphereCast`, `CapsuleCast`) and continuous forces/torques (`AddForce`, `AddForceAtPosition`, `AddTorque`).
  - `Input` timed gamepad rumble (`SetGamepadRumble`, `StopGamepadRumble`, `GetGamepadRumbleIntensity`) and multi-touch contact queries (`GetTouchCount`, `TryGetTouch`, `TouchPhase`, `TouchPoint`).
  - `GameCamera.WorldToScreenPoint` with `ScreenPoint` depth and front-of-camera state.
  - `Navigation` spatial queries (`SamplePosition`, `IsPointNavigable`, `Raycast`, `FindPath`) on `NavigationSurface`.
  - Dynamic UI scripting ABI version 4.2 (`AppendChild`, `AppendXml`, `RemoveFromParent`, `ClearChildren`, `ChildCount`, `GetChild`, `FindDescendant`, `SetVisible`, `IsVisible`, and `Label.BindLocalization`).
- **Multiple physics backends**: Jolt, Box3D, and Box2D implementations supporting ray casts, overlaps, shape casts, forces, and torques.
- **Automated weekly multi-platform builds**: GitHub Actions packages Windows x64, Linux x64, macOS (Apple Silicon and Intel), SteamOS / Steam Deck (Steam Runtime 4), and the WebGPU managed Web Editor.
- **Built-in MCP server integration** for editor inspection, scene queries, logs, captures, and test automation.
- **Open-source governance and CI hygiene**: `SECURITY.md`, `CODE_OF_CONDUCT.md`, structured GitHub issue forms, platform support matrix, and automated `CleanupGate` workflow checks.
