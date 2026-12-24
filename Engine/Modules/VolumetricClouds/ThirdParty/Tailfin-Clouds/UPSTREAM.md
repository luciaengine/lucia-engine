# Tailfin (`felixpy/tailfin`) Volumetric Clouds Provenance

This module ports the procedural volumetric cloud system from Felix Yang's
`tailfin` project to Lucia Engine's render-graph pipeline.

- Upstream: https://github.com/felixpy/tailfin
- Commit: `c9e70a3bd` (includes PR #25)
- License: MIT (see `LICENSE` in this directory and `Licenses/Tailfin-MIT.txt`)

Ported faithfully:
- **Procedural textures (`cloud-noise.ts`, `cloud-sampling.ts`)**: `96^3` periodic
  Worley + Perlin-Worley macro shape noise, `64^3` curl-warped detail erosion +
  curl vector field, `256^2` domain-warped synoptic weather map (coverage, tower,
  top height, fine modulation), and `64^2` periodic 4-channel void-and-cluster
  blue-noise rank tile with the 8x balanced subpixel offset sequence.
- **Toroidal reusable cascade windows (`cloud-window.ts`, `cloud-volume.ts`,
  `cloud-density-shader.ts`)**: `256x256x56` (`160 m` spacing) near cascade and
  `208x208x32` (`1200 m` spacing) far cascade using toroidal wrap addressing and
  `keepField` / sun-inset `keepLight` reuse boxes across snap steps so only newly
  exposed slices and shadow-affected borders rebake.
- **Internal cloud motion (`cloud-motion.ts`)**: wind-driven shear, vertical lift,
  roll/cell tilt (`TailfinCloudDisplacement` / `TailfinAdvect`), animated 3D eddy
  scrolling and curl weight (`cloudEddy`), and per-frame deformation reprojection
  (`cloudFlowStep`) in the temporal resolve pass.
- **Optical light & 3D diffuse multi-scatter caches (`cloud-volume.ts`)**:
  single curved solar march with early termination, 4-tap upper sky and 4-tap lower
  bounce cover, pre-baked local sun field margin (`.a` at `+52 m`), and
  4x-downsampled 6-neighbor toroidal diffuse caches (`CloudNearDiffuse`
  `64x64x14`, `CloudFarDiffuse` `52x52x8`).
- **Scattering, shafts, and primary raymarch (`cloud-scattering.ts`,
  `cloud-shafts.ts`, `cloud-raymarch-shader.ts`)**: paraboloid Earth-curved
  shell intersection, up-to-132-iteration adaptive stride with staggered clear-air
  skip, boundary backtrack, and coarse-hit revisit, 4-octave LOD-softened curl
  detail erosion, single-tap detail local light modulation using the baked margin,
  3-order phase and multi-order radiance, once-per-ray `TailfinCloudIndirect` fill
  and deferred Rayleigh/aerosol/limb aerial perspective, crepuscular light shafts,
  and sheared rain curtains.
- **Temporal resolve (`cloud-resolve-shader.ts`)**: 3x3 log-depth-aware spatial
  denoise, wind + internal-deformation reprojection through `ge_prevViewProjRel`,
  5-tap Catmull-Rom history resampling, and Karis-weighted YCoCg variance clipping.
- **Sky/cloud lighting palette (`sky-shader.ts`)**: daytime, golden-hour, dawn,
  overcast ceiling, storm, and night ambient/bounce palette curves scaled to
  Lucia's scene-linear sun illuminance.

Deliberate adaptations for Lucia Engine:
- **Coordinate system & depth**: ported from WebGPU/Three.js TSL (right-handed,
  0..1 forward depth) to Vulkan/GLSL 450 in Lucia's left-handed (`+Z` forward,
  `+Y` up), reverse-Z (`1.0` near, `0.0` far) render-origin-relative frame
  (`ViewParams.ge_cameraPosRel`, `ge_invViewRel`, `ge_prevViewProjRel`).
- **3D cascade Z clamping**: Vulkan `LinearRepeat` repeats on all three axes, so
  `TailfinCascadeUVW`, `volumetric_clouds_light_bake.comp`, and
  `volumetric_clouds_diffuse_bake.comp` clamp `.z` to `[0.5 / layers, 1.0 - 0.5 / layers]`
  while repeating seamlessly across XY.
- **Temporal resolve output**: `VolumetricCloudsMarch` and
  `VolumetricCloudsResolve` run as single-attachment full-width passes matching
  Lucia's `FullscreenShader` / `TemporalFullscreenShader` nodes (without upstream's
  half-width interleaved checkerboard or second `CloudMeta` / `prevDistance` MRT
  attachments); `VolumetricCloudsFrontMask` handles foreground blending.
- **General-engine scope**: upstream's aircraft-specific airframe bounding sphere
  and cockpit wing strobe lighting are omitted because Lucia is a general-purpose
  engine.
- **Pre-exposure & height fog**: `volumetric_clouds_composite.frag` composites
  premultiplied cloud radiance multiplied by `GE_PreExposure()` alongside
  Lucia's `GE_HeightFogAtPixel` term, and `volumetric_clouds_front_mask.frag`
  supplies `(transmittance, hitDistanceMeters)` to blended/transmissive geometry.
- **Component & weather mapping**: driven by `Components::VolumetricClouds` and
  `PostProcessSettings`, coupled to the shared world wind vector and
  `VolumetricCloudsWorldCouplingNode` (overhead cloud shadow map and
  upper-hemisphere reflection panorama for IBL).
