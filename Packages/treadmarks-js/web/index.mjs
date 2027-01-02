// Dual-target Three.js compatibility wrapper for TreadmarksJS (MIT License).
// Copyright (c) 2026-2027 Max Liebscher. See ../Licenses/TreadmarksJS-MIT.txt.
export * from '../upstream/index.js';

export const TREADMARKS_PRESETS = Object.freeze([
  { id: 'asphalt', label: 'Asphalt Skid Marks', kind: 'asphalt', sink: 0.002, cell: 0.01 },
  { id: 'snow', label: 'Deep Snow Tracks', kind: 'snow', sink: 0.095, cell: 0.005 },
  { id: 'clay', label: 'Wet Clay Ruts', kind: 'clay', sink: 0.065, cell: 0.008 },
  { id: 'dust', label: 'Dry Sand & Dust', kind: 'dust', sink: 0.045, cell: 0.01 },
  { id: 'leaves', label: 'Fallen Leaves', kind: 'leaves', sink: 0.03, cell: 0.012 },
  { id: 'puddle', label: 'Rain Puddle', kind: 'puddle', sink: 0.025, cell: 0.01 },
]);

export function createLuciaTreadmarksPreset(THREE, presetId = 'snow', overrides = {}) {
  const preset = TREADMARKS_PRESETS.find((p) => p.id === presetId) ?? TREADMARKS_PRESETS[1];
  const colorByKind = {
    asphalt: 0x303338,
    snow: 0xe7f1ff,
    clay: 0x6e4e37,
    dust: 0xc8b28e,
    leaves: 0x8f562e,
    puddle: 0x5f6b70,
  };
  const material = overrides.material ?? new THREE.MeshStandardMaterial({
    color: colorByKind[preset.kind] ?? 0xe7f1ff,
    roughness: preset.kind === 'puddle' ? 0.12 : preset.kind === 'clay' ? 0.55 : 0.85,
  });
  return {
    preset,
    material,
    options: {
      material,
      kind: preset.kind === 'dust' ? 'sand' : preset.kind === 'puddle' ? 'mud' : preset.kind,
      sink: overrides.sink ?? preset.sink,
      cell: overrides.cell ?? preset.cell,
      resolution: overrides.resolution ?? 240,
      levels: overrides.levels ?? 2,
      ...(preset.kind === 'snow' ? { snow: {} } : {}),
      ...(preset.kind === 'puddle' ? { wetness: 1.0 } : {}),
      ...overrides,
    },
  };
}
