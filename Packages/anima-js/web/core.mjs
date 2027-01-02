// Dependency-free helpers and verbatim upstream re-exports for animaJS.
// Safe to import in plain Node.js without Three.js installed.
import {
  animalPacks,
  animalPackFiles,
  animalSpecies,
  birdKeys,
  farmAnimalKeys,
  regionalAnimalKeys,
} from '../upstream/animals.js';
import {
  insectPacks,
  insectSpecies,
  centralEuropeanKeys,
  packFiles,
} from '../upstream/species.js';
import {
  biomes,
  habitatRules,
  animalActivity,
  selectAnimals,
} from '../upstream/ecology.js';
import { createWildlifeModule } from '../upstream/felden-module.js';

export {
  animalPacks,
  animalPackFiles,
  animalSpecies,
  birdKeys,
  farmAnimalKeys,
  regionalAnimalKeys,
  insectPacks,
  insectSpecies,
  centralEuropeanKeys,
  packFiles,
  biomes,
  habitatRules,
  animalActivity,
  selectAnimals,
  createWildlifeModule,
};

const TAU = Math.PI * 2;
const clamp = (v, lo = 0, hi = 1) => Math.max(lo, Math.min(hi, v));
const smooth = (a, b, x) => {
  const u = clamp((x - a) / (b - a));
  return u * u * (3 - 2 * u);
};

export function listAnimaSpecies() {
  return Object.values(animalSpecies);
}

export function getAnimaSpecies(key) {
  return Object.hasOwn(animalSpecies, key) ? animalSpecies[key] : null;
}

export function filterSpeciesForBiome(site) {
  return selectAnimals(site).map((key) => animalSpecies[key]);
}

/**
 * Compute normalized procedural body/limb/wing/tail archetype proportions in meters
 * matching the native C++20 AnimaJsCatalog implementation.
 */
export function getAnimaArchetype(key) {
  const sp = getAnimaSpecies(key);
  if (!sp) return null;

  if (sp.kind === 'bird') {
    const length = sp.length ?? 0.30;
    const span = sp.span ?? 0.50;
    return {
      bodyLength: length * 0.62,
      bodyWidth: length * 0.24,
      bodyHeight: length * 0.26,
      neckLength: length * 0.20,
      headRadius: length * 0.11,
      tailLength: length * 0.34,
      wingSpan: span,
      wingChord: span * 0.22,
      legLength: length * 0.30,
      legCount: 2,
      wingPairs: 1,
      defaultBeatHz: sp.beat ?? 7.5,
      defaultStrideHz: 2.2,
    };
  }

  if (sp.kind === 'insect') {
    const isLarge = ['dragonfly', 'damselfly', 'hawk-moth', 'hercules-beetle', 'goliath-beetle', 'stag-beetle'].includes(sp.key);
    const bodyLength = isLarge ? 0.068 : 0.026;
    const wingSpan = sp.motion === 'flutter' ? bodyLength * 2.8
      : sp.motion === 'patrol' || sp.motion === 'reed' ? bodyLength * 1.9
      : sp.motion === 'walk' || sp.motion === 'scurry' || sp.motion === 'trail' ? 0
      : bodyLength * 1.3;
    const twoPairs = ['patrol', 'reed', 'lace', 'flutter', 'silk'].includes(sp.motion);
    return {
      bodyLength,
      bodyWidth: bodyLength * 0.30,
      bodyHeight: bodyLength * 0.24,
      neckLength: bodyLength * 0.12,
      headRadius: bodyLength * 0.16,
      tailLength: bodyLength * 0.42,
      wingSpan,
      wingChord: wingSpan * 0.28,
      legLength: bodyLength * 0.48,
      legCount: 6,
      wingPairs: wingSpan > 0 ? (twoPairs ? 2 : 1) : 0,
      defaultBeatHz: sp.motion === 'flutter' ? 4.2 : 12.0,
      defaultStrideHz: sp.motion === 'scurry' || sp.motion === 'trail' ? 5.6 : 3.2,
    };
  }

  if (sp.kind === 'amphibian') {
    const frog = sp.motion === 'hop';
    const bodyLength = frog ? 0.075 : 0.14;
    return {
      bodyLength,
      bodyWidth: frog ? bodyLength * 0.56 : bodyLength * 0.22,
      bodyHeight: frog ? bodyLength * 0.34 : bodyLength * 0.16,
      neckLength: bodyLength * 0.10,
      headRadius: bodyLength * 0.24,
      tailLength: frog ? 0 : bodyLength * 0.72,
      wingSpan: 0,
      wingChord: 0,
      legLength: frog ? bodyLength * 0.92 : bodyLength * 0.32,
      legCount: 4,
      wingPairs: 0,
      defaultBeatHz: 0,
      defaultStrideHz: frog ? 0.9 : 1.4,
    };
  }

  if (sp.kind === 'reptile') {
    const slither = sp.motion === 'slither';
    const bodyLength = slither ? 0.78 : 0.19;
    return {
      bodyLength,
      bodyWidth: slither ? bodyLength * 0.045 : bodyLength * 0.18,
      bodyHeight: slither ? bodyLength * 0.038 : bodyLength * 0.14,
      neckLength: slither ? bodyLength * 0.08 : bodyLength * 0.18,
      headRadius: slither ? bodyLength * 0.042 : bodyLength * 0.14,
      tailLength: slither ? bodyLength * 0.45 : bodyLength * 0.95,
      wingSpan: 0,
      wingChord: 0,
      legLength: slither ? 0 : bodyLength * 0.28,
      legCount: slither ? 0 : 4,
      wingPairs: 0,
      defaultBeatHz: 0,
      defaultStrideHz: slither ? 1.35 : 3.4,
    };
  }

  if (sp.kind === 'fish') {
    const bodyLength = 0.18;
    return {
      bodyLength,
      bodyWidth: bodyLength * 0.18,
      bodyHeight: bodyLength * 0.30,
      neckLength: 0,
      headRadius: bodyLength * 0.15,
      tailLength: bodyLength * 0.36,
      wingSpan: bodyLength * 0.42,
      wingChord: bodyLength * 0.14,
      legLength: 0,
      legCount: 0,
      wingPairs: 1,
      defaultBeatHz: 3.1,
      defaultStrideHz: 2.8,
    };
  }

  if (sp.kind === 'mollusc') {
    const bodyLength = 0.09;
    return {
      bodyLength,
      bodyWidth: bodyLength * 0.24,
      bodyHeight: bodyLength * 0.22,
      neckLength: bodyLength * 0.16,
      headRadius: bodyLength * 0.13,
      tailLength: bodyLength * 0.28,
      wingSpan: 0,
      wingChord: 0,
      legLength: 0,
      legCount: 0,
      wingPairs: 0,
      defaultBeatHz: 0,
      defaultStrideHz: 0.75,
    };
  }

  if (sp.kind === 'annelid') {
    const bodyLength = 0.14;
    return {
      bodyLength,
      bodyWidth: bodyLength * 0.055,
      bodyHeight: bodyLength * 0.055,
      neckLength: 0,
      headRadius: bodyLength * 0.045,
      tailLength: bodyLength * 0.40,
      wingSpan: 0,
      wingChord: 0,
      legLength: 0,
      legCount: 0,
      wingPairs: 0,
      defaultBeatHz: 0,
      defaultStrideHz: 1.15,
    };
  }

  if (sp.kind === 'cnidarian') {
    const bodyLength = 0.16;
    return {
      bodyLength,
      bodyWidth: bodyLength,
      bodyHeight: bodyLength * 0.50,
      neckLength: 0,
      headRadius: bodyLength * 0.31,
      tailLength: bodyLength * 0.88,
      wingSpan: 0,
      wingChord: 0,
      legLength: 0,
      legCount: 0,
      wingPairs: 0,
      defaultBeatHz: 0.65,
      defaultStrideHz: 0.65,
    };
  }

  if (sp.kind === 'crustacean') {
    const bodyLength = 0.065;
    return {
      bodyLength,
      bodyWidth: bodyLength * 1.30,
      bodyHeight: bodyLength * 0.46,
      neckLength: 0,
      headRadius: bodyLength * 0.28,
      tailLength: 0,
      wingSpan: 0,
      wingChord: 0,
      legLength: bodyLength * 0.85,
      legCount: 6,
      wingPairs: 0,
      defaultBeatHz: 0,
      defaultStrideHz: 2.8,
    };
  }

  if (sp.kind === 'echinoderm') {
    const bodyLength = 0.12;
    return {
      bodyLength,
      bodyWidth: bodyLength,
      bodyHeight: bodyLength * 0.21,
      neckLength: 0,
      headRadius: bodyLength * 0.21,
      tailLength: 0,
      wingSpan: 0,
      wingChord: 0,
      legLength: 0,
      legCount: 0,
      wingPairs: 0,
      defaultBeatHz: 0,
      defaultStrideHz: 0.35,
    };
  }

  // Mammal archetype scales by motion category.
  if (sp.motion === 'swim') {
    const bodyLength = 1.45;
    return {
      bodyLength,
      bodyWidth: bodyLength * 0.28,
      bodyHeight: bodyLength * 0.25,
      neckLength: bodyLength * 0.16,
      headRadius: bodyLength * 0.12,
      tailLength: bodyLength * 0.28,
      wingSpan: bodyLength * 0.33,
      wingChord: bodyLength * 0.11,
      legLength: 0,
      legCount: 0,
      wingPairs: 1,
      defaultBeatHz: 1.6,
      defaultStrideHz: 1.2,
    };
  }
  const isBat = sp.motion === 'hawking';
  const isHoof = sp.motion === 'hoof';
  const isLarge = ['horse', 'grey-horse', 'draft-horse', 'cow', 'bull', 'water-buffalo', 'european-bison', 'eurasian-elk'].includes(sp.key);
  const bodyLength = isBat ? 0.055 : isLarge ? 1.85 : isHoof ? 1.15 : sp.motion === 'stride' ? 0.65 : sp.motion === 'prowl' ? 0.56 : 0.22;
  return {
    bodyLength,
    bodyWidth: bodyLength * (isHoof ? 0.30 : 0.26),
    bodyHeight: bodyLength * (isHoof ? 0.34 : 0.28),
    neckLength: bodyLength * (isHoof ? 0.32 : 0.18),
    headRadius: bodyLength * (isHoof ? 0.16 : 0.19),
    tailLength: bodyLength * (sp.motion === 'bound' ? 0.26 : 0.45),
    wingSpan: isBat ? 0.22 : 0,
    wingChord: isBat ? 0.08 : 0,
    legLength: isBat ? bodyLength * 0.28 : bodyLength * (isHoof ? 0.58 : 0.40),
    legCount: 4,
    wingPairs: isBat ? 1 : 0,
    defaultBeatHz: isBat ? 11.2 : 0,
    defaultStrideHz: isHoof ? 1.15 : sp.motion === 'bound' ? 2.4 : 1.75,
  };
}

/**
 * Evaluate procedural pose state for any species at elapsed `seconds`.
 * Mirrors the native C++20 EvaluateAnimaPose() state formulas.
 */
export function evaluateAnimaPhasePose(key, seconds, options = {}) {
  const sp = getAnimaSpecies(key);
  if (!sp) throw new RangeError(`Unknown animaJS species: ${key}`);
  const arch = getAnimaArchetype(key);
  const t = Number.isFinite(seconds) ? seconds : 0;
  const speed = Number.isFinite(options.animationSpeed) ? options.animationSpeed : 1.0;
  const wingbeatScale = Number.isFinite(options.wingbeatScale) ? options.wingbeatScale : 1.0;
  const strideAmp = Number.isFinite(options.strideAmplitude) ? options.strideAmplitude : 1.0;
  const wingSpread = Number.isFinite(options.wingSpread) ? options.wingSpread : 1.0;
  const tailSway = Number.isFinite(options.tailSway) ? options.tailSway : 1.0;
  const activity = options.activity ?? sp.activity ?? 'default';
  const duty = clamp(Number.isFinite(options.gaitDuty) ? options.gaitDuty : 0.62, 0.35, 0.88);
  const p = t * speed;

  const legPhases = new Array(Math.max(0, arch.legCount)).fill(0);
  const legLifts = new Array(Math.max(0, arch.legCount)).fill(0);
  const legSwings = new Array(Math.max(0, arch.legCount)).fill(0);

  let bodyPitch = 0;
  let bodyBank = 0;
  let bodyHeave = 0;
  let spineBend = 0;
  let wingElevation = 0;
  let wingSweep = 0;
  let wingPitch = 0;
  let wingFold = 0;
  let hindWingElevation = 0;
  let tailPitch = 0;
  let tailYaw = 0;
  let headPitch = 0;
  let headYaw = 0;
  let swimWave = 0;
  let glow = 0;

  if ((sp.kind === 'bird' && activity === 'flight') || sp.motion === 'hawking') {
    const hz = (arch.defaultBeatHz || 6.5) * wingbeatScale;
    const stroke = p * hz * TAU;
    const glideBlend = sp.profile === 'soar' || sp.profile === 'owl' || sp.profile === 'kite'
      ? smooth(0.35, 0.82, Math.sin(p * 0.75))
      : 0;
    const active = (1 - glideBlend) * wingSpread;
    wingElevation = active * (0.14 + 0.78 * Math.sin(stroke));
    wingSweep = active * (0.16 * Math.cos(stroke) - 0.08 * Math.sin(2 * stroke));
    wingPitch = active * 0.24 * Math.cos(stroke);
    wingFold = (1 - wingSpread) * 0.8 + active * 0.32 * Math.max(0, -Math.cos(stroke));
    bodyHeave = arch.bodyHeight * 0.14 * Math.sin(stroke - 0.85) * active;
    bodyPitch = 0.07 * Math.cos(stroke) * active;
    bodyBank = 0.12 * Math.sin(p * 0.85);
    tailPitch = -0.06 * Math.sin(stroke) * tailSway;
    tailYaw = 0.08 * Math.sin(p * 1.1) * tailSway;
    headPitch = -bodyPitch * 0.75;
  } else if (sp.kind === 'insect' && arch.wingPairs > 0 && activity !== 'perch' && activity !== 'walk') {
    const hz = (arch.defaultBeatHz || 10.0) * wingbeatScale;
    const stroke = p * hz * TAU;
    wingElevation = wingSpread * (sp.motion === 'flutter'
      ? 0.22 + 0.92 * Math.sin(stroke)
      : 0.95 * Math.sin(stroke));
    wingSweep = wingSpread * 0.32 * Math.cos(stroke);
    wingPitch = wingSpread * 0.36 * Math.cos(stroke);
    hindWingElevation = arch.wingPairs > 1
      ? wingSpread * 0.92 * Math.sin(stroke + (sp.motion === 'patrol' ? 1.57 : -0.35))
      : 0;
    bodyHeave = arch.bodyHeight * 0.22 * Math.sin(stroke - 0.6);
    bodyPitch = 0.09 * Math.sin(p * 3.1);
  } else if (sp.kind === 'fish' || sp.motion === 'dive' || sp.motion === 'swim' || sp.motion === 'undulate' || sp.motion === 'pulse') {
    const hz = (arch.defaultBeatHz || 3.0) * wingbeatScale;
    swimWave = p * hz * TAU;
    spineBend = (sp.motion === 'pulse' ? 0 : 0.28) * Math.sin(swimWave) * strideAmp;
    tailYaw = (sp.motion === 'pulse' ? 0.12 : 0.48) * Math.sin(swimWave - 1.1) * tailSway;
    wingElevation = sp.motion === 'undulate' ? 0.35 * Math.sin(swimWave) * wingSpread : 0;
    wingSweep = 0.24 * Math.sin(swimWave * 1.5) * wingSpread;
    bodyHeave = arch.bodyHeight * (sp.motion === 'pulse' ? 0.22 : 0.06) * Math.sin(swimWave);
  } else if (sp.motion === 'slither' || sp.motion === 'burrow' || sp.motion === 'glide') {
    const hz = (arch.defaultStrideHz || 1.2);
    swimWave = p * hz * TAU;
    spineBend = (sp.motion === 'glide' ? 0.06 : 0.38) * Math.sin(swimWave) * strideAmp;
    tailYaw = (sp.motion === 'glide' ? 0.05 : 0.42) * Math.sin(swimWave - 1.4) * tailSway;
    bodyHeave = sp.motion === 'burrow' ? arch.bodyHeight * 0.10 * Math.sin(swimWave * 2) : 0;
  } else if (sp.motion === 'hop') {
    const u = ((p * arch.defaultStrideHz) % 1 + 1) % 1;
    const airborne = smooth(0.18, 0.28, u) * (1 - smooth(0.76, 0.86, u));
    const arc = airborne * Math.sin(Math.PI * clamp((u - 0.18) / 0.68));
    bodyHeave = arch.legLength * 1.35 * arc * strideAmp;
    bodyPitch = 0.42 * Math.sin(TAU * u) * airborne;
    for (let i = 0; i < legPhases.length; i++) {
      legPhases[i] = u;
      legSwings[i] = (i >= 2 ? -0.9 : 0.65) * arc * strideAmp;
      legLifts[i] = arch.legLength * 0.28 * arc;
    }
  } else {
    // Walking, trotting, bounding, wading, swimming paddling, or hexapod tripod gait.
    const hz = arch.defaultStrideHz || 2.0;
    const beat = p * hz;
    const offsets = arch.legCount === 6
      ? [0.0, 0.5, 0.5, 0.0, 0.0, 0.5]
      : arch.legCount === 4
        ? (sp.motion === 'bound' ? [0.0, 0.06, 0.5, 0.56] : [0.0, 0.5, 0.5, 0.0])
        : [0.0, 0.5];
    for (let i = 0; i < arch.legCount; i++) {
      const u = ((beat + (offsets[i] ?? 0)) % 1 + 1) % 1;
      legPhases[i] = u;
      if (u < duty) {
        const stance = u / duty;
        legSwings[i] = (0.5 - stance) * 0.72 * strideAmp;
        legLifts[i] = 0;
      } else {
        const swing = (u - duty) / (1 - duty);
        legSwings[i] = (-0.5 + smooth(0, 1, swing)) * 0.72 * strideAmp;
        legLifts[i] = arch.legLength * 0.22 * Math.sin(Math.PI * swing) ** 2 * strideAmp;
      }
    }
    bodyHeave = arch.legLength * 0.045 * Math.sin(beat * TAU * 2) * strideAmp;
    bodyPitch = (sp.motion === 'bound' ? 0.14 : 0.03) * Math.sin(beat * TAU) * strideAmp;
    tailYaw = 0.22 * Math.sin(beat * TAU * 0.5) * tailSway;
    tailPitch = 0.08 * Math.cos(beat * TAU) * tailSway;
    headYaw = 0.12 * Math.sin(p * 1.15);
    headPitch = 0.06 * Math.sin(p * 1.9 + 0.5);
    if (sp.kind === 'bird' && (activity === 'perch' || activity === 'ground' || activity === 'swim')) {
      wingFold = 0.92;
      if (activity === 'swim') {
        bodyHeave = arch.bodyHeight * 0.05 * Math.sin(p * 2.2);
        bodyPitch = 0.025 * Math.cos(p * 1.7);
      }
    }
  }

  if (sp.motion === 'glow' || sp.motion === 'signal') {
    glow = (0.5 + 0.5 * Math.sin(5.6 * p)) ** 4;
  }

  return {
    key: sp.key,
    seconds: t,
    bodyPitch,
    bodyBank,
    bodyHeave,
    spineBend,
    wingElevation,
    wingSweep,
    wingPitch,
    wingFold,
    hindWingElevation,
    tailPitch,
    tailYaw,
    headPitch,
    headYaw,
    swimWave,
    glow,
    legPhases,
    legLifts,
    legSwings,
  };
}
