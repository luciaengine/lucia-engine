// Pure Node-safe catalog of all 108 KonstruktJS procedural structure generators,
// grouped by architectural family, plus deterministic terrain-fit and water-clearance helpers.

export const KONSTRUKT_UPSTREAM_COMMIT = 'a001d2e64f0cf53687af5adfb78845dc4a6143d3';
export const KONSTRUKT_UPSTREAM_VERSION = '0.12.1';

/**
 * Families mapped to the native C++20 StructureFamily enum.
 */
export const STRUCTURE_FAMILIES = Object.freeze([
  'fence',
  'timber',
  'bridge',
  'pool',
  'playground',
  'masonry',
  'path',
  'garden',
  'wildwood',
]);

/**
 * Complete 108-entry catalog matching upstream/structure.js `kinds` order exactly
 * (20 workshop axes + 88 structural/site/river/remains/machine generators).
 * Each entry: { kind, displayName, family, defaultLength, defaultWidth, defaultHeight, defaultBay, supportsWater, supportsSlope, defaultColorHex }.
 */
export const STRUCTURE_CATALOG = Object.freeze([
  // 20 Workshop structures (from upstream/workshop/index.js `axes`)
  { kind: 'rainBarrel', displayName: 'Rain Barrel', family: 'garden', defaultLength: 0.85, defaultWidth: 0.65, defaultHeight: 0.95, defaultBay: 0.85, supportsWater: false, supportsSlope: true, defaultColorHex: 0x7b5638 },
  { kind: 'compostBin', displayName: 'Compost Bin', family: 'garden', defaultLength: 1.4, defaultWidth: 1.1, defaultHeight: 0.9, defaultBay: 1.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8f6b48 },
  { kind: 'clothesline', displayName: 'Clothesline', family: 'garden', defaultLength: 4.5, defaultWidth: 0.9, defaultHeight: 2.05, defaultBay: 4.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9b7a56 },
  { kind: 'roseArch', displayName: 'Rose Arch', family: 'timber', defaultLength: 1.8, defaultWidth: 0.8, defaultHeight: 2.4, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0x4b5c49 },
  { kind: 'pavilion', displayName: 'Pavilion', family: 'timber', defaultLength: 4.2, defaultWidth: 3.4, defaultHeight: 2.8, defaultBay: 2.1, supportsWater: true, supportsSlope: true, defaultColorHex: 0xa47c52 },
  { kind: 'shadeSail', displayName: 'Shade Sail', family: 'garden', defaultLength: 4.5, defaultWidth: 3.6, defaultHeight: 2.85, defaultBay: 4.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0xbfb29d },
  { kind: 'raisedBed', displayName: 'Raised Bed', family: 'garden', defaultLength: 2.8, defaultWidth: 1.2, defaultHeight: 0.52, defaultBay: 1.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9e724a },
  { kind: 'planter', displayName: 'Planter', family: 'garden', defaultLength: 1.6, defaultWidth: 0.65, defaultHeight: 0.62, defaultBay: 1.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9e724a },
  { kind: 'poolCoping', displayName: 'Pool Coping', family: 'pool', defaultLength: 6.0, defaultWidth: 3.4, defaultHeight: 0.14, defaultBay: 1.2, supportsWater: true, supportsSlope: true, defaultColorHex: 0xcfc4ae },
  { kind: 'pool', displayName: 'Swimming Pool', family: 'pool', defaultLength: 8.0, defaultWidth: 3.8, defaultHeight: 1.65, defaultBay: 1.6, supportsWater: true, supportsSlope: true, defaultColorHex: 0x8bb6b3 },
  { kind: 'bench', displayName: 'Garden Bench', family: 'garden', defaultLength: 1.8, defaultWidth: 0.56, defaultHeight: 0.84, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa67c50 },
  { kind: 'table', displayName: 'Garden Table', family: 'garden', defaultLength: 2.2, defaultWidth: 0.92, defaultHeight: 0.75, defaultBay: 2.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa67c50 },
  { kind: 'parasol', displayName: 'Parasol', family: 'garden', defaultLength: 2.6, defaultWidth: 2.6, defaultHeight: 2.55, defaultBay: 2.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc6b69d },
  { kind: 'lounge', displayName: 'Sun Lounge', family: 'garden', defaultLength: 2.0, defaultWidth: 0.74, defaultHeight: 0.72, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb68d60 },
  { kind: 'playTower', displayName: 'Play Tower', family: 'playground', defaultLength: 1.8, defaultWidth: 1.8, defaultHeight: 2.8, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb88652 },
  { kind: 'ladder', displayName: 'Ladder', family: 'playground', defaultLength: 1.6, defaultWidth: 0.54, defaultHeight: 1.5, defaultBay: 0.3, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb48454 },
  { kind: 'climbingNet', displayName: 'Climbing Net', family: 'playground', defaultLength: 2.2, defaultWidth: 1.4, defaultHeight: 1.8, defaultBay: 0.35, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9e825a },
  { kind: 'slide', displayName: 'Slide', family: 'playground', defaultLength: 2.8, defaultWidth: 0.62, defaultHeight: 1.45, defaultBay: 1.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa8644c },
  { kind: 'balanceBeam', displayName: 'Balance Beam', family: 'playground', defaultLength: 3.4, defaultWidth: 0.28, defaultHeight: 0.42, defaultBay: 1.7, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb48858 },
  { kind: 'sandbox', displayName: 'Sandbox', family: 'playground', defaultLength: 2.4, defaultWidth: 2.4, defaultHeight: 0.32, defaultBay: 1.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc8a475 },

  // 88 Structural & site generators (matching upstream/structure.js)
  { kind: 'rotunda', displayName: 'Rotunda', family: 'masonry', defaultLength: 5.2, defaultWidth: 5.2, defaultHeight: 4.2, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc5bca9 },
  { kind: 'basin', displayName: 'Stone Basin', family: 'pool', defaultLength: 3.2, defaultWidth: 2.2, defaultHeight: 0.72, defaultBay: 1.6, supportsWater: true, supportsSlope: true, defaultColorHex: 0x99958c },
  { kind: 'radialSteps', displayName: 'Radial Steps', family: 'masonry', defaultLength: 4.8, defaultWidth: 3.6, defaultHeight: 1.1, defaultBay: 1.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb9b09f },
  { kind: 'terraceStairs', displayName: 'Terrace Stairs', family: 'masonry', defaultLength: 4.2, defaultWidth: 2.6, defaultHeight: 1.6, defaultBay: 1.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb3aa98 },
  { kind: 'gardenPortal', displayName: 'Garden Portal', family: 'masonry', defaultLength: 3.2, defaultWidth: 0.9, defaultHeight: 2.9, defaultBay: 1.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0xbdb3a0 },
  { kind: 'arborGate', displayName: 'Arbor Gate', family: 'timber', defaultLength: 1.9, defaultWidth: 0.85, defaultHeight: 2.45, defaultBay: 1.9, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa47c54 },
  { kind: 'estateFence', displayName: 'Estate Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.24, defaultHeight: 1.5, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x45494b },
  { kind: 'yardFence', displayName: 'Yard Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.18, defaultHeight: 1.25, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb38a5d },
  { kind: 'vineArbor', displayName: 'Vine Arbor', family: 'timber', defaultLength: 5.0, defaultWidth: 1.8, defaultHeight: 2.45, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9b744d },
  { kind: 'wireTrellis', displayName: 'Wire Trellis', family: 'timber', defaultLength: 6.0, defaultWidth: 0.22, defaultHeight: 2.1, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x868a8d },
  { kind: 'bedEdge', displayName: 'Bed Edge', family: 'garden', defaultLength: 5.0, defaultWidth: 0.16, defaultHeight: 0.24, defaultBay: 1.25, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8b6745 },
  { kind: 'arcade', displayName: 'Stone Arcade', family: 'masonry', defaultLength: 9.0, defaultWidth: 1.4, defaultHeight: 3.6, defaultBay: 2.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc2b8a3 },
  { kind: 'vineyardWall', displayName: 'Vineyard Wall', family: 'masonry', defaultLength: 8.0, defaultWidth: 0.55, defaultHeight: 1.4, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb1a690 },
  { kind: 'balustrade', displayName: 'Balustrade', family: 'masonry', defaultLength: 7.0, defaultWidth: 0.36, defaultHeight: 1.02, defaultBay: 2.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc6beac },
  { kind: 'terraceRail', displayName: 'Terrace Rail', family: 'masonry', defaultLength: 7.0, defaultWidth: 0.26, defaultHeight: 0.98, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8f8c84 },
  { kind: 'dryStone', displayName: 'Dry Stone Wall', family: 'masonry', defaultLength: 8.0, defaultWidth: 0.58, defaultHeight: 1.05, defaultBay: 1.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9b978d },
  { kind: 'gabion', displayName: 'Gabion Wall', family: 'masonry', defaultLength: 7.0, defaultWidth: 0.65, defaultHeight: 1.15, defaultBay: 1.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8d8e8a },
  { kind: 'boulders', displayName: 'Boulder Row', family: 'masonry', defaultLength: 6.5, defaultWidth: 0.9, defaultHeight: 0.75, defaultBay: 1.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8b867d },
  { kind: 'polygonal', displayName: 'Polygonal Wall', family: 'masonry', defaultLength: 8.0, defaultWidth: 0.52, defaultHeight: 1.2, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa29a8a },
  { kind: 'courtWall', displayName: 'Court Wall', family: 'masonry', defaultLength: 9.0, defaultWidth: 0.48, defaultHeight: 1.85, defaultBay: 2.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0xbcb3a1 },
  { kind: 'deadHedge', displayName: 'Dead Hedge', family: 'wildwood', defaultLength: 7.5, defaultWidth: 0.65, defaultHeight: 1.15, defaultBay: 1.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0x776249 },
  { kind: 'wattle', displayName: 'Wattle Fence', family: 'wildwood', defaultLength: 7.0, defaultWidth: 0.16, defaultHeight: 1.05, defaultBay: 1.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8b6c46 },
  { kind: 'hurdle', displayName: 'Willow Hurdle', family: 'wildwood', defaultLength: 6.0, defaultWidth: 0.14, defaultHeight: 1.15, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0x93714a },
  { kind: 'livingWillow', displayName: 'Living Willow', family: 'wildwood', defaultLength: 7.5, defaultWidth: 0.28, defaultHeight: 1.35, defaultBay: 1.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0x6c7c48 },
  { kind: 'fascine', displayName: 'Bank Fascine', family: 'wildwood', defaultLength: 7.5, defaultWidth: 0.42, defaultHeight: 0.55, defaultBay: 1.5, supportsWater: true, supportsSlope: true, defaultColorHex: 0x745f47 },
  { kind: 'archBridge', displayName: 'Arch Bridge', family: 'bridge', defaultLength: 7.5, defaultWidth: 1.55, defaultHeight: 1.16, defaultBay: 1.2, supportsWater: true, supportsSlope: true, defaultColorHex: 0xab8257 },
  { kind: 'suspensionBridge', displayName: 'Suspension Bridge', family: 'bridge', defaultLength: 9.0, defaultWidth: 1.25, defaultHeight: 2.45, defaultBay: 0.7, supportsWater: true, supportsSlope: true, defaultColorHex: 0x9c7850 },
  { kind: 'steppingLogs', displayName: 'Stepping Logs', family: 'bridge', defaultLength: 6.0, defaultWidth: 0.42, defaultHeight: 0.35, defaultBay: 0.56, supportsWater: true, supportsSlope: true, defaultColorHex: 0x8d6c4c },
  { kind: 'ropeRail', displayName: 'Rope Rail', family: 'bridge', defaultLength: 7.0, defaultWidth: 0.18, defaultHeight: 1.05, defaultBay: 1.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa28862 },
  { kind: 'shoreRamp', displayName: 'Shore Ramp', family: 'bridge', defaultLength: 4.5, defaultWidth: 1.4, defaultHeight: 0.9, defaultBay: 1.2, supportsWater: true, supportsSlope: true, defaultColorHex: 0xa37e56 },
  { kind: 'revetment', displayName: 'Timber Revetment', family: 'bridge', defaultLength: 8.0, defaultWidth: 0.42, defaultHeight: 1.25, defaultBay: 1.2, supportsWater: true, supportsSlope: true, defaultColorHex: 0x836243 },
  { kind: 'culvert', displayName: 'Box Culvert', family: 'bridge', defaultLength: 5.5, defaultWidth: 3.2, defaultHeight: 1.45, defaultBay: 1.8, supportsWater: true, supportsSlope: true, defaultColorHex: 0x9a968e },
  { kind: 'timberBridge', displayName: 'Covered Timber Bridge', family: 'bridge', defaultLength: 8.5, defaultWidth: 2.1, defaultHeight: 3.2, defaultBay: 1.7, supportsWater: true, supportsSlope: true, defaultColorHex: 0x9b724b },
  { kind: 'plaza', displayName: 'Courtyard Plaza', family: 'path', defaultLength: 8.0, defaultWidth: 8.0, defaultHeight: 0.14, defaultBay: 1.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb6ae9f },
  { kind: 'vault', displayName: 'Masonry Vault & Sluice', family: 'bridge', defaultLength: 5.6, defaultWidth: 2.8, defaultHeight: 2.1, defaultBay: 1.8, supportsWater: true, supportsSlope: true, defaultColorHex: 0x9e988c },
  { kind: 'labyrinth', displayName: 'Stone Labyrinth', family: 'masonry', defaultLength: 8.0, defaultWidth: 8.0, defaultHeight: 0.25, defaultBay: 1.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb0a899 },
  { kind: 'bondedWall', displayName: 'Bonded Wall', family: 'masonry', defaultLength: 6.0, defaultWidth: 0.48, defaultHeight: 0.85, defaultBay: 1.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb28a6c },
  { kind: 'gazebo', displayName: 'Garden Gazebo', family: 'timber', defaultLength: 4.4, defaultWidth: 4.4, defaultHeight: 3.4, defaultBay: 2.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9f7850 },
  { kind: 'stonePath', displayName: 'Stone Path & Rill', family: 'path', defaultLength: 8.0, defaultWidth: 1.4, defaultHeight: 0.14, defaultBay: 0.8, supportsWater: true, supportsSlope: true, defaultColorHex: 0xa6a094 },
  { kind: 'playFrame', displayName: 'Play Frame', family: 'playground', defaultLength: 4.2, defaultWidth: 2.0, defaultHeight: 2.25, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb2804e },
  { kind: 'shelter', displayName: 'Timber Shelter', family: 'timber', defaultLength: 6.0, defaultWidth: 2.8, defaultHeight: 2.75, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x99734c },
  { kind: 'greenhouse', displayName: 'Greenhouse', family: 'timber', defaultLength: 5.5, defaultWidth: 2.8, defaultHeight: 2.75, defaultBay: 1.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0x5c6763 },
  { kind: 'waterMill', displayName: 'Water Mill', family: 'timber', defaultLength: 6.5, defaultWidth: 4.2, defaultHeight: 3.8, defaultBay: 2.0, supportsWater: true, supportsSlope: true, defaultColorHex: 0x8e6945 },
  { kind: 'pergola', displayName: 'Pergola', family: 'timber', defaultLength: 7.8, defaultWidth: 2.2, defaultHeight: 2.5, defaultBay: 2.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb28759 },
  { kind: 'trellis', displayName: 'Trellis', family: 'timber', defaultLength: 5.5, defaultWidth: 0.35, defaultHeight: 2.1, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa98055 },
  { kind: 'boardwalk', displayName: 'Boardwalk', family: 'timber', defaultLength: 8.0, defaultWidth: 1.6, defaultHeight: 0.55, defaultBay: 1.6, supportsWater: true, supportsSlope: true, defaultColorHex: 0xa27b52 },
  { kind: 'stairs', displayName: 'Timber Stairs', family: 'timber', defaultLength: 4.5, defaultWidth: 1.4, defaultHeight: 1.6, defaultBay: 1.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa37a50 },
  { kind: 'wall', displayName: 'Masonry Wall', family: 'masonry', defaultLength: 8.0, defaultWidth: 0.45, defaultHeight: 1.35, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb2aba0 },
  { kind: 'paving', displayName: 'Paving Field', family: 'path', defaultLength: 6.5, defaultWidth: 3.2, defaultHeight: 0.1, defaultBay: 0.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa9a398 },
  { kind: 'stoneStairs', displayName: 'Stone Stairs', family: 'masonry', defaultLength: 4.2, defaultWidth: 1.6, defaultHeight: 1.35, defaultBay: 1.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0xaba498 },
  { kind: 'platform', displayName: 'Stone Platform', family: 'masonry', defaultLength: 5.0, defaultWidth: 3.5, defaultHeight: 0.65, defaultBay: 1.6, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb0a99d },
  { kind: 'ramp', displayName: 'Stone Ramp', family: 'masonry', defaultLength: 5.5, defaultWidth: 1.8, defaultHeight: 0.9, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa8a196 },
  { kind: 'hillside', displayName: 'Hillside Retaining Wall', family: 'masonry', defaultLength: 8.0, defaultWidth: 0.72, defaultHeight: 1.75, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x999287 },
  { kind: 'stepping', displayName: 'Stepping Stones', family: 'path', defaultLength: 6.5, defaultWidth: 0.7, defaultHeight: 0.08, defaultBay: 0.65, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa49f96 },
  { kind: 'edging', displayName: 'Stone Edging', family: 'path', defaultLength: 7.0, defaultWidth: 0.18, defaultHeight: 0.2, defaultBay: 0.7, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9f9a90 },
  { kind: 'road', displayName: 'Road', family: 'path', defaultLength: 10.0, defaultWidth: 3.4, defaultHeight: 0.18, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x676a6d },
  { kind: 'roadJunction', displayName: 'Road Junction', family: 'path', defaultLength: 10.0, defaultWidth: 5.2, defaultHeight: 0.18, defaultBay: 2.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0x676a6d },
  { kind: 'roundabout', displayName: 'Roundabout', family: 'path', defaultLength: 12.0, defaultWidth: 12.0, defaultHeight: 0.2, defaultBay: 2.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0x6d7072 },
  { kind: 'driveway', displayName: 'Driveway', family: 'path', defaultLength: 9.0, defaultWidth: 2.6, defaultHeight: 0.12, defaultBay: 1.8, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8d8980 },
  { kind: 'drain', displayName: 'Channel Drain', family: 'path', defaultLength: 7.0, defaultWidth: 0.32, defaultHeight: 0.18, defaultBay: 1.0, supportsWater: true, supportsSlope: true, defaultColorHex: 0x666a6c },
  { kind: 'worm', displayName: 'Worm Fence', family: 'fence', defaultLength: 9.0, defaultWidth: 0.65, defaultHeight: 1.25, defaultBay: 2.25, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa27e57 },
  { kind: 'stake', displayName: 'Stake & Rider Fence', family: 'fence', defaultLength: 9.0, defaultWidth: 0.72, defaultHeight: 1.35, defaultBay: 2.25, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9b7750 },
  { kind: 'post-rail', displayName: 'Post & Rail Fence', family: 'fence', defaultLength: 10.0, defaultWidth: 0.22, defaultHeight: 1.15, defaultBay: 2.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0xb08659 },
  { kind: 'skigard', displayName: 'Skigard Fence', family: 'fence', defaultLength: 9.0, defaultWidth: 0.38, defaultHeight: 1.2, defaultBay: 2.25, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8f6f4c },
  { kind: 'hybrid', displayName: 'Hybrid Fence', family: 'fence', defaultLength: 9.0, defaultWidth: 0.45, defaultHeight: 1.25, defaultBay: 2.25, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9e7a52 },
  { kind: 'chestnut', displayName: 'Chestnut Pale Fence', family: 'fence', defaultLength: 8.5, defaultWidth: 0.14, defaultHeight: 1.1, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9e7b54 },
  { kind: 'palisade', displayName: 'Palisade', family: 'fence', defaultLength: 8.0, defaultWidth: 0.2, defaultHeight: 1.45, defaultBay: 1.2, supportsWater: false, supportsSlope: true, defaultColorHex: 0x8e6b46 },
  { kind: 'picket', displayName: 'Picket Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.14, defaultHeight: 1.1, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xcbb08e },
  { kind: 'pointed', displayName: 'Pointed Picket Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.14, defaultHeight: 1.2, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc0a07a },
  { kind: 'privacy', displayName: 'Privacy Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.16, defaultHeight: 1.85, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa47c54 },
  { kind: 'ranch', displayName: 'Ranch Fence', family: 'fence', defaultLength: 10.0, defaultWidth: 0.18, defaultHeight: 1.25, defaultBay: 2.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa8825a },
  { kind: 'rope', displayName: 'Rope Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.16, defaultHeight: 0.95, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xa48a62 },
  { kind: 'cross', displayName: 'Cross-Rail Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.16, defaultHeight: 1.15, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0xad865c },
  { kind: 'horizontal', displayName: 'Horizontal Slat Fence', family: 'fence', defaultLength: 8.0, defaultWidth: 0.16, defaultHeight: 1.5, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x9b744d },
  { kind: 'hedge', displayName: 'Trimmed Hedge', family: 'wildwood', defaultLength: 8.0, defaultWidth: 0.65, defaultHeight: 1.25, defaultBay: 2.0, supportsWater: false, supportsSlope: true, defaultColorHex: 0x4f662f },

  // River bank constructions (6), ancient remains (4), and historical machines (3)
  { kind: 'shipMill', displayName: 'Ship Mill', family: 'bridge', defaultLength: 14.0, defaultWidth: 6.5, defaultHeight: 4.5, defaultBay: 3.5, supportsWater: true, supportsSlope: true, defaultColorHex: 0x8e6945 },
  { kind: 'ruinBridge', displayName: 'Ruin Bridge', family: 'bridge', defaultLength: 52.0, defaultWidth: 5.0, defaultHeight: 6.0, defaultBay: 8.0, supportsWater: true, supportsSlope: true, defaultColorHex: 0x9a9285 },
  { kind: 'quay', displayName: 'Quay Wall', family: 'masonry', defaultLength: 10.0, defaultWidth: 3.2, defaultHeight: 2.2, defaultBay: 2.5, supportsWater: true, supportsSlope: true, defaultColorHex: 0x9d988e },
  { kind: 'landingStage', displayName: 'Landing Stage', family: 'bridge', defaultLength: 8.0, defaultWidth: 2.6, defaultHeight: 1.4, defaultBay: 2.0, supportsWater: true, supportsSlope: true, defaultColorHex: 0x8f6b47 },
  { kind: 'weir', displayName: 'Timber Weir', family: 'bridge', defaultLength: 7.5, defaultWidth: 2.2, defaultHeight: 1.6, defaultBay: 2.45, supportsWater: true, supportsSlope: true, defaultColorHex: 0x846546 },
  { kind: 'fishWeir', displayName: 'Fish Weir', family: 'wildwood', defaultLength: 6.5, defaultWidth: 2.4, defaultHeight: 1.35, defaultBay: 1.4, supportsWater: true, supportsSlope: true, defaultColorHex: 0x7d6548 },
  { kind: 'fallenCapital', displayName: 'Fallen Capital', family: 'masonry', defaultLength: 5.5, defaultWidth: 3.0, defaultHeight: 1.4, defaultBay: 2.75, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc2b9a7 },
  { kind: 'columnDrum', displayName: 'Column Drum', family: 'masonry', defaultLength: 5.0, defaultWidth: 2.4, defaultHeight: 1.2, defaultBay: 2.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc0b6a4 },
  { kind: 'entablature', displayName: 'Entablature', family: 'masonry', defaultLength: 7.5, defaultWidth: 2.6, defaultHeight: 1.8, defaultBay: 2.5, supportsWater: false, supportsSlope: true, defaultColorHex: 0xc5bba8 },
  { kind: 'archSpringer', displayName: 'Arch Springer', family: 'masonry', defaultLength: 5.5, defaultWidth: 2.2, defaultHeight: 2.7, defaultBay: 2.75, supportsWater: false, supportsSlope: true, defaultColorHex: 0xbdb3a0 },
  { kind: 'treadwheelCrane', displayName: 'Treadwheel Crane', family: 'timber', defaultLength: 7.2, defaultWidth: 3.6, defaultHeight: 4.8, defaultBay: 2.4, supportsWater: false, supportsSlope: true, defaultColorHex: 0x99734c },
  { kind: 'lineShaft', displayName: 'Line Shaft', family: 'timber', defaultLength: 9.6, defaultWidth: 3.2, defaultHeight: 2.6, defaultBay: 3.2, supportsWater: true, supportsSlope: true, defaultColorHex: 0x8f6b47 },
  { kind: 'houseHoist', displayName: 'House Hoist', family: 'timber', defaultLength: 7.0, defaultWidth: 3.8, defaultHeight: 4.6, defaultBay: 2.3, supportsWater: false, supportsSlope: true, defaultColorHex: 0x95704a },
]);

export const STRUCTURE_KINDS = Object.freeze(STRUCTURE_CATALOG.map((e) => e.kind));

const catalogByKind = new Map(STRUCTURE_CATALOG.map((entry) => [entry.kind, entry]));

export function getStructurePreset(kind) {
  return catalogByKind.get(kind) ?? null;
}

export function listStructuresByFamily(family) {
  return STRUCTURE_CATALOG.filter((entry) => entry.family === family);
}

/**
 * Deterministic terrain-fit and water-clearance solver matching upstream/terrain/site.js semantics.
 * Samples ground elevation and optional water level along a polyline path and computes required
 * deck lift and per-station footing embedment so no span dips below water freeboard or terrain.
 */
export function solveTerrainFit(points, options = {}) {
  if (!Array.isArray(points) || points.length < 2) {
    throw new RangeError('Supply at least 2 path points.');
  }
  const groundAt = typeof options.groundAt === 'function' ? options.groundAt : () => 0;
  const waterAt = typeof options.waterAt === 'function' ? options.waterAt : null;
  const freeboard = Number.isFinite(options.freeboard) ? Math.max(0, options.freeboard) : 0.45;
  const headroom = Number.isFinite(options.headroom) ? Math.max(0, options.headroom) : 1.9;
  const deckThickness = Number.isFinite(options.deckThickness) ? Math.max(0, options.deckThickness) : 0.16;
  const isBridge = options.bridge === true;
  const baseRise = Number.isFinite(options.deckRise) ? options.deckRise : 0;

  let totalLength = 0;
  const stations = [];
  for (let i = 0; i < points.length; i++) {
    const { x, z } = points[i];
    if (i > 0) {
      totalLength += Math.hypot(x - points[i - 1].x, z - points[i - 1].z);
    }
    const groundY = groundAt(x, z);
    const waterY = waterAt ? waterAt(x, z) : null;
    if (!Number.isFinite(groundY)) {
      throw new RangeError('groundAt(x, z) must return a finite elevation.');
    }
    stations.push({ x, z, station: totalLength, groundY, waterY });
  }

  const startY = stations[0].groundY;
  const endY = stations[stations.length - 1].groundY;
  let lift = 0;
  if (isBridge && totalLength > 1e-5) {
    for (const s of stations) {
      const t = s.station / totalLength;
      const arch = Math.sin(t * Math.PI) * baseRise;
      const nominalY = startY + (endY - startY) * t + arch;
      if (s.waterY !== null && Number.isFinite(s.waterY)) {
        lift = Math.max(lift, s.waterY + freeboard + deckThickness - nominalY);
      }
      const runFromBank = Math.min(s.station, totalLength - s.station);
      const reserve = Math.min(deckThickness, 0.06 + runFromBank * 0.65);
      lift = Math.max(lift, s.groundY + reserve - nominalY);
    }
  }

  const fitted = stations.map((s) => {
    const t = totalLength > 1e-5 ? s.station / totalLength : 0;
    const arch = isBridge ? Math.sin(t * Math.PI) * baseRise : 0;
    const deckY = isBridge ? startY + (endY - startY) * t + arch + lift : s.groundY;
    const footingDepth = Math.max(0.18, deckY - s.groundY + 0.18);
    return {
      ...s,
      deckY,
      footingY: s.groundY - 0.18,
      footingDepth,
      clearanceAboveWater: s.waterY !== null && Number.isFinite(s.waterY) ? deckY - s.waterY : null,
    };
  });

  return {
    totalLength,
    lift: lift > 1e-7 ? lift : 0,
    freeboard,
    headroom,
    stations: fitted,
  };
}
