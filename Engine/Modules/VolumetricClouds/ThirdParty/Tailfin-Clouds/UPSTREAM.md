# Tailfin (`felixpy/tailfin`) Volumetric Clouds Provenance

This module ports the procedural volumetric cloud system from Felix Yang's
`tailfin` project to Lucia Engine's render-graph pipeline.

- Upstream: https://github.com/felixpy/tailfin
- Commit: `e2657eb5ff35d0496da327ee2622bd157b9dbe47`
- License: MIT (see `LICENSE` in this directory and `Licenses/Tailfin-MIT.txt`)

Ported faithfully:
- **Procedural textures (`cloud-noise.ts`, `cloud-sampling.ts`)**: `96^3` periodic
  Worley + Perlin-Worley macro shape noise, `64^3` curl-warped detail erosion +
  curl vector field, `256^2` domain-warped synoptic weather map (coverage, tower,
  top height, fine modulation), and `64^2` periodic 4-channel void-and-cluster
  blue-noise rank tile with the 8x balanced subpixel offset sequence.
- **Two-cascade cloud field & optical-path light caches (`cloud-volume.ts`,
  `cloud-density-shader.ts`)**: `256x256x56` (`160 m` spacing) near cascade and
  `208x208x32` (`1200 m` spacing) far cascade baked on demand by compute shaders
  when weather or snapped cascade origin changes, plus 18-step curved solar +
  11-step vertical sky optical-path transmittance baking.
- **Scattering, shafts, and primary raymarch (`cloud-scattering.ts`,
  `cloud-shafts.ts`, `cloud-raymarch-shader.ts`)**: paraboloid Earth-curved
  shell intersection, adaptive footprint stride with empty-space skipping and
  coarse-hit revisit, 4-octave LOD-gated curl detail erosion, local 2-tap sun +
  vertical sky self-shadowing, 3-order phase function and multi-order radiance,
  cloud-internal lightning scattering, Rayleigh/aerosol/limb aerial perspective,
  crepuscular light shafts, and sheared rain curtains.
- **Temporal resolve (`cloud-resolve-shader.ts`)**: 3x3 log-depth-aware spatial
  denoise, advected wind reprojection through `ge_prevViewProjRel`, 5-tap
  Catmull-Rom history resampling, and Karis-weighted YCoCg variance clipping.
- **Sky/cloud lighting palette (`sky-shader.ts`)**: daytime, golden-hour, dawn,
  overcast ceiling, storm, and night ambient/bounce palette curves scaled to
  Lucia's scene-linear sun illuminance.

Deliberate adaptations for Lucia Engine:
- **Coordinate system & depth**: ported from WebGPU/Three.js TSL (right-handed,
  0..1 forward depth) to Vulkan/GLSL 450 in Lucia's left-handed (`+Z` forward,
  `+Y` up), reverse-Z (`1.0` near, `0.0` far) render-origin-relative frame
  (`ViewParams.ge_cameraPosRel`, `ge_invViewRel`, `ge_prevViewProjRel`).
- **Pre-exposure & height fog**: `volumetric_clouds_composite.frag` composites
  premultiplied cloud radiance multiplied by `GE_PreExposure()` alongside
  Lucia's `GE_HeightFogAtPixel` term, and `volumetric_clouds_front_mask.comp`
  supplies `(transmittance, hitDistanceMeters)` to blended/transmissive geometry.
- **Component & weather mapping**: driven by the existing `Components::VolumetricClouds`
  and `PostProcessSettings` parameters (`Altitude`, `Thickness`, `DensityOffset`,
  `DensityMultiplier`, `DetailNoiseWeight`, `LightAbsorptionThroughCloud`,
  `LightAbsorptionTowardSun`, `DarknessThreshold`, `RainSettingsEffect::LensRainIntensity`)
  and coupled to `VolumetricCloudsWorldCouplingNode` (overhead cloud shadow map and
  upper-hemisphere reflection panorama for IBL).
