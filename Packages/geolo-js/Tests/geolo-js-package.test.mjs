import assert from 'node:assert/strict';
import test from 'node:test';
import {
  GEOLO_LOD_TIERS,
  GEOLO_STONE_KINDS,
  auditMesh,
  compile,
  createGravelTextureSet,
  createLuciaGeoloSite,
  createSurfaceTextureSet,
  finish,
  formation,
  formations,
  gravelData,
  hull,
  listGeoloCatalog,
  lithologies,
  outcrop,
  piece,
  surfaceData,
  surfaceTypes,
} from '../web/index.mjs';

function makeMockThree() {
  return {
    RGBAFormat: 1023,
    RepeatWrapping: 1000,
    LinearMipmapLinearFilter: 1008,
    LinearFilter: 1006,
    BufferAttribute: class {
      constructor(array, itemSize) {
        this.array = array;
        this.itemSize = itemSize;
      }
    },
    BufferGeometry: class {
      constructor() {
        this.attributes = {};
        this.index = null;
        this.disposed = false;
      }
      setAttribute(name, attr) {
        this.attributes[name] = attr;
      }
      setIndex(idx) {
        this.index = idx;
      }
      computeBoundingBox() {}
      computeBoundingSphere() {}
      dispose() {
        this.disposed = true;
      }
    },
    MeshStandardMaterial: class {
      constructor(params) {
        Object.assign(this, params);
        this.disposed = false;
      }
      dispose() {
        this.disposed = true;
      }
    },
    DataTexture: class {
      constructor(data, width, height, format) {
        this.data = data;
        this.width = width;
        this.height = height;
        this.format = format;
        this.userData = {};
      }
    },
    Mesh: class {
      constructor(geometry, material) {
        this.geometry = geometry;
        this.material = material;
        this.userData = {};
      }
    },
    Group: class {
      constructor() {
        this.children = [];
      }
      add(child) {
        this.children.push(child);
      }
    },
  };
}

test('catalog exposes all lithologies, formations, stone kinds, surfaces, and LOD tiers', () => {
  const catalog = listGeoloCatalog();
  assert.deepEqual(catalog.lithologies, Object.keys(lithologies));
  assert.deepEqual(catalog.stoneKinds, [...GEOLO_STONE_KINDS]);
  assert.deepEqual(catalog.surfaces, Object.keys(surfaceTypes));
  assert.deepEqual(catalog.lods, [...GEOLO_LOD_TIERS]);
  assert.ok(catalog.lithologies.length >= 9);
  assert.ok(Object.keys(catalog.formations).length >= 7);
  assert.ok(catalog.surfaces.length >= 10);
});

test('piece() produces deterministic closed geometry for all stone kinds and LOD tiers', () => {
  for (const kind of GEOLO_STONE_KINDS) {
    const a = piece({ id: `s-${kind}`, kind, rock: kind === 'drum' ? 'basalt' : 'sandstone', seed: 101, lod: 'near' });
    const b = piece({ id: `s-${kind}`, kind, rock: kind === 'drum' ? 'basalt' : 'sandstone', seed: 101, lod: 'near' });
    assert.deepEqual(a.positions, b.positions, `${kind} positions must be deterministic`);
    assert.deepEqual(a.indices, b.indices, `${kind} indices must be deterministic`);
    const audit = auditMesh(a.positions, a.indices);
    assert.equal(audit.boundaryEdges, 0, `${kind} must be closed`);
    assert.equal(audit.windingConflicts, 0, `${kind} must have consistent winding`);
    assert.ok(audit.signedVolume > 0, `${kind} must have positive volume`);

    const far = piece({ id: `s-${kind}`, kind, rock: kind === 'drum' ? 'basalt' : 'sandstone', seed: 101, lod: 'far' });
    assert.ok(far.indices.length <= a.indices.length, `${kind} far LOD must not exceed near LOD`);
  }
});

test('representative formations pass watertight topology audits', () => {
  const samples = [
    { kind: 'basalt', form: 'organ', cooling: 0.35 },
    { kind: 'hoodoo', form: 'spires', erosion: 0.55 },
    { kind: 'arch', form: 'gate', erosion: 0.55 },
    { kind: 'concretion', form: 'split', shrinkage: 0.5 },
    { kind: 'tsingy', form: 'blade', rain: 0.6 },
    { kind: 'tufa', form: 'lump', porosity: 0.5 },
    { kind: 'landform', form: 'fold', erosion: 0.5 },
  ];
  for (const spec of samples) {
    assert.ok(Object.hasOwn(formations, spec.kind));
    const mesh = formation({ ...spec, seed: 42, lod: 'far' });
    assert.equal(mesh.audit.boundaryEdges, 0, `${spec.kind}/${spec.form} must have no boundary edges`);
    assert.equal(mesh.audit.windingConflicts, 0, `${spec.kind}/${spec.form} must have consistent winding`);
    assert.ok(mesh.audit.signedVolume > 0, `${spec.kind}/${spec.form} must have positive volume`);
    const finished = finish(mesh, mesh.rock);
    assert.equal(finished.normals.length, mesh.positions.length);
    assert.equal(finished.colors.length, mesh.positions.length);
  }
});

test('outcrop() generates closed bedrock walls for sandstone, gohrisch, and granite', () => {
  for (const spec of [
    { rock: 'sandstone', form: 'shelf', lod: 'far', seed: 7 },
    { rock: 'gohrisch', form: 'alcove', lod: 'far', seed: 13 },
    { rock: 'granite', form: 'wall', lod: 'far', seed: 19 },
  ]) {
    const wall = outcrop(spec);
    assert.equal(wall.audit.boundaryEdges, 0, `${spec.rock}/${spec.form} must be watertight`);
    assert.equal(wall.audit.windingConflicts, 0);
    assert.ok(wall.audit.signedVolume > 0);
    assert.ok(wall.triangles > 100);
  }
});

test('gravelData() and surfaceData() produce valid periodic RGBA buffers', () => {
  const fines = [
    { material: 'sandstone', diameter: 0.04 },
    { material: 'sandstone', diameter: 0.06 },
  ];
  const gravel = gravelData(fines, { seed: 5, rock: 'sandstone', resolution: 64, tile: 1.0 });
  assert.equal(gravel.albedo.length, 64 * 64 * 4);
  assert.equal(gravel.normals.length, 64 * 64 * 4);

  const surface = surfaceData('gneiss', { size: 64, seed: 17 });
  assert.equal(surface.albedo.length, 64 * 64 * 4);
  assert.equal(surface.normalRoughness.length, 64 * 64 * 4);
  assert.ok(surface.heightRange[1] > surface.heightRange[0]);

  const THREE = makeMockThree();
  const gravelTex = createGravelTextureSet(gravel, THREE);
  assert.equal(gravelTex.map.width, 64);
  assert.equal(gravelTex.normalMap.height, 64);
  assert.equal(gravelTex.map.userData.metersPerTile, 1.0);

  const surfTex = createSurfaceTextureSet('travertine', THREE, { size: 64 });
  assert.equal(surfTex.map.width, 64);
  assert.equal(surfTex.normalRoughnessMap.height, 64);
});

test('compile() and createLuciaGeoloSite() batch formations and stones into Three.js meshes', () => {
  const options = {
    seed: 42,
    lod: 'far',
    formations: [{ id: 'pipes', kind: 'basalt', form: 'organ', cooling: 0.4, x: 0, z: 0 }],
    pieces: [
      { id: 'slab-1', kind: 'slab', rock: 'sandstone', x: 3, z: 2, size: [1.2, 0.35, 0.9] },
      { id: 'cobble-1', kind: 'pebble', rock: 'limestone', x: -2, z: 1, size: [0.32, 0.16, 0.24], transport: 0.8 },
    ],
  };
  const compiled = compile(options);
  assert.ok(compiled.cells.length >= 2);
  assert.ok(compiled.metrics.triangles > 0);

  const THREE = makeMockThree();
  const built = createLuciaGeoloSite(options, THREE);
  assert.equal(built.meshes.length, compiled.cells.length);
  assert.equal(built.group.children.length, compiled.cells.length);
  for (const mesh of built.meshes) {
    assert.ok(mesh.geometry.attributes.position.array.length > 0);
    assert.ok(mesh.geometry.attributes.normal.array.length > 0);
    assert.ok(mesh.geometry.attributes.color.array.length > 0);
  }
  built.dispose();
  assert.ok(built.meshes.every((m) => m.geometry.disposed));
});

test('hull preserves input order and tsingy shallow corridors remain watertight', () => {
  const pts = [[1, 1], [-1, 1], [1, -1], [-1, -1]];
  const copy = pts.map((p) => [...p]);
  const out = hull(pts);
  assert.deepEqual(pts, copy);
  assert.equal(out.length, 4);

  const shallow = formation({ kind: 'tsingy', form: 'corridor', size: [4, 3, 2.2], seed: 42, lod: 'far' });
  assert.equal(shallow.audit.boundaryEdges, 0);
  assert.ok(shallow.audit.signedVolume > 0);
  assert.throws(
    () => formation({ kind: 'tsingy', form: 'corridor', size: [4, 3, 1.0], seed: 42, lod: 'far' }),
    RangeError,
  );
});
