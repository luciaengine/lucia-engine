// Offline catalog of concise, verified Lucia Engine recipes for AI agents and developers.
// Adapted in structure from RaySynapse docs/recipes/ (MIT, georgevibing/raysynapse).

export type RecipeCategory =
  | "build"
  | "editor"
  | "rendering"
  | "animation"
  | "web"
  | "agents";

export interface Recipe {
  readonly id: string;
  readonly title: string;
  readonly category: RecipeCategory;
  readonly summary: string;
  readonly files: readonly string[];
  readonly steps: readonly string[];
  readonly snippet: string;
  readonly verify: string;
}

export const kRecipes: readonly Recipe[] = Object.freeze([
  Object.freeze({
    id: "build-and-test",
    title: "Configure, build, and run a focused GoogleTest suite",
    category: "build",
    summary: "Build only the target a change touches in DebugFast and write gtest XML outside the repo.",
    files: ["CMakePresets.json", "AGENTS.md"],
    steps: [
      "Configure a dedicated worktree with BUILD_TESTING=ON and the shared vcpkg toolchain.",
      "Build the focused test target (never the whole tree).",
      "Execute the test binary directly with --gtest_output=xml:<external path>.",
    ],
    snippet: "cmake --preset macos-arm64-ninja-sccache -DBUILD_TESTING=ON\ncmake --build --preset macos-arm64-ninja-sccache --target AnimationPlayerTests -j 8\n./build/macos-arm64-ninja-sccache/bin/DebugFast/Tests/AnimationPlayerTests --gtest_output=xml:/tmp/AnimationPlayerTests.xml",
    verify: "Exit code 0 and gtest XML reports zero failures.",
  }),
  Object.freeze({
    id: "inspect-scene",
    title: "Inspect the live editor scene and logs via CLI",
    category: "editor",
    summary: "Query entities, render graph passes, and logs from a running editor using the shared CLI.",
    files: ["mcp/ge.mjs", "mcp/src/tools/index.ts"],
    steps: [
      "Target the intended editor instance explicitly with --port or GE_EDITOR_DEBUG_PORT.",
      "Run list_entities or get_log with --json for machine-readable output.",
    ],
    snippet: "node mcp/ge.mjs --port 9999 --json list_entities\nnode mcp/ge.mjs --port 9999 --json get_log --level warning",
    verify: "JSON output includes ok: true and reports the responding editor endpoint.",
  }),
  Object.freeze({
    id: "capture-screenshot",
    title: "Capture an editor viewport frame without OS input",
    category: "editor",
    summary: "Trigger a render-graph readback capture through MCP/CLI instead of desktop screenshots.",
    files: ["mcp/src/tools/capture.ts", "Apps/Editor/Source/DebugServer/Capture/RenderDocCapture.cpp"],
    steps: [
      "Launch the editor with the needed view active (avoid focus_view/move_window foreground requests).",
      "Run the capture tool; CLI writes PNG bytes to disk and returns savedTo.",
    ],
    snippet: "node mcp/ge.mjs --port 9999 --json capture_screenshot",
    verify: "Output ok: true with a readable savedTo PNG path.",
  }),
  Object.freeze({
    id: "render-options-matrix",
    title: "Validate renderer capability and option combinations",
    category: "rendering",
    summary: "Check a RendererProfile against NextGenRenderOptions using the single-source matrix.",
    files: [
      "Engine/Modules/Rendering/Include/Rendering/Core/RenderOptionMatrix.def",
      "Engine/Modules/Rendering/Include/Rendering/Core/RenderOptionMatrix.h",
      "Tools/Scripts/generate_render_option_matrix.py",
    ],
    steps: [
      "Add or edit options and conflict rules only in RenderOptionMatrix.def.",
      "Run ValidateRenderOptions(profile, RenderOptionSnapshot::CaptureCurrent()).",
      "Regenerate docs/rendering/render-option-matrix.mdx with the Python script.",
    ],
    snippet: "const auto conflicts = ValidateRenderOptions(profile, RenderOptionSnapshot::CaptureCurrent());\nfor (const auto& c : conflicts) {\n    Logger::Log::Warn(\"[{}] {} Fix: {}\", c.Code, c.Reason, c.Fix);\n}",
    verify: "python3 Tools/Scripts/generate_render_option_matrix.py --check",
  }),
  Object.freeze({
    id: "capsule-body-shade",
    title: "Fit bone capsules and evaluate ground-grid body shade",
    category: "rendering",
    summary: "Automatically wrap a skinned mesh in up to 16 bone capsules and pack them into an XZ occlusion grid.",
    files: [
      "Engine/Modules/Animation/Include/Animation/LimbCapsuleFitter.h",
      "Engine/Modules/Rendering/Include/Rendering/Core/BodyShadeGrid.h",
      "Engine/Modules/Rendering/Shaders/Includes/body_shade.glsl",
    ],
    steps: [
      "Call FitLimbCapsules once at model load time to fit up to 16 bone-local capsules.",
      "Each frame call AppendPosedLimbCapsules for nearby characters and pass them to BuildBodyShadeGrid.",
      "Bind BodyShadeGridData::Words to the body_shade_eval compute shader or sample Includes/body_shade.glsl.",
    ],
    snippet: "std::vector<Animation::FittedLimbCapsule> limbs;\nAnimation::FitLimbCapsules(skeleton, positions, influences, indices, 15, limbs);\nstd::vector<Animation::WorldLimbCapsule> posed;\nAnimation::AppendPosedLimbCapsules(limbs, boneWorlds, modelMatrix, bodyId, posed);",
    verify: "Run LimbCapsuleFitterTests and BodyShadeGridTests.",
  }),
  Object.freeze({
    id: "eulerian-flow-setup",
    title: "Plan and step the 3D Eulerian flow solver",
    category: "rendering",
    summary: "Validate grid dimensions, compute buffer sizes, and build a non-aliasing ping-pong dispatch schedule.",
    files: [
      "Engine/Modules/Rendering/Include/Rendering/Core/EulerianFlowSolver.h",
      "Engine/Modules/Rendering/Shaders/eulerian_flow_advect.comp",
      "Engine/Modules/Rendering/Shaders/eulerian_flow_divergence.comp",
      "Engine/Modules/Rendering/Shaders/eulerian_flow_pressure.comp",
      "Engine/Modules/Rendering/Shaders/eulerian_flow_project.comp",
    ],
    steps: [
      "Populate EulerianFlowParams (64-byte uniform layout).",
      "Call ComputeEulerianFlowLayout to validate parameters and size ping-pong velocity/field/pressure buffers.",
      "Dispatch each pass returned by BuildEulerianFlowSchedule(pressureIterations).",
    ],
    snippet: "EulerianFlowParams params{};\nparams.GridAndCellSize = {32.0f, 32.0f, 32.0f, 0.1f};\nparams.OriginAndDeltaTime = {0.0f, 0.0f, 0.0f, 0.016f};\nauto layout = ComputeEulerianFlowLayout(params);\nauto schedule = BuildEulerianFlowSchedule(8);",
    verify: "Run EulerianFlowSolverTests.",
  }),
  Object.freeze({
    id: "animation-update-recovery",
    title: "Handle invalid animation clocks and poses safely",
    category: "animation",
    summary: "Use AnimationUpdateReport and ValidateAndRecoverPose to preserve the last valid pose on bad inputs.",
    files: [
      "Engine/Modules/Animation/Include/Animation/AnimationPlayer.h",
      "Engine/Modules/Animation/Include/Animation/PoseUtilities.h",
    ],
    steps: [
      "Check the AnimationUpdateReport returned by AnimationPlayer::Update.",
      "Run PoseUtilities::ValidateAndRecoverPose before uploading bone palettes.",
      "When MotionHistoryReset is true, reset temporal motion vectors for that character.",
    ],
    snippet: "const AnimationUpdateReport r = player.Update(dt, clipDuration);\nif (!r && r.MotionHistoryReset) {\n    // Reset temporal history for this character instance.\n}",
    verify: "Run AnimationPlayerTests.",
  }),
  Object.freeze({
    id: "web-library-quickstart",
    title: "Start the WebGPU engine with pre-download probing",
    category: "web",
    summary: "Probe WebGPU API, adapter, and device before downloading WebAssembly and pack payloads.",
    files: ["Apps/WebLibrary/ts/src/engine.ts", "Apps/WebLibrary/ts/src/host.ts"],
    steps: [
      "Ensure the target canvas is visible with non-zero CSS dimensions.",
      "Call Engine.create({ canvas, quality: 'auto', hdr: 'available' }).",
      "Catch OpenEngineError with code 'NoWebGPU' to display recovery instructions.",
    ],
    snippet: "try {\n    const engine = await Engine.create({ canvas, quality: 'auto', hdr: 'available' });\n    engine.run();\n} catch (err) {\n    if (err?.code === 'NoWebGPU') showFallbackMessage(err.message);\n}",
    verify: "node Apps/WebLibrary/ts/test/run-tests.mjs && node Apps/WebLibrary/ts/test/check-declarations.mjs",
  }),
  Object.freeze({
    id: "web-quality-tiers",
    title: "Expose manual and automatic WebGPU quality tiers",
    category: "web",
    summary: "Allow players to switch between auto, low, medium, and high presets on the web player.",
    files: ["Apps/WebLibrary/ts/src/quality.ts", "Apps/WebLibrary/ts/opengine.d.ts"],
    steps: [
      "Pass quality: 'auto' to Engine.create so slow frames step down high -> medium -> low.",
      "Bind UI controls to engine.quality.setTier('low' | 'medium' | 'high' | 'auto').",
    ],
    snippet: "console.log(engine.quality.mode, engine.quality.active);\nengine.quality.setTier('medium');",
    verify: "node Apps/WebLibrary/ts/test/run-tests.mjs",
  }),
  Object.freeze({
    id: "project-agents-md",
    title: "Keep a project AGENTS.md synced across engine upgrades",
    category: "agents",
    summary: "Maintain a managed instruction block in AGENTS.md without overwriting project-specific notes.",
    files: ["mcp/src/managed-agents.ts", "mcp/src/tools/recipes.ts"],
    steps: [
      "Call sync_project_agents_md with the absolute project directory path.",
      "Place project-specific rules below <!-- lucia:managed:end -->.",
      "Re-run sync_project_agents_md on upgrades to refresh only the managed section.",
    ],
    snippet: "node mcp/ge.mjs --json sync_project_agents_md --projectDir /path/to/my-game --writeSchema true",
    verify: "node Tests/Mcp/agent-ergonomics-check.mjs",
  }),
]);

export function findRecipe(id: string): Recipe | undefined {
  return kRecipes.find(r => r.id === id);
}
