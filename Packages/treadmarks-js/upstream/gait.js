import { Vector3 } from 'three';
import { createSoles } from './soles.js';

const interval = .6;
function readBone(target, bone) {
  if (bone?.isVector3) target.copy(bone);
  else if (bone?.matrixWorld) target.setFromMatrixPosition(bone.matrixWorld);
  else return false;
  return true;
}

// The foot provider may return two world points or two animated joints,
// left then right. Read the matrices just evaluated for the pose. No second
// hierarchy walk, skinning, or terrain sampling between strikes. The event
// and its vectors are borrowed until the next contact.
export function footfallStream({ feet, sample, onStep }) {
  const previous = new Vector3(), motion = new Vector3();
  const left = new Vector3(), right = new Vector3();
  const soles = createSoles();
  const hit = {
    position: new Vector3(), up: new Vector3(), forward: new Vector3(), right: new Vector3(),
    id: 0, time: 0, side: 0, speed: 0, age: 0, landing: false, impact: 0,
    material: 'grass', hard: false, submerged: false, depth: 0, cover: 0, wet: 0,
    water: 0, mud: 0, snow: 0, leaves: 0,
    transferWater: 0, transferMud: 0, transferSnow: 0, transferLeaves: 0,
    pressure: 0
  };
  let ready = false, airborne = 0, remainder = 0, stance = 0;
  let floor = Infinity, last = -Infinity, serial = 0;
  function reset() {
    ready = false;
    floor = Infinity;
    last = -Infinity;
    stance = remainder = airborne = 0;
    soles.reset();
  }

  function strike(state, time, speed, age, side, landing, joint, progress) {
    hit.time = time - age;
    hit.side = side;
    hit.speed = speed;
    hit.age = age;
    hit.landing = landing;
    hit.impact = landing ? 1 : Math.min(.95, .28 + speed * .138);
    const { position, up, forward, right } = hit;
    position.lerpVectors(previous, state.pos, progress);
    // The initial tangent frame comes from the caller, including at the
    // origin of a flat world. The material sampler can then tilt it.
    up.copy(state.dir).normalize();
    forward.copy(motion).projectOnPlane(up);
    if (forward.lengthSq() < 1e-12) {
      // A vertical jump has no horizontal tangent. Use the avatar's heading.
      if (Math.abs(up.x) > .999) right.set(0, 0, 1);
      else right.set(1, 0, 0);
      right.projectOnPlane(up).normalize();
      const angle = state.heading ?? 0;
      forward.crossVectors(up, right).multiplyScalar(Math.cos(angle)).addScaledVector(right, Math.sin(angle));
    } else {
      forward.normalize();
      if (state.speed < 0) forward.negate();
    }
    right.crossVectors(forward, up).normalize();
    if (joint) position.copy(joint).addScaledVector(forward, .044);
    else position.addScaledVector(right, side * .12);
    stance = side;
    last = hit.time;
    hit.material='grass';hit.hard=hit.submerged=false;hit.wet=hit.depth=hit.cover=hit.sinkDepth=hit.excavated=0;
    if (!sample(hit, state)) return;
    soles.touch(hit);
    if (hit.submerged) return;
    right.crossVectors(forward, up).normalize();
    forward.crossVectors(up, right).normalize();
    hit.id = ++serial;
    onStep(hit);
  }

  function update(state, dt, time, grounded = true) {
    if(state.paused||!(dt>=0))return;
    const { pos, dir } = state;
    if (!ready || time < last || previous.distanceToSquared(pos) > 64) {
      reset();
      previous.copy(pos);
      ready = true;
    }
    if (!grounded) {
      airborne += dt;
      previous.copy(pos);
      return;
    }
    const landing = airborne >= .065 && airborne < 2;
    airborne = 0;
    motion.subVectors(pos, previous);
    const distance = motion.length();
    if (distance < 1e-6 && !landing && stance) return;

    const bones = feet?.();
    const tracked = readBone(left, bones?.[0]) && readBone(right, bones?.[1]) &&
      left.distanceToSquared(pos) < 2.25 && right.distanceToSquared(pos) < 2.25;
    const vertical = motion.dot(dir);
    const horizontal = Math.sqrt(Math.max(0, distance * distance - vertical * vertical));
    const speed = dt > 0 ? Math.min(12, horizontal / dt) : Math.abs(state.speed ?? 0);
    if (tracked) {
      const a = left.dot(dir) - pos.dot(dir), b = right.dot(dir) - pos.dot(dir);
      const side = a < b ? -1 : 1;
      // Changing support alone is not enough while running. Wait for the
      // lower ankle to approach its recent stance height after the flight.
      floor = Math.min(floor + dt * .026, a, b);
      if (landing || (stance && side !== stance && Math.abs(a - b) > .012 &&
          Math.min(a, b) < floor + .052 && time - last > .106 && horizontal > .0001)) {
        strike(state, time, speed, 0, side, landing, side < 0 ? left : right, 1);
      }
      if (!stance) stance = side;
      remainder = 0;
    } else if (landing) {
      strike(state, time, speed, 0, stance > 0 ? -1 : 1, true, null, 1);
      remainder = 0;
    } else if (horizontal > 1e-6) {
      // Rigless clients can span multiple contacts in one coarse step.
      for (let at = interval - remainder; at <= horizontal; at += interval) {
        const u = at / horizontal;
        strike(state, time, speed, dt * (1 - u), stance < 0 ? 1 : -1, false, null, u);
      }
      remainder = (remainder + horizontal) % interval;
    }
    previous.copy(pos);
  }
  return { update, reset };
}
