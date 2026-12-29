import { Vector3 } from 'three';
import { preparePath } from '../stone/path.js';
import { assembler, dimension } from './solid.js';
import { dryStone, polygonal } from './masonry.js';
import { boulders } from './boulders.js';
import { gabion } from './gabion.js';
import { balustrade, parapet } from './balustrade.js';
import { battlement } from './battlement.js';
import { arcade } from './arcade.js';
import { vineyardWall } from './vineyard.js';
import { terraceRail } from './rail.js';
import { courtWall } from './court.js';
import { configureEndJoints, finishEndJoints } from './joints.js';

const profiles = {
  arcade: [arcade, [0.52, 0.32, 0.95], [3.25, 1.65, 4.8]],
  vineyardWall: [vineyardWall, [0.64, 0.40, 1.10], [2.4, 0.95, 4.2]],
  balustrade: [balustrade, [0.34, 0.22, 0.58], [1.08, 0.68, 1.65]],
  terraceRail: [terraceRail, [0.20, 0.20, 0.20], [1.05, 0.55, 1.65]],
  dryStone: [dryStone, [0.56, 0.30, 1.2], [1.12, 0.45, 2.2]],
  gabion: [gabion, [0.55, 0.35, 1.0], [1.0, 0.4, 1.8]],
  boulders: [boulders, [0.88, 0.30, 1.8], [0.58, 0.15, 1.4]],
  polygonal: [polygonal, [0.42, 0.22, 1.0], [1.45, 0.50, 2.6]],
  courtWall: [courtWall, [0.34, 0.22, 0.70], [1.55, 0.65, 2.6]],
};
const jointProfiles = new Set(['arcade', 'vineyardWall', 'balustrade']);

export function build(kind, points, options = {}, heightAt = () => 0) {
  if (!Object.hasOwn(profiles, kind)) throw new RangeError('Unknown stonecraft profile.');
  const [generate, widths, heights] = profiles[kind];
  const width = dimension(options.width, ...widths), height = dimension(options.height, ...heights);
  const detail = options.detail ?? 'full';
  if (!['low', 'full'].includes(detail)) throw new RangeError('Choose low or full stone detail.');
  const { anchors, closed, length, at } = preparePath(points, width);
  const plan = { kind, width, height, detail, length, anchors, closed, seed: options.seed ?? 1, parts: [] };
  const joints = jointProfiles.has(kind) ? configureEndJoints(plan, options) : null;
  function ground({ x, z }) {
    const y = heightAt(x, z);
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return a finite height in metres.');
    return y;
  }
  const start = at(0);
  const builder = assembler(plan, new Vector3(start.x, ground(start), start.z),
    joints?.start.flushCut || joints?.end.flushCut);
  const site = { plan, at, ground, member: builder.member };
  const built = generate(site, options);
  if (plan.portal) {
    const {position, direction, width, center, springY, crownY} = plan.portal;
    plan.opening = {position, direction, width, center, springY, crownY};
  }
  if (kind === 'vineyardWall' && options.parapet !== undefined && options.parapet !== 'none') {
    const style = options.parapet;
    const height = dimension(options.railingHeight, 1, .68, 1.5);
    const bay = dimension(options.railBay, 2.45, 1.2, 3.8);
    if (style === 'battlement') {
      battlement(built, {height, bay, gap: dimension(options.gapWidth, .6, .25, 1.2), width: Math.max(.3, width * .8), cap: options.merlonCap});
    } else if (style === 'turned' || style === 'panel') {
      parapet(site, {style, height, bay, width: Math.min(.34, width * .73), stone: plan.finish === 'rubble' ? 'limestone' : 'travertine', spheres: false}, plan.crowns);
    } else terraceRail(site, {style, height, bay}, plan.crowns);
  }
  const result = builder.finish();
  return jointProfiles.has(kind) ? finishEndJoints(result) : result;
}
