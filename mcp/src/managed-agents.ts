import * as fs from "fs";
import * as path from "path";

// Managed AGENTS.md updater preserving project-specific notes outside HTML markers.
// Adapted in structure from RaySynapse docs/agents.md (MIT, georgevibing/raysynapse).

export const kManagedStartMarker = "<!-- lucia:managed:start -->";
export const kManagedEndMarker = "<!-- lucia:managed:end -->";
export const kDefaultClaudePointer = "Read [AGENTS.md](./AGENTS.md) for project instructions.\n";

export interface SyncManagedAgentsResult {
  readonly agentsPath: string;
  readonly agentsAction: "created" | "updated" | "appended";
  readonly claudePath?: string;
  readonly claudeAction?: "created" | "unchanged";
  readonly schemaPath?: string;
}

export function buildManagedSection(): string {
  return [
    kManagedStartMarker,
    "## Lucia Engine workflow",
    "",
    "- Query offline recipes before guessing: `node mcp/ge.mjs --json list_recipes` and `get_recipe --id <id>`.",
    "- Inspect stable CLI/MCP error codes offline: `node mcp/ge.mjs --json list_error_codes`.",
    "- Drive the running editor through the MCP tools or `node mcp/ge.mjs --port <port> --json <tool>`.",
    "- Use `validate` / focused test suites instead of full rebuilds; keep generated logs outside the repository.",
    "- Keep project-specific instructions below the end marker so engine upgrades preserve them.",
    kManagedEndMarker,
  ].join("\n");
}

export function buildProjectSchemaJson(): Record<string, unknown> {
  return {
    $schema: "https://json-schema.org/draft/2020-12/schema",
    title: "Lucia Project Manifest",
    type: "object",
    required: ["name"],
    properties: {
      $schema: { type: "string" },
      name: { type: "string", minLength: 1 },
      version: { type: "string" },
      entryScene: { type: "string" },
      defaultQuality: { type: "string", enum: ["auto", "low", "medium", "high"] },
      hdr: { type: "string", enum: ["off", "available"] },
    },
    additionalProperties: true,
  };
}

export function syncManagedAgentsFile(
  projectDir: string,
  options: { writeClaudePointer?: boolean; writeSchema?: boolean } = {},
): SyncManagedAgentsResult {
  const resolvedDir = path.resolve(projectDir);
  fs.mkdirSync(resolvedDir, { recursive: true });

  const agentsPath = path.join(resolvedDir, "AGENTS.md");
  const managed = buildManagedSection();
  let agentsAction: "created" | "updated" | "appended";

  if (!fs.existsSync(agentsPath)) {
    fs.writeFileSync(agentsPath, `# Project Agent Guide\n\n${managed}\n\n## Project notes\n`, "utf8");
    agentsAction = "created";
  } else {
    const existing = fs.readFileSync(agentsPath, "utf8");
    const startIdx = existing.indexOf(kManagedStartMarker);
    const endIdx = existing.indexOf(kManagedEndMarker);
    if (startIdx >= 0 && endIdx > startIdx) {
      const before = existing.slice(0, startIdx);
      const after = existing.slice(endIdx + kManagedEndMarker.length);
      fs.writeFileSync(agentsPath, `${before}${managed}${after}`, "utf8");
      agentsAction = "updated";
    } else {
      const sep = existing.endsWith("\n") ? "\n" : "\n\n";
      fs.writeFileSync(agentsPath, `${existing}${sep}${managed}\n`, "utf8");
      agentsAction = "appended";
    }
  }

  let claudePath: string | undefined;
  let claudeAction: "created" | "unchanged" | undefined;
  if (options.writeClaudePointer !== false) {
    claudePath = path.join(resolvedDir, "CLAUDE.md");
    if (!fs.existsSync(claudePath)) {
      fs.writeFileSync(claudePath, kDefaultClaudePointer, "utf8");
      claudeAction = "created";
    } else {
      claudeAction = "unchanged";
    }
  }

  let schemaPath: string | undefined;
  if (options.writeSchema) {
    schemaPath = path.join(resolvedDir, "lucia-project.schema.json");
    fs.writeFileSync(schemaPath, `${JSON.stringify(buildProjectSchemaJson(), null, 2)}\n`, "utf8");
  }

  return { agentsPath, agentsAction, claudePath, claudeAction, schemaPath };
}
