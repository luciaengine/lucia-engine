// Verifies offline MCP error catalog, recipe tools, bounded diagnostics, and managed AGENTS.md sync.

import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const cliPath = path.join(repoRoot, "mcp/dist/cli.js");

function runCli(args) {
  const res = spawnSync(process.execPath, [cliPath, ...args], { encoding: "utf8" });
  return { status: res.status, stdout: res.stdout.trim(), stderr: res.stderr.trim() };
}

// 1. list_error_codes works offline.
{
  const res = runCli(["--json", "list_error_codes"]);
  assert.equal(res.status, 0, res.stderr);
  const payload = JSON.parse(res.stdout);
  assert.equal(payload.ok, true);
  assert.ok(payload.data.count >= 5);
  assert.ok(payload.data.errors.some(e => e.code === "GE-RECIPE-NOT-FOUND"));
}

// 2. list_recipes & get_recipe (valid + missing).
{
  const listRes = runCli(["--json", "list_recipes"]);
  assert.equal(listRes.status, 0, listRes.stderr);
  const listPayload = JSON.parse(listRes.stdout);
  assert.equal(listPayload.ok, true);
  assert.ok(listPayload.data.count >= 10);

  const getRes = runCli(["--json", "get_recipe", "--id", "capsule-body-shade"]);
  assert.equal(getRes.status, 0, getRes.stderr);
  const getPayload = JSON.parse(getRes.stdout);
  assert.equal(getPayload.data.id, "capsule-body-shade");

  const missRes = runCli(["--json", "get_recipe", "--id", "does-not-exist"]);
  assert.equal(missRes.status, 2);
  const missPayload = JSON.parse(missRes.stdout);
  assert.equal(missPayload.ok, false);
  assert.equal(missPayload.catalogCode, "GE-RECIPE-NOT-FOUND");
  assert.equal(missPayload.stage, "recipes");
  assert.match(missPayload.fix, /capsule-body-shade/);
}

// 3. sync_project_agents_md creates managed section, preserves user notes, and writes valid JSON Schema.
const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "lucia-agents-sync-"));
try {
  const first = runCli(["--json", "sync_project_agents_md", "--projectDir", tmpDir, "--writeSchema", "true"]);
  assert.equal(first.status, 0, first.stderr);
  const firstPayload = JSON.parse(first.stdout);
  assert.equal(firstPayload.data.agentsAction, "created");
  assert.equal(firstPayload.data.claudeAction, "created");

  const agentsPath = path.join(tmpDir, "AGENTS.md");
  const customNote = "\nMy custom game rule: keep draw calls under 500.\n";
  fs.appendFileSync(agentsPath, customNote, "utf8");

  const second = runCli(["--json", "sync_project_agents_md", "--projectDir", tmpDir]);
  assert.equal(second.status, 0, second.stderr);
  const secondPayload = JSON.parse(second.stdout);
  assert.equal(secondPayload.data.agentsAction, "updated");
  assert.equal(secondPayload.data.claudeAction, "unchanged");
  const content = fs.readFileSync(agentsPath, "utf8");
  assert.ok(content.includes("<!-- lucia:managed:start -->"));
  assert.ok(content.includes("<!-- lucia:managed:end -->"));
  assert.ok(content.includes("My custom game rule: keep draw calls under 500."));

  const schema = JSON.parse(fs.readFileSync(path.join(tmpDir, "lucia-project.schema.json"), "utf8"));
  assert.equal(schema.$schema, "https://json-schema.org/draft/2020-12/schema");
  assert.equal(schema.type, "object");
} finally {
  fs.rmSync(tmpDir, { recursive: true, force: true });
}

console.log("[agent-ergonomics-check] PASS");
