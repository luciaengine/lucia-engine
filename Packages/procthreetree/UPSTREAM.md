# ProcThreeTree & TreeGen Native Upstream Sync

This package uses a hybrid dual-backend architecture combining two MIT-licensed upstream repositories from SamG-Coder with native Lucia Engine UI, ECS runtime, shaders, and asset export:

1. **Native C++23 fast path (`treegen-native` + `treegen_pbr`):** Generates 1,837 species, turf, and soil directly in C++23 without a JavaScript VM, and runs `treegen_pbr` to produce delighted albedo, Castaño alpha-coverage mip chains, unit normals, Toksvig roughness-from-normal-variance mips, and leaf/soil scatter maps.
2. **Studio / full-parity fallback (`ProcThreeTree` JS):** Runs the verbatim upstream JavaScript bundle inside Lucia's JS runtime for newer catalog species beyond `v2.19.0`, LOD chains, branch colliders, growth simulation, dead stubs, epiphytes, branch sketches, phenology, root sites, shader graphs, hanging plants, forest planning, and the local English tree-prompt encoder.

## Pinned Upstreams

- **JS upstream repository:** `https://github.com/SamG-Coder/ProcThreeTree`
- **Upstream version:** `2.24.0`
- **Pinned commit:** `ffd1b960b3c9f81afe7bac006042e3b5f5ddf658`
- **Native upstream repository:** `https://github.com/SamG-Coder/treegen-native`
- **Pinned native commit:** `bd580c71343e392be4e3b0e17b71cc99918298d3`
- **Code licenses:** MIT (`Licenses/LICENSE.txt`, `Licenses/ProcThreeTree.txt`, `Licenses/TreeGenNative-MIT.txt`, `Licenses/TreeGenNative.txt`)
- **English prompt model:** Fine-tuned Google BERT-Tiny, Apache 2.0 (`Licenses/BERT-Tiny-Apache-2.0.txt`, `Licenses/BERT-Tiny-NOTICE.md`)
- **Field study reference data:** CC BY 4.0 (`Licenses/Studies-NOTICE.md`)
- **Bundled Three.js math/geometry library:** MIT (`Licenses/ThreeJS-MIT.txt`)

## Verbatim Synced Files

| Local Path | Upstream Repository & Path |
| --- | --- |
| `Packages/procthreetree/upstream/src/**` | `ProcThreeTree: src/**` |
| `Packages/procthreetree/upstream/docs/phenology/michigan-phenology.json` | `ProcThreeTree: docs/phenology/michigan-phenology.json` |
| `Packages/procthreetree/upstream/editor/catalog.js` | `ProcThreeTree: editor/catalog.js` |
| `Packages/procthreetree/upstream/editor/tree-prompt/{encoder.js,recipe.js,design.js,settings.js,english.bin,LICENSE-2.0.txt,NOTICE.md}` | `ProcThreeTree: editor/tree-prompt/...` |
| `Packages/procthreetree/upstream/{LICENSE,package.json}` | `ProcThreeTree: {LICENSE,package.json}` |
| `Packages/procthreetree/upstream-native/{LICENSE,README.md,PORTING.md,pbr/README.md}` | `treegen-native: ...` |
| `Packages/procthreetree/upstream-native/{include,src,pbr/include,pbr/src}/**` | `treegen-native: {include,src,pbr/include,pbr/src}/**` |

## Hybrid Routing Rules

- `GenerateAsset` routes to `treegen-native` when the species exists in `tg_species_name`, `GenerateLODs` is false, `ColliderMode` is not `"branches"`, and the recipe contains no Studio-only keys (`branchSketch`, `growth`, `deadStubs`, `epiphytes`, `rootSite`, `cutHeight`, `shader`, `phenology`, `date`, `branchCards`, `vigour`, `heightCap`, `widthCap`, `depthCap`, `stemCount`, `stemThickness`, `branchCount`, `subBranches`, `bladeScale`) and no setting rejected by `tg_recipe_set_*`.
- `GenerateGrassTile` routes to `treegen-native` (`tg_grow_turf` + `tg_pbr_soil`) when the preset and parameters are accepted by `treegen.h`.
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
