import test from "node:test";
import assert from "node:assert/strict";
import { mkdtempSync, mkdirSync, writeFileSync, readFileSync, existsSync, rmSync } from "node:fs";
import os from "node:os";
import path from "node:path";
import entries from "../entries.mjs";

const manifestPath = path.resolve(import.meta.dirname, "..", "omg-plugin.json");
const manifest = JSON.parse(readFileSync(manifestPath, "utf8"));

function byName(name) {
  const entry = entries.find((item) => item.name === name);
  assert.ok(entry, `Missing entry: ${name}`);
  return entry;
}

function makeMockHost(project, overrides = {}) {
  const saved = [];
  const calls = [];
  return {
    project,
    saved,
    calls,
    progress() {},
    async which(program) {
      return overrides.which?.[program] ?? `/mock/bin/${program}`;
    },
    async run(program, args, options) {
      calls.push({ program, args, options });
      if (overrides.run) return overrides.run(program, args, options);
      return { exitCode: 0, output: "", stdout: "", stderr: "" };
    },
    async save(file, bytes) {
      const target = path.join(project, ".ohmygame", "media", "plugins", "lucia", file);
      mkdirSync(path.dirname(target), { recursive: true });
      writeFileSync(target, bytes);
      saved.push(target);
      return target;
    },
  };
}

test("manifest conforms to OhMyGame plugin contract", () => {
  assert.equal(manifest.name, "lucia");
  assert.equal(manifest.displayName, "Lucia Engine");
  assert.ok(manifest.categories.includes("engine"));
  assert.equal(manifest.web.when, ".Editor/ProjectSettings.json");
  assert.equal(manifest.web.build, "export");
  assert.equal(manifest.web.folder, ".ohmygame/build/web");
  assert.ok(manifest.programs.editor);
  assert.ok(manifest.programs.player);
  assert.ok(manifest.programs.dotnet);
  assert.ok(manifest.programs.node);
  assert.ok(existsSync(path.resolve(import.meta.dirname, "..", manifest.icon)));
});

test("entries have unique names and valid object schemas", () => {
  const names = entries.map((e) => e.name);
  assert.equal(new Set(names).size, names.length);
  for (const name of ["status", "build", "open", "mcp", "capture", "export"]) {
    assert.ok(names.includes(name), `Expected entry ${name}`);
  }
  for (const entry of entries) {
    assert.equal(entry.input?.type, "object");
    assert.equal(typeof entry.run, "function");
    assert.ok(["read", "write", "paid", "public", "secret"].includes(entry.risk));
  }
});

test("status detects Lucia project and binaries", async () => {
  const temp = mkdtempSync(path.join(os.tmpdir(), "lucia-omg-status-"));
  try {
    mkdirSync(path.join(temp, ".Editor"), { recursive: true });
    writeFileSync(path.join(temp, ".Editor", "ProjectSettings.json"), "{}");
    const host = makeMockHost(temp);
    const result = await byName("status").run({}, host);
    assert.equal(result.data.isLuciaProject, true);
    assert.match(result.text, /Editor: \/mock\/bin\/editor/);
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
});

test("mcp emits stdio configuration for gameengine-mcp", async () => {
  const result = await byName("mcp").run({ debugPort: 8123 }, makeMockHost(undefined));
  assert.equal(result.data.debugPort, 8123);
  assert.equal(result.data.mcpConfig.mcpServers.lucia.env.GE_EDITOR_DEBUG_PORT, "8123");
  assert.match(result.text, /gameengine-mcp/);
});

test("build parses C# compiler errors into file:line:col", async () => {
  const temp = mkdtempSync(path.join(os.tmpdir(), "lucia-omg-build-"));
  try {
    writeFileSync(path.join(temp, "Game.csproj"), "<Project />");
    const scriptFile = path.join(temp, "Assets", "Scripts", "Player.cs");
    const host = makeMockHost(temp, {
      run: async () => ({
        exitCode: 1,
        output: `${scriptFile}(12,5): error CS1002: ; expected [${path.join(temp, "Game.csproj")}]\n`,
      }),
    });
    const result = await byName("build").run({ configuration: "Debug" }, host);
    assert.equal(result.data.built, false);
    assert.deepEqual(result.data.errors, ["Assets/Scripts/Player.cs:12:5 CS1002: ; expected"]);
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
});

test("open launches Lucia Editor in background with debug port", async () => {
  const temp = mkdtempSync(path.join(os.tmpdir(), "lucia-omg-open-"));
  try {
    const host = makeMockHost(temp);
    await byName("open").run({ debugPort: 7890 }, host);
    assert.equal(host.calls.length, 1);
    assert.equal(host.calls[0].program, "editor");
    assert.equal(host.calls[0].options.background, true);
    assert.deepEqual(host.calls[0].args, ["--project", temp, "--debug-port", "7890"]);
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
});

test("capture saves screenshot produced by ge CLI", async () => {
  const temp = mkdtempSync(path.join(os.tmpdir(), "lucia-omg-cap-"));
  try {
    const host = makeMockHost(temp, {
      run: async (_program, args) => {
        const outIdx = args.indexOf("--output");
        const outPath = args[outIdx + 1];
        mkdirSync(path.dirname(outPath), { recursive: true });
        writeFileSync(outPath, Buffer.from("fake-png"));
        return { exitCode: 0, output: "ok" };
      },
    });
    const result = await byName("capture").run({ debugPort: 7777, name: "shot.png" }, host);
    assert.equal(host.saved.length, 1);
    assert.equal(result.data.savedPath, host.saved[0]);
    assert.ok(existsSync(result.data.savedPath));
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
});

test("export stages a static web build into .ohmygame/build/web", async () => {
  const temp = mkdtempSync(path.join(os.tmpdir(), "lucia-omg-export-"));
  const webSrc = path.join(temp, "Builds", "Web");
  try {
    mkdirSync(webSrc, { recursive: true });
    writeFileSync(path.join(webSrc, "index.html"), "<html>ok</html>");
    const result = await byName("export").run({}, makeMockHost(temp));
    assert.equal(result.data.folder, ".ohmygame/build/web");
    assert.ok(existsSync(path.join(temp, ".ohmygame", "build", "web", "index.html")));
  } finally {
    rmSync(temp, { recursive: true, force: true });
  }
});
