import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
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
  listAnimaSpecies,
  getAnimaSpecies,
  filterSpeciesForBiome,
  getAnimaArchetype,
  evaluateAnimaPhasePose,
} from '../web/core.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const upstreamDir = path.resolve(__dirname, '../upstream');

test('vendored upstream contains all 106 runtime JS modules, package.json, and MIT license', () => {
  const jsFiles = fs.readdirSync(upstreamDir).filter((f) => f.endsWith('.js'));
  assert.equal(jsFiles.length, 106);
  assert.ok(fs.existsSync(path.join(upstreamDir, 'LICENSE.txt')));
  assert.ok(fs.existsSync(path.join(upstreamDir, 'package.json')));
  const pkg = JSON.parse(fs.readFileSync(path.join(upstreamDir, 'package.json'), 'utf8'));
  assert.equal(pkg.type, 'module');

  // Verify every relative import between vendored JS modules resolves to an existing file.
  for (const file of jsFiles) {
    const src = fs.readFileSync(path.join(upstreamDir, file), 'utf8');
    const imports = [...src.matchAll(/from\s+['"](\.\/[^'"]+)['"]/g)].map((m) => m[1]);
    for (const rel of imports) {
      assert.ok(
        fs.existsSync(path.join(upstreamDir, rel)),
        `Broken local import ${rel} in ${file}`,
      );
    }
  }
});

test('species taxonomy matches upstream animaJS 0.7.1 counts and pack mappings', () => {
  const all = listAnimaSpecies();
  assert.equal(all.length, 329);
  assert.equal(Object.keys(animalSpecies).length, 329);
  assert.equal(Object.keys(insectSpecies).length, 84);
  assert.equal(Object.keys(insectPacks).length, 11);
  assert.equal(Object.keys(animalPacks).length, 55);
  assert.equal(birdKeys.length, 82);
  assert.equal(farmAnimalKeys.length, 98);
  assert.equal(regionalAnimalKeys.length, 276);
  assert.ok(centralEuropeanKeys.length >= 25);

  const byKind = {};
  for (const s of all) {
    byKind[s.kind] = (byKind[s.kind] ?? 0) + 1;
    assert.ok(Object.hasOwn(animalPacks, s.pack), `Unknown pack ${s.pack} for ${s.key}`);
    const files = animalPackFiles(s.pack);
    assert.ok(files.near.endsWith('.glb') && files.far.endsWith('-far.glb'));
  }
  assert.deepEqual(byKind, {
    insect: 88,
    annelid: 1,
    mammal: 133,
    amphibian: 5,
    bird: 82,
    reptile: 6,
    mollusc: 2,
    fish: 9,
    cnidarian: 1,
    crustacean: 1,
    echinoderm: 1,
  });

  const coreFiles = packFiles('core');
  assert.equal(coreFiles.near, 'insects.glb');
  assert.equal(coreFiles.far, 'insects-far.glb');
});

test('ecology biome suitability filter selects valid diurnal, nocturnal, and wetland species', () => {
  assert.ok(Object.keys(biomes).length >= 9);
  assert.ok(Object.keys(habitatRules).length >= 200);

  const meadowDay = selectAnimals({ biome: 'meadow', hour: 14, season: 'summer', weather: 'sun' });
  assert.ok(meadowDay.includes('red-fox') || meadowDay.includes('buzzard'));

  const pondDay = filterSpeciesForBiome({ biome: 'pond', hour: 12, season: 'summer', weather: 'sun', nearWater: true });
  assert.ok(pondDay.some((s) => s.key === 'mallard'));
  assert.ok(pondDay.some((s) => s.key === 'dragonfly'));

  const seaDay = filterSpeciesForBiome({ biome: 'sea', hour: 12, season: 'summer', weather: 'sun' });
  assert.ok(seaDay.some((s) => s.key === 'atlantic-herring'));
  assert.ok(seaDay.some((s) => s.key === 'harbour-seal'));

  const glowNight = animalActivity('glow-worm', { biome: 'hedgerow', hour: 23, season: 'summer', weather: 'sun', artificialLight: false });
  assert.equal(glowNight.active, true);
  const glowLit = animalActivity('glow-worm', { biome: 'hedgerow', hour: 23, season: 'summer', weather: 'sun', artificialLight: true });
  assert.equal(glowLit.active, false);
});

test('archetype proportions and procedural phase animation evaluator cover every taxonomic kind', () => {
  const samples = [
    ['robin', 'flight'],
    ['mallard', 'swim'],
    ['dragonfly', 'flight'],
    ['ground-beetle', 'walk'],
    ['glow-worm', 'default'],
    ['horse', 'walk'],
    ['red-fox', 'walk'],
    ['common-frog', 'default'],
    ['fire-salamander', 'default'],
    ['grass-snake', 'default'],
    ['sand-lizard', 'default'],
    ['roach', 'default'],
    ['roman-snail', 'default'],
    ['earthworm', 'default'],
    ['brown-trout', 'default'],
    ['common-stingray', 'default'],
    ['moon-jellyfish', 'default'],
    ['shore-crab', 'default'],
    ['common-starfish', 'default'],
    ['harbour-seal', 'default'],
  ];

  for (const [key, activity] of samples) {
    const arch = getAnimaArchetype(key);
    assert.ok(arch && arch.bodyLength > 0 && arch.bodyWidth > 0 && arch.bodyHeight > 0);
    const p0 = evaluateAnimaPhasePose(key, 0.0, { activity });
    const p1 = evaluateAnimaPhasePose(key, 0.17, { activity });
    const p2 = evaluateAnimaPhasePose(key, 0.53, { activity });

    for (const p of [p0, p1, p2]) {
      for (const field of [
        'bodyPitch', 'bodyBank', 'bodyHeave', 'spineBend',
        'wingElevation', 'wingSweep', 'wingPitch', 'wingFold',
        'hindWingElevation', 'tailPitch', 'tailYaw', 'headPitch', 'headYaw', 'glow',
      ]) {
        assert.ok(Number.isFinite(p[field]), `Non-finite ${field} for ${key}`);
      }
      assert.equal(p.legPhases.length, arch.legCount);
    }

    if (key === 'robin' || key === 'dragonfly') {
      assert.notEqual(p0.wingElevation, p1.wingElevation, `${key} wings must animate`);
    }
    if (key === 'horse' || key === 'ground-beetle') {
      assert.notEqual(p0.legSwings[0], p2.legSwings[0], `${key} legs must stride`);
    }
    if (key === 'roach' || key === 'grass-snake') {
      assert.notEqual(p0.spineBend, p1.spineBend, `${key} spine must undulate`);
    }
    if (key === 'glow-worm') {
      assert.ok(p0.glow >= 0 && p0.glow <= 1);
    }
  }
});

test('wildlife module adapter initializes, updates signals, and disposes cleanly', () => {
  let seen = null;
  const mod = createWildlifeModule({
    id: 'anima-test',
    priority: 5,
    cadence: 1,
    onUpdate: (env) => { seen = { ...env }; },
  });
  mod.init({ signals: new Map([['time', 42], ['rainIntensity', 0.4], ['windSpeed', 3.2]]) });
  mod.update(0.016);
  assert.equal(seen.time, 42);
  assert.equal(seen.rainIntensity, 0.4);
  assert.equal(seen.windSpeed, 3.2);
  mod.dispose();
  seen = null;
  mod.update(0.016);
  assert.equal(seen, null);
});
