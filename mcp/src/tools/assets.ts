import { z } from "zod";
import type { ToolDef } from "../registry.js";
import { proxyTool } from "./proxy.js";

export const tools: ToolDef[] = [
  proxyTool({
    name: "create_image_asset",
    category: "assets",
    description: "Draw a sprite, icon, or texture from SVG artwork. Saves a uniquely named RGBA PNG in the project's Textures folder and returns its asset path. Use SVG paths, gradients, and transparent areas to define the artwork.",
    schema: {
      name: z.string().describe("File stem containing letters, digits, spaces, underscores, or hyphens"),
      svg: z.string().describe("Self-contained SVG markup with a viewBox and explicit artwork"),
      width: z.number().int().min(1).max(2048).default(256),
      height: z.number().int().min(1).max(2048).default(256),
    },
  }),
  proxyTool({
    name: "open_asset",
    category: "assets",
    description: "Open an asset in the appropriate editor panel (project C# scripts, timeline, shader graphs, animation). Returns editable source for C# and openMs for graphs.",
    schema: { path: z.string().describe("Absolute or project-relative path to the asset file") },
  }),

  proxyTool({
    name: "edit_game_script",
    category: "assets",
    description: "Save multiline C# gameplay code in the Script Editor and trigger managed hot reload. Open the file with open_asset first. Check get_log for compiler diagnostics and verify behavior in Play.",
    schema: {
      path: z.string().describe("Path to the open C# file in the project Assets directory"),
      expected: z.string().describe("The full source returned by open_asset"),
      source: z.string().describe("The complete replacement C# source"),
    },
  }),

  proxyTool({
    name: "select_asset",
    category: "assets",
    description: "Select an asset in the Assets panel (panelId=Assets) and push it to Asset View (panelId=AssetView). Returns assetView preview debug state.",
    schema: {
      path: z.string().describe("Absolute or project-relative path to the asset file"),
      silent: z.boolean().optional().describe("If true, do not fire inspector/asset callbacks (default false)"),
    },
    params: ({ path, silent }) => ({ path, silent: silent ?? false }),
  }),

  proxyTool({
    name: "generate_folder_thumbnails",
    category: "assets",
    description: "Queue the persistent thumbnails of every model and material under a folder (the Assets panel's Generate Thumbnails command). They bake after the visible tiles. Returns the queued count.",
    schema: { path: z.string().describe("Folder, absolute or relative to the assets root") },
  }),

  proxyTool({
    name: "get_asset_preview",
    category: "assets",
    description: "Get Asset View preview state: video decode/upload flags, texture resource name, preview path. Use after select_asset.",
    schema: {},
  }),
];
