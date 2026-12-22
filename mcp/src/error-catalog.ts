import type { ToolErrorCode } from "./registry.js";

// Single-source error code catalog for the MCP server and CLI.
// Adapted in structure from RaySynapse docs/errors.md (MIT, georgevibing/raysynapse).

export interface ErrorCatalogEntry {
  readonly code: string;
  readonly toolErrorCode: ToolErrorCode;
  readonly stage: string;
  readonly cause: string;
  readonly fix: string;
}

export interface DiagnosticProblem {
  readonly code: string;
  readonly stage: string;
  readonly message: string;
  readonly fix?: string;
  readonly file?: string;
  readonly line?: number;
}

export const kErrorCatalog: readonly ErrorCatalogEntry[] = Object.freeze([
  Object.freeze({
    code: "GE-CLI-ARG",
    toolErrorCode: "BAD_ARGUMENT",
    stage: "cli",
    cause: "A command received an invalid flag, missing required value, or out-of-range argument.",
    fix: "Run 'ge help <tool>' or 'ge list --json' to inspect valid arguments and retry.",
  }),
  Object.freeze({
    code: "GE-CLI-UNKNOWN-TOOL",
    toolErrorCode: "BAD_ARGUMENT",
    stage: "cli",
    cause: "The requested tool name does not exist in the shared tool registry.",
    fix: "Run 'ge list' for registered tools, or use 'ge raw <method>' for raw debug-server methods.",
  }),
  Object.freeze({
    code: "GE-IPC-UNREACHABLE",
    toolErrorCode: "EDITOR_UNREACHABLE",
    stage: "ipc",
    cause: "No running editor debug server answered at the configured host and port.",
    fix: "Start the editor with its debug server active, or pass --port / set GE_EDITOR_DEBUG_PORT.",
  }),
  Object.freeze({
    code: "GE-IPC-TIMEOUT",
    toolErrorCode: "EDITOR_TIMEOUT",
    stage: "ipc",
    cause: "The editor debug server connected but did not respond before the timeout expired.",
    fix: "Check whether the editor is blocked on a modal dialog or heavy compile, or raise --timeout.",
  }),
  Object.freeze({
    code: "GE-TOOL-FAILED",
    toolErrorCode: "TOOL_FAILED",
    stage: "tool",
    cause: "The handler ran and refused the operation or encountered a runtime failure.",
    fix: "Inspect the error message details and verify the target path, entity, or build output.",
  }),
  Object.freeze({
    code: "GE-RECIPE-NOT-FOUND",
    toolErrorCode: "BAD_ARGUMENT",
    stage: "recipes",
    cause: "The requested offline recipe id is not in the catalog.",
    fix: "Call list_recipes to see all valid recipe ids.",
  }),
  Object.freeze({
    code: "GE-AGENTS-SYNC-FAILED",
    toolErrorCode: "TOOL_FAILED",
    stage: "agents",
    cause: "Failed to create or update the managed AGENTS.md section or project schema file.",
    fix: "Verify the target project directory exists or is writable and retry.",
  }),
]);

const byCode = new Map(kErrorCatalog.map(entry => [entry.code, entry]));
const defaultByToolCode = new Map<ToolErrorCode, ErrorCatalogEntry>([
  ["BAD_ARGUMENT", byCode.get("GE-CLI-ARG")!],
  ["EDITOR_UNREACHABLE", byCode.get("GE-IPC-UNREACHABLE")!],
  ["EDITOR_TIMEOUT", byCode.get("GE-IPC-TIMEOUT")!],
  ["TOOL_FAILED", byCode.get("GE-TOOL-FAILED")!],
]);

export function resolveErrorCatalogEntry(
  toolErrorCode: ToolErrorCode,
  override?: { catalogCode?: string; stage?: string; fix?: string },
): { catalogCode: string; stage: string; fix: string } {
  const fromOverride = override?.catalogCode ? byCode.get(override.catalogCode) : undefined;
  const fallback = defaultByToolCode.get(toolErrorCode) ?? byCode.get("GE-TOOL-FAILED")!;
  const entry = fromOverride ?? fallback;
  return {
    catalogCode: override?.catalogCode ?? entry.code,
    stage: override?.stage ?? entry.stage,
    fix: override?.fix ?? entry.fix,
  };
}

/** Deduplicate and bound diagnostic lists so agent JSON responses stay compact. */
export function capProblems(
  problems: readonly DiagnosticProblem[],
  maxCount = 20,
  maxMessageLength = 400,
): { problems: DiagnosticProblem[]; dropped: number } {
  const seen = new Set<string>();
  const kept: DiagnosticProblem[] = [];
  let dropped = 0;

  for (const problem of problems) {
    const message = problem.message.length > maxMessageLength
      ? `${problem.message.slice(0, maxMessageLength - 3)}...`
      : problem.message;
    const key = `${problem.code}|${problem.stage}|${problem.file ?? ""}|${problem.line ?? ""}|${message}`;
    if (seen.has(key)) continue;
    seen.add(key);
    if (kept.length < maxCount) {
      kept.push({ ...problem, message });
    } else {
      ++dropped;
    }
  }
  return { problems: kept, dropped };
}
