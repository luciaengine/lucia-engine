import { z } from "zod";
import type { ToolDef } from "../registry.js";
import { proxyTool } from "./proxy.js";

// The editor is the Tripo Studio client (Packages/tripo-studio): it holds the sign-in
// and calls Tripo, so these tools reach Tripo only through the editor and its gate.

/** Tripo answers a tool call within the editor's 120 s limit; the margin covers the queue. */
const kTripoCallTimeoutMs = 150_000;
/** A model download may take the editor's full 10 minutes. */
const kTripoImportTimeoutMs = 660_000;

export const tools: ToolDef[] = [
  proxyTool({
    name: "tripo_list_tools",
    category: "assets",
    description: "List the tools of Tripo Studio, the 3D model generation service, through the editor's sign-in. Returns Tripo's instructions and each tool's name, description, inputSchema and readOnly. Call tripo_query_tool for a readOnly tool and tripo_run_tool for the others. Refused with the fix when the editor is not signed in (Settings > Tripo Studio).",
    schema: {},
    timeoutMs: kTripoCallTimeoutMs,
  }),
  proxyTool({
    name: "tripo_query_tool",
    category: "assets",
    description: "Call a read-only Tripo Studio tool (readOnly in tripo_list_tools): read a task's progress, a model, an export, the account balance. Returns Tripo's tool result. Refused when the tool is not read-only; call it with tripo_run_tool.",
    schema: {
      name: z.string().describe("The Tripo tool's name, from tripo_list_tools"),
      arguments: z.record(z.string(), z.unknown()).optional().describe("The tool's arguments, matching its inputSchema"),
    },
    timeoutMs: kTripoCallTimeoutMs,
  }),
  proxyTool({
    name: "tripo_run_tool",
    category: "assets",
    description: "Call any Tripo Studio tool, including those that spend the user's Tripo credits (generate, texture, rig, export) or change the account. The editor asks the user first unless they allowed it. Generation runs at Tripo: the result holds a task id; read it with tripo_query_tool until it finishes, then bring the model into the project with tripo_import_model.",
    schema: {
      name: z.string().describe("The Tripo tool's name, from tripo_list_tools"),
      arguments: z.record(z.string(), z.unknown()).optional().describe("The tool's arguments, matching its inputSchema"),
    },
    timeoutMs: kTripoCallTimeoutMs,
  }),
  proxyTool({
    name: "tripo_import_model",
    category: "assets",
    description: "Download a finished Tripo Studio model or export into the project's Tripo folder (glb, fbx or obj). The editor reads a fresh download link from Tripo and keeps it; the link does not pass through this tool. Returns the new asset's path and format. Give exactly one of modelId and exportId.",
    schema: {
      modelId: z.string().optional().describe("A finished model's id, from its task"),
      exportId: z.string().optional().describe("A finished export's id, for a format other than the model's own"),
      name: z.string().optional().describe("File stem: 1 to 80 letters, digits, spaces, '_' or '-' (default: Tripo and the id's first characters)"),
    },
    timeoutMs: kTripoImportTimeoutMs,
  }),
];
