# Lucia Engine Plugin for OhMyGame

Official engine plugin connecting **OhMyGame** (`WhiteTowerAI/ohmygame`) to **Lucia Engine**.

## Install into OhMyGame

```bash
omg plugin add ./Tools/OhMyGamePlugin/lucia
```

## Available commands

- `omg lucia status` — Check installed Editor, Player, .NET SDK, Node.js, and `gameengine-mcp`.
- `omg lucia build` — Compile project C# scripts with `dotnet build` and report `file:line:col` errors.
- `omg lucia open` — Launch Lucia Editor on the active project with `--debug-port 7777`.
- `omg lucia mcp` — Print the `mcpServers` config connecting OhMyGame agents to Lucia's `gameengine-mcp`.
- `omg lucia capture` — Capture a viewport screenshot through Lucia's `ge` CLI.
- `omg lucia export` — Stage a single-threaded WASM build (`wasm-release-singlethread`) into `.ohmygame/build/web`.

## Using OhMyGame inside Lucia Editor

1. Start OhMyGame (`omg open`).
2. In Lucia Editor's **AI Assistant** settings, select **OhMyGame (Local studio)** to chat with OhMyGame's agents and BYOK models directly inside Lucia.
3. In Lucia Editor's **AI Board**, choose **OhMyGame** as the Image, Video, or 3D backend, or use **Pull OhMyGame** / **Push OhMyGame** to sync boards with `.ohmygame/canvas/`.
4. Lucia automatically ignores `.ohmygame/` during asset scanning and universal search.

## Running tests

```bash
node --test Tools/OhMyGamePlugin/lucia/test/plugin.test.mjs
```
