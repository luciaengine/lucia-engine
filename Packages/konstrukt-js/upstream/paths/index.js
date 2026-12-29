import { MathUtils, Vector3 } from 'three';
import { preparePath } from '../stone/path.js';
import { addStone, compileStone } from '../stone/ashlar.js';
import { buildStepping } from './stepping.js';

const { clamp, radToDeg } = MathUtils;
const option = (value, fallback, low, high) =>
  clamp(Number.isFinite(value) ? value : fallback, low, high);

// From the Garden Designer stone spine. Adapt the block spacing to the
// heading change, then cut both ends against a shared transverse section.
// In particular, a curve does not need a wedge-shaped filler at every joint.
function buildEdging(plan, at, ground, options) {
  const { length, width, closed } = plan;
  const height = option(options.height, 0.16, 0.04, 0.35);
  const blockLength = option(options.blockLength, 0.34, 0.22, 1.8);
  const gap = option(options.gap, 0.012, 0.006, 0.06);
  const embed = Math.min(0.10, height * 0.625);
  const bevel = Math.min(0.014, width * 0.07, height * 0.16);
  const minimum = Math.max(0.16, blockLength * 0.28);
  Object.assign(plan, { height, blockLength, gap, embed });

  function section(station) {
    const center = at(station), normal = at(station, 1);
    const nx = normal.x - center.x, nz = normal.z - center.z;
    return {
      station, nx, nz,
      corner(side, inset) {
        return {
          x: center.x + nx * width / 2 * side + nz * inset,
          z: center.z + nz * width / 2 * side - nx * inset
        };
      }
    };
  }
  const turn = (a, b) => radToDeg(Math.acos(clamp(a.nx * b.nx + a.nz * b.nz, -1, 1)));
  function span(a, b) {
    const middle = section((a.station + b.station) / 2);
    const angle = turn(a, middle) + turn(middle, b);
    if (angle > 5 && b.station - a.station >= 2 * minimum) {
      span(a, middle);
      span(middle, b);
      return;
    }
    const startInset = !closed && a.station === 0 ? 0 : gap / 2;
    const endInset = !closed && b.station === length ? 0 : gap / 2;
    const footprint = [
      a.corner(-1, startInset), b.corner(-1, -endInset),
      b.corner(+1, -endInset), a.corner(+1, startInset)
    ];
    const ys = footprint.map(ground);
    // Survey the centre and both long edges. The joint remains at the planned
    // station even if the ground has a shallow ridge or hollow under the block.
    let lift = 0, drop = 0;
    for (const side of [-1, 0, 1]) {
      const error = ground(middle.corner(side, 0)) -
        ((ys[0] + ys[1]) * (1 - side) + (ys[2] + ys[3]) * (1 + side)) / 4;
      lift = Math.max(lift, error - (height - embed) * 0.5);
      drop = Math.max(drop, -error - embed * 0.5);
    }
    // Ashlar bit order is station, elevation, side.
    const corners = Array.from({ length: 8 }, (_, i) => {
      const k = i & 4 ? 3 - (i & 1) : i & 1;
      const p = footprint[k], y = ys[k] - embed + (i & 2 ? height + lift : -drop);
      return new Vector3(p.x, y, p.z);
    });
    addStone(plan, 'curb', corners, bevel, {
      id: 'curb-' + plan.parts.length, material: 'stone', footprint,
      stationStart: a.station + startInset, stationEnd: b.station - endInset, turn: angle
    });
  }
  // Fit a whole number of blocks to avoid a sliver at the end of the run.
  const count = Math.max(closed ? 4 : 1, Math.round((length + (closed ? 0 : gap)) / (blockLength + gap)));
  let a = section(0);
  for (let i = 1; i <= count; i++) {
    const b = section(i === count ? length : length * i / count);
    span(a, b);
    a = b;
  }
  const result = compileStone(plan);
  result.group.children[0].material.color.setHex(0xbeb9ac);
  return result;
}

export function build(kind, points, options = {}, heightAt = () => 0) {
  if (kind !== 'stepping' && kind !== 'edging') throw new RangeError('Unknown stone path kind.');
  const width = kind === 'stepping' ? option(options.width, 1.02, 0.6, 1.6) : option(options.width, 0.08, 0.08, 0.4);
  const { anchors, closed, length, at } = preparePath(points, width);
  const seed = Number.isFinite(options.seed) ? options.seed | 0 : 1;
  const plan = { kind, width, length, closed, anchors, seed, parts: [] };
  function ground({ x, z }) {
    const y = heightAt(x, z);
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return a finite height in metres.');
    return y;
  }
  if (kind === 'edging') return buildEdging(plan, at, ground, options);
  Object.assign(plan, {
    spacing: option(options.spacing, 1.05, 0.45, 1.6),
    height: option(options.height, 0.065, 0.02, 0.3),
    scatter: option(options.scatter, 0.42, 0, 1),
    sizeVariation: option(options.sizeVariation, 0.38, 0, 1)
  });
  return buildStepping(plan, at, ground);
}
