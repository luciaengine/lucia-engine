# Specialty Showcase Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or unclear-license source code, shaders, or assets were copied or adapted.**

Every external reference below with GPL, AGPL, proprietary, or unclear licensing was explicitly excluded from code reuse and re-implemented solely from public mathematical, physical, and algorithmic specifications.

## Catalog of All 38 BlueprintBin References

### Optical & Spectral (10)

| # | BlueprintBin Slug | URL | Capability | Provenance |
| --- | --- | --- | --- | --- |
| 1 | `/black-hole-lensing` | `https://blueprintbin.com/black-hole-lensing` | Schwarzschild null-geodesic deflection & accretion disk blackbody color evaluator | 100% clean-room MIT original |
| 2 | `/procedural-nebula-skies` | `https://blueprintbin.com/procedural-nebula-skies` | Layered fBM volumetric emission nebula and starfield radiance evaluator | 100% clean-room MIT original |
| 3 | `/iridescent-gemstone-shading` | `https://blueprintbin.com/iridescent-gemstone-shading` | Snell refraction, Cauchy RGB dispersion, and thin-film Fresnel interference | 100% clean-room MIT original |
| 4 | `/procedural-feather-rendering` | `https://blueprintbin.com/procedural-feather-rendering` | Barb/rachis directional anisotropic glint and barbule alpha profile | 100% clean-room MIT original |
| 5 | `/analytic-sphere-soft-shadows` | `https://blueprintbin.com/analytic-sphere-soft-shadows` | Solid-angle sphere-occluder soft shadow visibility factor | 100% clean-room MIT original |
| 6 | `/spectral-light-transport` | `https://blueprintbin.com/spectral-light-transport` | Multi-wavelength hero-sampling transmittance and CIE XYZ integration | 100% clean-room MIT original |
| 7 | `/spectral-sky-color-conversion` | `https://blueprintbin.com/spectral-sky-color-conversion` | Rayleigh/Mie spectral radiance to linear sRGB via CIE matching fits | 100% clean-room MIT original |
| 8 | `/caustic-photon-mapping` | `https://blueprintbin.com/caustic-photon-mapping` | Refractive ray caustic splat accumulation and density normalization | 100% clean-room MIT original |
| 9 | `/baked-palette-ramp-lighting` | `https://blueprintbin.com/baked-palette-ramp-lighting` | N·L and shadow quantized palette ramp lookup with ordered dithering | 100% clean-room MIT original |
| 10 | `/room-daylight-estimation` | `https://blueprintbin.com/room-daylight-estimation` | Solid-angle window sky-factor irradiance estimator | 100% clean-room MIT original |

### Media & Sprites (6)

| # | BlueprintBin Slug | URL | Capability | Provenance |
| --- | --- | --- | --- | --- |
| 11 | `/analog-tape-dub-emulation` | `https://blueprintbin.com/analog-tape-dub-emulation` | Wow/flutter pitch wobble, soft tape saturation, bandwidth smear, and hiss | 100% clean-room MIT original |
| 12 | `/video-scan-processor` | `https://blueprintbin.com/video-scan-processor` | Scanline mask, phosphor persistence decay, and horizontal jitter pass | 100% clean-room MIT original |
| 13 | `/sprite-stacking-renderer` | `https://blueprintbin.com/sprite-stacking-renderer` | Rotated slice-layer offset projection and depth-sorted compositing | 100% clean-room MIT original |
| 14 | `/sprite-geometry-reconstruction` | `https://blueprintbin.com/sprite-geometry-reconstruction` | Alpha contour tracing, simplification, and ear-clipped hull triangulation | 100% clean-room MIT original |
| 15 | `/turntable-sprite-caching` | `https://blueprintbin.com/turntable-sprite-caching` | LRU quantized yaw-angle sprite cache with hit/miss telemetry | 100% clean-room MIT original |
| 16 | `/duplicate-frame-suppression` | `https://blueprintbin.com/duplicate-frame-suppression` | Perceptual difference hash and SAD delta duplicate-frame suppression | 100% clean-room MIT original |

### Physics, Camera & Geometry (11)

| # | BlueprintBin Slug | URL | Capability | Provenance |
| --- | --- | --- | --- | --- |
| 17 | `/fixed-step-flight-physics` | `https://blueprintbin.com/fixed-step-flight-physics` | Lift/drag/thrust/torque aerodynamic rigid-body integrator | 100% clean-room MIT original |
| 18 | `/traffic-collision-handoff` | `https://blueprintbin.com/traffic-collision-handoff` | Kinematic-to-dynamic handoff on impact impulse threshold | 100% clean-room MIT original |
| 19 | `/exact-primitive-intersection-tests` | `https://blueprintbin.com/exact-primitive-intersection-tests` | Segment, triangle, AABB, sphere, and OBB intersection predicates | 100% clean-room MIT original |
| 20 | `/curved-shape-contact-generation` | `https://blueprintbin.com/curved-shape-contact-generation` | Analytic sphere, capsule, and cylinder contact manifold generator | 100% clean-room MIT original |
| 21 | `/terrain-aware-ski-camera` | `https://blueprintbin.com/terrain-aware-ski-camera` | Slope-aligned pitch and terrain-clearance smoothing camera rig | 100% clean-room MIT original |
| 22 | `/named-camera-views` | `https://blueprintbin.com/named-camera-views` | Named pose presets with smooth cubic interpolation and blend weights | 100% clean-room MIT original |
| 23 | `/free-camera-override` | `https://blueprintbin.com/free-camera-override` | Non-destructive free-camera takeover and handback stack | 100% clean-room MIT original |
| 24 | `/timber-joinery-cutting` | `https://blueprintbin.com/timber-joinery-cutting` | Mortise/tenon and dovetail boolean profile CSG cut generator | 100% clean-room MIT original |
| 25 | `/silhouette-voxel-carving` | `https://blueprintbin.com/silhouette-voxel-carving` | Multi-view orthographic silhouette intersection voxel carving | 100% clean-room MIT original |
| 26 | `/slab-split-grid-solving` | `https://blueprintbin.com/slab-split-grid-solving` | Axis-aligned slab subdivision grid layout solver | 100% clean-room MIT original |
| 27 | `/physarum-slime-mold` | `https://blueprintbin.com/physarum-slime-mold` | Multi-agent sense/turn/deposit/diffuse/decay trail simulation | 100% clean-room MIT original |

### Gameplay Systems & Tools (11)

| # | BlueprintBin Slug | URL | Capability | Provenance |
| --- | --- | --- | --- | --- |
| 28 | `/headless-balance-testing` | `https://blueprintbin.com/headless-balance-testing` | Monte Carlo combat/economy win-rate and DPS variance simulator | 100% clean-room MIT original |
| 29 | `/reversible-game-state` | `https://blueprintbin.com/reversible-game-state` | Delta-based immutable undo/redo game state stack | 100% clean-room MIT original |
| 30 | `/seeded-scenario-replay` | `https://blueprintbin.com/seeded-scenario-replay` | Deterministic PRNG input log recorder and bit-exact replay verifier | 100% clean-room MIT original |
| 31 | `/energy-turn-system` | `https://blueprintbin.com/energy-turn-system` | Energy-budget action queue turn scheduler | 100% clean-room MIT original |
| 32 | `/wanted-level-system` | `https://blueprintbin.com/wanted-level-system` | Heat accumulation, tier escalation, decay, and line-of-sight cooldown | 100% clean-room MIT original |
| 33 | `/plate-armor-penetration` | `https://blueprintbin.com/plate-armor-penetration` | Oblique impact effective thickness and penetration probability | 100% clean-room MIT original |
| 34 | `/in-world-pet-controls` | `https://blueprintbin.com/in-world-pet-controls` | Point-and-command companion state machine (Follow/Stay/Fetch/Guard) | 100% clean-room MIT original |
| 35 | `/text-name-generation` | `https://blueprintbin.com/text-name-generation` | Seeded Markov syllable procedural name generator | 100% clean-room MIT original |
| 36 | `/procedural-pixel-creatures` | `https://blueprintbin.com/procedural-pixel-creatures` | Genome-driven symmetric pixel-art creature sprite synthesizer | 100% clean-room MIT original |
| 37 | `/procedural-reef-organisms` | `https://blueprintbin.com/procedural-reef-organisms` | Radial branching coral L-system and tentacle SDF organism generator | 100% clean-room MIT original |
| 38 | `/script-type-inference` | `https://blueprintbin.com/script-type-inference` | Hindley-Milner unification type inferencer with let-polymorphism | 100% clean-room MIT original |

## Module Layout

- `Native/OpticalAndSpectral.{h,cpp}`: Group 1 evaluators (10 slugs).
- `Native/MediaAndSprites.{h,cpp}`: Group 2 evaluators (6 slugs).
- `Native/PhysicsCameraAndGeometry.{h,cpp}`: Group 3 evaluators (11 slugs).
- `Native/GameplaySystemsAndTools.{h,cpp}`: Group 4 evaluators (11 slugs).
- `Native/SpecialtyShowcaseCatalog.{h,cpp}`: Unified catalog metadata and deterministic self-check runners for all 38 evaluators.
- `Native/SpecialtyShowcaseModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/SpecialtyShowcasePanel.{h,cpp}`: Native `Editor::AssetBoundDockPanel` with category filtering, module selection, single-demo execution, full 38-check runner, and `Editor::IPanelUndoRedo` integration.
- `Editor/SpecialtyShowcaseEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/`: Theme-variable-driven UXML, single-selector CSS stylesheets, and monochrome toolbar SVG icon.
- `Tests/SpecialtyShowcaseTests.cpp`: Google Test suite verifying concrete numerical behavior, determinism, and NaN/Inf safety across all 38 evaluators.

## License Compliance

No external code, shaders, or assets were copied or adapted. No GPL, AGPL, proprietary, or unclear-license dependency is introduced, and no `THIRD_PARTY_NOTICES.md` entry is required.
