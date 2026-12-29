// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
// Undo, redo, save and load for everything the user can edit.
import { clamp } from '../core/math.js';
import { SCHEMA } from '../core/params.js';
import { CELL } from './cliffs.js';
import { TYPES } from './scatter.js';
import { PEAK } from './terrain.js';

const VERSION = 3; // of saved islands
const LIMIT = 40;
const ORIGIN = 16, STEPS = 1024; // stored height = (metres + ORIGIN) * STEPS, the grid Terrain.settle() rounds to
const LAND = 1; // metres above sea level where plants may take hold
const SAVED = Object.keys(SCHEMA).filter((key) => key !== 'resolution'); // resolution belongs to the device, not to the island
const ROW_MAX = 20000;
const SLICE = 3; // milliseconds of a frame that finishing a stroke may take
const REST_MAX = 48; // steps in which the ground has to come to rest after a stroke
// Range of every number an item may carry, and whether it must be whole. `size` stands for the width of the map.
const FIELDS = {
  y: [-100, 100], scale: [1e-3, 100], yaw: [-1e3, 1e3], seed: [0, 1], variant: [0, 999, true], tint: [0, 1], traced: [0, 999, true],
  squash: [1e-3, 20], lean: [-1e3, 1e3], nx: [-1, 1], ny: [-1, 1], nz: [-1, 1], high: [1e-3, 100], out: [-100, 100], run: [0, 100], skew: [-10, 10],
};
const REQUIRED = ['x', 'y', 'z', 'scale', 'yaw', 'seed', 'variant'];
const NEEDS = { traced: ['squash'], high: ['out', 'run', 'skew', 'cell'] }; // fields that only make sense together with others
const STONES = new Set(['rock', 'stack', 'slab', 'pebble']); // their `tint` is the name of a palette

/** Row-predicted integers as variable-length bytes with zero runs: smooth ground takes about one byte per sample. */
function pack(values, width) {
  const bytes = [];
  const put = (v) => {
    for (; v > 127; v >>>= 7) bytes.push((v & 127) | 128);
    bytes.push(v);
  };
  let run = 0;
  for (let o = 0; o < values.length; o++) {
    const d = values[o] - predict(values, o, width);
    if (d === 0) {
      run++;
      continue;
    }
    if (run) put(0), put(run);
    run = 0;
    put(d > 0 ? d * 2 : -d * 2 - 1);
  }
  if (run) put(0), put(run);
  let text = '';
  for (let i = 0; i < bytes.length; i += 0x8000) text += String.fromCharCode(...bytes.slice(i, i + 0x8000));
  return btoa(text);
}

/** Fills `out` from `pack`ed text; throws unless the text holds exactly that many samples, all within 0..max. */
function unpack(text, out, width, max) {
  const bin = atob(text);
  let at = 0;
  const get = () => {
    let v = 0;
    for (let shift = 0; shift < 28; shift += 7) {
      if (at >= bin.length) break;
      const b = bin.charCodeAt(at++);
      v |= (b & 127) << shift;
      if (b < 128) return v;
    }
    throw new Error('damaged number');
  };
  for (let o = 0; o < out.length; ) {
    const v = get(), run = v ? 1 : get(), d = v & 1 ? -(v + 1) / 2 : v / 2;
    if (run < 1 || run > out.length - o) throw new Error('damaged run');
    for (const end = o + run; o < end; o++) {
      const value = predict(out, o, width) + d;
      if (value < 0 || value > max) throw new Error('sample out of range');
      out[o] = value;
    }
  }
  if (at !== bin.length) throw new Error('trailing data');
  return out;
}

const isTable = (v) => v !== null && typeof v === 'object' && !Array.isArray(v);

/** Throws unless `tables` are complete scatter lists in which every field is of its kind and within its range. */
function checkItems(tables, size) {
  if (!isTable(tables)) throw new Error('no items');
  const { bare = [] } = tables, cell = [0, Math.ceil(size / CELL) ** 2 - 1, true], within = (v, [min, max, whole]) => Number.isFinite(v) && v >= min && v <= max && (!whole || Number.isInteger(v));
  if (!Array.isArray(bare) || bare.length > cell[1] + 1 || !bare.every((v) => within(v, cell))) throw new Error('bad cleared cells');
  const ranges = { ...FIELDS, x: [-size / 2, size / 2], z: [-size / 2, size / 2], cell };
  for (const type of TYPES) {
    const { keys, rows } = tables[type] ?? {};
    if (!Array.isArray(keys) || !Array.isArray(rows) || rows.length > ROW_MAX) throw new Error(`no ${type} table`);
    if (new Set(keys).size !== keys.length || !keys.every((k) => /^[a-z]\w*$/i.test(k))) throw new Error(`bad ${type} fields`);
    const fits = (v, i) => {
      const key = keys[i];
      if (v === null) return !REQUIRED.includes(key);
      if (key === 'tint' && STONES.has(type)) return typeof v === 'string' && /^[a-z]{1,24}$/.test(v) && !(v in {});
      return Object.hasOwn(ranges, key) ? within(v, ranges[key]) : typeof v === 'boolean' || within(v, [-1e4, 1e4]);
    };
    const has = (row, key) => (row[keys.indexOf(key)] ?? null) !== null;
    for (const row of rows) {
      if (!Array.isArray(row) || row.length !== keys.length || !row.every(fits)) throw new Error(`bad ${type}`);
      if (!REQUIRED.every((key) => has(row, key))) throw new Error(`incomplete ${type}`);
      for (const key in NEEDS) if (has(row, key) && !NEEDS[key].every((other) => has(row, other))) throw new Error(`incomplete ${type}`);
    }
  }
}

/**
 * Item tables of a version 1 or 2 file in the present form. The first rocks on cliffs, known by their `nx`, counted cells of a finer grid. Later
 * ones had no `out`: they leaned back by `run`, but at most by half their height, and their foot stood out from the rim by as much.
 */
function upgrade(tables, size) {
  const { keys, rows } = tables.slab, [x, z, cell, high, run] = ['x', 'z', 'cell', 'high', 'run'].map((key) => keys.indexOf(key));
  const slab = (list, change) => ({ ...tables, slab: { keys: list, rows: rows.map(change) } });
  if (keys.includes('nx')) {
    const index = (v) => Math.floor((v + size / 2) / CELL);
    return slab(keys, (row) => row.map((v, i) => (i === cell ? index(row[z]) * Math.ceil(size / CELL) + index(row[x]) : v)));
  }
  if (high < 0 || run < 0 || keys.includes('out')) return tables;
  const lean = (row) => (row[high] === null || row[run] === null ? null : Math.min(row[run], row[high] * 0.5));
  return slab([...keys, 'out'], (row) => [...row.map((v, i) => (i === run ? lean(row) : v)), lean(row)]);
}

function predict(v, o, width) {
  const left = o % width ? v[o - 1] : 0, up = o >= width ? v[o - width] : 0;
  return left && up ? left + up - v[o - width - 1] : left || up;
}

export default function create(ctx) {
  const { terrain, scatter, params } = ctx;
  const undo = [], redo = [], listeners = new Set();
  // `base` is the state as of the last history entry; entries only keep the rectangle of each layer that differs from it.
  const layers = [
    { live: terrain.heights, base: terrain.base, width: terrain.res, step: 1, n: 1 },
    { live: terrain.paint, base: terrain.paint.slice(), width: terrain.paintRes, step: terrain.res / terrain.paintRes, n: 4 },
  ];
  const [land, cover] = layers;
  let lists = null, plan = terrain.seed;
  let closing = null; // what is left to do for the stroke that just ended
  terrain.edited = null;

  /** Bounds [x0, z0, x1, z1), in the layer's own cells, of what differs from `base` inside the texel rectangle; null if nothing does. */
  const changes = ({ live, base, width, step, n }, rect) => {
    const [a, b, c, d] = rect.map((v, i) => (i < 2 ? Math.floor(v / step) : Math.ceil(v / step)));
    let x0 = c, z0 = d, x1 = a, z1 = b;
    for (let j = b; j < d; j++)
      for (let i = a; i < c; i++) {
        const o = (j * width + i) * n;
        let k = 0;
        while (k < n && live[o + k] === base[o + k]) k++;
        if (k === n) continue;
        x0 = Math.min(x0, i); x1 = Math.max(x1, i + 1); z0 = Math.min(z0, j); z1 = j + 1;
      }
    return x1 > x0 ? [x0, z0, x1, z1] : null;
  };
  const rows = ({ width, n }, [x0, z0, x1, z1], fn) => {
    for (let j = z0, size = (x1 - x0) * n; j < z1; j++) fn((j * width + x0) * n, (j * width + x1) * n, (j - z0) * size);
  };
  const cut = (l, from, rect) => {
    const [x0, z0, x1, z1] = rect, out = new l.live.constructor((x1 - x0) * (z1 - z0) * l.n);
    rows(l, rect, (a, b, at) => out.set(from.subarray(a, b), at));
    return { rect, data: out };
  };
  const touch = (l, rect) => terrain.touch(...rect.map((v) => v * l.step), l === cover);
  const same = (a, b) => Object.keys(a).every((t) => a[t].length === b[t].length && a[t].every((item, i) => item === b[t][i]));
  const settings = () => Object.fromEntries(SAVED.map((key) => [key, params[key]]));
  const apply = (values) => Object.entries(values).forEach(([key, v]) => params.set(key, v));
  const notify = () => listeners.forEach((fn) => fn());

  /** Swaps an entry with the live state and returns the entry that reverses it. */
  const swap = (entry) => {
    const back = { seed: terrain.seed, lists: scatter.snapshot(), parts: entry.parts.map((part, i) => part && cut(layers[i], layers[i].live, part.rect)), settings: entry.settings && settings() };
    terrain.seed = plan = entry.seed;
    entry.parts.forEach((part, i) => {
      if (!part) return;
      const l = layers[i];
      rows(l, part.rect, (a, b, at) => {
        const row = part.data.subarray(at, at + b - a);
        l.live.set(row, a);
        l.base.set(row, a);
      });
      touch(l, part.rect);
    });
    terrain.flush();
    terrain.edited = null;
    if (entry.settings) apply(entry.settings);
    scatter.restore(entry.lists);
    return back;
  };

  /**
   * Lets the ground of the last stroke come to rest and stores what changed, pausing wherever the rest can wait for the next frame. Returns
   * whether there was a change. `before` holds the slider values to bring back, for edits that replace the whole island.
   */
  function* close(before = null) {
    const old = lists;
    for (let i = 0; i < REST_MAX && terrain.rest(); i++) yield;
    const area = terrain.edited;
    let rects = [null, null];
    if (area) {
      if (terrain.settle(...area)) terrain.touch(...area);
      yield;
      terrain.flush();
      yield;
      terrain.edited = null;
      rects = layers.map((l) => changes(l, area));
      yield;
    }
    if (!rects[0] && !rects[1] && !before) {
      if (same(old, scatter.items)) return false;
      if (area) {
        // The ground came to rest as it was, but rocks on it were rebuilt meanwhile.
        scatter.restore(old);
        return false;
      }
    }
    if (rects[0] && !before) {
      const [x0, z0, x1, z1] = rects[0].map((v) => v * terrain.cell - terrain.size / 2);
      const index = (v) => clamp(Math.floor((v + terrain.size / 2) / terrain.cell), 0, terrain.res - 1);
      yield* scatter.colonise({ x0, z0, x1, z1 }, (x, z) => land.base[index(z) * terrain.res + index(x)] > LAND);
      yield;
    }
    undo.push({ seed: plan, lists: old, parts: layers.map((l, i) => rects[i] && cut(l, l.base, rects[i])), settings: before });
    layers.forEach((l, i) => rects[i] && rows(l, rects[i], (a, b) => l.base.set(l.live.subarray(a, b), a)));
    if (undo.length > LIMIT) undo.shift();
    redo.length = 0;
    return true;
  }

  /** Works on `closing` for about `ms` milliseconds. */
  const proceed = (ms) => {
    const until = performance.now() + ms;
    while (closing) {
      const { done, value } = closing.next();
      if (done) {
        closing = lists = null;
        if (value) notify();
      } else if (performance.now() > until) return;
    }
  };
  /** Ends the stroke, if there is one, and completes all work on it. */
  const finish = (before) => {
    if (lists) closing ||= close(before);
    proceed(Infinity);
  };

  ctx.world = {
    /** `fn()` runs after every finished edit, undo, redo, new island and load. */
    onChange(fn) {
      listeners.add(fn);
    },
    finish,
    /** Call before the first change of a stroke. */
    begin() {
      finish();
      lists = scatter.snapshot();
      plan = terrain.seed;
      terrain.startStroke();
    },
    /** Call when the stroke ends. A stroke that changed nothing leaves no entry. After a large one the ground settles over the next frames. */
    commit() {
      if (!lists || closing) return;
      closing = close();
      proceed(SLICE);
    },
    canUndo: () => undo.length > 0 || !!closing,
    canRedo: () => redo.length > 0 && !closing,
    undo() {
      finish();
      if (!undo.length) return;
      redo.push(swap(undo.pop()));
      notify();
    },
    redo() {
      finish();
      if (!redo.length) return;
      undo.push(swap(redo.pop()));
      notify();
    },
    /** Replaces the island with a freshly generated one. */
    regenerate(seed) {
      this.begin();
      terrain.generate(seed);
      terrain.flush();
      scatter.populate(seed);
      finish(settings());
    },
    /** Snapshot that survives JSON.stringify and restores the exact state. */
    save() {
      finish();
      const { res, paintRes, paint } = terrain, count = paintRes * paintRes;
      const channel = (c) => pack(Uint8Array.from({ length: count }, (_, i) => paint[i * 4 + c]), paintRes);
      return {
        version: VERSION, seed: terrain.seed, params: settings(),
        heights: pack(Int32Array.from(terrain.heights, (h) => (h + ORIGIN) * STEPS), res), paint: [0, 1, 2, 3].map(channel), items: scatter.save(),
      };
    },
    /** Restores a `save`. Everything is checked first: a damaged file throws and changes nothing. */
    load(data) {
      if (!isTable(data) || !Number.isInteger(data.version) || data.version < 1 || data.version > VERSION) throw new Error('unknown version');
      const { seed, paint } = data, { res, paintRes, size } = terrain;
      if (!Number.isInteger(seed) || seed < 1 || seed > 1e9) throw new Error('bad seed');
      // Files from before tufts could be cleared have three paint channels, and the first ones no settings.
      if (!Array.isArray(paint) || paint.length < 3 || paint.length > 4) throw new Error('no paint');
      const values = data.params ?? {};
      if (!isTable(values)) throw new Error('bad settings');
      const wanted = {};
      for (const key of SAVED) {
        if (!Object.hasOwn(values, key)) continue;
        if (!Number.isFinite(values[key])) throw new Error(`bad ${key}`);
        wanted[key] = clamp(values[key], SCHEMA[key].min, SCHEMA[key].max);
      }
      const items = data.version < 3 ? upgrade(data.items, size) : data.items;
      checkItems(items, size);
      const heights = unpack(data.heights, new Int32Array(res * res), res, (PEAK + ORIGIN) * STEPS);
      const channels = paint.map((text) => unpack(text, new Uint8Array(paintRes * paintRes), paintRes, 255));

      this.begin();
      const before = settings();
      for (let i = 0; i < heights.length; i++) terrain.heights[i] = heights[i] / STEPS - ORIGIN;
      for (let c = 0; c < 4; c++) for (let i = 0; i < paintRes * paintRes; i++) terrain.paint[i * 4 + c] = channels[c]?.[i] ?? 0;
      terrain.seed = seed;
      layers.forEach((l) => touch(l, [0, 0, l.width, l.width]));
      terrain.flush();
      apply(wanted);
      scatter.load(items);
      finish(before);
    },
  };
  return { name: 'history', update: () => proceed(SLICE) };
}
