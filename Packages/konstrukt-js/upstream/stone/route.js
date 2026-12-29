// Adapted from the Garden Designer route-window classifier. A single
// endpoint grade would flatten an entire hill whose two approaches start
// at the same elevation. Keep the uphill and downhill runs distinct.
const PLATFORM_ENTER = 0.03;
const PLATFORM_EXIT = 0.05;
const STAIRS_ENTER = 1 / 6;
const STAIRS_EXIT = 1 / 7.5;
const EPS = 1e-8;

function classify(state, rise, grade) {
  if (state === 'stairs' && grade > STAIRS_EXIT + EPS) return 'stairs';
  if (rise <= (state === 'platform' ? PLATFORM_EXIT : PLATFORM_ENTER) + EPS) return 'platform';
  return grade >= STAIRS_ENTER - EPS ? 'stairs' : 'ramp';
}

export function terrainAt(site, station, width = site.plan.width) {
  const point = site.at(station);
  const center = site.ground(point);
  let high = center, low = center;
  // A wide terrace can cover a ridge between the centerline and the rim.
  // Keep the center and both edges exact, with at most 30 cm between probes.
  const steps = Math.max(1, Math.ceil(width / 0.6));
  for (let i = -steps; i <= steps; i++) {
    if (!i) continue;
    const height = site.ground(site.at(station, width * i / (steps * 2)));
    high = Math.max(high, height);
    low = Math.min(low, height);
  }
  return { station, point, center, high, low };
}

function windowBounds(samples, span) {
  const total = samples.at(-1).station;
  const anchors = [0];
  // Protect crests, troughs and sharp changes in grade. Do not let a
  // confirmation window smear one of those breaks across a whole bay.
  for (let i = 1; i < samples.length - 1; i++) {
    const a = samples[i - 1], b = samples[i], c = samples[i + 1];
    const before = (b.center - a.center) / (b.station - a.station);
    const after = (c.center - b.center) / (c.station - b.station);
    const turn = before * after < -EPS || Math.abs(before - after) >= STAIRS_ENTER;
    if (turn && b.station - anchors.at(-1) >= span * 0.5 && total - b.station >= span * 0.5) {
      anchors.push(b.station);
    }
  }
  anchors.push(total);
  const bounds = [0];
  for (let i = 1; i < anchors.length; i++) {
    const start = anchors[i - 1], length = anchors[i] - start;
    const count = Math.max(1, Math.round(length / span));
    for (let j = 1; j <= count; j++) bounds.push(start + length * j / count);
  }
  return bounds;
}

function classifyWindows(site, samples) {
  // Keep the windows at walking scale. A broad path still needs to see a
  // three-metre flight between two gently sloped landings.
  const span = Math.min(1.5, Math.max(0.75, 0.75 * site.plan.width));
  const bounds = windowBounds(samples, span);
  const windows = [];
  let state, pending;
  for (let i = 1; i < bounds.length; i++) {
    const fromStation = bounds[i - 1], toStation = bounds[i];
    const delta = site.ground(site.at(toStation)) - site.ground(site.at(fromStation));
    const grade = Math.abs(delta) / (toStation - fromStation);
    const candidate = classify(state, Math.abs(delta), grade);
    state ??= candidate;
    const direction = Math.abs(delta) <= PLATFORM_ENTER ? 0 : Math.sign(delta);
    windows.push({ fromStation, toStation, direction, profileId: state });
    if (candidate === state) {
      pending = undefined;
      continue;
    }
    // Two consecutive windows must confirm a new profile. One oversteep
    // sample is often just a stone or a dip in the underlying heightfield.
    if (pending?.profileId !== candidate) pending = { profileId: candidate, first: windows.length - 1 };
    const confirmed = pending.first < windows.length - 1 && toStation - windows[pending.first].fromStation >= span - EPS;
    // At the last endpoint no second window exists to confirm an approach.
    // Use a full final window, so a mirrored hillside keeps both approaches.
    const terminal = i === bounds.length - 1 && toStation - fromStation >= 0.9 * span;
    if (confirmed || terminal) {
      state = candidate;
      for (let j = pending.first; j < windows.length; j++) windows[j].profileId = candidate;
      pending = undefined;
    }
  }
  const runs = [];
  for (const window of windows) {
    const prev = runs.at(-1);
    if (prev?.profileId === window.profileId &&
      (window.profileId === 'platform' || !window.direction || !prev.direction || prev.direction === window.direction)) {
      prev.toStation = window.toStation;
      prev.direction ||= window.direction;
    } else runs.push({ ...window });
  }
  return runs;
}

function section(profileId, fromStation, toStation, startY, endY) {
  return { profileId, fromStation, toStation, startY, endY };
}

// Preserve a level turning bay at a deliberate bend inside a long flight.
// Measure over a walking-scale window on the fitted line. Measuring adjacent
// raw samples instead would make landings appear and disappear with jitter.
function protectBends(site, runs, samples) {
  const { width, anchors } = site.plan;
  const half = width / 2, clearance = half + Math.max(0.75, width * 0.75);
  const probe = Math.max(0.8, width * 0.7);
  let cursor = 0;
  for (const anchor of anchors.slice(1, -1)) {
    const distance = p => (anchor.x - p.x) ** 2 + (anchor.z - p.z) ** 2;
    while (cursor + 1 < samples.length && distance(samples[cursor + 1].point) < distance(samples[cursor].point)) cursor++;
    const { station, point } = samples[cursor];
    const index = runs.findIndex(run => run.profileId === 'stairs' &&
      station > run.fromStation + clearance && station < run.toStation - clearance);
    if (index < 0) continue;
    const before = site.at(station - probe), after = site.at(station + probe);
    const dx = point.x - before.x, dz = point.z - before.z;
    const ex = after.x - point.x, ez = after.z - point.z;
    const cosine = (dx * ex + dz * ez) / (Math.hypot(dx, dz) * Math.hypot(ex, ez));
    if (cosine > Math.cos(20 * Math.PI / 180)) continue;
    const flight = runs[index];
    runs.splice(index, 1, { ...flight, toStation: station - half },
      { profileId: 'platform', fromStation: station - half, toStation: station + half },
      { ...flight, fromStation: station + half });
  }
  return runs;
}

// Subdivide a long, curved vertical profile when a single straight grade
// would require lifting both ends by more than half a typical riser. Keep
// nearly level shelves intact, and avoid tiny residual flights at either end.
function fitRuns(site, runs, samples) {
  const result = [];
  function fit(profileId, a, b) {
    let split, deviation = 0.09;
    if (profileId !== 'platform' && b - a > 1.5) {
      const start = terrainAt(site, a).high, end = terrainAt(site, b).high;
      for (const p of samples) {
        if (p.station < a + 0.75 || p.station > b - 0.75) continue;
        const error = Math.abs(p.high - (start + (end - start) * (p.station - a) / (b - a)));
        if (error > deviation) { deviation = error; split = p.station; }
      }
    }
    if (split === undefined) result.push({ profileId, fromStation: a, toStation: b });
    else {
      fit(profileId, a, split);
      fit(profileId, split, b);
    }
  }
  for (const run of runs) fit(run.profileId, run.fromStation, run.toStation);
  return result;
}

function hillsideSections(site, samples, targetRiser) {
  const classified = classifyWindows(site, samples);
  const runs = fitRuns(site, protectBends(site, classified, samples), samples);
  const levels = [samples[0].high, ...runs.map(run => terrainAt(site, run.toStation).high)];
  const sections = [];
  // Adjacent sections share an elevation, including at a change of profile.
  // Raise the chord just enough to clear even the high side of a cross slope.
  for (const [i, run] of runs.entries()) {
    const { fromStation: a, toStation: b } = run;
    let lift = 0;
    for (const p of samples) {
      if (p.station < a || p.station > b) continue;
      const y = levels[i] + (levels[i + 1] - levels[i]) * (p.station - a) / (b - a);
      lift = Math.max(lift, p.high - y);
    }
    levels[i] += lift;
    levels[i + 1] += lift;
  }
  if (site.plan.closed) levels[0] = levels[levels.length - 1] = Math.max(levels[0], levels.at(-1));
  // Connected platform runs must share one level even across a ring seam.
  for (let pass = 0; pass < 2; pass++) {
    for (const [i, run] of runs.entries()) {
      if (run.profileId !== 'platform') continue;
      levels[i] = levels[i + 1] = Math.max(levels[i], levels[i + 1]);
    }
    if (site.plan.closed) levels[0] = levels[levels.length - 1] = Math.max(levels[0], levels.at(-1));
  }
  for (const [i, run] of runs.entries()) {
    const { fromStation: a, toStation: b } = run;
    const top = section(run.profileId, a, b, levels[i] + 0.035, levels[i + 1] + 0.035);
    const rise = Math.abs(top.endY - top.startY);
    const grade = rise / (b - a);
    if (top.profileId !== 'platform') {
      const threshold = top.profileId === 'stairs' ? STAIRS_EXIT : STAIRS_ENTER;
      top.profileId = rise >= 0.10 && grade >= threshold - EPS ? 'stairs' : 'ramp';
    }
    if (top.profileId === 'stairs') {
      top.steps = Math.max(1, Math.min(128, Math.round(rise / targetRiser)));
      top.riser = rise / top.steps;
      top.going = (b - a) / top.steps;
    }
    sections.push(top);
  }
  return sections;
}

export function routeSections(site, options) {
  const { plan, length } = site;
  const count = Math.max(4, 2 * Math.ceil(length / 0.24));
  const samples = Array.from({ length: count + 1 }, (_, i) => terrainAt(site, length * i / count));
  if (plan.kind === 'platform') {
    const y = Math.max(...samples.map(p => p.high)) + options.height;
    return [section('platform', 0, length, y, y)];
  }
  if (plan.kind === 'ramp') {
    if (plan.closed && Math.abs(options.rise) > EPS) {
      throw new RangeError('A rising ramp needs distinct ends. Use a level platform for a closed path.');
    }
    const y = Math.max(...samples.map(p => p.high - options.rise * p.station / length)) + 0.035;
    return [section('ramp', 0, length, y, y + options.rise)];
  }
  return hillsideSections(site, samples, options.targetRiser);
}
