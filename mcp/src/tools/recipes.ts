import { z } from "zod";
import { kErrorCatalog } from "../error-catalog.js";
import { syncManagedAgentsFile } from "../managed-agents.js";
import { findRecipe, kRecipes } from "../recipes.js";
import { defineTool, ToolError, type ToolDef } from "../registry.js";

export const tools: ToolDef[] = [
  defineTool({
    name: "list_error_codes",
    category: "meta",
    description: "List stable CLI/MCP error codes with their stage, cause, and remediation fix. Works offline.",
    schema: {
      stage: z.string().optional().describe("Filter by error stage (cli, ipc, tool, recipes, agents)"),
    },
    run: async ({ stage }) => {
      const entries = stage
        ? kErrorCatalog.filter(e => e.stage === stage)
        : kErrorCatalog;
      return {
        data: { count: entries.length, errors: entries },
        summary: `${entries.length} error code(s)`,
      };
    },
  }),
  defineTool({
    name: "list_recipes",
    category: "meta",
    description: "List offline task recipes covering builds, editor inspection, rendering, animation, web, and agent setup.",
    schema: {
      category: z.enum(["build", "editor", "rendering", "animation", "web", "agents"]).optional(),
    },
    run: async ({ category }) => {
      const entries = category
        ? kRecipes.filter(r => r.category === category)
        : kRecipes;
      return {
        data: {
          count: entries.length,
          recipes: entries.map(r => ({
            id: r.id,
            title: r.title,
            category: r.category,
            summary: r.summary,
          })),
        },
        summary: `${entries.length} recipe(s)`,
      };
    },
  }),
  defineTool({
    name: "get_recipe",
    category: "meta",
    description: "Return one offline recipe by id, including source files, steps, code snippet, and verification command.",
    schema: {
      id: z.string().min(1).describe("Recipe id from list_recipes"),
    },
    run: async ({ id }) => {
      const recipe = findRecipe(id);
      if (!recipe) {
        const ids = kRecipes.map(r => r.id).join(", ");
        throw new ToolError(
          `Unknown recipe '${id}'.`,
          "BAD_ARGUMENT",
          {
            catalogCode: "GE-RECIPE-NOT-FOUND",
            stage: "recipes",
            fix: `Use one of: ${ids}`,
          },
        );
      }
      return {
        data: recipe,
        summary: `${recipe.id}: ${recipe.title}`,
      };
    },
  }),
  defineTool({
    name: "sync_project_agents_md",
    category: "meta",
    description: "Create or refresh the managed Lucia section in a project's AGENTS.md while preserving custom notes below the markers. Optionally writes CLAUDE.md pointer and lucia-project.schema.json.",
    schema: {
      projectDir: z.string().min(1).describe("Target project directory path"),
      writeClaudePointer: z.boolean().optional().describe("Create CLAUDE.md pointing to AGENTS.md if missing (default true)"),
      writeSchema: z.boolean().optional().describe("Write lucia-project.schema.json (JSON Schema 2020-12)"),
    },
    actsOnHost: true,
    run: async ({ projectDir, writeClaudePointer, writeSchema }) => {
      try {
        const result = syncManagedAgentsFile(projectDir, { writeClaudePointer, writeSchema });
        return {
          data: result,
          summary: `${result.agentsAction} ${result.agentsPath}`,
        };
      } catch (err) {
        throw new ToolError(
          `Failed to sync AGENTS.md in '${projectDir}': ${(err as Error)?.message ?? String(err)}`,
          "TOOL_FAILED",
          { catalogCode: "GE-AGENTS-SYNC-FAILED", stage: "agents" },
        );
      }
    },
  }),
];
