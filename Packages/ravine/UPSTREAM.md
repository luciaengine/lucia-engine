# Ravine Procedural Gorge Upstream Sync

This package vendors the Rust procedural geology, rainforest vegetation, waterfall/shallow-water simulation, 3D plunge-pool aeration, and all 41 WGSL shaders from [diffusionstudio/procedural-webgpu-vegitation](https://github.com/diffusionstudio/procedural-webgpu-vegitation), compiled natively via `ravine-ffi` on `wgpu` 30.0.2 and composited into Lucia Engine's main forward pass.

- **Upstream repository:** `https://github.com/diffusionstudio/procedural-webgpu-vegitation`
- **Pinned commit:** `0aa45e9ddb3008472da2518be7f75d680aa9022c`
- **License:** MIT (`Licenses/Ravine-MIT.txt`, Copyright (c) 2026 DIffusion Studio Inc.)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/ravine/Rust/ravine/shaders/*.wgsl` (41 files) | `shaders/*.wgsl` |
| `Packages/ravine/Licenses/Ravine-MIT.txt` | `LICENSE` |

All 41 WGSL shaders are kept verbatim on disk:
`bubble_light`, `cache`, `caustics`, `cliff`, `common`, `compose`, `contacts`, `drops`, `eddies`, `entrain`, `environment`, `flight`, `floating`, `gas`, `globals`, `gradients`, `gusts`, `hydraulics`, `impulse`, `irradiance`, `jumps`, `meter`, `minerals`, `mip`, `moss`, `opacity`, `order`, `plunge`, `post`, `projection`, `rings`, `river`, `scene`, `sheet`, `shelf`, `spray`, `strikes`, `wash`, `water`, `waves`, `wind`.

## Native Desktop Adaptations

To run natively in Lucia Engine without a browser canvas or WebAssembly host:

- `Rust/ravine/Cargo.toml`: enables native `wgpu` 30.0.2 backends (`metal`, `vulkan`, `dx12`, `wgsl`) alongside `wasm32`.
- `Rust/ravine/src/lib.rs`: enables library modules on native desktop and adds `generate_sync` (polling the existing async `generate` generator).
- `Rust/ravine/src/mesh.rs`: removes the `wasm32` guard on `CELL_COUNT` and `cell_index`.
- `Rust/ravine/src/render.rs`:
  - Replaces `Surface` / `HtmlCanvasElement` / JS `performance.now()` with native offscreen targets (`Rgba16Float` HDR color + `R32Float` linear ray distance ring buffer of 4 slots, plus an `Rgba8Unorm` filmic preview target) and `std::time::Instant`.
  - Requests the adapter with `compatible_surface: None` and the adapter's native `limits()`.
  - Adds an in-memory `lens_hdr` entry point appended to `POST` at pipeline compilation time (leaving `shaders/post.wgsl` verbatim on disk) so Lucia can receive pre-tonemap linear HDR with full lens meniscus, water film, droplets, near-focus DoF, underwater bubble bokeh, bloom, and exposure, or optionally Ravine's filmic curve linearized.
  - Exposes `draw_external`, `readback_hdr_and_depth`, `readback_rgba8`, and macOS `as_hal` Metal texture handles for zero-copy import into Lucia's Vulkan/MoltenVK renderer.
- `Rust/ravine-ffi/`: thin panic-safe C ABI static library wrapper (`extern "C"`).

## Lucia Integration Layout

- `Native/RavineFfi.h`: C ABI declarations matching `ravine-ffi`.
- `Native/RavineComponent.h`: trivially-copyable `Components::RavineGorge` ECS component.
- `Native/RavineCamera.{h,cpp}`: maps Lucia LH (`+X` right, `+Y` up, `+Z` forward) cameras to Ravine RH (`+X` right, `+Y` up, `-Z` forward).
- `Native/RavineSession.{h,cpp}`: lifecycle, `JobSystem` async generation, camera velocity tracking, zero-copy Metal or readback rendering.
- `Native/RavineRenderFeature.{h,cpp}`: `IRenderFeature` compositing HDR + Reverse-Z depth inside `WorldRenderNode`.
- `Native/RavineSystem.{h,cpp}`: ECS system managing active gorge instances and publishing render state.
- `Native/RavineSceneSchema.{h,cpp}`: `.scene` serialization and deserialization.
- `Native/RavineModuleInit.cpp`: runtime plugin registration.
- `Editor/`: Inspector, wireframe gizmo, and Hierarchy `Create/Ravine Gorge` action.
- `Runtime/RavineGorge.cs`: C# struct mirror for scripting.
- `Assets/Shaders/Scene/ravine_scene_composite.{vert,frag}`: forward-pass composite shader.
- `Assets/Scenes/RavineDemo.scene`: starter demo scene.

## Updating From Upstream

1. Copy updated `shaders/*.wgsl` verbatim and `LICENSE` from the upstream commit.
2. Re-apply the minimal native offscreen adaptations in `src/lib.rs`, `src/mesh.rs`, and `src/render.rs`.
3. Update the pinned commit SHA above and in `THIRD_PARTY_NOTICES.md`.
4. Run `cargo test --manifest-path Packages/ravine/Rust/Cargo.toml --package ravine`, build Lucia targets, and run `RavineTests`.
