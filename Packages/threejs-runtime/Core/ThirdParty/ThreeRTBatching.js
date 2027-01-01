// ThreeRT batching, MIT, Copyright (c) 2026 Meshy LLC. See Licenses/ThreeRT.txt.
// https://github.com/meshy-dev/ThreeRT/tree/88b8dcfd5e6dd3a24b0204a5f00eaa30df23ed95/packages/three/src/batching
// Bundle index.ts with esbuild 0.28.2 --bundle --external:three/* --format=esm --target=es2022.
// Lucia adjustments preserve material fallbacks, reclassify shared and expired batches,
// and let skeletons invalidate the bone cache without retaining a renderer.

// batching.ts
import * as T5 from "three/webgpu";

// batch.ts
import * as T from "three/webgpu";
import { attribute, Fn, materialColor, materialEmissive, materialMetalness, materialRoughness, normalGeometry, normalLocal, positionGeometry, storage, varying, vec3, vec4 } from "three/tsl";
var ROW = 20;
var SEEN = 12;
var Member = class {
  mesh;
  geometry;
  material;
  look;
  flags = -1;
  layers = 0;
  order = 0;
  batch;
  slot = -1;
  pose;
  skeleton;
  /** Its matrix is one that a batch cannot draw. */
  odd = false;
  /** Frames: when it was last in the scene, last written, and last moved. */
  seen = -1;
  wrote = -1;
  moved = -1e3;
  constructor(mesh) {
    this.mesh = mesh;
  }
};
var Batch = class {
  key;
  geometry;
  lookKey;
  disposed = false;
  skinned;
  cast;
  receive;
  layers;
  order;
  /** Those that are in the scene and visible. */
  live = [];
  /** All that have a row, by its number. */
  members = [];
  made = false;
  /** The last frame with one of its objects in the scene. Too few for a batch have no row in it, but it is theirs. */
  used = 0;
  free = [];
  capacity = 0;
  attribute;
  seen;
  /** The balls around the objects in the world. */
  spheres;
  material;
  views = /* @__PURE__ */ new Map();
  buffer = 0;
  constructor(key, of) {
    const { mesh } = of;
    this.key = key;
    this.geometry = mesh.geometry;
    this.lookKey = of.look.key;
    this.skinned = mesh.isSkinnedMesh === true;
    this.cast = mesh.castShadow;
    this.receive = mesh.receiveShadow;
    this.layers = mesh.layers.mask;
    this.order = mesh.renderOrder;
  }
  leave(member) {
    if (member.slot >= 0) {
      this.members[member.slot] = void 0;
      this.free.push(member.slot);
    }
    member.slot = -1;
    member.batch = void 0;
  }
  /** Writes what changed since the last frame. */
  update(frame, poses) {
    const { live } = this;
    const needed = this.members.length - this.free.length + live.reduce((n, m) => n + (m.slot < 0 ? 1 : 0), 0);
    if (needed > this.capacity) this.grow(needed);
    if (!this.made || this.skinned && this.buffer !== poses.buffer) this.make(poses);
    const out = this.attribute.array, { seen, spheres, skinned } = this;
    let low = Infinity, high = -1;
    for (let i = 0; i < live.length; i++) {
      const m = live[i], fresh = m.slot < 0;
      if (fresh) {
        m.slot = this.free.pop() ?? this.members.length;
        this.members[m.slot] = m;
      }
      const e = m.mesh.matrixWorld.elements, s = m.slot * SEEN, r = m.slot * ROW;
      if (fresh || seen[s] !== e[0] || seen[s + 1] !== e[1] || seen[s + 2] !== e[2] || seen[s + 3] !== e[4] || seen[s + 4] !== e[5] || seen[s + 5] !== e[6] || seen[s + 6] !== e[8] || seen[s + 7] !== e[9] || seen[s + 8] !== e[10] || seen[s + 9] !== e[12] || seen[s + 10] !== e[13] || seen[s + 11] !== e[14]) {
        seen[s] = e[0];
        seen[s + 1] = e[1];
        seen[s + 2] = e[2];
        seen[s + 3] = e[4];
        seen[s + 4] = e[5];
        seen[s + 5] = e[6];
        seen[s + 6] = e[8];
        seen[s + 7] = e[9];
        seen[s + 8] = e[10];
        seen[s + 9] = e[12];
        seen[s + 10] = e[13];
        seen[s + 11] = e[14];
        if (!fresh) m.moved = frame;
        this.place(m, e);
        if (skinned) out[r] = m.pose.first;
        else for (let k = 0; k < 3; k++) {
          out[r + k * 4] = e[k];
          out[r + k * 4 + 1] = e[k + 4];
          out[r + k * 4 + 2] = e[k + 8];
          out[r + k * 4 + 3] = e[k + 12];
        }
        m.wrote = -1;
      }
      const look = m.look;
      if (m.wrote < 0 || look.changed > m.wrote) {
        out.set(look.values, r + 12);
        m.wrote = frame;
        if (r < low) low = r;
        if (r > high) high = r;
      }
      if (skinned) {
        m.moved = frame;
        poses.use(m.pose, frame);
      }
      if (spheres[m.slot * 4 + 3] === Infinity !== !m.mesh.frustumCulled) this.place(m, e);
    }
    if (high < 0) return;
    this.attribute.addUpdateRange(low, high + ROW - low);
    this.attribute.needsUpdate = true;
  }
  place(m, e) {
    const mesh = m.mesh, g = mesh.geometry, at2 = m.slot * 4, out = this.spheres;
    if (this.skinned) {
      if (!mesh.boundingSphere) mesh.computeBoundingSphere();
    } else if (!g.boundingSphere) g.computeBoundingSphere();
    const { center: c, radius } = (this.skinned ? mesh : g).boundingSphere;
    const a = e[0] * e[0] + e[1] * e[1] + e[2] * e[2], b = e[4] * e[4] + e[5] * e[5] + e[6] * e[6], d = e[8] * e[8] + e[9] * e[9] + e[10] * e[10];
    out[at2] = e[0] * c.x + e[4] * c.y + e[8] * c.z + e[12];
    out[at2 + 1] = e[1] * c.x + e[5] * c.y + e[9] * c.z + e[13];
    out[at2 + 2] = e[2] * c.x + e[6] * c.y + e[10] * c.z + e[14];
    out[at2 + 3] = mesh.frustumCulled ? radius * Math.sqrt(Math.max(a, b, d)) : Infinity;
    if (this.skinned) return;
    const ab = e[0] * e[4] + e[1] * e[5] + e[2] * e[6], ad = e[0] * e[8] + e[1] * e[9] + e[2] * e[10], bd = e[4] * e[8] + e[5] * e[9] + e[6] * e[10];
    const turn = e[0] * (e[5] * e[10] - e[6] * e[9]) - e[4] * (e[1] * e[10] - e[2] * e[9]) + e[8] * (e[1] * e[6] - e[2] * e[5]);
    m.odd = !(turn > 0) || ab * ab > 1e-8 * a * b || ad * ad > 1e-8 * a * d || bd * bd > 1e-8 * b * d;
  }
  grow(needed) {
    const capacity = Math.max(8, Math.ceil(needed * 1.5)), { attribute: old, seen, spheres } = this;
    this.capacity = capacity;
    this.attribute = new T.StorageBufferAttribute(new Float32Array(capacity * ROW), 4);
    this.seen = new Float64Array(capacity * SEEN);
    this.spheres = new Float64Array(capacity * 4);
    if (old) {
      this.attribute.array.set(old.array);
      this.seen.set(seen);
      this.spheres.set(spheres);
    }
    this.made = false;
  }
  make(poses) {
    this.views.clear();
    this.material?.dispose();
    const look = this.live[0].look;
    const material = this.material = look.shared(), rows2 = storage(this.attribute, "vec4").toReadOnly();
    const row = attribute("batchRow", "uint").mul(ROW / 4), line = (i) => rows2.element(row.add(i));
    if (this.skinned) {
      this.buffer = poses.buffer;
      const bones = poses.node;
      material.positionNode = Fn(() => {
        const index = attribute("skinIndex", "uvec4"), weight = attribute("skinWeight", "vec4"), first = line(0).x.toUint().toVar();
        const sum = (k) => {
          const at2 = (c2) => bones.element(first.add(index[c2].mul(3)).add(k)).mul(weight[c2]);
          return at2("x").add(at2("y")).add(at2("z")).add(at2("w")).toVar();
        };
        const a = sum(0), b = sum(1), c = sum(2), p = vec4(positionGeometry, 1), n = normalGeometry;
        normalLocal.assign(vec3(a.xyz.dot(n), b.xyz.dot(n), c.xyz.dot(n)).normalize());
        return vec3(a.dot(p), b.dot(p), c.dot(p));
      })();
    } else
      material.positionNode = Fn(() => {
        const a = line(0).toVar(), b = line(1).toVar(), c = line(2).toVar(), p = vec4(positionGeometry, 1);
        const n = normalGeometry.div(a.xyz.mul(a.xyz).add(b.xyz.mul(b.xyz)).add(c.xyz.mul(c.xyz)));
        normalLocal.assign(vec3(a.xyz.dot(n), b.xyz.dot(n), c.xyz.dot(n)));
        return vec3(a.dot(p), b.dot(p), c.dot(p));
      })();
    const one = varying(line(3)).setInterpolation(T.InterpolationSamplingType.FLAT), two = varying(line(4)).setInterpolation(T.InterpolationSamplingType.FLAT);
    const m = material;
    m.colorNode = materialColor.mul(vec4(one.xyz, 1));
    if (m.emissive) m.emissiveNode = materialEmissive.mul(two.yzw);
    if ("roughness" in look.material) {
      m.roughnessNode = materialRoughness.mul(one.w);
      m.metalnessNode = materialMetalness.mul(two.x);
    }
    this.made = true;
  }
  /** The draw for this camera of those that it can see, or of those that `pick` says. Undefined: of none. */
  draw(camera, planes2, frame, pick) {
    let view = this.views.get(camera);
    if (!view) this.views.set(camera, view = this.view());
    view.used = frame;
    const { live, spheres } = this, { list } = view;
    let n = 0, changed = false;
    next: for (let i = 0; i < live.length; i++) {
      const m = live[i];
      if (m.odd || pick && !pick(m)) continue;
      const at2 = m.slot * 4, x = spheres[at2], y = spheres[at2 + 1], z = spheres[at2 + 2], r = -spheres[at2 + 3];
      for (let p = 0; p < 24; p += 4) if (planes2[p] * x + planes2[p + 1] * y + planes2[p + 2] * z + planes2[p + 3] < r) continue next;
      if (list[n] !== m.slot) {
        list[n] = m.slot;
        changed = true;
      }
      n++;
    }
    if (changed) {
      view.rows.clearUpdateRanges();
      view.rows.addUpdateRange(0, n);
      view.rows.needsUpdate = true;
    }
    view.count = view.geometry.instanceCount = n;
    return n ? view.mesh : void 0;
  }
  view() {
    const geometry = new T.InstancedBufferGeometry(), { geometry: from } = this, list = new Uint32Array(this.capacity).fill(4294967295);
    geometry.index = from.index;
    Object.assign(geometry.attributes, from.attributes);
    geometry.drawRange = from.drawRange;
    geometry.boundingSphere = from.boundingSphere ?? new T.Sphere();
    const rows2 = new T.InstancedBufferAttribute(list, 1);
    geometry.setAttribute("batchRow", rows2);
    const mesh = new T.Mesh(geometry, this.material);
    mesh.name = "Batch";
    mesh.castShadow = this.cast;
    mesh.receiveShadow = this.receive;
    mesh.layers.mask = this.layers;
    mesh.renderOrder = this.order;
    mesh.frustumCulled = false;
    mesh.matrixAutoUpdate = mesh.matrixWorldAutoUpdate = false;
    return { mesh, rows: rows2, list, count: 0, used: 0, geometry };
  }
  /** How many a view has, for the numbers that an application can show. */
  shown(camera) {
    return this.views.get(camera)?.count ?? 0;
  }
  /** Forgets objects and views that have been gone since. True if nobody is left. */
  sweep(before) {
    for (const m of this.members) if (m && m.seen < before) this.leave(m);
    for (const [camera, view] of this.views) if (view.used < before) this.views.delete(camera);
    return this.used < before && this.members.length === this.free.length;
  }
  dispose() {
    this.disposed = true;
    this.material?.dispose();
    this.views.clear();
  }
};

// poses.ts
import * as T2 from "three/webgpu";
import { storage as storage2 } from "three/tsl";
var Pose = class {
  bones;
  /** From the vertices as they are in the geometry to those of each bone. */
  bind;
  /** Its first row in the buffer. */
  first = 0;
  /** Frames: when it was last written, and when a mesh that has it was last in the scene. */
  seen = -1;
  kept = -1;
  constructor(mesh) {
    const { bones, boneInverses } = mesh.skeleton, m = new T2.Matrix4();
    this.bones = bones;
    this.bind = new Float64Array(bones.length * 16);
    bones.forEach((_, i) => m.multiplyMatrices(boneInverses[i], mesh.bindMatrix).toArray(this.bind, i * 16));
  }
  is(other) {
    return this.bones.length === other.bones.length && this.bones.every((b, i) => b === other.bones[i]) && this.bind.every((v, i) => v === other.bind[i]);
  }
};
var Poses = class {
  /** By the first bone. */
  all = /* @__PURE__ */ new Map();
  attribute;
  used = 0;
  /** Rows that nobody has any more, by how many bones they are for: the next figure of that kind takes them. */
  free = /* @__PURE__ */ new Map();
  live = [];
  /** Changes when shaders have to read another buffer. */
  buffer = 0;
  node;
  of(mesh) {
    const pose = new Pose(mesh), key = pose.bones[0], list = this.all.get(key) ?? [];
    const known = list.find((p) => p.is(pose));
    if (known) return known;
    const n = pose.bones.length, again = this.free.get(n)?.pop();
    pose.first = again ?? this.used;
    if (again === void 0) this.used += n * 3;
    list.push(pose);
    this.all.set(key, list);
    return pose;
  }
  begin() {
    this.live.length = 0;
  }
  use(pose, frame) {
    if (pose.seen === frame) return;
    pose.seen = frame;
    this.live.push(pose);
  }
  /** Enough room for all. Call it before shaders are made. */
  reserve() {
    if (!this.used || this.attribute?.count >= this.used) return;
    this.attribute = new T2.StorageBufferAttribute(new Float32Array(4 * Math.ceil(this.used * 1.5)), 4);
    this.node = rows(this.attribute);
    this.buffer++;
  }
  /** Where the bones are now. */
  write() {
    if (!this.live.length) return;
    const out = this.attribute.array;
    let low = Infinity, high = 0;
    for (const { bones, bind, first } of this.live) {
      let o = first * 4;
      if (o < low) low = o;
      for (let b = 0, i = 0; b < bones.length; b++, i += 16) {
        const m = bones[b].matrixWorld.elements;
        const i0 = bind[i], i1 = bind[i + 1], i2 = bind[i + 2], i4 = bind[i + 4], i5 = bind[i + 5], i6 = bind[i + 6];
        const i8 = bind[i + 8], i9 = bind[i + 9], i10 = bind[i + 10], i12 = bind[i + 12], i13 = bind[i + 13], i14 = bind[i + 14];
        for (let r = 0; r < 3; r++, o += 4) {
          const a = m[r], c = m[r + 4], d = m[r + 8];
          out[o] = a * i0 + c * i1 + d * i2;
          out[o + 1] = a * i4 + c * i5 + d * i6;
          out[o + 2] = a * i8 + c * i9 + d * i10;
          out[o + 3] = a * i12 + c * i13 + d * i14 + m[r + 12];
        }
      }
      if (o > high) high = o;
    }
    this.attribute.addUpdateRange(low, high - low);
    this.attribute.needsUpdate = true;
  }
  /** Lets go of skeletons whose meshes have not been in the scene since. */
  sweep(before) {
    for (const [key, list] of this.all) {
      const left = list.filter((p) => {
        if (p.kept >= before) return true;
        const n = p.bones.length, rows2 = this.free.get(n);
        if (rows2) rows2.push(p.first);
        else this.free.set(n, [p.first]);
        return false;
      });
      if (left.length) this.all.set(key, left);
      else this.all.delete(key);
    }
    if (!this.all.size) {
      this.used = 0;
      this.free.clear();
    }
  }
};
var rows = (attribute3) => storage2(attribute3, "vec4").toReadOnly();

// rules.ts
import * as T3 from "three/webgpu";
var classes = {
  MeshStandardMaterial: T3.MeshStandardNodeMaterial,
  MeshPhysicalMaterial: T3.MeshPhysicalNodeMaterial,
  MeshBasicMaterial: T3.MeshBasicNodeMaterial,
  MeshLambertMaterial: T3.MeshLambertNodeMaterial,
  MeshPhongMaterial: T3.MeshPhongNodeMaterial
};
var own = /* @__PURE__ */ new Set(["color", "roughness", "metalness", "emissive", "emissiveIntensity"]);
var names = /* @__PURE__ */ new Set(["uuid", "name", "id", "version", "userData", "_listeners", "type", "isMaterial"]);
var watched = ["visible", "opacity", "transparent", "side", "alphaTest", "envMapIntensity", "map", "normalMap", "roughnessMap", "metalnessMap", "emissiveMap", "envMap", "depthWrite", "depthTest", "wireframe"];
var VALUES = 8;
var plain = T3.Material.prototype;
function reasonOf(m) {
  if (m.isNodeMaterial) return "nodes";
  if (m.transparent || m.transmission > 0 || m.alphaHash) return "transparent";
  if (m.onBeforeCompile !== plain.onBeforeCompile || m.onBeforeRender !== plain.onBeforeRender) return "nodes";
  if (!classes[m.type]) return "material";
  if (m.displacementMap || m.clippingPlanes?.length || m.stencilWrite || m.wireframe || m.blending !== T3.NormalBlending) return "material";
}
var words = (v) => {
  const o = v;
  if (typeof v !== "object" || !o) return typeof v === "function" ? void 0 : v;
  return o.isTexture ? o.uuid : o.toArray ? o.toArray() : void 0;
};
var Look = class {
  material;
  /** Materials with the same words can be one. Undefined: this one cannot. */
  key;
  reason;
  values = new Float64Array(VALUES);
  /** The frame in which a value last changed, and in which anything was last compared. */
  changed = -1;
  seen = -1;
  version = -1;
  state = [];
  constructor(material) {
    this.material = material;
  }
  /** Looks what became of it. True if it may have to go with others now. */
  look(frame) {
    if (this.seen === frame) return false;
    this.seen = frame;
    const m = this.material, { values: v, state } = this;
    let other = m.version !== this.version;
    for (let i = 0; i < watched.length; i++) {
      const now = m[watched[i]];
      if (state[i] !== now) {
        state[i] = now;
        other = true;
      }
    }
    if (other) {
      this.version = m.version;
      this.describe();
    }
    if (this.reason) return other;
    const c = m.color, e = m.emissive, k = e ? m.emissiveIntensity ?? 1 : 0, rough = m.roughness ?? 1, metal = m.metalness ?? 0;
    if (v[0] !== c.r || v[1] !== c.g || v[2] !== c.b || v[3] !== rough || v[4] !== metal || e && (v[5] !== e.r * k || v[6] !== e.g * k || v[7] !== e.b * k)) {
      v[0] = c.r;
      v[1] = c.g;
      v[2] = c.b;
      v[3] = rough;
      v[4] = metal;
      if (e) {
        v[5] = e.r * k;
        v[6] = e.g * k;
        v[7] = e.b * k;
      }
      this.changed = frame;
    }
    return other;
  }
  describe() {
    const m = this.material;
    this.reason = reasonOf(m);
    this.key = this.reason ? void 0 : m.type + JSON.stringify(Object.keys(m).filter((k) => !own.has(k) && !names.has(k)).map((k) => [k, words(m[k])]));
  }
  /** The material that draws all that have these words. Color, roughness, metalness and light of each come as nodes. */
  shared() {
    const from = this.material, to = new classes[from.type]();
    for (const key of Object.keys(from)) if (!names.has(key) && key !== "defines") to[key] = from[key];
    to.name = "Batch";
    const lit = to;
    for (const [key, value] of [["color", new T3.Color(1, 1, 1)], ["emissive", new T3.Color(1, 1, 1)], ["emissiveIntensity", 1], ["roughness", 1], ["metalness", 1]])
      if (from[key] !== void 0) lit[key] = value;
    return to;
  }
};
var object = T3.Object3D.prototype;
function single(mesh, skinned) {
  const o = mesh;
  if (mesh.userData.threeRTBatch === false) return "off";
  if (o.isInstancedMesh || o.isBatchedMesh || (o.count ?? 1) !== 1) return "instanced";
  if (Array.isArray(mesh.material)) return "several materials";
  if (o.onBeforeRender !== object.onBeforeRender || o.onAfterRender !== object.onAfterRender || o.onBeforeShadow !== object.onBeforeShadow || o.onAfterShadow !== object.onAfterShadow || o.occlusionTest || o.customDepthMaterial || o.customDistanceMaterial) return "callbacks";
  const g = mesh.geometry;
  if (mesh.morphTargetInfluences?.length || Object.keys(g.morphAttributes).length) return "morph";
  if (g.isInstancedBufferGeometry || g.indirect || !g.attributes.position || !g.attributes.normal || g.attributes.tangent) return "geometry";
  if (o.isSkinnedMesh && (!skinned || o.bindMode !== T3.AttachedBindMode)) return "detached";
}

// still.ts
import * as T4 from "three/webgpu";
import { attribute as attribute2, Fn as Fn2, ivec2, screenCoordinate, texture, uniform, vec4 as vec42 } from "three/tsl";
var EDGE = 1 / 16;
var DEEP = 0.25;
var SOON = 4;
var PATIENCE = 3;
var PAUSE = 240;
var Kept = class {
  camera = new T4.OrthographicCamera();
  target;
  mesh;
  size;
  edge;
  signature = NaN;
  made = -Infinity;
  fails = 0;
  paused = -Infinity;
  /** Where the light's camera was when the map was made, and in the frame before. */
  from = new T4.Matrix4();
  last = new T4.Matrix4();
  box = new Float64Array(6);
  shift = uniform(new T4.Vector2());
  depth = uniform(new T4.Vector2(1, 0));
  constructor(size) {
    this.size = size;
    this.edge = Math.round(size * EDGE);
    const full = size + 2 * this.edge, map = new T4.DepthTexture(full, full, T4.FloatType);
    map.name = "Still shadows";
    this.target = new T4.RenderTarget(full, full, { depthTexture: map, type: T4.UnsignedByteType });
    this.camera.matrixAutoUpdate = false;
    const material = new T4.NodeMaterial();
    material.name = "Still shadows";
    material.allowOverride = false;
    material.lights = material.fog = material.toneMapped = false;
    material.depthFunc = T4.AlwaysDepth;
    material.vertexNode = Fn2(() => vec42(attribute2("position", "vec3").xy, 0, 1))();
    material.colorNode = vec42(0, 0, 0, 1);
    material.depthNode = Fn2(() => {
      const d = texture(map).load(ivec2(screenCoordinate.xy.floor().add(this.shift))).r;
      return d.greaterThanEqual(1).select(1, d.mul(this.depth.x).add(this.depth.y).clamp(0, 1));
    })();
    const geometry = new T4.BufferGeometry().setAttribute("position", new T4.BufferAttribute(new Float32Array([-1, -1, 0, 3, -1, 0, -1, 3, 0]), 3));
    const mesh = this.mesh = new T4.Mesh(geometry, material);
    mesh.name = "Still shadows";
    mesh.castShadow = true;
    mesh.frustumCulled = false;
    mesh.renderOrder = -1e9;
  }
  dispose() {
    this.target.dispose();
    this.target.depthTexture?.dispose();
    this.mesh.geometry.dispose();
    this.mesh.material.dispose();
  }
};
var turned = (a, b) => {
  for (let i = 0; i < 11; i++) if (Math.abs(a.elements[i] - b.elements[i]) > 1e-9) return true;
  return false;
};
var delta = new T4.Vector3();
var here = new T4.Vector3();
var StillShadows = class {
  kept = /* @__PURE__ */ new Map();
  used = /* @__PURE__ */ new Map();
  /** How many maps the last frame copied, and how many were made in it. */
  copied = 0;
  renewed = 0;
  /** The mesh that puts what stands still into the shadow map, to be drawn before all else. Undefined: draw everything.
   *  `make` draws what stands still for the camera that it gets. `signature` changes with any of these objects. */
  use(renderer, camera, signature, frame, make) {
    const c = camera, target = renderer.getRenderTarget(), size = target?.width ?? 0;
    if (!c.isOrthographicCamera || !target?.depthTexture || target.height !== size || size < 256 || renderer.shadowMap.type === T4.VSMShadowMap || renderer.shadowMap.transmitted || renderer.reversedDepthBuffer) return;
    let k = this.kept.get(camera);
    if (k && k.size !== size) {
      k.dispose();
      this.kept.delete(camera);
      k = void 0;
    }
    if (!k) this.kept.set(camera, k = new Kept(size));
    this.used.set(k, frame);
    const turning = turned(k.last, c.matrixWorld);
    k.last.copy(c.matrixWorld);
    if (turning || frame < k.paused) return;
    const wide = (c.right - c.left) / size, high = (c.top - c.bottom) / size;
    const offset = () => {
      delta.setFromMatrixPosition(c.matrixWorld).sub(here.setFromMatrixPosition(k.from));
      const e = k.from.elements;
      return [(delta.x * e[0] + delta.y * e[1] + delta.z * e[2]) / wide, (delta.x * e[4] + delta.y * e[5] + delta.z * e[6]) / high, delta.x * e[8] + delta.y * e[9] + delta.z * e[10]];
    };
    const deep = (c.far - c.near) * DEEP, box = [c.left, c.right, c.top, c.bottom, c.near, c.far];
    let [x, y, z] = offset();
    if (k.signature !== signature || turned(k.from, c.matrixWorld) || box.some((v, i) => v !== k.box[i]) || Math.abs(x) > k.edge || Math.abs(y) > k.edge || Math.abs(z) > deep) {
      if (frame - k.made < SOON) {
        if (++k.fails >= PATIENCE) {
          k.fails = 0;
          k.paused = frame + PAUSE;
          return;
        }
      } else k.fails = 0;
      k.signature = signature;
      k.made = frame;
      k.from.copy(c.matrixWorld);
      k.box.set(box);
      const { camera: own2, edge } = k;
      own2.left = c.left - edge * wide;
      own2.right = c.right + edge * wide;
      own2.top = c.top + edge * high;
      own2.bottom = c.bottom - edge * high;
      own2.near = c.near - deep;
      own2.far = c.far + deep;
      own2.coordinateSystem = c.coordinateSystem;
      own2.updateProjectionMatrix();
      own2.matrix.copy(c.matrixWorld);
      own2.matrixWorldNeedsUpdate = true;
      own2.layers.mask = c.layers.mask;
      renderer.setRenderTarget(k.target);
      try {
        make(own2);
      } finally {
        renderer.setRenderTarget(target);
      }
      this.renewed++;
      [x, y, z] = [0, 0, 0];
    }
    if (Math.abs(x - Math.round(x)) > 0.02 || Math.abs(y - Math.round(y)) > 0.02) {
      k.fails = 0;
      k.paused = frame + PAUSE;
      return;
    }
    k.shift.value.set(k.edge + Math.round(x), k.edge - Math.round(y));
    const range = c.far - c.near;
    k.depth.value.set((range + 2 * deep) / range, (z - deep) / range);
    this.copied++;
    return k.mesh;
  }
  sweep(before) {
    for (const [camera, k] of this.kept) if ((this.used.get(k) ?? 0) < before) {
      k.dispose();
      this.kept.delete(camera);
      this.used.delete(k);
    }
  }
  dispose() {
    for (const k of this.kept.values()) k.dispose();
    this.kept.clear();
    this.used.clear();
  }
};

// batching.ts
var KEPT = 300;
var QUIET = 30;
var WORTH = 2e4;
var at = new T5.Vector4();
var planes = new Float64Array(24);
const bareBones = new WeakMap();
function invalidateBones({ target }) {
  for (let o = target; o; o = o.parent) bareBones.delete(o);
}
// Older Three.js builds have no drawing pipeline. Leave their renderer intact.
var Batching = T5.StandardDrawingPipeline && class extends T5.StandardDrawingPipeline {
  options;
  stats = { objects: 0, draws: 0, batches: 0, batched: 0, alone: {}, kept: 0, renewed: 0 };
  /** Where something looks at each draw, as the rays of `HybridRenderer` do, every object has its own. */
  listsObjects = true;
  /** False: the next frame is drawn as without. */
  enabled = true;
  members = /* @__PURE__ */ new WeakMap();
  looks = /* @__PURE__ */ new WeakMap();
  batches = /* @__PURE__ */ new Map();
  poses = new Poses();
  /** What the last search found besides batches: lights, objects with a draw of their own, and parts of the scene that
   *  three.js goes through itself. */
  lights = [];
  singles = [];
  others = [];
  scene;
  /** The last picture was drawn without a search, so that the next shadow map needs one. */
  stale = true;
  frame = 0;
  before;
  still;
  /** Of objects with a draw of their own: what was last seen of them, and when that was something else. */
  places = /* @__PURE__ */ new WeakMap();
  /** Of all casters that stand still. */
  signature = 0;
  triangles = 0;
  /** The part of the casters that the current shadow map is to have. */
  part = "all";
  context;
  constructor(renderer, { min = 4, skinned = true, stillShadows = true } = {}) {
    super();
    this.options = { min, skinned, stillShadows };
    if (stillShadows) this.still = new StillShadows();
    this.before = renderer.drawingPipeline;
    renderer.drawingPipeline = this;
  }
  begin(camera, context) {
    this.context = context;
    super.begin(camera, context);
  }
  project(object2, camera, groupOrder, list, clipping) {
    const scene = object2;
    if (!this.enabled || !this.reads() || !scene.isScene || !scene.visible || camera.isArrayCamera) return super.project(object2, camera, groupOrder, list, clipping);
    const shadow = clipping.shadowPass === true;
    if (!shadow && this.each()) {
      this.stale = true;
      return super.project(object2, camera, groupOrder, list, clipping);
    }
    if (!shadow || this.stale || this.scene !== scene) this.collect(scene);
    if (!shadow || this.part === "still" || !this.still || this.triangles < WORTH) return this.draw(camera, list, clipping, shadow);
    const { context } = this, renderer = this.renderer;
    const kept = this.still.use(renderer, camera, this.signature, this.frame, (own2) => {
      this.part = "still";
      try {
        renderer.render(scene, own2);
      } finally {
        this.part = "all";
      }
      this.begin(camera, context);
    });
    this.stats.kept = this.still.copied;
    this.stats.renewed = this.still.renewed;
    if (!kept) return this.draw(camera, list, clipping, shadow);
    this.stats.draws++;
    this.pushRenderItem(list, kept, kept.geometry, kept.material, 0, 0, null, clipping);
    this.part = "moving";
    this.draw(camera, list, clipping, shadow);
    this.part = "all";
  }
  /** The next shadow map looks at the scene again. */
  renew() {
    this.stale = true;
  }
  /** Vertex shaders can read the rows. Without WebGPU three.js draws with WebGL 2, which has no storage buffers, and WebGPU's
   *  compatibility mode may have none for vertices. */
  reads() {
    const { backend } = this.renderer;
    return !backend?.isWebGLBackend && (backend?.device?.limits.maxStorageBuffersInVertexStage ?? 8) >= 2;
  }
  /** Somebody has to see each object: a function of the application that draws them, or an output that says how far they moved. */
  each() {
    const renderer = this.renderer;
    if (renderer.getRenderObjectFunction()) return true;
    const mrt = renderer.getMRT();
    return !!mrt?.has?.("velocity");
  }
  collect(scene) {
    this.scene = scene;
    this.stale = false;
    const frame = ++this.frame, { stats, singles, batches, poses, options } = this;
    this.lights.length = singles.length = this.others.length = 0;
    stats.objects = stats.draws = stats.batches = stats.batched = 0;
    stats.alone = {};
    for (const b of batches.values()) b.live.length = 0;
    poses.begin();
    const { children } = scene;
    for (let i = 0; i < children.length; i++) this.visit(children[i], frame);
    poses.reserve();
    for (const b of batches.values()) {
      const n = b.live.length;
      if (!n) continue;
      b.used = frame;
      if (!b.made && n < options.min) {
        for (const m of b.live) singles.push(m.mesh);
        stats.alone.few = (stats.alone.few ?? 0) + n;
        b.live.length = 0;
        continue;
      }
      b.update(frame, poses);
      stats.batched += n;
      for (const m of b.live) if (m.odd) {
        singles.push(m.mesh);
        stats.batched--;
        this.count("moved by a shear");
      }
    }
    poses.write();
    if (this.still) {
      this.still.copied = this.still.renewed = 0;
      this.sign(frame);
    }
    if (frame % KEPT) return;
    for (const [key, b] of batches) if (b.sweep(frame - KEPT)) {
      b.dispose();
      batches.delete(key);
    }
    poses.sweep(frame - KEPT);
    this.still?.sweep(frame - KEPT);
  }
  /** Which casters stand still, and a number that changes with them. */
  sign(frame) {
    let hash = 17, triangles = 0;
    const size = (g) => (g.index ?? g.attributes.position).count / 3;
    for (const b of this.batches.values()) {
      if (!b.cast || b.skinned || !b.live.length) continue;
      const each = size(b.geometry), { index, attributes, drawRange } = b.geometry;
      hash = Math.imul(hash ^ attributes.position.version, 16777619) + (index?.version ?? 0) + drawRange.start + Math.min(drawRange.count, 1e9);
      for (const m of b.live) if (!m.odd && frame - m.moved > QUIET) {
        hash = Math.imul(hash ^ m.mesh.id, 16777619) + m.moved;
        triangles += each;
      }
    }
    for (const o of this.singles) {
      if (!o.castShadow || !this.stands(o, frame)) continue;
      const mesh = o;
      hash = Math.imul(hash ^ o.id, 16777619) + this.places.get(o).moved;
      triangles += size(mesh.geometry) * (mesh.isInstancedMesh ? mesh.count : 1);
    }
    this.signature = hash;
    this.triangles = triangles;
  }
  stands(o, frame) {
    const mesh = o, m = mesh.material;
    if (!o.isMesh || o.isSkinnedMesh || Array.isArray(mesh.material) || mesh.morphTargetInfluences?.length || m.isNodeMaterial || mesh.isBatchedMesh || m.transparent || m.alphaTest > 0) return false;
    let place = this.places.get(o);
    if (!place) this.places.set(o, place = { state: [], moved: -QUIET });
    const { state } = place, e = o.matrixWorld.elements, { geometry } = mesh;
    const now = (i, v) => {
      if (state[i] !== v) {
        if (state.length > i) place.moved = frame;
        state[i] = v;
      }
    };
    for (let i = 0; i < 16; i++) now(i, e[i]);
    now(16, geometry.id);
    now(17, geometry.attributes.position.version);
    now(18, m.version);
    now(19, m.side);
    if (mesh.isInstancedMesh) {
      now(20, mesh.count);
      now(21, mesh.instanceMatrix.version);
    }
    return frame - place.moved > QUIET;
  }
  count(reason) {
    this.stats.alone[reason] = (this.stats.alone[reason] ?? 0) + 1;
  }
  visit(o, frame) {
    if (!o.visible) return;
    if (o.isBone && this.isBare(o)) return;
    if (o.isLOD || o.isClippingGroup || o.isBundleGroup || o.isGroup && o.renderOrder !== 0) {
      this.others.push(o);
      return;
    }
    if (o.isLight) this.lights.push(o);
    else if (o.isMesh) this.mesh(o, frame);
    else if (o.isSprite || o.isLine || o.isPoints || o.isLineLoop) this.singles.push(o);
    const { children } = o;
    for (let i = 0; i < children.length; i++) this.visit(children[i], frame);
  }
  /** A skeleton is most of the objects of a scene with figures, and none of them is drawn. What hangs on a bone is. */
  isBare(bone) {
    let bare = bareBones.get(bone);
    if (bare === void 0) {
      bare = true;
      bone.traverse((o) => {
        if (!o.isBone && o.type !== "Object3D") bare = false;
      });
      bareBones.set(bone, bare);
      bone.traverse((o) => o.addEventListener("childadded", invalidateBones));
    }
    return bare;
  }
  mesh(mesh, frame) {
    let m = this.members.get(mesh);
    if (!m) this.members.set(mesh, m = new Member(mesh));
    m.seen = frame;
    if (m.pose) m.pose.kept = frame;
    const { material, geometry } = mesh, { skeleton } = mesh;
    const flags = (mesh.castShadow ? 1 : 0) | (mesh.receiveShadow ? 2 : 0);
    let other = m.geometry !== geometry || m.material !== material || m.flags !== flags || m.layers !== mesh.layers.mask || m.order !== mesh.renderOrder || m.skeleton !== skeleton;
    if (!Array.isArray(material)) {
      let look = m.look;
      if (!look || look.material !== material) {
        look = this.looks.get(material);
        if (!look) this.looks.set(material, look = new Look(material));
        m.look = look;
        other = true;
      }
      look.look(frame);
      if (!material.visible) return;
    }
    if (!m.batch || m.batch.disposed || m.batch.lookKey !== m.look?.key) other = true;
    if (other) {
      if (m.geometry) m.moved = frame;
      m.geometry = geometry;
      m.material = material;
      m.flags = flags;
      m.layers = mesh.layers.mask;
      m.order = mesh.renderOrder;
      m.skeleton = skeleton;
      m.batch?.leave(m);
      const reason = single(mesh, this.options.skinned) ?? m.look.reason;
      if (reason) {
        this.count(reason);
        this.singles.push(mesh);
        return;
      }
      const skinned = mesh.isSkinnedMesh === true;
      const key = geometry.id + "|" + flags + "|" + m.layers + "|" + m.order + "|" + (skinned ? 1 : 0) + m.look.key;
      let batch = this.batches.get(key);
      if (!batch) this.batches.set(key, batch = new Batch(key, m));
      m.batch = batch;
      if (skinned) {
        m.pose = this.poses.of(mesh);
        m.pose.kept = frame;
      }
    } else if (single(mesh, this.options.skinned)) {
      m.batch.leave(m);
      this.singles.push(mesh);
      return;
    }
    m.batch.live.push(m);
  }
  draw(camera, list, clipping, shadow) {
    const { stats, renderer, part, frame } = this, mask = camera.layers, every = renderer.shadowMap.type === T5.VSMShadowMap;
    const still = (m) => frame - m.moved > QUIET, moving = (m) => frame - m.moved <= QUIET;
    this._frustum.planes.forEach((p, i) => {
      planes[i * 4] = p.normal.x;
      planes[i * 4 + 1] = p.normal.y;
      planes[i * 4 + 2] = p.normal.z;
      planes[i * 4 + 3] = p.constant;
    });
    for (const light of this.lights) if (light.layers.test(mask)) list.pushLight(light);
    if (part !== "still") for (const o of this.others) super.project(o, camera, 0, list, clipping);
    for (const o of this.singles) {
      if (shadow && !o.castShadow && !(every && o.receiveShadow)) continue;
      if (part !== "all" && this.stands(o, frame) !== (part === "still")) continue;
      if (o.layers.test(mask)) this.one(o, camera, list, clipping);
    }
    for (const b of this.batches.values()) {
      if (!b.live.length || shadow && !b.cast && !(every && b.receive) || !(b.layers & mask.mask)) continue;
      if (part === "still" && b.skinned) continue;
      const mesh = b.draw(camera, planes, frame, part === "all" || b.skinned ? void 0 : part === "still" ? still : moving);
      if (!mesh) continue;
      stats.batches++;
      stats.draws++;
      stats.objects += b.shown(camera);
      this.pushRenderItem(list, mesh, mesh.geometry, mesh.material, 0, 0, null, clipping);
    }
  }
  /** What `StandardDrawingPipeline.project` does for one object without its children. */
  one(o, camera, list, clipping) {
    if (o.isLineLoop || this.isCulled(o, camera)) return;
    const { geometry, material } = o;
    if (this.renderer.sortObjects) {
      if (o.isSprite) at.setFromMatrixPosition(o.matrixWorld);
      else {
        if (!geometry.boundingSphere) geometry.computeBoundingSphere();
        at.set(...geometry.boundingSphere.center.toArray(), 1).applyMatrix4(o.matrixWorld);
      }
      at.applyMatrix4(this._projScreenMatrix);
    }
    const push = (m, group) => {
      if (!m?.visible) return;
      this.stats.draws++;
      this.stats.objects++;
      this.pushRenderItem(list, o, geometry, m, 0, at.z, group, clipping);
    };
    if (Array.isArray(material)) for (const group of geometry.groups) push(material[group.materialIndex ?? 0], group);
    else push(material, null);
  }
  dispose() {
    for (const b of this.batches.values()) b.dispose();
    this.batches.clear();
    this.still?.dispose();
    const { renderer } = this;
    if (renderer && renderer.drawingPipeline === this) renderer.drawingPipeline = this.before;
  }
};
function enableBatching(renderer, options) {
  return new Batching(renderer, options);
}
export {
  Batching,
  enableBatching
};
