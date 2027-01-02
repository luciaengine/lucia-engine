# Upstream Provenance — `treadmarks-js`

Dual-target integration of **TreadmarksJS** providing both a native Lucia C++20 port and full Three.js web compatibility.

- **Upstream repository:** `https://github.com/lucia-engine/TreadmarksJS.git`
- **Upstream version / commit:** `0.1.0` / `49f4bdd7c42af6c4daadf1a1713e6e8a277796af`
- **License:** MIT License (see `Licenses/TreadmarksJS-MIT.txt` and `Licenses/NOTICE`)
- **Copyright:** Copyright (c) 2026-2027 Max Liebscher

## Dual-Target Layout

- **Three.js Compatibility (`upstream/` & `web/index.mjs`):**
  - `upstream/`: Verbatim upstream ES modules (`src/`, `src/terrain/`, `src/nodes/`) with TypeScript definitions, `LICENSE`, and `NOTICE`.
  - `web/index.mjs`: Three.js web-export wrapper re-exporting all upstream entry points (`createTerrainTracks`, `createSurfaceMarks`, `createGroundEffects`, `createGroundContacts`, `createPickup`, `impactWaves`, `footfallStream`, `createSoles`, `tyreStream`, `fillStep`, `footSound`, `imprintFromContact`, `imprintTile`) plus Lucia scene-preset helpers (`TREADMARKS_PRESETS`, `createLuciaTreadmarksPreset`).
- **Native Lucia Port (`Native/` & `Editor/`):**
  - `Native/`: C++20 heightfield deformation & multi-level track solver (asphalt, snow, clay, dust/sand, leaves, puddle), tyre treads, sole profiles, clay/leaf pickup & carry-out, puddle impact rings, ejecta particle pool, gait contact stream, procedural foot-sound PCM synthesis, mesh builder, ECS component, scene schema, and plugin registration.
  - `Editor/`: Native Editor panel (`Tools/Environment/TreadmarksJS`), standard component inspector with header icons and info card, Hierarchy `Create/Environment/Treadmarks Surface` action, and Preset Library `Treadmarks` folder.
