// Official OhMyGame engine plugin for Lucia Engine.
// Exposes read/write entries following WhiteTowerAI/ohmygame's docs/plugins.md contract:
// status, build, open, mcp, capture, and export.
import { existsSync, readdirSync, statSync, cpSync, mkdirSync, rmSync, readFileSync } from "node:fs";
import path from "node:path";

const WEB_FOLDER = ".ohmygame/build/web";
const DEFAULT_DEBUG_PORT = 7777;

function parseCSharpErrors(output, projectRoot) {
  const errors = [];
  const seen = new Set();
  const pattern = /^\s*(.+?\.cs)\((\d+),(\d+)\):\s*error\s+(CS\d+):\s*(.+?)(?:\s+\[.*\])?\s*$/gm;
  for (const match of output.matchAll(pattern)) {
    const rawFile = match[1].trim();
    const file =
      projectRoot && rawFile.startsWith(projectRoot)
        ? rawFile.slice(projectRoot.length + 1).replaceAll("\\", "/")
        : rawFile;
    const line = `${file}:${match[2]}:${match[3]} ${match[4]}: ${match[5].trim()}`;
    if (!seen.has(line)) {
      seen.add(line);
      errors.push(line);
    }
  }
  return errors.slice(0, 40);
}

function findEngineRoot() {
  const candidates = [
    process.env.LUCIA_ENGINE_ROOT,
    path.resolve(import.meta.dirname, "..", "..", ".."),
  ].filter(Boolean);
  for (const candidate of candidates) {
    if (existsSync(path.join(candidate, "mcp", "dist", "index.js"))) {
      return candidate;
    }
  }
  return candidates[0];
}

function findProjectBuildFile(projectRoot) {
  if (!projectRoot || !existsSync(projectRoot)) return undefined;
  const entries = readdirSync(projectRoot);
  const sln = entries.find((name) => name.endsWith(".sln"));
  if (sln) return path.join(projectRoot, sln);
  const csproj = entries.find((name) => name.endsWith(".csproj"));
  if (csproj) return path.join(projectRoot, csproj);
  const scriptsDir = path.join(projectRoot, "Assets", "Scripts");
  if (existsSync(scriptsDir) && statSync(scriptsDir).isDirectory()) {
    const nested = readdirSync(scriptsDir).find((name) => name.endsWith(".csproj") || name.endsWith(".sln"));
    if (nested) return path.join(scriptsDir, nested);
  }
  return undefined;
}

function isLuciaProject(projectRoot) {
  if (!projectRoot) return false;
  return (
    existsSync(path.join(projectRoot, ".Editor", "ProjectSettings.json")) ||
    (existsSync(path.join(projectRoot, "Assets")) && existsSync(path.join(projectRoot, "AssetDatabase.assetdb")))
  );
}

function tail(output, lines = 25) {
  return String(output ?? "").trim().split("\n").slice(-lines).join("\n");
}

function findWebBuildSource(projectRoot, engineRoot, explicitSource) {
  const candidates = [
    explicitSource,
    projectRoot && path.join(projectRoot, "Builds", "Web"),
    projectRoot && path.join(projectRoot, "build", "web"),
    engineRoot && path.join(engineRoot, "build", "wasm-release-singlethread", "bin", "Release"),
  ].filter(Boolean);
  for (const candidate of candidates) {
    if (existsSync(path.join(candidate, "index.html"))) {
      return candidate;
    }
  }
  return undefined;
}

export default [
  {
    name: "status",
    summary: "Report detected Lucia Engine binaries, MCP server path, and project status",
    risk: "read",
    input: {
      type: "object",
      properties: {},
      additionalProperties: false,
    },
    examples: [{ input: {}, about: "Check installed Lucia Engine tools" }],
    async run(_input, host) {
      const editor = await host.which("editor");
      const player = await host.which("player");
      const dotnet = await host.which("dotnet");
      const node = await host.which("node");
      const engineRoot = findEngineRoot();
      const mcpServer = engineRoot ? path.join(engineRoot, "mcp", "dist", "index.js") : undefined;
      const hasMcp = Boolean(mcpServer && existsSync(mcpServer));
      const projectOk = isLuciaProject(host.project);

      const lines = [
        `Editor: ${editor ?? "not found (set LUCIA_EDITOR or build Editor)"}`,
        `Player: ${player ?? "not found"}`,
        `.NET SDK: ${dotnet ?? "not found"}`,
        `Node.js: ${node ?? "not found"}`,
        `gameengine-mcp: ${hasMcp ? mcpServer : "not built (run: cmake --build --preset <preset> --target McpServer)"}`,
      ];
      if (host.project) {
        lines.push(`Project: ${projectOk ? "Lucia Engine project detected" : "no .Editor/ProjectSettings.json found"}`);
      }

      return {
        text: lines.join("\n"),
        data: { editor, player, dotnet, node, mcpServer: hasMcp ? mcpServer : undefined, isLuciaProject: projectOk },
      };
    },
  },
  {
    name: "build",
    summary: "Compile Lucia Engine project C# scripts with dotnet build",
    description: "Builds the project's .sln or .csproj using dotnet build and reports C# compiler errors as file:line:col.",
    risk: "write",
    scope: "project",
    input: {
      type: "object",
      properties: {
        configuration: {
          type: "string",
          enum: ["Debug", "Release"],
          default: "Debug",
          description: "Build configuration passed to dotnet build",
        },
      },
      additionalProperties: false,
    },
    examples: [{ input: { configuration: "Debug" }, about: "Compile project C# scripts" }],
    async run(input, host) {
      const buildFile = findProjectBuildFile(host.project);
      if (!buildFile) {
        return {
          text: "No .sln or .csproj file was found in this Lucia project.",
          data: { built: false, errors: [] },
        };
      }
      const configuration = input?.configuration ?? "Debug";
      host.progress(`Building ${path.basename(buildFile)} (${configuration})`);
      const { exitCode, output } = await host.run("dotnet", ["build", buildFile, "--nologo", "-c", configuration], {
        timeoutMs: 300_000,
      });
      const errors = parseCSharpErrors(output, host.project);
      if (exitCode === 0) {
        return {
          text: `Built ${path.basename(buildFile)} (${configuration}) with no errors.`,
          data: { built: true, buildFile, configuration, errors: [] },
        };
      }
      const summary = errors.length
        ? `${errors.length} C# error${errors.length === 1 ? "" : "s"} (exit ${exitCode}):\n${errors.join("\n")}`
        : `dotnet build failed with exit ${exitCode}:\n${tail(output)}`;
      return {
        text: summary,
        data: { built: false, buildFile, configuration, exitCode, errors, output: output.slice(-8000) },
      };
    },
  },
  {
    name: "open",
    summary: "Launch Lucia Editor on the active project",
    risk: "write",
    scope: "project",
    input: {
      type: "object",
      properties: {
        debugPort: {
          type: "integer",
          minimum: 1024,
          maximum: 65535,
          default: DEFAULT_DEBUG_PORT,
          description: "TCP port for EditorDebugServer and gameengine-mcp",
        },
      },
      additionalProperties: false,
    },
    examples: [{ input: { debugPort: 7777 }, about: "Open the project with MCP debug server enabled" }],
    async run(input, host) {
      const debugPort = input?.debugPort ?? DEFAULT_DEBUG_PORT;
      const args = ["--project", host.project, "--debug-port", String(debugPort)];
      host.progress(`Launching Lucia Editor on port ${debugPort}`);
      await host.run("editor", args, { background: true });
      return {
        text: `Launched Lucia Editor on ${host.project} (debug port ${debugPort}). Run \`omg lucia mcp\` to connect agents.`,
        data: { project: host.project, debugPort },
      };
    },
  },
  {
    name: "mcp",
    summary: "Show the MCP server configuration that connects agents to Lucia Editor",
    risk: "read",
    input: {
      type: "object",
      properties: {
        debugPort: {
          type: "integer",
          minimum: 1024,
          maximum: 65535,
          default: DEFAULT_DEBUG_PORT,
          description: "EditorDebugServer port",
        },
      },
      additionalProperties: false,
    },
    examples: [{ input: { debugPort: 7777 }, about: "Print gameengine-mcp connection JSON" }],
    async run(input, _host) {
      const debugPort = input?.debugPort ?? DEFAULT_DEBUG_PORT;
      const engineRoot = findEngineRoot();
      const serverScript = path.join(engineRoot, "mcp", "dist", "index.js");
      const cliScript = path.join(engineRoot, "mcp", "dist", "cli.js");
      const config = {
        mcpServers: {
          lucia: {
            type: "stdio",
            command: "node",
            args: [serverScript],
            env: { GE_EDITOR_DEBUG_PORT: String(debugPort) },
          },
        },
      };
      return {
        text: [
          "Connect your agent to Lucia Editor via gameengine-mcp:",
          JSON.stringify(config, null, 2),
          `CLI helper: node ${cliScript} --port ${debugPort} <tool>`,
        ].join("\n"),
        data: { serverScript, cliScript, debugPort, mcpConfig: config },
      };
    },
  },
  {
    name: "capture",
    summary: "Capture a screenshot from a running Lucia Editor instance via the ge CLI",
    risk: "read",
    scope: "project",
    input: {
      type: "object",
      properties: {
        debugPort: {
          type: "integer",
          minimum: 1024,
          maximum: 65535,
          default: DEFAULT_DEBUG_PORT,
          description: "EditorDebugServer port",
        },
        name: {
          type: "string",
          default: "lucia-capture.png",
          description: "Output filename inside .ohmygame/media/plugins/lucia/",
        },
      },
      additionalProperties: false,
    },
    examples: [{ input: { debugPort: 7777, name: "viewport.png" }, about: "Capture the active Editor viewport" }],
    async run(input, host) {
      const debugPort = input?.debugPort ?? DEFAULT_DEBUG_PORT;
      const fileName = path.basename(input?.name ?? "lucia-capture.png");
      const engineRoot = findEngineRoot();
      const cliScript = path.join(engineRoot, "mcp", "dist", "cli.js");
      const tempOut = path.join(host.project, ".ohmygame", "tmp", fileName);
      mkdirSync(path.dirname(tempOut), { recursive: true });

      host.progress(`Capturing viewport from Lucia Editor (port ${debugPort})`);
      const { exitCode, output } = await host.run(
        "node",
        [cliScript, "--port", String(debugPort), "capture_screenshot", "--output", tempOut],
        { timeoutMs: 60_000 },
      );
      if (exitCode !== 0 || !existsSync(tempOut)) {
        throw new Error(`Lucia capture failed (exit ${exitCode}): ${tail(output, 15)}`);
      }
      const bytes = readFileSync(tempOut);
      const savedPath = await host.save(fileName, bytes);
      return {
        text: `Captured Lucia Editor screenshot to ${savedPath}.`,
        data: { debugPort, savedPath },
      };
    },
  },
  {
    name: "export",
    summary: "Stage a single-threaded Lucia WebAssembly build into .ohmygame/build/web",
    description:
      "Copies an existing single-threaded static web export (containing index.html) into .ohmygame/build/web so OhMyGame's browser preview can serve it without COOP/COEP headers.",
    risk: "write",
    scope: "project",
    input: {
      type: "object",
      properties: {
        source: {
          type: "string",
          description: "Optional folder containing index.html and compiled WASM assets",
        },
      },
      additionalProperties: false,
    },
    examples: [{ input: {}, about: "Stage the project's single-threaded WASM web build" }],
    async run(input, host) {
      const engineRoot = findEngineRoot();
      const source = findWebBuildSource(host.project, engineRoot, input?.source);
      if (!source) {
        throw new Error(
          "No single-threaded Lucia web build (index.html) was found. " +
            "Build one with `cmake --preset wasm-release-singlethread && cmake --build --preset wasm-release-singlethread` " +
            "or pass --source <folder>.",
        );
      }
      const target = path.join(host.project, WEB_FOLDER);
      rmSync(target, { recursive: true, force: true });
      mkdirSync(target, { recursive: true });
      cpSync(source, target, { recursive: true });
      return {
        text: `Staged Lucia Web build from ${source} into ${WEB_FOLDER}.`,
        data: { source, folder: WEB_FOLDER },
      };
    },
  },
];
