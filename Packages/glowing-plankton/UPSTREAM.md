# Glowing Plankton — Upstream Mapping

- **Upstream repository:** https://github.com/Aureliengmz/Glowing-plankton
- **Commit:** `c324005acc6c01a8ce7f3bfbf085be79a236331f`
- **License:** MIT (`Copyright (c) 2027 Lumaris`), see `Licenses/LICENSE.txt`.
- **Assets:** Poly Haven CC0 textures and scanned rocks (`rocks.bin`, `rocks.json`, `stars.bin`, `shore.png`, `milky.jpg`, `peb_{d,n}.jpg`, `coast_rocks_05_{d,n}.jpg`, `coast_land_rocks_02_{d,n}.jpg`, `boulder_01_{d,n}.jpg`). Web fallback `still.jpg` and web font `title.woff2` are intentionally omitted.

## Architecture & Shader Mapping

All 21 WebGL 2 shader stages from upstream `src/shaders.js` are ported directly to Vulkan 1.2 GLSL (`#version 450`) in `Assets/Shaders/`, compiled via `glslc` and embedded into `GlowingPlanktonShaders.inl`:

| Stage | Upstream | Lucia Shader | Purpose |
| --- | --- | --- | --- |
| Fullscreen VS | `VS` | `gp_fullscreen.vert` | Fullscreen triangle, `(0,0)` top-left UV |
| Swell Spectrum | `FS_SPEC` | `gp_spec.frag` | 256×256 Tessendorf ocean spectrum |
| Swell FFT | `FS_FFT` | `gp_fft.frag` | 256×256 radix-2 Stockham butterfly |
| Swell Resolve | `FS_RESOLVE` | `gp_resolve.frag` | Height, slope, slope-variance resolve |
| Dispersion Low | `FS_RLOW` | `gp_rlow.frag` | Wide bands from mips 2..6 (¼-res) |
| Interactive Waves | `FS_RIPPLE` | `gp_ripple.frag` | 60 Hz dispersive height field + hollows + impacts |
| Ripple Normals | `FS_RIPN` | `gp_ripn.frag` | Height, slope, velocity pack |
| Current Advection | `FS_ADV` | `gp_adv.frag` | 2D fluid advection + vorticity confinement + strokes |
| Current Projection | `FS_DIV`/`JAC`/`GRAD` | `gp_div`/`jac`/`grad.frag` | Incompressible Jacobi projection |
| Plankton Field | `FS_PLK` | `gp_plk.frag` | Flash (0.17s), afterglow (1.0s), reserve (7.0s) |
| Spark Simulation | `FS_PART` | `gp_part.frag` | GPU spark particle advection & respawn |
| Night Sky Bake | `FS_SKYBAKE` | `gp_skybake.frag` | Milky Way, twilight, clouds, ridge, 6 lamps |
| Scanned Rocks | `VS_ROCK`/`FS_ROCK` | `gp_rock.{vert,frag}` | Normal map, wetness, mip glow, water film |
| Water Ray-March | `FS_WATER` | `gp_water.frag` | MRT HDR color + ray distance `t` |
| Stars | `VS_STAR`/`FS_STAR` | `gp_star.{vert,frag}` | Instanced quads for 5,200 catalog stars |
| Spark Draw | `VS_PART`/`FS_PARTD` | `gp_partd.{vert,frag}` | Instanced quads occluded by rock depth |
| Splash Drops | `VS_DROP`/`FS_DROP` | `gp_drop.{vert,frag}` | Velocity-stretched instanced quads |
| Bloom Pyramid | `FS_DOWN`/`FS_UP` | `gp_down`/`up.frag` | 6-level Karis downsample + additive tent upsample |
| Composite | `FS_FINAL` | `gp_composite.{vert,frag}` | FXAA, bloom, vignette, ACES, grain, Reverse-Z depth |

## Coordinate Conventions

- Plankton simulation space is right-handed Y-up looking toward `-Z` (matching upstream).
- Lucia world space is left-handed Y-up looking toward `+Z`.
- Entity-local conversion maps `(x, y, z)` between Lucia and Plankton via `z -> -z` (same convention as `Packages/shadeland`).
- Positive Vulkan viewport `(0, 0, w, h)` uses `vUv = (0, 0)` top-left across all 2D simulation passes; `gp_water.frag` flips `ndc.y = 1.0 - vUv.y * 2.0`, and `uVP` sets `proj[1][1] = -1.0 / tanHalf` with depth `[0, 1]`.
- `GL_POINTS` passes (`star`, `partd`, `drop`) are rendered as instanced 2-triangle quads (`Draw(6, count)`) to avoid MoltenVK point-size caps and `gl_PointCoord` origin differences.
