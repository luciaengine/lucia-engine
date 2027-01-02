# Third-party notices

## Open Engine

Lucia Engine shares its foundation with [Open Engine](https://openengine.dev/) and follows its own creative and technical direction. Portions originating from Open Engine retain the following MIT copyright and license notice.

Source: [Game-Crafters-Guild/OpenEngine](https://github.com/Game-Crafters-Guild/OpenEngine).

```text
MIT License

Copyright (c) 2026 Gamecrafters Guild Limited and contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Godot Engine

Lucia Engine's visual shader and lightmap-baking work includes adaptations and references from [Godot Engine](https://github.com/godotengine/godot). Godot's 2D implementation also serves as a design reference.

Godot Engine is licensed under the MIT License. Its [copyright and license notice](Packages/lightmap-baking/Licenses/Godot-MIT.txt) is included with the lightmap-baking package. See the [lightmap-baking adaptation notice](Packages/lightmap-baking/Licenses/NOTICE.txt) and [visual shader license metadata](cmake/ports/godot-visual-shader-upstream/portfile.cmake) for component-specific references.

## Foil (`codepawl/foil`)

The `foil` package bundles `foil-core` from [codepawl/foil](https://github.com/codepawl/foil) for automatic UV unwrapping and atlas packing. It is licensed under the MIT License; see [Foil-MIT.txt](Packages/foil/Licenses/Foil-MIT.txt) and [NOTICE.txt](Packages/foil/Licenses/NOTICE.txt).

## QuickJS-NG (`quickjs-ng/quickjs`)

The `threejs-runtime` package embeds [QuickJS-NG](https://github.com/quickjs-ng/quickjs) (0.19.0) for native ECMAScript execution. It is licensed under the MIT and Unicode-3.0 licenses.

## Solstice (`SamG-Coder/solstice`)

Portions of Lucia Engine's rendering, cluster LOD thinning, screen-space GI/tracing, sky/cloud, and weather effects include adaptations from [SamG-Coder/solstice](https://github.com/SamG-Coder/solstice).

Solstice is licensed under the MIT License (`Copyright (c) 2026 SamG-Coder`). See [Solstice-MIT.txt](Licenses/Solstice-MIT.txt) for the full license notice.

## SmartImposter (`SamG-Coder/SmartImposter`)

Lucia Engine's stochastic single-frame far impostor sampling, tight projected card cropping, atlas-level rectangular frame cropping, thin-shell multi-step parallax march, GPU coverage-weighted mipmap pyramid (`far_mip.comp`), GPU block compression (`far_bcenc.comp`), demand-streamed base/full-res far atlases, height-proportional LOD switch scaling, broadened crown transmission + grazing leaf sheen, mip-relaxed foliage/grass alpha cutoff, and sheared-height mid-range lawn grass impostor atlas (`GrassLawnAtlas`, `terrain_lawn_impostor.glsl`) in `Engine/Modules/Rendering/Shaders/Surfaces/far_impostor.glsl`, `Engine/Modules/Rendering/Shaders/Includes/standard_pbr.glsl`, `Engine/Modules/Rendering/Shaders/Includes/mask_coverage.glsl`, `Engine/Modules/Rendering/Shaders/Includes/terrain_lawn_impostor.glsl`, `Engine/Modules/CBTTerrain/Shaders/CBT/cbt_surface.glsl`, `Engine/Modules/Terrain/Include/Terrain/GrassLawnAtlas.h`, `Engine/Modules/Terrain/Source/GrassLawnAtlas.cpp`, `Engine/Modules/Rendering/Shaders/Surfaces/forest_canopy.glsl`, `Engine/Modules/TerrainGrass/Shaders/TerrainGrass/terrain_grass_surface.glsl`, `Engine/Modules/Rendering/Shaders/far_mip.comp`, `Engine/Modules/Rendering/Shaders/far_bcenc.comp`, `Engine/Include/Assets/FarRepresentationCache.h`, `Engine/Source/Assets/FarRepresentationCache.cpp`, and `Engine/Source/Engine/Rendering/FarRepresentation/` include adaptations from [SamG-Coder/SmartImposter](https://github.com/SamG-Coder/SmartImposter) under the following MIT License.

```text
MIT License

Copyright (c) 2026 SamG-Coder

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Falcon Engine

Portions and adaptations in `Engine/Modules/SceneBvh/`, `Engine/Modules/Networking/`, `Engine/Modules/PlatformProviders/Steam/`, `Engine/Modules/Audio/`, `Engine/Modules/ProceduralMaterial/`, `Engine/Modules/LevelDesign/`, and `Engine/Modules/PageStreaming/` (`VirtualMaterial`) originate from [Tebarem/falcon](https://github.com/Tebarem/falcon) under the MIT License:

```text
MIT License

Copyright (c) 2026 Tebarem

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Storm Passage (`heldeneye/storm-passage`)

Portions and adaptations in `Engine/Modules/Rendering/Shaders/Water/water_shading.glsl`, `Engine/Modules/Rendering/Shaders/Ocean/ocean_foam_sim.comp`, `Engine/Modules/Rendering/Shaders/Ocean/ocean_spray_gpu*.{comp,vert,frag}`, and the photographic textures `storm_foam.png` and `storm_spray.png` in `Apps/Editor/Assets/Examples/Materials/Ocean/` originate from [heldeneye/storm-passage](https://github.com/heldeneye/storm-passage) (commit `d19e7d594603a177ae038a84e8d442b9b40ba220`) under the MIT License:

```text
MIT License

Copyright (c) 2026 Heldeneye

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Sierra Water

Portions and adaptations of the alpine lake surface system in `Engine/Modules/Ocean/Include/Ocean/LakeSimulationMath.h`, `Engine/Modules/Ocean/Source/LakeSurfaceAtlas.cpp`, `Engine/Modules/Rendering/Shaders/lake_surface.vert`, and `Engine/Modules/Rendering/Shaders/lake_surface.frag` (procedural tileable slope/Worley surface atlas, clear-water three-band spectral absorption, refracted bed caustics, fetch-limited directional lake swell modes, polarization-aware dielectric Fresnel, anisotropic sun glitter, shoreline swash foam, and optional whirlpool intake vortex deformation and shading; MIT-licensed source code only) originate from [Sierra Water](https://patch.gg/rehan/sierra-water) (commit `f154e614c21097bb628c3a3f6ab4616e44db8ed8`) under the MIT License (see [SierraWater-MIT.txt](Licenses/SierraWater-MIT.txt)):

```text
MIT License

Copyright (c) 2026 Rehan and Sierra Water contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Tailfin (`felixpy/tailfin`)

Lucia Engine's volumetric clouds (procedural 3D Worley/Perlin-Worley/curl detail and 2D weather textures, void-and-cluster blue-noise sampling, two-cascade field and optical-path light baking, sky/cloud lighting palette curves, volumetric raymarch with crepuscular shafts and rain curtains, Catmull-Rom YCoCg temporal resolve, cloud shadow map, and reflection panorama) in `Engine/Source/Engine/Rendering/TailfinCloudNoise.{h,cpp}`, `Engine/Source/Engine/Rendering/Pipeline/Nodes/VolumetricCloudsVolumeNode.cpp`, `Engine/Source/Engine/Rendering/Pipeline/Nodes/VolumetricCloudsParamsUploadNode.cpp`, and `Engine/Modules/VolumetricClouds/` include adaptations from [felixpy/tailfin](https://github.com/felixpy/tailfin) (commit `e2657eb5ff35d0496da327ee2622bd157b9dbe47`).

Tailfin is licensed under the MIT License (`Copyright (c) 2026 Felix Yang`). See [Tailfin-MIT.txt](Licenses/Tailfin-MIT.txt) and [Engine/Modules/VolumetricClouds/ThirdParty/Tailfin-Clouds/UPSTREAM.md](Engine/Modules/VolumetricClouds/ThirdParty/Tailfin-Clouds/UPSTREAM.md) for the full license notice and adaptation notes.

## tinyNeDO (`wrong-nebula/tinyNeDO`)

The `tinynedo` package includes adaptations of [wrong-nebula/tinyNeDO](Packages/tinynedo/NOTICE), based on [Neural Deformable Optimizer (NeDO)](https://github.com/zhojyu/nedo) by Jingyu Zhou et al., under the Apache License, Version 2.0 (`Copyright 2026 wrong-nebula`). See [LICENSE](Packages/tinynedo/LICENSE) and [NOTICE](Packages/tinynedo/NOTICE).

## FFmpeg

Lucia Engine optionally integrates [FFmpeg](https://ffmpeg.org/) under the GNU Lesser General Public License, Version 2.1 (LGPL-2.1), configured without GPL or nonfree components:

- **Windows & Linux builds (`video` feature):** Dynamically link LGPL-2.1 FFmpeg shared libraries (`avcodec`, `avformat`, `swscale`; Linux additionally links BSD-2 `openh264`, Windows uses Media Foundation) from the pinned dependency manifest (`vcpkg.json` and `vcpkg-configuration.json`).
- **macOS Apple Silicon Editor builds (`editor-workspaces` feature):** When bundling the Editroom workspace, an LGPL-2.1 `ffmpeg` command-line binary is distributed as an external helper executable invoked as a separate process.

In accordance with LGPL-2.1 Section 6, the corresponding FFmpeg source reference, pinned dependency manifest (`vcpkg.json`, `vcpkg-configuration.json`), and build scripts (`cmake/`) are available at `https://github.com/luciaengine/lucia-engine`, and upstream FFmpeg source archives are available at `https://ffmpeg.org/download.html`, enabling users to inspect, modify, or replace the dynamically linked LGPL-2.1 shared libraries.

Other third-party components retain their respective licenses and notices included with their source.

## ws

Source: [websockets/ws](https://github.com/websockets/ws). Used by the optional browser session gateway.

```text
Copyright (c) 2011 Einar Otto Stangvik <einaros@gmail.com>
Copyright (c) 2013 Arnout Kazemier and contributors
Copyright (c) 2016 Luigi Pinca and contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software, and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

## RayEngine

The HDR benchmark and offline network runner in `Tools/Benchmarks/Rendering/path-tracing/` and the path tracer's
water segment, reflected fog and sky reprojection math adapt ideas and formulas from
[RayEngine](https://github.com/juggrnaute/rayengine/tree/7476e3333721c4bb4e0851bd291fdf3c0060ca99)
(Copyright 2026 Tyler Ray and RayEngine contributors). The Lucia versions use render graph
readbacks, NumPy inference and GLSL. See the [Apache License 2.0](Licenses/RayEngine/LICENSE.txt)
and [upstream notice](Licenses/RayEngine/NOTICE.txt). The GPU runner adapts RayEngine's convolution, register-layout probe, and light encoding for Lucia's compute passes
(including `Conv3x3_8Fast.hlsl` and `Elements.hlsl` from
[a30d0adb6](https://github.com/juggrnaute/rayengine/commit/a30d0adb6), and `Couple.hlsl`,
`CoupleGain.hlsli`, and `GlassLimits.h` from
[v0.1.14-alpha (`c80ff154`)](https://github.com/juggrnaute/rayengine/commit/c80ff154)).
The bundled [net8cq model](Engine/Modules/Rendering/Models/net8cq.rdnn) is the
[unmodified RayDenoiser network](https://github.com/juggrnaute/rayengine/blob/c80ff154/assets/raydenoiser/raydenoiser.rdnn),
trained by RayEngine from [Open Image Denoise weights](https://github.com/RenderKit/oidn-weights)
(Copyright Intel Corporation, Apache License 2.0). Training scene credits are preserved in
[`Licenses/RayEngine/TrainingScenes-CREDITS.txt`](Licenses/RayEngine/TrainingScenes-CREDITS.txt).

## JoltPhysics.js and Jolt Physics

The standalone Three.js physics export can bundle [JoltPhysics.js](https://github.com/jrouwe/JoltPhysics.js) (Copyright 2022–2024 Jorrit Rouwe, MIT) and [Jolt Physics](https://github.com/jrouwe/JoltPhysics) (Copyright 2021 Jorrit Rouwe, MIT). See [JOLT-LICENSE.txt](Tools/Web/StandaloneThree/JOLT-LICENSE.txt) for both notices.

## Recast Navigation JS, Recast Navigation, and Detour

The standalone Three.js navigation export can bundle [Recast Navigation JS](https://github.com/isaac-mason/recast-navigation-js) (Copyright 2025 Isaac Mason, MIT) and [Recast Navigation and Detour](https://github.com/recastnavigation/recastnavigation) (Copyright 2009 Mikko Mononen, zlib). See [RECAST-LICENSE.txt](Tools/Web/StandaloneThree/RECAST-LICENSE.txt) for both notices.

## OpenColorIO

The ACES 1 and ACES 2 shader transforms derive from [OpenColorIO 2.5.2](https://github.com/AcademySoftwareFoundation/OpenColorIO/tree/v2.5.2).
The [BSD-3-Clause license](ThirdParty/OpenColorIO/LICENSE.txt) and [transform details](ThirdParty/OpenColorIO/UPSTREAM.md) are bundled with the source.

## Humanoit

Lucia Humanoid adapts animated garment binding, projection, hoodie, trouser and footwear poses, cloth contact and pose-space skin relief from
[Humanoit](https://github.com/azakhary/humanoit/tree/29ef3b4d429ff6211194d36fe369158e784d0e1c/src).
Copyright (c) 2026 Avetis Zakharyan and Humanoit contributors.
[MIT license and copyright notice](Packages/humanoid/Licenses/Humanoit.txt). No upstream character assets are included.

## Motion Matching

The nearest-neighbor search in ThirdParty/MotionMatching is adapted from
[Guilherme Sousa's godot-motion-matching](https://github.com/GuilhermeGSousa/godot-motion-matching),
copyright 2024 Guilherme Sousa. See the [MIT license](ThirdParty/MotionMatching/LICENSE.md)
and [source revision](ThirdParty/MotionMatching/REVISION).

Only the tree build and single-neighbor search are used. The importer removes
the host-specific packed-array serialization, unused search stub and a discarded
expression, and wraps the code in a private namespace. The original source stays
in the upstream checkout. To verify the pinned subset, run
`python3 Tools/Scripts/import-motion-search.py <upstream-checkout> --check`.
For a reviewed fix, pass `--revision <commit>` without `--check`, inspect the
resulting diff and rerun AnimationCoreTests and AnimationSystemTests. Changes
to the license require a separate review.

## WeedsJS surface tuft models

The five GLBs in the editor's moss brush use the WeedsJS surface tuft generator
by maxliebscher, copyright 2026. The model metadata identifies the pinned
upstream source. Each GLB embeds the full notice from the
[bundled MIT license](Apps/Editor/Assets/Models/Moss/LICENSE.txt).

## GeoloJS

The granite boulder in the Three.js example importer was generated with GeoloJS 0.4.0, copyright 2026 Max Liebscher, under the MIT license. The native package includes the notice. [Upstream](https://github.com/maxliebscher/GeoloJS/tree/d38f4ffe668a8fba8365d0889eda968bedc059d1) · [License](Apps/Editor/Assets/Tools/ThreeJs/GeoloJS/LICENSE.txt) Its embedded base color, tangent-space normal and roughness maps were baked from the same revision’s granite material and MIT granite maps by Max Liebscher. The erosion detail includes the CC0 Rock Pitted Mossy normal and displacement scan photographed by Dimitrios Savva and processed by Rico Cilliers. [GeoloJS asset inventory](https://github.com/maxliebscher/GeoloJS/blob/d38f4ffe668a8fba8365d0889eda968bedc059d1/THIRD_PARTY.md) · [Rock Pitted Mossy](https://polyhaven.com/a/rock_pitted_mossy) The editable generator adapts the same revision’s fragment topology, fracture field, deterministic noise and seed stream. Its six-chart material uses the same licensed granite and erosion sources.

## WeedsJS surface painting

The moss authoring tool runs the surface sampler, brush, biomass field, pigment,
relief and tuft generator from [WeedsJS](https://github.com/maxliebscher/WeedsJS/tree/61e8996336a2bcd4471cc1c79b4be88d381d1bb6).
Copyright 2026 maxliebscher. The upstream modules and the adaptation of the
near surface material use the [MIT license](Tools/Web/StandaloneThree/moss/upstream/LICENSE.txt).

### Editroom

[Editroom](https://github.com/robbietilton/Editroom/tree/69251738dff243c3b1332baf0358e1803aa06f77) (`v1.7.3`), copyright 2026 Wonder Assembly LLC. The [MIT license](Licenses/Editroom.txt) covers the bundled macOS editor and its local patches.

## RaySynapse

Lucia Engine adapts automatic bone-attached capsule fitting and ground-grid body shading,
the 3D Eulerian flow solver layout/schedule and advection/projection kernels, the
single-source render option matrix pattern, WebGPU pre-download capability probing and
adaptive quality tier stepping, and structured animation update recovery from
[RaySynapse](https://github.com/georgevibing/raysynapse/tree/d1572622bc64f60a27dc20725aca8b873c279552).
Copyright (c) 2026 georgevibing and contributors.
See the [MIT license and copyright notice](Licenses/RaySynapse.txt).

## Raindrop FX

Lucia Engine adapts the droplet physics simulation (collision coalescing, stick-slip
meandering, velocity-driven stretching, trail-bead shedding, and wiped condensation mist)
and metaball liquid-field blending from
[SardineFish/raindrop-fx](https://github.com/SardineFish/raindrop-fx).
Copyright (c) 2021 SardineFish.
See the [MIT license and copyright notice](Licenses/RaindropFx.txt).

## AllWeatherJS

Lucia Engine vendors the core precipitation, leaf/edge runoff, and surface-film modules in
`Packages/allweather/upstream/` and adapts the wet-surface dielectric film and microdroplet
shading (`awRainSkin` / `awBeadLight`), surface runoff and side-drip simulator
(`SurfaceRunoffSimulator`), optical depth-of-field rain streak/drip defocus, and ground
splash rings/jets from
[maxliebscher/AllWeatherJS](https://github.com/maxliebscher/AllWeatherJS/tree/83d7c1a54e65e59843e9aa8ad3bfc93830d09960).
Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors.
See the [MIT license and copyright notice](Licenses/AllWeatherJS.txt),
[`Packages/allweather/Licenses/NOTICE.txt`](Packages/allweather/Licenses/NOTICE.txt), and
[upstream sync instructions](Packages/allweather/UPSTREAM.md).

## ProcThreeTree (TreeGen Studio)

Lucia Engine vendors the procedural tree, plant, grass, hanging-plant, rock, forest-planning,
and local English tree-prompt modules from
[SamG-Coder/ProcThreeTree](https://github.com/SamG-Coder/ProcThreeTree/tree/cd8dfc89f6025c0b14b83dc206132b7f8542a41c)
(`v2.34.0`) under `Packages/procthreetree/upstream/` with native Lucia UI, ECS runtime,
GLSL shaders, and asset export. See [`Packages/procthreetree/UPSTREAM.md`](Packages/procthreetree/UPSTREAM.md)
for sync instructions.

- **ProcThreeTree (`src/`, `editor/catalog.js`, `editor/tree-prompt/`):** Copyright (c) 2026 SamG-Coder and contributors, MIT License. See [`Licenses/ProcThreeTree.txt`](Licenses/ProcThreeTree.txt) and [`Packages/procthreetree/Licenses/LICENSE.txt`](Packages/procthreetree/Licenses/LICENSE.txt).
- **TreeGen Native & TreeGen PBR ([SamG-Coder/treegen-native](https://github.com/SamG-Coder/treegen-native/tree/6c5558c16d0b433b8cc844e9d5cb91a649b3ac57), `upstream-native/`):** Copyright (c) 2026 SamG-Coder and contributors, MIT License. See [`Licenses/TreeGenNative.txt`](Licenses/TreeGenNative.txt) and [`Packages/procthreetree/Licenses/TreeGenNative-MIT.txt`](Packages/procthreetree/Licenses/TreeGenNative-MIT.txt).
- **Embedded English tree-prompt model (`english.bin`):** Fine-tuned modification of Google's BERT-Tiny (`google/bert_uncased_L-2_H-128_A-2`), Apache License 2.0. See [`Packages/procthreetree/Licenses/BERT-Tiny-Apache-2.0.txt`](Packages/procthreetree/Licenses/BERT-Tiny-Apache-2.0.txt) and [`Packages/procthreetree/Licenses/BERT-Tiny-NOTICE.md`](Packages/procthreetree/Licenses/BERT-Tiny-NOTICE.md).
- **Field study reference data (`src/studies/`):** CC BY 4.0 datasets documented in [`Packages/procthreetree/Licenses/Studies-NOTICE.md`](Packages/procthreetree/Licenses/Studies-NOTICE.md).
- **Bundled Three.js math/geometry library (`Assets/Runtime/procthreetree.bundle.js`):** Copyright (c) 2010-2026 three.js authors, MIT License. See [`Packages/procthreetree/Licenses/ThreeJS-MIT.txt`](Packages/procthreetree/Licenses/ThreeJS-MIT.txt).
- **Matsynth / MapSynth ([xirtus/Matsynth](https://github.com/xirtus/Matsynth), commit `4b2b4022cc9e6c66f907776ca4c65d90fd8e9e4d`, `Packages/procthreetree/Rust/`):** Procedural PBR material synthesizer and reactive ground simulation applied under the Mozilla Public License 2.0 (file-scope copyleft, isolated inside `Packages/procthreetree/Rust/matsynth/` and `Packages/procthreetree/Rust/matsynth-ffi/`). See [`Packages/procthreetree/Licenses/Matsynth-MPL-2.0.txt`](Packages/procthreetree/Licenses/Matsynth-MPL-2.0.txt) and [`Packages/procthreetree/Licenses/Matsynth-NOTICE.txt`](Packages/procthreetree/Licenses/Matsynth-NOTICE.txt).

## Water Shader Lab / Realistic Water (`dxu/wobble-fx`, `dxu/water-shader-lab`)

Portions and adaptations in the Shallow Water system (`ShallowWater`,
`ShallowWaterSimulation`, `ShallowWaterSpray`, `ShallowWaterRenderFeature`,
`Engine/Modules/Rendering/Shaders/shallow_water_wave_propagate.comp`,
`Engine/Modules/Rendering/Shaders/shallow_water_wave_pack.comp`,
`Engine/Modules/Rendering/Shaders/shallow_water_wave_light_x.comp`,
`Engine/Modules/Rendering/Shaders/shallow_water_wave_light_z.comp`,
`Engine/Modules/Rendering/Shaders/shallow_water_surface.{vert,frag}`,
`Engine/Modules/Rendering/Shaders/shallow_water_sheet.{vert,frag}`, and
`Engine/Modules/Rendering/Shaders/shallow_water_droplet.{vert,frag}`) originate from
[dxu/wobble-fx/realistic-water](https://github.com/dxu/wobble-fx/tree/main/realistic-water)
(commit `d5b1d662859a0cbd421bcb8e885ae4158655eb4d`, successor to
[dxu/water-shader-lab](https://github.com/dxu/water-shader-lab) commit
`bf1067cab3e03102cfd21e085b76300ed6147f71`) under the MIT License (`Copyright (c) 2026 dxu`).
The procedural hash functions used in `shallow_water_surface.frag` originate from
[Hash without Sine](https://www.shadertoy.com/view/4djSRW) by David Hoskins
(`Copyright (c) 2014 David Hoskins`, MIT License). See
[`Licenses/WaterShaderLab-MIT.txt`](Licenses/WaterShaderLab-MIT.txt) for both verbatim
license notices.

## Intertidal (`jeantimex/Intertidal`)

The standalone `Packages/intertidal/` package vendors the 81 WGSL simulation and rendering shaders
verbatim under `Packages/intertidal/Assets/Shaders/` and ports the TypeScript orchestration
modules (`settings.ts`, `waves.ts`, `camera.ts`, `pace.ts`, `gpu.ts`, `rock.ts`, `sim.ts`,
`renderer.ts`) to native C++20 on `wgpu-native`. Originating from
[jeantimex/Intertidal](https://github.com/jeantimex/Intertidal) (commit
`4d6bd709b1a7a2be33e7452308049f58536fdccc`) under the MIT License
(`Copyright (c) 2026 Yong Su (jeantimex)`). See
[`Packages/intertidal/Licenses/Intertidal-MIT.txt`](Packages/intertidal/Licenses/Intertidal-MIT.txt)
for the verbatim license notice and [`Packages/intertidal/UPSTREAM.md`](Packages/intertidal/UPSTREAM.md)
for sync instructions.

## Ravine (`diffusionstudio/procedural-webgpu-vegitation`)

The `ravine` package vendors the Rust procedural geology, rainforest flora, shallow-water, and 3D
plunge-pool aeration simulation and all 41 WGSL shaders from
[diffusionstudio/procedural-webgpu-vegitation](https://github.com/diffusionstudio/procedural-webgpu-vegitation)
(commit `0aa45e9ddb3008472da2518be7f75d680aa9022c`) under the MIT License
(`Copyright (c) 2026 DIffusion Studio Inc.`). See
[`Packages/ravine/Licenses/Ravine-MIT.txt`](Packages/ravine/Licenses/Ravine-MIT.txt) for the
verbatim license notice and [`Packages/ravine/UPSTREAM.md`](Packages/ravine/UPSTREAM.md) for sync
and native adaptation notes.

## Compositor

Lucia Engine's macOS creative workspace optionally builds and bundles
[robbietilton/Compositor](https://github.com/robbietilton/Compositor/tree/0a00c3b8a9d3b63da80c869d5077548d2ad31bc2) (`v2.3.1`) under the MIT License;
the upstream license is staged at `Compositor.app/Contents/Resources/Upstream-LICENSE.txt`.

## AMD FidelityFX (Depth of Field, Lens, and Denoiser)

- **Depth of Field (`Packages/depth-of-field/`):** Compute implementation adapted from AMD FidelityFX Depth of Field (`v1.1.4`) under the MIT License (held back from `v2.x`, which moved to a proprietary binary-only license and removed Lens/DoF). See [`Packages/depth-of-field/LICENSE.txt`](Packages/depth-of-field/LICENSE.txt).
- **Lens / Film Grain (`Packages/film-simulation/`):** Derived from AMD FidelityFX SDK (`v1.1.4`) under the MIT License (held back from `v2.x`, which moved to a proprietary binary-only license and removed Lens/DoF). See [`Packages/film-simulation/LICENSE.txt`](Packages/film-simulation/LICENSE.txt).
- **Denoiser (`ThirdParty/FidelityFX-Denoiser/`):** MIT License. See [`ThirdParty/FidelityFX-Denoiser/LICENSE.txt`](ThirdParty/FidelityFX-Denoiser/LICENSE.txt).

## Runevision Erosion Filter (`ThirdParty/RunevisionErosionFilter/`)

Applied under the Mozilla Public License 2.0 (file-scope copyleft) to
`Engine/Modules/TerrainECS/Include/TerrainECS/Erosion/ErosionFilter.h`,
`Engine/Modules/TerrainECS/Source/Erosion/ErosionFilter.cpp`,
`Engine/Modules/CBTTerrain/Shaders/CBT/erosion_filter.glsl`, and
`Engine/Modules/CBTTerrain/Shaders/CBT/cbt_erosion_detail.glsl`. All four files
and the license text are staged verbatim in `ThirdPartyNotices/Runevision-Erosion-Filter/`.

## Slug (`ThirdParty/Slug/`)

MIT License. See [`ThirdParty/Slug/LICENSE-MIT`](ThirdParty/Slug/LICENSE-MIT) and
[`ThirdParty/Slug/NOTICE`](ThirdParty/Slug/NOTICE).

## Film stock example data

The 49 display LUTs in `Packages/film-stocks/Assets/Film Stocks` derive from the
[spektrafilm profiles](https://github.com/andreavolpato/spektrafilm/tree/3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/src/spektrafilm/data/profiles)
by Andrea Volpato (© 2026). The Film Lab and Lucia Film Lab teams calibrated
and labeled the tables. This opt-in package is distributed separately under
[CC BY-SA 4.0](Packages/film-stocks/Licenses/SPEKTRAFILM_LICENSE.txt).
Keep the license and [change record](Packages/film-stocks/Licenses/CHANGELOG.txt)
with the tables.

## Bundled Fonts (`Apps/Editor/Assets/Fonts/`)

- **Roboto:** Apache License 2.0.
- **Roboto Mono:** SIL Open Font License 1.1.
See [`Apps/Editor/Assets/Fonts/LICENSE.txt`](Apps/Editor/Assets/Fonts/LICENSE.txt).

## Test Content (`Tests/EditorHarness/rg2-gate1-content/Assets/Models/Duck/`)

The `Duck.glb` test fixture is used under the SCEA Shared Source License 1.0 (test harness
content only; not bundled in `Apps/Editor/Assets/`).

## wobble-fx Snow (`dxu/wobble-fx`)

Portions of Lucia Engine's snow noise, wind-sculpted drifts, sastrugi ledges, boot-sole SDF and
ragged plowed rims, triplanar crust grain, multi-bounce azure hollow occlusion, chromatic subsurface
scatter, forward-scatter sun phase, 5-facet prismatic glints, spindrift ribbons, airborne snow
scattering, persistent 2D track field (`SnowTrackField`), and 3D tileable Worley powder billow
generator (`GeneratePowderBillowSlice`) in `Engine/Modules/Rendering/Shaders/Includes/{snow_noise,snow_relief,snow_crystal,snow_surface}.glsl`,
`Engine/Modules/Rendering/Shaders/Surfaces/snow_cover.glsl`,
`Engine/Modules/Rendering/Shaders/VertexModifiers/snow_cover.glsl`,
`Engine/Modules/Rendering/Shaders/rain_streaks.{vert,frag}`,
`Engine/Include/Engine/Weather/SnowTrackField.h`, and
`Engine/Source/Engine/Weather/SnowTrackField.cpp` include adaptations from
[dxu/wobble-fx](https://github.com/dxu/wobble-fx/tree/main/snow) under the MIT License:

```text
MIT License

Copyright (c) 2026 dxu

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## PCG3D (`markjarzynski/PCG3D`)

The 3D integer hash used by `GeneratePowderBillowSlice` in
`Engine/Source/Engine/Weather/SnowTrackField.cpp` is adapted from
[markjarzynski/PCG3D](https://github.com/markjarzynski/PCG3D) (via `dxu/wobble-fx`,
`snow/docs/vendor/PCG3D-LICENSE.txt`) under the MIT License:

```text
PCG3D, https://github.com/markjarzynski/PCG3D

Copyright 2020 Mark Jarzynski & Marc Olano

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Procedural World & Rendering Packages (`maxliebscher/*`)

Lucia Engine vendors and ports the following MIT- and Apache-2.0-licensed packages under
`Packages/` (with full upstream license texts in each package's `Licenses/` folder and sync
metadata in `UPSTREAM.md`):

- **WeedsJS (`Packages/weeds-js/`, `Tools/Web/StandaloneThree/moss/upstream/`, `Apps/Editor/Include/SceneView/Moss/NativeMossBaker.h`, `Apps/Editor/Source/SceneView/Moss/NativeMossField.cpp`, `Apps/Editor/Source/SceneView/Moss/NativeMossGlb.cpp`):**
  [maxliebscher/WeedsJS](https://github.com/maxliebscher/WeedsJS/tree/281e926e51fc6820b292cac3c4196df556bc02d0) (commit `281e926e51fc6820b292cac3c4196df556bc02d0`; moss-brush subset from `61e89963`).
  Copyright (c) 2026 maxliebscher. MIT License — see [`Packages/weeds-js/Licenses/LICENSE.txt`](Packages/weeds-js/Licenses/LICENSE.txt).
  Includes beech scaffold layout adapted from ProcThreeTree (Copyright (c) 2026 SamG-Coder and contributors, MIT License) — see [`Packages/weeds-js/Licenses/NOTICE.txt`](Packages/weeds-js/Licenses/NOTICE.txt).
- **GeoloJS (`Packages/geolo-js/`):**
  [maxliebscher/GeoloJS](https://github.com/maxliebscher/GeoloJS/tree/ac594596854937c15bd9c7e39890cff769cb91df) (commit `ac594596854937c15bd9c7e39890cff769cb91df`).
  Copyright (c) 2026 Max Liebscher. MIT License — see [`Packages/geolo-js/Licenses/LICENSE.txt`](Packages/geolo-js/Licenses/LICENSE.txt).
- **WateryJS (`Packages/watery-js/`):**
  [maxliebscher/WateryJS](https://github.com/maxliebscher/WateryJS/tree/93e2b6f4452339f45f83230300f4d4af21786fb6) (commit `93e2b6f4452339f45f83230300f4d4af21786fb6`).
  Copyright (c) 2026 Max Liebscher and WateryJS contributors. MIT License — see [`Packages/watery-js/Licenses/LICENSE.txt`](Packages/watery-js/Licenses/LICENSE.txt).
- **Shadeland (`Packages/shadeland/`)**
  [xikhar/shadeland](https://github.com/xikhar/shadeland/tree/45ccfc130b6f379af496dc5bc85c6c103111ce75).
  Copyright (c) 2026 Shikhar. MIT license. The complete notice is in
  [Packages/shadeland/Licenses/LICENSE.txt](Packages/shadeland/Licenses/LICENSE.txt).
  Includes the procedural island, shaders, editing tools and package preview.
  The same license covers the waterfall brush and Highlands by lee101
  ([#1](https://github.com/xikhar/shadeland/pull/1), [#3](https://github.com/xikhar/shadeland/pull/3))
  and lighting looks and camera moves by Atakan Karsli ([#2](https://github.com/xikhar/shadeland/pull/2)).
  Exact revisions are recorded in [the package notes](Packages/shadeland/UPSTREAM.md).

- **GroundsJS (`Packages/grounds-js/`):**
  [maxliebscher/GroundsJS](https://github.com/maxliebscher/GroundsJS/tree/e15331abab63df9a1766f6d3fc99f84ce6c9c867) (commit `e15331abab63df9a1766f6d3fc99f84ce6c9c867`).
  Copyright 2026 Max Liebscher. Apache License 2.0 — see [`Packages/grounds-js/Licenses/LICENSE.txt`](Packages/grounds-js/Licenses/LICENSE.txt) and [`Packages/grounds-js/Licenses/NOTICE.txt`](Packages/grounds-js/Licenses/NOTICE.txt).
- **KonstruktJS (`Packages/konstrukt-js/`):**
  [maxliebscher/KonstruktJS](https://github.com/maxliebscher/KonstruktJS/tree/a001d2e64f0cf53687af5adfb78845dc4a6143d3) (commit `a001d2e64f0cf53687af5adfb78845dc4a6143d3`).
  Copyright (c) 2026 maxliebscher. MIT License — see [`Packages/konstrukt-js/Licenses/LICENSE.txt`](Packages/konstrukt-js/Licenses/LICENSE.txt).
  Includes Split Rail Fence Lab code under MIT License — see [`Packages/konstrukt-js/Licenses/SPLIT-RAIL-LICENSE.txt`](Packages/konstrukt-js/Licenses/SPLIT-RAIL-LICENSE.txt).
- **FireyJS (`Packages/firey-js/`):**
  [maxliebscher/FireyJS](https://github.com/maxliebscher/FireyJS/tree/9b89c5858d35d91600dbf154db921ae96ae3f1b9) (commit `9b89c5858d35d91600dbf154db921ae96ae3f1b9`).
  Copyright (c) 2026 Max Liebscher and FireyJS contributors. MIT License — see [`Packages/firey-js/Licenses/LICENSE.txt`](Packages/firey-js/Licenses/LICENSE.txt).
- **AlltagJS (`Packages/alltag-js/`):**
  [maxliebscher/AlltagJS](https://github.com/maxliebscher/AlltagJS/tree/92448b953ebe5ad3103120bccc48724094f626c2) (commit `92448b953ebe5ad3103120bccc48724094f626c2`).
  Copyright (c) 2026 maxliebscher. MIT License — see [`Packages/alltag-js/Licenses/LICENSE.txt`](Packages/alltag-js/Licenses/LICENSE.txt).
- **animaJS (`Packages/anima-js/`):**
  [maxliebscher/animaJS](https://github.com/maxliebscher/animaJS/tree/82d0bf20c10919cd3d7af8f607e614a604e2c905) (commit `82d0bf20c10919cd3d7af8f607e614a604e2c905`).
  Copyright (c) 2026 maxliebscher. MIT License — see [`Packages/anima-js/Licenses/LICENSE.txt`](Packages/anima-js/Licenses/LICENSE.txt) and [`Packages/anima-js/Licenses/THIRD_PARTY.md`](Packages/anima-js/Licenses/THIRD_PARTY.md).
- **optimize-three (`Packages/optimize-three/`):**
  [maxliebscher/optimize-three](https://github.com/maxliebscher/optimize-three/tree/58d87e7f330bd6be99c17ae641c2628914ceee8d) (commit `58d87e7f330bd6be99c17ae641c2628914ceee8d`).
  Copyright (c) 2026 Max Liebscher. MIT License — see [`Packages/optimize-three/Licenses/LICENSE.txt`](Packages/optimize-three/Licenses/LICENSE.txt).
- **AF-NTC (`Packages/afntc/`):**
  [maxliebscher/afntc](https://github.com/maxliebscher/afntc/tree/b5b3e2cd9fd3c6d35b8935ad74318cdbdba06703) (commit `b5b3e2cd9fd3c6d35b8935ad74318cdbdba06703`).
  Copyright (c) 2026 wrong-nebula. MIT License — see [`Packages/afntc/Licenses/LICENSE.txt`](Packages/afntc/Licenses/LICENSE.txt).
- **[Three.js](https://github.com/mrdoob/three.js/tree/r188) (0.188.0, built-in editor demo):**
  Copyright © 2010-2026 three.js authors. The editor ships the package with its MIT license at
  `Tools/ThreeJsDemo/three/LICENSE`. See the identical [license text](Packages/procthreetree/Licenses/ThreeJS-MIT.txt).
- **ThreeRT (`Packages/threejs-runtime/` compatibility API):**
  [meshy-dev/ThreeRT](https://github.com/meshy-dev/ThreeRT).
  MIT License — `@threert/three`, `@threert/three/path`, `@threert/three/hybrid`, and `@threert/scene` API compatibility shims over Lucia's `NativePathTracer` and `NativeWebGLRenderer`.
  The WebGPU implementation of [`@threert/three/batching`](https://github.com/meshy-dev/ThreeRT/tree/88b8dcfd5e6dd3a24b0204a5f00eaa30df23ed95/packages/three/src/batching)
  is bundled in `Packages/threejs-runtime/Core/ThirdParty/ThreeRTBatching.js`.
  Copyright (c) 2026 Meshy LLC. MIT License — see [`Packages/threejs-runtime/Licenses/ThreeRT.txt`](Packages/threejs-runtime/Licenses/ThreeRT.txt).

## JasperEngine & Adopted MIT Components

The following standalone modules and algorithms include ports or adaptations from [Arakuma-Studio/JasperEngine](https://github.com/Arakuma-Studio/JasperEngine) (forked from [Doriax](https://github.com/doriaxengine/doriax), MIT License) and the MIT-licensed upstream projects it incorporates:

- **JasperEngine / Doriax** (`Tools/Docker/llvmpipe-guard/`, `Engine/Modules/SpriteNormals/`, `Engine/Modules/TextureSynthesis/`, `Engine/Modules/TitleArt/`, `Engine/Modules/Dialogue/`, `Engine/Modules/Lattice/`): MIT License, Copyright (c) Eduardo Doria and contributors.
- **spritefusion-sprite-normals** (`Engine/Modules/SpriteNormals/`): [Hugo-Dz/spritefusion-sprite-normals](https://github.com/Hugo-Dz/spritefusion-sprite-normals) (commit `d14b067`). MIT License, Copyright (c) 2026 Hugo Duprez.
- **texture-synthesis** (`Engine/Modules/TextureSynthesis/`): [EmbarkStudios/texture-synthesis](https://github.com/EmbarkStudios/texture-synthesis) (v0.8.2, commit `22825ec`). Used under the MIT License, Copyright (c) 2019 Embark Studios.
- **Aseprite Document IO** (`Engine/Modules/Sprite2D/Source/PixelArt/AsepriteImporter.cpp`): MIT License, Copyright (c) 2019-2025 Igara Studio S.A., Copyright (c) 2001-2018 David Capello.
- **spryte** (`Engine/Modules/Sprite2D/Source/PixelArt/PixelSnap.cpp`): [debuffjp/spryte](https://github.com/debuffjp/spryte). MIT License, Copyright (c) 2026 debuff contributors.
- **CORTAO** (`Engine/Modules/Rendering/Include/Rendering/PostProcess/CortaoLut.h`, `CortaoConfig.h`, `Shaders/AmbientOcclusion/cortao.comp`): [theagentd/CORTAO](https://github.com/theagentd/CORTAO) (commit `420b168`). MIT License, Copyright (c) 2026 Daniel Isheden.
- **Dynamic Lighting** (`Engine/Modules/Rendering/Source/Lighting/DynamicLightEffects.cpp`, `Shaders/Includes/light_patterns.glsl`): [Henry00IS/DynamicLighting](https://github.com/Henry00IS/DynamicLighting) (commit `e2a51ad`). MIT License, Copyright (c) 2022-2024 Henry de Jongh.
- **Transvoxel Algorithm Data Tables** (`Engine/Modules/VoxelVolume/Source/TransvoxelTablesRaw.inc`): [transvoxel.org](https://transvoxel.org/). MIT License, Copyright (c) 2009 Eric Lengyel.

```text
MIT License

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Surface Track, Rut, Dust, and Spray Models (`diffusionstudio/fuji-drift`)

The unified surface deformation, rut, skid-mark, carry-over, dust plume, and spray models in
`Engine/Include/Engine/Weather/MultiSurfaceDeformationField.h`,
`Engine/Source/Engine/Weather/MultiSurfaceDeformationField.cpp`,
`Engine/Include/Engine/Weather/MultiSurfaceDeformationAbi.h`,
`Engine/Source/Engine/Weather/MultiSurfaceDeformationAbi.cpp`, and
`Engine/Modules/Rendering/Shaders/Includes/surface_deformation.glsl` are adapted from
[diffusionstudio/fuji-drift](https://github.com/diffusionstudio/fuji-drift)
(`src/tracks.ts`, `src/ruts.ts`, `src/dust.ts`, and `src/spray.ts`) under the MIT License:

```text
MIT License

Copyright (c) 2026 Diffusion Studio Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Diffusion Studio — Procedural Drift Vehicle & Audio (`diffusionstudio/fuji-drift`)

Lucia Engine's deterministic 120 Hz drift vehicle dynamics, powertrain, replay verification, chase camera, exhaust afterfire envelope, and procedural inline-six / multi-surface tire audio synthesizer in `Engine/Modules/Physics/Include/Physics/DriftVehicleModel.h`, `Engine/Modules/Physics/Source/DriftVehicleModel.cpp`, `Engine/Modules/Physics/Include/Physics/DriftVehicleAbi.h`, `Engine/Modules/Physics/Source/DriftVehicleAbi.cpp`, `Engine/Modules/PhysicsECS/Include/PhysicsECS/Components/DriftVehicleController.h`, `Engine/Modules/PhysicsECS/Include/PhysicsECS/Systems/DriftVehicleSystem.h`, `Engine/Modules/PhysicsECS/Source/Systems/DriftVehicleSystem.cpp`, `Engine/Modules/Audio/Include/Audio/VehicleAudioSynth.h`, `Engine/Modules/Audio/Source/VehicleAudioSynth.cpp`, `Engine/Modules/Audio/Include/Audio/VehicleAudioAbi.h`, and `Engine/Modules/Audio/Source/VehicleAudioAbi.cpp` include adaptations from [diffusionstudio/fuji-drift](https://github.com/diffusionstudio/fuji-drift) under the MIT License:

```text
MIT License

Copyright (c) 2026 Diffusion Studio Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## DirectX Headers and DirectX Shader Compiler (Windows DX12 backend)

- **DirectX-Headers (`microsoft/DirectX-Headers`):** Used via vcpkg on Windows for the optional DirectX 12 backend under the MIT License (`Copyright (c) Microsoft Corporation`).
- **DirectX Shader Compiler (`microsoft/DirectXShaderCompiler`):** Used via vcpkg on Windows for HLSL Shader Model 6.6 to DXIL compilation under the University of Illinois/NCSA Open Source License (`Copyright (c) Microsoft Corporation`).
- **Slang (`shader-slang/slang`):** Used via vcpkg on desktop platforms for embedded Slang shader compilation to SPIR-V under the Apache License 2.0 with LLVM Exception (`https://github.com/shader-slang/slang`).

## VoxaGame (`VoxaAILabs/VoxaGame`)

Lucia Engine's CreatorSession architecture (`Packages/ai-assistant/Editor/CreatorSession/`, `Tools/QA/candidate_playtest_guard.py`, `Tools/QA/generation_eval.py`, `Tools/QA/player_guard_runner.py`, `mcp/src/tools/creator-session.ts`, and `docs/ai/CREATOR_SESSION_ARCHITECTURE.md`) is an original clean-room implementation written for Lucia Engine. No source code was copied from VoxaGame; its architectural concepts (unified `EditCommand`, four-pointer session separation, isolated candidate promotion/rollback, persistent project-level asset jobs, scoped compilation receipts, schema-driven live tuning with state-bound playtest feedback, and unblended 4-axis generation evals) were inspired by the public architecture documentation and ADRs in [VoxaAILabs/VoxaGame](https://github.com/VoxaAILabs/VoxaGame) (`docs/ARCHITECTURE-MVP.md` and `docs/adr/`).

VoxaGame is licensed under the Apache License, Version 2.0. Its `NOTICE` text is preserved below for attribution:

```text
VoxaGame
Copyright 2026 VoxaGame Contributors

This product includes software developed for VoxaGame
(https://github.com/VoxaAILabs/VoxaGame).

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
```

## Glowing Plankton (`Aureliengmz/Glowing-plankton`)

`Packages/glowing-plankton/` ports the shaders, simulation logic, and assets from
[Aureliengmz/Glowing-plankton](https://github.com/Aureliengmz/Glowing-plankton)
(commit `c324005acc6c01a8ce7f3bfbf085be79a236331f`) under the MIT License
(`Copyright (c) 2027 Lumaris`), bundled verbatim in
`Packages/glowing-plankton/Licenses/LICENSE.txt`. The shader hash helpers
(`hash12`, `hash32`) are from David Hoskins's *Hash without Sine* (MIT License,
`Copyright (c) 2014 David Hoskins`). Bundled scanned rock, pebble, and night-sky
assets (`coast_rocks_05`, `coast_land_rocks_02`, `boulder_01`, `peb`, `milky`)
are from [Poly Haven](https://polyhaven.com) under CC0 1.0 Universal.

## Ajian Motion (`Ajian-Motion/ajian-motion`)

`Packages/ajian-motion/Assets/Motions/index.csv` is bundled verbatim from
[Ajian-Motion/ajian-motion](https://github.com/Ajian-Motion/ajian-motion) under
the MIT License (`Motions/LICENSE`). Individual MIT-licensed BVH motion clips
are fetched on demand at runtime from the
[lucia-engine/ajian-motion](https://github.com/lucia-engine/ajian-motion) mirror
into the user's project under `Assets/Exports/AjianMotion/Library/`.

```text
MIT License

Copyright (c) 2026 Ajian Motion contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### NeDO.cpp (`Packages/nedo-baker/`)

`Packages/nedo-baker/` adapts **NeDO.cpp** v0.7.1
([uraimo/NeDO.cpp](https://github.com/uraimo/NeDO.cpp), commit
`9c7ebd77db4813e1cab2c1bc62444a0c8fe61644`), including its 44 WGSL compute shaders,
4 pretrained checkpoints (`nedo-2026-12-{05,08}.{fp16,fp32}.nedw`), and CPU scene/BVH/bake/analysis/export
sources, under the Apache License, Version 2.0. The full license text and upstream `NOTICE`
(covering Umberto Raimondi, the NeDO authors, and Newton Physics Engine / Newton Neural) are
bundled in `Packages/nedo-baker/Licenses/Apache-2.0.txt` and `Packages/nedo-baker/Licenses/NOTICE`.

### TreadmarksJS (`Packages/treadmarks-js/`)

`Packages/treadmarks-js/` bundles and adapts **TreadmarksJS** v0.1.0
([lucia-engine/TreadmarksJS](https://github.com/lucia-engine/TreadmarksJS), commit
`49f4bdd7c42af6c4daadf1a1713e6e8a277796af`), preserving the upstream Three.js ES module
sources under `Packages/treadmarks-js/upstream/` and providing a native C++20 deformable
surface port under `Packages/treadmarks-js/Native/`. The full upstream license and `NOTICE`
are bundled in `Packages/treadmarks-js/Licenses/TreadmarksJS-MIT.txt` and
`Packages/treadmarks-js/Licenses/NOTICE`.

```
MIT License

Copyright (c) 2026-2027 Max Liebscher

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Trademarks

All third-party product names, trademarks, and registered trademarks referenced in notices or
compatibility documentation belong to their respective owners. Lucia Engine is not affiliated
with, endorsed by, or sponsored by those third parties.
