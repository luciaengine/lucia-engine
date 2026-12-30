import { z } from "zod";
import type { ToolDef } from "../registry.js";
import { proxyTool } from "./proxy.js";

// Creator Session fast-path tools handled by CreatorSessionEditorPlugin
// (Packages/ai-assistant/Editor/CreatorSession/CreatorSessionService.cpp).

export const tools: ToolDef[] = [
  proxyTool({
    name: "creator_session_status",
    category: "editor",
    description: "Read the CreatorSession four-pointer state (documentRevision, activeRuntimeRevision, activeCheckpointId, activeArtifactDigest), pinned intents, undo/redo depth, asset job counts, receipt count, tuning keys, and feedback count.",
    schema: {},
  }),
  proxyTool({
    name: "creator_apply_edit_command",
    category: "scene",
    description: "Apply a typed, undoable EditCommand through the CreatorSession fast-path with epoch checking, idempotent operationId, optional gestureId coalescing, and non-overlapping optimistic rebase.",
    schema: {
      operationId: z.string().describe("Unique idempotency key for this edit"),
      projectSessionEpoch: z.number().int().nonnegative().optional().describe("Expected session epoch; mismatched non-zero epochs are rejected as stale"),
      expectedDocumentRevision: z.number().int().nonnegative().optional().describe("Document revision the edit was authored against for optimistic concurrency"),
      gestureId: z.string().optional().describe("Optional gesture id to coalesce continuous slider/scrub updates into one undo step"),
      targetEntityId: z.string().describe("Target entity id"),
      componentName: z.string().describe("Target component name"),
      typedPatch: z.record(z.string(), z.unknown()).describe("Object mapping property keys to new values"),
      applyPolicy: z.enum(["immediate_live", "defer_until_next_play", "reload_runtime", "rebuild_required"]).optional().describe("How the edit applies to the live runtime"),
      impactScope: z.enum(["visual_tuning", "gameplay_feel", "layout", "asset_slot", "script_logic", "opaque_code"]).optional().describe("Impact scope for conflict detection and verification widening"),
      source: z.string().optional().describe("Origin of the edit (e.g. inspector, live-tuning, agent)"),
      label: z.string().optional().describe("Human-readable undo label"),
    },
  }),
  proxyTool({
    name: "creator_ack_runtime_revision",
    category: "editor",
    description: "Record an explicit runtime ACK for the revision applied by the live preview/runtime. Rejects stale epochs, backwards revisions, or revisions ahead of documentRevision.",
    schema: {
      appliedRevision: z.number().int().nonnegative().describe("Document revision confirmed applied by the runtime"),
      epoch: z.number().int().nonnegative().optional().describe("Session epoch of the acknowledging runtime"),
      artifactDigest: z.string().optional().describe("Optional content digest of the running artifact"),
    },
  }),
  proxyTool({
    name: "creator_create_checkpoint",
    category: "editor",
    description: "Snapshot the authoritative CreatorSession document into a named checkpoint bound to an optional artifact digest.",
    schema: {
      label: z.string().optional().describe("Human-readable checkpoint label"),
      artifactDigest: z.string().optional().describe("Artifact digest associated with this checkpoint"),
      verified: z.boolean().optional().describe("Whether this checkpoint has passed verification"),
    },
  }),
  proxyTool({
    name: "creator_list_tuning_keys",
    category: "editor",
    description: "List declarative live feel/visual tuning keys registered with the CreatorSession, optionally filtered by category.",
    schema: {
      category: z.string().optional().describe("Optional category filter (e.g. movement, camera, lighting)"),
    },
  }),
  proxyTool({
    name: "creator_register_asset_job",
    category: "assets",
    description: "Enqueue a project-scoped async asset generation job whose lifetime is decoupled from AI chat turn cancellation.",
    schema: {
      jobId: z.string().describe("Unique project-level job id"),
      originTurnId: z.string().optional().describe("Informational originating turn id; ending the turn does not cancel the job"),
      provider: z.string().optional().describe("Generator provider id (e.g. tripo-studio, media-workspace)"),
      targetSlot: z.string().optional().describe("Intended target visual/audio slot"),
    },
  }),
  proxyTool({
    name: "creator_adopt_asset_candidate",
    category: "assets",
    description: "Adopt an immutable generated asset candidate into an entity slot as an undoable EditCommand while refusing silent physics/collider mutation unless allowPhysicsMutation is explicitly true.",
    schema: {
      operationId: z.string().describe("Unique idempotency key for this adoption edit"),
      candidateId: z.string().describe("Immutable candidate id from AssetCandidateStore"),
      targetEntityId: z.string().describe("Target entity id"),
      componentName: z.string().describe("Target component name"),
      slotProperty: z.string().describe("Visual/audio slot property name (e.g. meshAsset, materialAsset, audioClip)"),
      extraOverrides: z.record(z.string(), z.unknown()).optional().describe("Optional additional component properties to apply"),
      allowPhysicsMutation: z.boolean().optional().describe("Must be explicitly true to touch collider/mass/friction/feel properties"),
    },
  }),
  proxyTool({
    name: "creator_submit_playtest_feedback",
    category: "editor",
    description: "Submit playtest feedback bound to a specific checkpointId and artifactDigest, with optional bookmark and entity state snapshot.",
    schema: {
      note: z.string().describe("Tester feedback note"),
      checkpointId: z.string().optional().describe("Checkpoint id the feedback applies to (defaults to active checkpoint)"),
      artifactDigest: z.string().optional().describe("Artifact digest the feedback applies to (defaults to active artifact)"),
      documentRevision: z.number().int().nonnegative().optional().describe("Document revision observed during playtest"),
      severity: z.enum(["info", "feel", "bug", "blocker"]).optional().describe("Feedback severity"),
      author: z.string().optional().describe("Tester or reviewer identifier"),
      bookmarkId: z.string().optional().describe("Optional scene/level bookmark id"),
      entityStateSnapshot: z.record(z.string(), z.unknown()).optional().describe("Optional entity state snapshot captured with the note"),
      tags: z.array(z.string()).optional().describe("Optional tags for filtering feedback"),
    },
  }),
];
