import { z } from "zod";
import { type ToolDef } from "../registry.js";
import { proxyTool } from "./proxy.js";

export const tools: readonly ToolDef[] = [
  proxyTool({
    name: "scene_check",
    category: "scene",
    description: "Run Scene Check authoring rules over a snapshot of scene entities.",
    schema: {
      entities: z.array(z.record(z.string(), z.unknown())).optional(),
      checkEmptyObjects: z.boolean().optional(),
    },
  }),
  proxyTool({
    name: "image_diff",
    category: "capture",
    description: "Compare two RGBA8 images and report PSNR, MAE, max channel diff, changed %, and dirty bounds.",
    schema: {
      pathA: z.string(),
      pathB: z.string(),
      threshold: z.number().int().min(0).max(255).optional(),
    },
  }),
  proxyTool({
    name: "profiling_hints",
    category: "profiling",
    description: "Analyze frame and per-pass timing metrics into prioritized bottleneck remediation hints.",
    schema: {
      frameMs: z.number(),
      cpuFrameMs: z.number(),
      gpuFrameMs: z.number(),
      drawCalls: z.number().int().optional(),
      targetBudgetMs: z.number().optional(),
      passes: z.array(z.object({
        name: z.string(),
        gpuMs: z.number().optional(),
        cpuMs: z.number().optional(),
        drawCalls: z.number().int().optional(),
      })).optional(),
    },
  }),
  proxyTool({
    name: "physics_place",
    category: "scene",
    description: "Solve edit-time physics placement (drop, slide, separate overlaps, surface snap).",
    schema: {
      mode: z.number().int().min(0).max(3).optional(),
      bodies: z.array(z.record(z.string(), z.unknown())),
    },
  }),
  proxyTool({
    name: "generate_sprite_normals",
    category: "assets",
    description: "Generate a tangent-space sprite normal map (OpenGL green-up) from a source sprite PNG.",
    schema: {
      inputPath: z.string(),
      outputPath: z.string(),
      preset: z.number().int().min(0).max(9).optional(),
    },
  }),
  proxyTool({
    name: "synthesize_texture",
    category: "assets",
    description: "Synthesize a texture from an example image (extend, make tileable, inpaint, guided).",
    schema: {
      inputPath: z.string(),
      outputPath: z.string(),
      outputWidth: z.number().int().positive().optional(),
      outputHeight: z.number().int().positive().optional(),
      seed: z.number().int().optional(),
      mode: z.number().int().min(0).max(3).optional(),
    },
  }),
  proxyTool({
    name: "device_simulate",
    category: "view",
    description: "Query rotated viewport size, safe-area insets, and usable safe rect for a simulated device preset.",
    schema: {
      preset: z.string().optional(),
      orientation: z.number().int().min(0).max(3).optional(),
    },
  }),
];
