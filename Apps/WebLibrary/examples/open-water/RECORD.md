# Open-water capture record

Worktree /Users/macultra/GitHub/lucia-engine/.claude/worktrees/open-water-test, branch
claude/open-water-test. Web module built from head 7eef81fa6 (origin/main 8db370bea +
origin/claude/three-page-vertex-programs (#1023, carries #1013) + origin/claude/three-tsl-node-
materials), preset wasm-release, emsdk 6.0.5; native DebugFast tree (ComponentScanner,
MaterialVariantCook, ContentArchiveTool, CompileShaderPkgs, ShaderReflect) for the pack;
engine_pack: opengine-core.gepak 418 files, 8,626,556 bytes + 5,791 programs.

Browser: Brave (headless=new), 1280x720 window, capture 1280x583, cross-origin isolation from
the gate's own headers. Example: Apps/WebLibrary/examples/open-water (main.js 39 lines,
film.js, index.html). Reference: the reference checkout's own ?at=SECONDS&paused path.

## The five timestamps

| t | engine capture | reference capture | side-by-side | frame detail / centre pixel |
|---|---|---|---|---|
| 4.1 | engine-step1.png | ref-4.1.png | side-by-side-4.1.jpg | 167 / (43,10,18) |
| 13 | engine-step2.png | ref-13.png | side-by-side-13.jpg | 139 / (64,74,69) |
| 33.3 | engine-step3.png | ref-33.3.png | side-by-side-33.3.jpg | 238 / (73,64,51) |
| 72 | engine-step4.png | ref-72.png | side-by-side-72.jpg | 234 / (51,46,33) |
| 88.4 | engine-step5.png | ref-88.4.png | side-by-side-88.4.jpg | 175 / (118,62,3) |

## Recorded poses (demo.pose(), one line per capture, gate-engine.log)

- t=4.1 camera (0.622, 0.508, 14.166) target (0, 3.978, -1.037) fov 50 fog 0.008; boat
  (26, -1.559, -40); whale (0, 5.4, 0) — breach apex, spray live.
- t=13 camera (2.5, -3.2, 7.5) target (0.5, -2.6, -4) fov 50 fog 0.0493 — submerged; whale
  (0.5, -2.8, -4) alongside.
- t=33.3 camera (-6.8, 0.87, 9) target (-4.5, 0.75, 4.5) fov 50 fog 0.008 — shark broadside
  at the lens; reef channel below through the transmissive surface.
- t=72 camera (4, 9.462, 14) target (6, 1, -3) fov 50 fog 0.008 — mother (6, 0.5, -3) and calf
  at the surface above the wreck.
- t=88.4 camera (0, 1.202, 3) target (0, 1.18, 0) fov 50 fog 0.008 — rope and refracting drop
  macro; the mini whale and coral behind it.

## Other captures and probes

- engine-split.jpg: ?view=split&at=4.1 — the main view in the left viewport and the boat-pass
  camera in the right (setViewport/setScissor, #1011), one reload in the run.
- Cache Storage 'opengine-shader-programs': 14 programs after the cold run (the worker compiled
  the page materials the cook has not: the transmissive ocean, the layered foam, the drop and
  their depth/shadow variants); 12 keys after one reload — the warm read path served them.
- TSL probe (demo.tsl(), three/webgpu + the slice 8b builder over a whale-skin node material):
  shading standard, 861-line EvaluateSurface, 408-line vertex modifier, five property lanes
  (tslU0..tslU4), no diagnostics — the conversion runs on the page; nothing draws it until N2.
- Gate logs: gate-engine.log, gate-split.log, gate-ref-*.log; every run exit 0, 0 WebGPU
  validation errors.

## Known rendering notes (not defects of the test)

- CascadeCache warns of an invalidation storm under a held pose (casters re-drawn every frame);
  the mapped-buffer warning names the per-frame upload pools. Performance notes, recorded.
- The reference's clouds and whale anatomy are beyond the page path's surfaces: see MAPPING.md.