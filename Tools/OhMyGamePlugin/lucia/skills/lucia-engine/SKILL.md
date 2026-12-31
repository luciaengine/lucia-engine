# Lucia Engine

Build, inspect, and iterate on Lucia Engine projects from OhMyGame.

## Project layout

- `Assets/` — Authored scenes, textures, models, materials, and C# scripts managed by Lucia's asset database.
- `.Editor/ProjectSettings.json` — Project marker and editor settings.
- `.ohmygame/` — OhMyGame boards, chats, cached media, and staged web builds (automatically ignored by Lucia's asset scanner).

## Workflow

1. Run `omg lucia status` to verify the Editor, Player, .NET SDK, and `gameengine-mcp` build.
2. Run `omg lucia open` to start Lucia Editor with its debug server enabled (default port `7777`).
3. Run `omg lucia mcp` to connect your coding agent directly to Lucia's `gameengine-mcp` server for live ECS, scene, asset, animation, and profiling tool calls.
4. Edit C# scripts under `Assets/` and verify compilation with `omg lucia build`.
5. Capture visual checks from the running Editor with `omg lucia capture`.
6. For browser preview inside OhMyGame, build Lucia's single-threaded WebAssembly preset (`wasm-release-singlethread`) so static serving works without COOP/COEP headers, then run `omg lucia export`.

## Safety rules

- Never launch Lucia Editor directly against a tracked repository sample folder (`Apps/Editor/Player/`); always work on an isolated project folder.
- When Lucia Editor is already open on a project, mutate scenes and assets through `gameengine-mcp` rather than modifying `AssetDatabase.assetdb` externally.
- Generated assets meant for the game belong under `Assets/` (for example `Assets/AIBoard/OhMyGame/`), never solely inside `.ohmygame/`.
