# ProcThreeTree & TreeGen Native Upstream Sync

This package uses a hybrid dual-backend architecture combining two MIT-licensed upstream repositories from SamG-Coder with native Lucia Engine UI, ECS runtime, shaders, and asset export:

1. **Native C++23 fast path (`treegen-native` + `treegen_pbr`):** Generates 2,137 species, turf, and soil directly in C++23 without a JavaScript VM, and runs `treegen_pbr` to produce delighted albedo, Castaño alpha-coverage mip chains, unit normals, Toksvig roughness-from-normal-variance mips, and leaf/soil scatter maps.
2. **Studio / full-parity fallback (`ProcThreeTree` JS):** Runs the verbatim upstream JavaScript bundle inside Lucia's JS runtime for minerals & ores beyond `v2.25.0`, LOD chains, branch colliders, growth simulation, dead stubs, epiphytes, branch sketches, phenology, root sites, shader graphs, hanging plants, forest planning, and the local English tree-prompt encoder.

## Pinned Upstreams

- **JS upstream repository:** `https://github.com/SamG-Coder/ProcThreeTree`
- **Upstream version:** `2.34.0`
- **Pinned commit:** `cd8dfc89f6025c0b14b83dc206132b7f8542a41c`
- **Native upstream repository:** `https://github.com/SamG-Coder/treegen-native`
- **Pinned native commit:** `6c5558c16d0b433b8cc844e9d5cb91a649b3ac57`
- **Code licenses:** MIT (`Licenses/LICENSE.txt`, `Licenses/ProcThreeTree.txt`, `Licenses/TreeGenNative-MIT.txt`, `Licenses/TreeGenNative.txt`)
- **English prompt model:** Fine-tuned Google BERT-Tiny, Apache 2.0 (`Licenses/BERT-Tiny-Apache-2.0.txt`, `Licenses/BERT-Tiny-NOTICE.md`)
- **Field study reference data:** CC BY 4.0 (`Licenses/Studies-NOTICE.md`)
- **Bundled Three.js math/geometry library:** MIT (`Licenses/ThreeJS-MIT.txt`)
- **Matsynth procedural PBR materials repository:** `https://github.com/xirtus/Matsynth` (renamed `MapSynth` upstream)
- **Pinned Matsynth commit:** `4b2b4022cc9e6c66f907776ca4c65d90fd8e9e4d` (2026-12-30); keeps crate name `matsynth` and empty `gpu`/`scans` features for offline static FFI builds (binaries, `wgpu`, `tiff`, `bmp`, and `webp` omitted), includes new upstream library modules (`distill`, `holo`, `crystal`, `grist_bridge`, `holo_fit`, `micro_stats`, `optics`, `pcb`, `terrain_micro`, `weave_micro`) plus `events`/`field`/`material`/`object`/`trace` optimizations, `calib`/`relief_proof` fixes, and `mapsynth 1` preset headers (backward-compatible with `matsynth 1`).
- **Matsynth license:** MPL-2.0 file-scope copyleft isolated under `Rust/matsynth/` and `Rust/matsynth-ffi/` (`Licenses/Matsynth-MPL-2.0.txt`, `Licenses/Matsynth-NOTICE.txt`)

## Lucia integration

A hanging plant recipe with a positive `climb` grows from the foot of the wall. Set `spread` in meters to control its width. A missing or zero climb keeps the original hanging behavior. The bridge also accepts explicit upstream `roots` and `area` arrays. The studio uses its existing wall plane for both live and exported plants.

The five Snow & Ice presets sample the upstream CPU snow model on a repeating half-meter tile. The bake stores albedo, tangent normals, roughness, occlusion and height. View-dependent glints and light transport require a renderer that evaluates the snow model at runtime. The bundled shader is included for source parity.

## Verbatim Synced Files

| Local Path | Upstream Repository & Path |
| --- | --- |
| `Packages/procthreetree/upstream/src/**` | `ProcThreeTree: src/**` |
| `Packages/procthreetree/upstream/docs/phenology/michigan-phenology.json` | `ProcThreeTree: docs/phenology/michigan-phenology.json` |
| `Packages/procthreetree/upstream/editor/catalog.js` | `ProcThreeTree: editor/catalog.js` |
| `Packages/procthreetree/Assets/Editor/UI/Thumbnails/catalog_thumbs_{0..3}.png` | `ProcThreeTree: editor/images/{0..2289}.webp` (packed 24×24 RGBA PNG atlases, 80×80 tile with 2 px gutter) |
| `Packages/procthreetree/Assets/Editor/UI/Thumbnails/presets/*.png` | Generated 144×96 preset thumbnails from `ground.js`, `hanging/plants.js`, `shader/presets.js`, and `editor/images/0.webp` |
| `Packages/procthreetree/upstream/editor/tree-prompt/{encoder.js,recipe.js,design.js,settings.js,english.bin,LICENSE-2.0.txt,NOTICE.md}` | `ProcThreeTree: editor/tree-prompt/...` |
| `Packages/procthreetree/upstream/{LICENSE,package.json}` | `ProcThreeTree: {LICENSE,package.json}` |
| `Packages/procthreetree/upstream-native/{LICENSE,README.md,PORTING.md,pbr/README.md}` | `treegen-native: ...` |
| `Packages/procthreetree/upstream-native/{include,src,pbr/include,pbr/src}/**` | `treegen-native: {include,src,pbr/include,pbr/src}/**` |

## Hybrid Routing Rules

- `GenerateAsset` handles `asset: "grassTile"` (native `tg_grow_turf` + `tg_pbr_soil` with JS fallback) and `asset: "hangingPlant"` (JS runtime) as live ECS entities with vertex-colored foliage and fixed soil wind gating.
- Tree/shrub/rock/nature assets route to `treegen-native` when the species exists in `tg_species_name`, `ColliderMode` is not `"branches"`, and the recipe contains no Studio-only keys (`branchSketch`, `growth`, `deadStubs`, `epiphytes`, `rootSite`, `cutHeight`, `shader`, `phenology`, `date`, `branchCards`, `vigour`, `heightCap`, `widthCap`, `depthCap`, `cardSpan`, `leafRounding`, `crownShade`, `baseRoots`, `patchCards`, `crystalSize`, `crystalCount`, `accent`, `clarity`, `metal`, `formation`, `structure`, `stone`, `blockSize`, `ledges`, `taper`, `rubble`, `opening`, `produceCut`, `cutAt`, `cutSize`, `length`, `girth`, `shoulder`, `bow`, `bumps`, `stem`, `hairs`, `tail`, `ageing`, `dirt`, `spines`, `cords`, `barkColours`, `leafCards`, `cropCards`, `details`, `foliage`) and no setting rejected by `tg_recipe_set_*`.
- `GenerateLODs` runs Lucia's `GenerateMeshLODsInto` (`MeshLODBorderRule::Free`, `balanced` / `game` / `mobile`) on `Wood`, `CutWood`, and `Foliage` meshes when authored LOD chains are absent.
- `ColliderMode` supports `"trunk"` (single oriented `CapsuleShapeDef`) and `"branches"` (`Physics::CompoundShapeDef` with up to 64 oriented branch capsules) synchronized via `PhysicsECS::PhysicsWorldService`.
- When cut wood is present (`cutMaps` and `joint.z < 0`), cut-wood triangles are partitioned into a dedicated 3rd `CutWood` submesh/material slot with atlas UVs and bark POM disabled.
- Both `procthreetree_bark.glsl` and `procthreetree_foliage.glsl` honor the `unlit` material parameter from upstream shader graphs (`recipe.shader.output.unlit`).
- Scene View authoring registers a live component gizmo (`branchSketch`, `rootSite.props`, `cutHeight` ring, collider wireframe) and the interactive `procthreetree-sculpt` tool strip entry (modes: `1` Branch Sketch, `2` Root Obstacle, `3` Saw Cut Height; full undo/redo).
- On builds without the JS runtime (e.g., Emscripten/Wasm), `GetCatalogMeta`, `FilterCatalog`, `GetRecipeDefaults`, `ResolveRecipe`, `GetInspectorDescriptor` (including `grassTile`), `GenerateAsset`, `GenerateGrassTile`, `PlanForest`, and `ExportAsset` (`json`, `obj`, `ply`, `stl`) run natively in C++23.
- All other requests fall back seamlessly to the `ProcThreeTree` JS bundle. Both backends pass their textures through `treegen_pbr` (swizzling `mask` from `(roughness, AO, metal, height)` to Lucia's `(AO, roughness, metal, height)` ORM order).

## Updating From Upstream

Check whether local checkouts differ from the vendored copies:

```bash
python3 Packages/procthreetree/sync-upstream.py --check /path/to/ProcThreeTree
python3 Packages/procthreetree/sync-upstream.py --check-native /path/to/treegen-native
```

Apply updates from reviewed upstream revisions:

```bash
python3 Packages/procthreetree/sync-upstream.py --apply /path/to/ProcThreeTree
python3 Packages/procthreetree/sync-upstream.py --apply-native /path/to/treegen-native
```

Rebuild only the JS bundle after editing `Bridge/procthreetree-bridge.mjs`:

```bash
python3 Packages/procthreetree/sync-upstream.py --bundle /path/to/ProcThreeTree
```

After updating:

1. Run `node --test Packages/procthreetree/Tests/procthreetree-bridge.test.mjs`.
2. Build and run `ProcThreeTreeTests`.
3. Inspect diffs in `upstream/src/` and `upstream-native/` for any API changes in `Bridge/procthreetree-bridge.mjs`, `Core/ProcThreeTreeNativeBackend.cpp`, or shader uniforms in `Assets/Shaders/`.
