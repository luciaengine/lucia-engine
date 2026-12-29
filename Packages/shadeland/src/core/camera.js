// Adapted from github.com/xikhar/shadeland (MIT, Copyright 2026 Shikhar). See ../../Licenses/LICENSE.txt.
import { landmarkViews } from './landmarks.js';
import { add, clamp, cross, dot, lerp, mat4, normalize, rad, scale, sub } from './math.js';

// Yaw 0 looks toward -Z (north) with +X to the right; pitch is the downward angle in degrees.
// Views with `fill` frame whatever land exists: it covers at most that share of the picture's width and height.
// The other poses are composed for the authored island (seed 1); generated ones get theirs from landmarkViews().
export const VIEWS = {
  hero: { target: [62, 0, -16], yaw: 0, pitch: 55, dist: 16.06, fov: 35 },
  island: { yaw: 0, pitch: 32, fov: 34, fill: [0.82, 0.62] },
  beach: { target: [62, 1, -20], yaw: 22, pitch: 13, dist: 34, fov: 46 },
  cliffs: { target: [-64, 3.5, 55], yaw: -62, pitch: 21, dist: 46, fov: 42 },
  low: { target: [66, 2.6, -10], yaw: 30, pitch: 4, dist: 26, fov: 50 },
  top: { yaw: 0, pitch: 89, fov: 34, fill: [0.76, 0.72] },
};

const KEYS = ['yaw', 'pitch', 'dist', 'fov'];
const DESIGN_ASPECT = 16 / 9;

const backward = (yaw, pitch) => [Math.sin(yaw) * Math.cos(pitch), Math.sin(pitch), Math.cos(yaw) * Math.cos(pitch)];

// Target and distance that show all land of `terrain` inside the given share of the frame.
function frameLand(view, terrain, aspect) {
  const back = backward(rad(view.yaw), rad(view.pitch)), right = [Math.cos(rad(view.yaw)), 0, -Math.sin(rad(view.yaw))], up = cross(back, right);
  const land = [], step = terrain.size / 72;
  for (let x = -terrain.size / 2; x < terrain.size / 2; x += step)
    for (let z = -terrain.size / 2; z < terrain.size / 2; z += step) {
      const y = terrain.heightAt(x, z);
      if (y > 0.2) land.push([x, y, z]);
    }
  if (!land.length) return { target: [0, 0, 0], dist: 200 };
  const tanY = Math.tan(rad(view.fov) / 2), tanX = tanY * aspect;
  const target = [0, 0, 0];
  let dist = 200;
  // Each pass picks the distance the outermost points need, then slides the target to centre the picture.
  for (let k = 0; k < 8; k++) {
    dist = 20;
    for (const p of land) {
      const q = sub(p, target);
      dist = Math.max(dist, dot(q, back) + Math.max(Math.abs(dot(q, right)) / (tanX * view.fill[0]), Math.abs(dot(q, up)) / (tanY * view.fill[1])));
    }
    let x0 = Infinity, x1 = -Infinity, y0 = Infinity, y1 = -Infinity;
    for (const p of land) {
      const q = sub(p, target), depth = dist - dot(q, back), x = dot(q, right) / depth, y = dot(q, up) / depth;
      x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y);
    }
    const slide = ((x0 + x1) / 2) * dist, ahead = (((y0 + y1) / 2) * dist) / Math.sin(rad(view.pitch));
    target[0] += right[0] * slide - Math.sin(rad(view.yaw)) * ahead;
    target[2] += right[2] * slide - Math.cos(rad(view.yaw)) * ahead;
  }
  return { target, dist };
}

/** Orbit camera. Inputs move `goal`; `update()` eases the live pose toward it. */
export class Camera {
  constructor() {
    this.view = mat4.create();
    this.proj = mat4.create();
    this.viewProj = mat4.create();
    this.invViewProj = mat4.create();
    this.eye = [0, 0, 0];
    this.fwd = [0, 0, -1];
    this.right = [1, 0, 0];
    this.up = [0, 1, 0];
    this.aspect = DESIGN_ASPECT;
    this.terrain = null; // set by the app; views that frame the land need it
    this.set('hero', true);
  }

  // Pose of a named view for the present island and window shape.
  resolve(name) {
    const authored = VIEWS[name];
    if (authored.fill) return { ...authored, ...frameLand(authored, this.terrain, this.aspect) };
    const v = this.terrain && this.terrain.seed !== 1 ? landmarkViews(this.terrain)[name] : authored;
    if (!v) return this.resolve('island'); // an island without cliffs, say
    // Narrow windows step back so the picture keeps its width; the waves shot also leans toward the sand.
    const narrow = clamp(DESIGN_ASPECT / this.aspect, 1, name === 'hero' ? 1.6 : 2.2);
    const lean = name === 'hero' && this.aspect < 1 ? 2 : 0;
    return { ...v, dist: v.dist * narrow, target: [v.target[0] - lean, v.target[1], v.target[2]] };
  }

  /** `view` is a key of VIEWS or a partial pose object. */
  set(view, immediate = false) {
    const v = typeof view === 'string' ? this.resolve(view) : view;
    const base = this.goal || VIEWS.hero;
    this.goal = { yaw: 0, ...base, ...v, target: [...(v.target || base.target)] };
    if (immediate) this.pose = { ...this.goal, target: [...this.goal.target] };
  }

  orbit(dYaw, dPitch) {
    this.goal.yaw += dYaw;
    this.goal.pitch = clamp(this.goal.pitch + dPitch, 2, 89);
  }

  /** Moves the target along the ground; arguments are metres right and metres forward. */
  pan(right, forward) {
    const a = rad(this.goal.yaw);
    const t = this.goal.target;
    t[0] = clamp(t[0] + right * Math.cos(a) - forward * Math.sin(a), -140, 140);
    t[2] = clamp(t[2] - right * Math.sin(a) - forward * Math.cos(a), -140, 140);
  }

  zoom(factor) {
    this.goal.dist = clamp(this.goal.dist * factor, 0.8, 420);
  }

  /** `groundAt(x, z)` keeps the eye out of the terrain. */
  update(dt, aspect, groundAt) {
    const { goal, pose } = this;
    const k = 1 - Math.exp(-dt * 9);
    for (const key of KEYS) pose[key] = lerp(pose[key], goal[key], k);
    for (let i = 0; i < 3; i++) pose.target[i] = lerp(pose.target[i], goal.target[i], k);
    this.eye = add(pose.target, scale(backward(rad(pose.yaw), rad(pose.pitch)), pose.dist));
    if (groundAt) this.eye[1] = Math.max(this.eye[1], groundAt(this.eye[0], this.eye[2]) + clamp(pose.dist * 0.15, 0.15, 0.6));
    this.near = clamp(pose.dist * 0.02, 0.02, 8);
    this.far = 4000;
    this.aspect = aspect;
    this.tanHalf = Math.tan(rad(pose.fov) / 2);
    mat4.lookAt(this.view, this.eye, pose.target, [0, 1, 0]);
    mat4.perspective(this.proj, rad(pose.fov), aspect, this.near, this.far);
    mat4.multiply(this.viewProj, this.proj, this.view);
    mat4.invert(this.invViewProj, this.viewProj);
    this.fwd = normalize([pose.target[0] - this.eye[0], pose.target[1] - this.eye[1], pose.target[2] - this.eye[2]]);
    this.right = normalize(cross(this.fwd, [0, 1, 0]));
    this.up = cross(this.right, this.fwd);
  }

  /** World-space ray through normalised device coordinates (x right, y up). */
  ray(nx, ny) {
    const d = add(this.fwd, add(scale(this.right, nx * this.tanHalf * this.aspect), scale(this.up, ny * this.tanHalf)));
    return { origin: this.eye, dir: normalize(d) };
  }
}
