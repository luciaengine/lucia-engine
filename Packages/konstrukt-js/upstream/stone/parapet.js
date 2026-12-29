import { terrainAt } from './route.js';

function measure(o, key, fallback, min, max) {
  const n = o[key] === undefined ? fallback : o[key];
  if (!Number.isFinite(n) || n < min || n > max)
    throw new RangeError('Choose ' + key + ' between ' + min + ' and ' + max + ' metres.');
  return n;
}

// Every course, including staggered bonds, uses the same half-stone stations.
// The shared cross-sections keep the joints closed on a vertical or horizontal curve.
export function planParapet(site, o, block) {
  const { plan, length } = site;
  if (o.openingWidth || o.coping === false)
    throw new RangeError('A parapet needs continuous coping and no arched opening.');
  const width = measure(o, 'width', plan.width, .16, 1.2);
  const height = measure(o, 'height', .61, .32, 1.6);
  const target = measure(o, 'blockLength', .78, .3, 1.2);
  const course = measure(o, 'courseHeight', .21, .1, .4);
  const cap = Math.min(.13, course * .5), rows = Math.max(1, Math.round((height - cap) / course));
  const pitch = (height - cap) / rows;
  const capWidth = measure(o, 'pierCapWidth', width + .09, width + .06, width + .24);
  const pierWidth = capWidth - .032, copingWidth = Math.min(width + .04, pierWidth - .012);
  const bay = measure(o, 'bay', 5.6, capWidth + .4, 12);
  const endHeight = measure(o, 'endPierHeight', height + .21, height + .065, height + 1);
  const pierHeight = measure(o, 'pierHeight', height + .11, height + .065, height + 1);
  const run = length - (plan.closed ? 0 : capWidth);
  if (run < pierWidth + .22) throw new RangeError('Leave room for two piers and a wall panel.');
  const bays = Math.max(plan.closed ? 3 : 1, Math.round(length / bay));
  if (run / bays < pierWidth + .22) throw new RangeError('Increase the pier spacing on this path.');
  const low = o.detail === 'low';
  Object.assign(plan, {detail: o.detail ?? 'full', height, courseHeight: pitch, blockLength: target,
    coping: true, copingWidth, piers: [], footings: [], crowns: []});
  const centerY = s => site.ground(site.at(s));
  const bearing = i => (plan.closed ? 0 : capWidth / 2) + run * i / bays;
  for (let i = 0; i < (plan.closed ? bays : bays + 1); i++) {
    const station = bearing(i), id = 'pier-' + i;
    const end = plan.closed ? null : i === 0 ? 'start' : i === bays ? 'end' : null;
    const h = end ? endHeight : pierHeight;
    const y = centerY(station), position = { ...site.at(station), y };
    const a = station - pierWidth / 2, b = station + pierWidth / 2;
    const base = Math.min(...[a, station, b].map(t => terrainAt(site, t, pierWidth).low)) - .065;
    const top = y + h, seat = top - Math.min(.073, .60 * (h - height));
    if (seat < Math.max(centerY(station - capWidth / 2), centerY(station + capWidth / 2),
      centerY(a), centerY(b)) + height + .002)
      throw new RangeError('Raise the pier cap to clear the uphill end of the coping.');
    plan.piers.push({id, end, station, position, width:pierWidth, height:h, capWidth, topY:top});
    plan.footings.push({id, position, embed:y - base});
    const half = pierWidth / 2;
    const slices = low ? 1 : Math.max(1, Math.round((seat - y) / course));
    for (let j = 0; j < slices; j++) {
      const bottomY = j ? y + (seat - y) * j / slices : base;
      const topY = y + (seat - y) * (j + 1) / slices;
      block(site, 'pier', a, b, -half, half, bottomY, topY, 0,
        {pierId:id, bottomY, topY, split:true});
    }
    const r = capWidth / 2;
    block(site, 'pier-cap', station - r, station + r, -r, r, seat, top, low ? 0 : .01,
      {pierId:id, bottomY:seat, topY:top, split:true});
  }
  for (let i = 0; i < bays; i++) {
    const a = bearing(i) + pierWidth / 2, b = bearing(i + 1) - pierWidth / 2;
    // Refine the same lattice in both levels. Reject a cliff instead of drawing
    // a paper-thin or floating parapet over an unresolvable height discontinuity.
    let cells = 2 * Math.max(1, Math.round((b - a) / target)), grid;
    for (;;) {
      grid = Array.from({length:cells + 1}, (_, j) => terrainAt(site, a + (b - a) * j / cells));
      let error = 0;
      for (let j = 1; j <= cells; j++) {
        const p = grid[j - 1], q = grid[j];
        for (const t of [.25, .5, .75]) error = Math.max(error,
          Math.abs(centerY(p.station + (q.station - p.station) * t) - p.center - (q.center - p.center) * t));
      }
      if (error <= .008) break;
      if ((b - a) / cells < .09) throw new RangeError('Use a more continuous grade between parapet piers.');
      cells *= 2;
    }
    const bed = p => p.low - .065;
    const level = offset => p => p.center + offset;
    function put(j, k, role, w, bottom, top, row, bevel) {
      const start = grid[j], end = grid[k], mid = grid[(j + k) >> 1];
      const pair = fn => [fn(start), fn(end), fn(start), fn(end)];
      block(site, role, start.station, end.station, -w / 2, w / 2, pair(bottom), pair(top), bevel,
        {bay:i, course:row, startY:top(start), endY:top(end), split:k - j === 2,
          midBed:bottom(mid), midCrown:top(mid)});
    }
    for (let row = 0; row < (low ? 1 : rows); row++) {
      for (let j = 0; j < cells;) {
        const k = Math.min(cells, j + (!j && (row & 1) ? 1 : 2));
        put(j, k, 'block', width, row ? level(pitch * row) : bed,
          level(low ? height - cap : pitch * (row + 1)), row, 0);
        j = k;
      }
    }
    const crest = p => ({...p.point, y:p.center + height});
    for (let j = 0; j < cells; j += 2) {
      put(j, j + 2, 'coping', copingWidth, level(height - cap), level(height), rows, low ? 0 : .008);
      for (let k = j; k < j + 2; k++) plan.crowns.push({from:crest(grid[k]), to:crest(grid[k + 1]), width:copingWidth});
    }
  }
}
