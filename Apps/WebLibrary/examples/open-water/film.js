// The film's content: the wave modes and the textures they bake, the ocean and its drifting
// normal field, the sailboat and its render pass, the whales, the reef channel with its shark
// pass and fish school, the galleon, the rope and the refracting drop, and the timeline that
// places every actor and the camera at the challenge's timestamps (4.1, 13, 33.3, 72, 88.4).
// Every pose is a pure function of the film's time, so ?at=<seconds>&paused matches playback
// at that moment. The wave modes are the page's stand-in for the reference film's inverse
// Fourier spectrum: the camera and the sailboat sample the same mode sum, and one baked normal
// field of it drifts under the ocean material.

import * as THREE from 'three';

// ---- the wave modes: wavelengths divide the 660 m texture tile, so the field tiles seamlessly.

const kTile = 660;
const kModes = [
    // [wavelength m, direction rad, amplitude m]
    [330, 0.25, 1.15], [220, -0.4, 0.85], [165, 0.8, 0.55],   // swell
    [132, 1.9, 0.3], [110, -1.2, 0.2], [66, 2.6, 0.1],         // middle
    [60, 0.6, 0.05], [44, -1.7, 0.03], [33, 2.9, 0.018],       // ripples
];

/**
 * @param {number} x
 * @param {number} z
 * @param {number} t
 */
function waveHeight(x, z, t) {
    let h = 0;
    for (const [length, dir, amp] of kModes) {
        const k = (2 * Math.PI) / length;
        const omega = Math.sqrt(9.81 * k);
        h += amp * Math.sin(k * (x * Math.cos(dir) + z * Math.sin(dir)) - omega * t);
    }
    return h;
}

/**
 * @param {number} x
 * @param {number} z
 * @param {number} t
 */
function waveSlope(x, z, t) {
    const e = 0.75;
    return [(waveHeight(x + e, z, t) - waveHeight(x - e, z, t)) / (2 * e),
            (waveHeight(x, z + e, t) - waveHeight(x, z - e, t)) / (2 * e)];
}

// ---- small helpers.

/**
 * @param {number} a
 * @param {number} b
 * @param {number} x
 */
function smoothstep(a, b, x) {
    const t = Math.min(1, Math.max(0, (x - a) / (b - a)));
    return t * t * (3 - 2 * t);
}

/**
 * @param {number} a
 * @param {number} b
 * @param {number} f
 */
function lerp(a, b, f) { return a + (b - a) * f; }

/** Samples a keyframe table: each row is [time, ...values]; every value interpolates with a smoothstep. */
/**
 * @param {Array<any>} keys
 * @param {number} t
 */
function sampleKeys(keys, t) {
    if (t <= keys[0][0]) return keys[0].slice(1);
    for (let i = 0; i + 1 < keys.length; ++i) {
        if (t < keys[i + 1][0]) {
            const f = smoothstep(keys[i][0], keys[i + 1][0], t);
            const a = keys[i].slice(1), b = keys[i + 1].slice(1);
            return a.map(/** @param {any} v @param {number} j */ (v, j) => Array.isArray(v) ? v.map(/** @param {any} vv @param {number} k */ (vv, k) => lerp(vv, b[j][k], f)) : lerp(v, b[j], f));
        }
    }
    return keys[keys.length - 1].slice(1);
}

/**
 * @param {number} ix
 * @param {number} iy
 */
function hash2(ix, iy) {
    let h = ix * 374761393 + iy * 668265263;
    h = (h ^ (h >> 13)) * 1274126177;
    return ((h ^ (h >> 16)) >>> 0) / 4294967295;
}

/**
 * @param {number} x
 * @param {number} y
 */
function valueNoise(x, y) {
    const ix = Math.floor(x), iy = Math.floor(y);
    const fx = x - ix, fy = y - iy;
    const sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    return lerp(lerp(hash2(ix, iy), hash2(ix + 1, iy), sx),
                lerp(hash2(ix, iy + 1), hash2(ix + 1, iy + 1), sx), sy);
}

/**
 * @param {number} x
 * @param {number} y
 * @param {number} octaves
 */
function fbm(x, y, octaves) {
    let sum = 0, amp = 0.5, scale = 1;
    for (let i = 0; i < octaves; ++i) {
        sum += amp * valueNoise(x * scale, y * scale);
        amp *= 0.5; scale *= 2;
    }
    return sum;
}

/** A seeded random, so the film looks the same on every load. */
/**
 * @param {number} seed
 * @returns {() => number}
 */
function seeded(seed) {
    let s = seed >>> 0;
    return () => { s = (s * 1664525 + 1013904223) >>> 0; return s / 4294967296; };
}

/**
 * @param {number} width
 * @param {number} height
 * @param {(data: Uint8Array, width: number, height: number) => void} fill
 */
function dataTexture(width, height, fill) {
    const data = new Uint8Array(width * height * 4);
    fill(data, width, height);
    const texture = new THREE.DataTexture(data, width, height);
    texture.wrapS = THREE.RepeatWrapping;
    texture.wrapT = THREE.RepeatWrapping;
    texture.magFilter = THREE.LinearFilter;
    texture.minFilter = THREE.LinearMipmapLinearFilter;
    texture.generateMipmaps = true;
    texture.needsUpdate = true;
    return texture;
}

// ---- the generated textures.

/** A golden-hour equirectangular sky: warm horizon, deep zenith, a low sun glow, sea haze below. */
function skyTexture() {
    const w = 256, h = 128;
    const sunAz = 2.35, sunEl = 0.16;
    const texture = dataTexture(w, h, (data, width, height) => {
        for (let y = 0; y < height; ++y) {
            const phi = (0.5 - (y + 0.5) / height) * Math.PI;
            for (let x = 0; x < width; ++x) {
                const theta = ((x + 0.5) / width - 0.5) * 2 * Math.PI;
                const dx = Math.cos(phi) * Math.sin(theta), dy = Math.sin(phi), dz = Math.cos(phi) * Math.cos(theta);
                const sunDot = dx * Math.cos(sunEl) * Math.sin(sunAz) + dy * Math.sin(sunEl) + dz * Math.cos(sunEl) * Math.cos(sunAz);
                let r, g, b;
                if (phi >= 0) {
                    const up = smoothstep(0.06, 0.78, phi);
                    r = lerp(1.0, 0.15, up); g = lerp(0.52, 0.25, up); b = lerp(0.24, 0.5, up);
                    const glow = Math.pow(Math.max(0, sunDot), 90) * 2.6 + Math.pow(Math.max(0, sunDot), 7) * 0.5;
                    r += glow * 1.0; g += glow * 0.72; b += glow * 0.42;
                } else {
                    const deep = smoothstep(0, -0.5, phi);
                    r = lerp(0.62, 0.1, deep); g = lerp(0.42, 0.16, deep); b = lerp(0.34, 0.2, deep);
                }
                const o = (y * width + x) * 4;
                data[o] = Math.min(255, r * 255); data[o + 1] = Math.min(255, g * 255);
                data[o + 2] = Math.min(255, b * 255); data[o + 3] = 255;
            }
        }
    });
    texture.mapping = THREE.EquirectangularReflectionMapping;
    texture.colorSpace = THREE.SRGBColorSpace;
    return texture;
}

/** One baked snapshot of the mode sum as a tangent-space normal field; the ocean drifts it. */
function waveNormalTexture() {
    return dataTexture(256, 256, (data, width, height) => {
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const px = ((x + 0.5) / width - 0.5) * kTile;
                const pz = ((y + 0.5) / height - 0.5) * kTile;
                const [sx, sz] = waveSlope(px, pz, 0);
                const nx = -sx * 1.6, ny = -sz * 1.6, nz = 1;
                const inv = 1 / Math.hypot(nx, ny, nz);
                const o = (y * width + x) * 4;
                data[o] = (nx * inv * 0.5 + 0.5) * 255;
                data[o + 1] = (ny * inv * 0.5 + 0.5) * 255;
                data[o + 2] = (nz * inv * 0.5 + 0.5) * 255;
                data[o + 3] = 255;
            }
        }
    });
}

/** A seamless relief field: fbm height as a normal map, for coral cups, sponge pores and sand. */
function reliefTexture() {
    return dataTexture(256, 256, (data, width, height) => {
        /** @type {(x: number, y: number) => number} */
        const field = (x, y) => fbm(x * 6, y * 6, 4) + 0.35 * fbm(x * 17 + 31, y * 17 + 7, 3);
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const u = (x + 0.5) / width, v = (y + 0.5) / height;
                const e = 1 / width;
                const gx = (field(u + e, v) - field(u - e, v)) / (2 * e);
                const gy = (field(u, v + e) - field(u, v - e)) / (2 * e);
                const nx = -gx * 0.09, ny = -gy * 0.09, nz = 1;
                const inv = 1 / Math.hypot(nx, ny, nz);
                const o = (y * width + x) * 4;
                data[o] = (nx * inv * 0.5 + 0.5) * 255;
                data[o + 1] = (ny * inv * 0.5 + 0.5) * 255;
                data[o + 2] = (nz * inv * 0.5 + 0.5) * 255;
                data[o + 3] = 255;
            }
        }
    });
}

/** Twisted rope fibers: a diagonal strand pattern as a normal map. */
function ropeTexture() {
    return dataTexture(64, 256, (data, width, height) => {
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const u = (x + 0.5) / width, v = (y + 0.5) / height;
                const strand = Math.sin((u * 5 + v * 14) * 2 * Math.PI);
                const fine = Math.sin((u * 15 - v * 40) * 2 * Math.PI) * 0.3;
                const nx = (strand + fine) * 0.55, ny = 0.12, nz = 1;
                const inv = 1 / Math.hypot(nx, ny, nz);
                const o = (y * width + x) * 4;
                data[o] = (nx * inv * 0.5 + 0.5) * 255;
                data[o + 1] = (ny * inv * 0.5 + 0.5) * 255;
                data[o + 2] = (nz * inv * 0.5 + 0.5) * 255;
                data[o + 3] = 255;
            }
        }
    });
}

// ---- geometry builders. Everything faces +Z; castShadow lands on the meshes that should take it.

/**
 * @param {import('three').BufferGeometry} geometry
 * @param {import('three').Material} material
 * @param {number} x
 * @param {number} y
 * @param {number} z
 */
function mesh(geometry, material, x = 0, y = 0, z = 0) {
    const m = new THREE.Mesh(geometry, material);
    m.position.set(x, y, z);
    return m;
}

/**
 * @param {import('three').Texture} waveNormal
 */
function makeOcean(waveNormal) {
    const geometry = new THREE.PlaneGeometry(2640, 2640, 128, 128);
    geometry.rotateX(-Math.PI / 2);
    const position = geometry.attributes.position;
    for (let i = 0; i < position.count; ++i) {
        position.setY(i, waveHeight(position.getX(i), position.getZ(i), 0));
    }
    geometry.computeVertexNormals();
    waveNormal.repeat.set(4, 4);
    const material = new THREE.MeshPhysicalMaterial({
        color: 0x0a3038, roughness: 0.16, metalness: 0, normalMap: waveNormal, side: THREE.DoubleSide,
        transmission: 0.8, thickness: 2, ior: 1.33, attenuationColor: 0x0d3844, attenuationDistance: 26,
    });
    const ocean = mesh(geometry, material);
    ocean.receiveShadow = true;
    return ocean;
}

/**
 * @param {import('three').Texture} relief
 */
function makeSeabed(relief) {
    const geometry = new THREE.PlaneGeometry(760, 760, 96, 96);
    geometry.rotateX(-Math.PI / 2);
    const position = geometry.attributes.position;
    for (let i = 0; i < position.count; ++i) {
        const x = position.getX(i), z = position.getZ(i);
        position.setY(i, -14 + fbm(x * 0.012 + 9, z * 0.012 + 3, 4) * 3.2 - 1.2);
    }
    geometry.computeVertexNormals();
    const material = new THREE.MeshStandardMaterial({ color: 0xc4ac82, roughness: 0.95, normalMap: relief });
    const seabed = mesh(geometry, material, 0, 0, -10);
    seabed.receiveShadow = true;
    return seabed;
}

/** Two silhouette ridges standing in for the layered coastal terrain. */
function makeCoast() {
    const group = new THREE.Group();
    /** @type {(width: number, height: number, z: number, color: number, seed: number) => void} */
    const ridge = (width, height, z, color, seed) => {
        const geometry = new THREE.PlaneGeometry(width, height, 72, 6);
        const position = geometry.attributes.position;
        const rand = seeded(seed);
        for (let i = 0; i < position.count; ++i) {
            if (position.getY(i) > 0) {
                const x = position.getX(i);
                const profile = 0.45 + 0.55 * Math.sin(x * 0.004 + seed) * Math.sin(x * 0.011 + seed * 2);
                position.setY(i, position.getY(i) * (0.35 + 0.65 * Math.abs(profile)) + rand() * height * 0.06);
            }
        }
        const material = new THREE.MeshStandardMaterial({ color, roughness: 1 });
        const m = mesh(geometry, material, 0, height * 0.32, z);
        group.add(m);
    };
    ridge(1500, 130, -1150, 0x3a3226, 7);
    ridge(2100, 190, -1550, 0x4a4438, 13);
    return group;
}

function makeBoat() {
    const group = new THREE.Group();
    const hullMaterial = new THREE.MeshStandardMaterial({ color: 0x7a2a22, roughness: 0.6 });
    const wood = new THREE.MeshStandardMaterial({ color: 0x8a6f4d, roughness: 0.85 });
    const hull = mesh(new THREE.BoxGeometry(6.4, 1.15, 2.1), hullMaterial, 0, 0.35, 0);
    hull.scale.set(1, 1, 1);
    const bow = mesh(new THREE.ConeGeometry(1.05, 2.2, 4), hullMaterial, 3.9, 0.35, 0);
    bow.rotation.z = -Math.PI / 2;
    bow.rotation.y = Math.PI / 4;
    const mast = mesh(new THREE.CylinderGeometry(0.07, 0.1, 9.5, 8), wood, 0.4, 5.4, 0);
    const boom = mesh(new THREE.CylinderGeometry(0.05, 0.05, 4.2, 6), wood, -1.2, 1.35, 0);
    boom.rotation.z = Math.PI / 2;
    const sailGeometry = new THREE.PlaneGeometry(4.1, 7.4, 12, 12);
    const sailPosition = sailGeometry.attributes.position;
    for (let i = 0; i < sailPosition.count; ++i) {
        const x = sailPosition.getX(i), y = sailPosition.getY(i);
        sailPosition.setZ(i, Math.sin((x / 4.1 + 0.5) * Math.PI) * 0.55 * (1 - Math.abs(y / 7.4)));
    }
    sailGeometry.computeVertexNormals();
    const sail = mesh(sailGeometry, new THREE.MeshStandardMaterial({
        color: 0xf2ead8, roughness: 0.8, side: THREE.DoubleSide,
    }), -1.3, 5.2, 0);
    sail.rotation.y = 0.35;
    for (const part of [hull, bow, mast, boom, sail]) { part.castShadow = true; group.add(part); }
    group.position.set(26, 0, -40);
    group.rotation.y = -0.6;
    return { boat: group };
}

/**
 * @param {number} length
 * @param {number} color
 */
function makeWhale(length, color) {
    const group = new THREE.Group();
    const skin = new THREE.MeshStandardMaterial({ color, roughness: 0.58 });
    const body = mesh(new THREE.SphereGeometry(1, 28, 18), skin, 0, 0, length * 0.06);
    body.scale.set(length * 0.15, length * 0.112, length * 0.36);
    body.castShadow = true;
    const jaw = mesh(new THREE.SphereGeometry(1, 20, 12), skin, 0, -length * 0.025, length * 0.3);
    jaw.scale.set(length * 0.125, length * 0.075, length * 0.15);
    jaw.castShadow = true;
    const peduncle = mesh(new THREE.CylinderGeometry(length * 0.05, length * 0.034, length * 0.3, 10), skin, 0, 0, -length * 0.37);
    peduncle.rotation.x = Math.PI / 2;
    peduncle.castShadow = true;
    const flukes = new THREE.Group();
    flukes.position.set(0, 0, -length * 0.51);
    for (const side of [-1, 1]) {
        const fluke = mesh(new THREE.BoxGeometry(length * 0.17, length * 0.013, length * 0.075), skin,
            side * length * 0.095, 0, -length * 0.02);
        fluke.rotation.y = side * 0.55;
        fluke.castShadow = true;
        flukes.add(fluke);
    }
    group.add(flukes);
    for (const side of [-1, 1]) {
        const fin = mesh(new THREE.BoxGeometry(length * 0.14, length * 0.015, length * 0.05), skin,
            side * length * 0.155, -length * 0.05, length * 0.13);
        fin.rotation.set(0.3, side * 0.6, side * -0.4);
        fin.castShadow = true;
        group.add(fin);
    }
    const dorsal = mesh(new THREE.BoxGeometry(length * 0.028, length * 0.05, length * 0.05), skin, 0, length * 0.11, -length * 0.2);
    dorsal.rotation.x = 0.45;
    group.add(dorsal);
    group.add(body, jaw, peduncle);
    return { group, flukes };
}

function makeShark() {
    const group = new THREE.Group();
    const skin = new THREE.MeshStandardMaterial({ color: 0x67787f, roughness: 0.5 });
    const body = mesh(new THREE.SphereGeometry(1, 24, 14), skin, 0, 0, 0.1);
    body.scale.set(0.24, 0.26, 1.15);
    body.castShadow = true;
    const dorsal = mesh(new THREE.BoxGeometry(0.03, 0.34, 0.3), skin, 0, 0.3, -0.05);
    dorsal.rotation.x = 0.35;
    const tail = new THREE.Group();
    tail.position.set(0, 0, -1.12);
    const upper = mesh(new THREE.BoxGeometry(0.025, 0.42, 0.2), skin, 0, 0.17, -0.08);
    upper.rotation.x = -0.3;
    const lower = mesh(new THREE.BoxGeometry(0.025, 0.24, 0.14), skin, 0, -0.1, -0.05);
    tail.add(upper, lower);
    for (const side of [-1, 1]) {
        const fin = mesh(new THREE.BoxGeometry(0.3, 0.02, 0.12), skin, side * 0.24, -0.06, 0.42);
        fin.rotation.z = side * -0.45;
        group.add(fin);
    }
    group.add(body, dorsal, tail);
    return { group, tail };
}

function makeTurtle() {
    const group = new THREE.Group();
    const shellMaterial = new THREE.MeshStandardMaterial({ color: 0x5d7a48, roughness: 0.7 });
    const skinMaterial = new THREE.MeshStandardMaterial({ color: 0x77935e, roughness: 0.75 });
    const shell = mesh(new THREE.SphereGeometry(1, 20, 14), shellMaterial, 0, 0, 0);
    shell.scale.set(0.5, 0.19, 0.6);
    shell.castShadow = true;
    const head = mesh(new THREE.SphereGeometry(0.11, 12, 8), skinMaterial, 0, 0.02, 0.66);
    const flippers = [];
    for (const [side, front] of [[-1, 1], [1, 1], [-1, -1], [1, -1]]) {
        const pivot = new THREE.Group();
        pivot.position.set(side * 0.42, 0, front * 0.3);
        const flipper = mesh(new THREE.BoxGeometry(front > 0 ? 0.42 : 0.24, 0.025, front > 0 ? 0.12 : 0.09),
            skinMaterial, side * (front > 0 ? 0.2 : 0.11), 0, 0);
        flipper.castShadow = true;
        pivot.add(flipper);
        group.add(pivot);
        flippers.push({ pivot, side, front });
    }
    group.add(shell, head);
    return { group, flippers };
}

/**
 * @param {number} count
 * @param {number} seed
 */
function makeFishSchool(count, seed) {
    const geometry = new THREE.ConeGeometry(0.05, 0.24, 5);
    geometry.rotateX(Math.PI / 2);
    const material = new THREE.MeshStandardMaterial({ color: 0x9fc8dc, roughness: 0.3, metalness: 0.55 });
    const school = new THREE.InstancedMesh(geometry, material, count);
    school.castShadow = true;
    const rand = seeded(seed);
    const members = [];
    for (let i = 0; i < count; ++i) {
        members.push({ angle: rand() * 2 * Math.PI, radius: 3.6 + rand() * 3.4, y: -0.6 + rand() * 1.6,
                       speed: 0.22 + rand() * 0.1, phase: rand() * 2 * Math.PI, scale: 0.75 + rand() * 0.6 });
    }
    return { school, members };
}

const kCoralColors = [0xcf6a48, 0xc45878, 0x7d9c58, 0x8a68b2, 0xcf9a58, 0x58a89c];

/**
 * @param {Array<number>} center
 * @param {import('three').Texture} relief
 * @param {number} seed
 */
function makeCoralCluster(center, relief, seed) {
    const group = new THREE.Group();
    const rand = seeded(seed);
    const heads = 3 + Math.floor(rand() * 4);
    for (let i = 0; i < heads; ++i) {
        const radius = 0.5 + rand() * 1.1;
        const geometry = new THREE.IcosahedronGeometry(radius, 1);
        const position = geometry.attributes.position;
        for (let v = 0; v < position.count; ++v) {
            position.setXYZ(v, position.getX(v) * (0.85 + rand() * 0.3),
                              position.getY(v) * (0.6 + rand() * 0.25),
                              position.getZ(v) * (0.85 + rand() * 0.3));
        }
        geometry.computeVertexNormals();
        const material = new THREE.MeshStandardMaterial({
            color: kCoralColors[Math.floor(rand() * kCoralColors.length)], roughness: 0.85, normalMap: relief,
        });
        const head = mesh(geometry, material,
            center[0] + (rand() - 0.5) * 3.2, center[1] + radius * 0.4, center[2] + (rand() - 0.5) * 3.2);
        head.castShadow = true;
        head.receiveShadow = true;
        group.add(head);
    }
    return group;
}

/**
 * @param {import('three').Texture} relief
 */
function makeGalleon(relief) {
    const group = new THREE.Group();
    const wood = new THREE.MeshStandardMaterial({ color: 0x54402e, roughness: 0.95, normalMap: relief });
    const darkWood = new THREE.MeshStandardMaterial({ color: 0x3c2e20, roughness: 0.95 });
    const canvas = new THREE.MeshStandardMaterial({ color: 0xcfc4ae, roughness: 0.9, side: THREE.DoubleSide });
    const hull = mesh(new THREE.BoxGeometry(28, 4.6, 7.6), wood, 0, 0, 0);
    const stern = mesh(new THREE.BoxGeometry(7, 3.4, 7.2), wood, -10.5, 3.4, 0);
    const bowCastle = mesh(new THREE.BoxGeometry(5, 2.2, 6), wood, 11, 2.9, 0);
    const bowsprit = mesh(new THREE.CylinderGeometry(0.18, 0.26, 7, 8), darkWood, 15.5, 4.6, 0);
    bowsprit.rotation.z = -1.15;
    for (const part of [hull, stern, bowCastle, bowsprit]) { part.castShadow = true; part.receiveShadow = true; group.add(part); }
    const masts = [[-3.5, 21, 0], [6.5, 13, 0.22]];
    for (const [x, height, tilt] of masts) {
        const mast = mesh(new THREE.CylinderGeometry(0.24, 0.34, height, 8), darkWood, x, 2.3 + height / 2, 0);
        mast.rotation.z = tilt;
        mast.castShadow = true;
        group.add(mast);
        const yard = mesh(new THREE.CylinderGeometry(0.12, 0.12, 8.5, 6), darkWood, x, 2.3 + height * 0.62, 0);
        yard.rotation.z = Math.PI / 2 + tilt;
        group.add(yard);
        const sail = mesh(new THREE.PlaneGeometry(7.6, height * 0.42, 8, 8), canvas, x - 0.4, 2.3 + height * 0.42, 0.4);
        sail.rotation.y = 0.18;
        sail.rotation.z = tilt * 0.5;
        const position = sail.geometry.attributes.position;
        for (let i = 0; i < position.count; ++i) {
            position.setZ(i, Math.sin((position.getX(i) / 7.6 + 0.5) * Math.PI) * 0.8);
        }
        sail.geometry.computeVertexNormals();
        sail.castShadow = true;
        group.add(sail);
        const torn = mesh(new THREE.PlaneGeometry(3.4, height * 0.2), canvas, x + 1.8, 2.3 + height * 0.24, 0.55);
        torn.rotation.set(0.3, 0.5, 0.9);
        group.add(torn);
    }
    const rigging = [];
    for (const [x, height] of masts) {
        rigging.push(x, 2.3 + height, 0, 14.5, 4.8, 0, x, 2.3 + height, 0, -13.5, 5.2, 0);
        rigging.push(x, 2.3 + height * 0.8, 0, x + 3.8, 2.3 + height * 0.62, 0, x, 2.3 + height * 0.8, 0, x - 3.8, 2.3 + height * 0.62, 0);
    }
    const riggingGeometry = new THREE.BufferGeometry();
    riggingGeometry.setAttribute('position', new THREE.Float32BufferAttribute(rigging, 3));
    group.add(new THREE.LineSegments(riggingGeometry, new THREE.LineBasicMaterial({ color: 0x2e261c })));
    const coralRelief = relief.clone();
    coralRelief.repeat.set(2, 2);
    for (const [x, y, z, r] of [[-8, 1.2, 3.4, 0.9], [2, 0.4, -3.6, 1.2], [9, 2.2, 2.8, 0.7], [-12, 3.8, 2.2, 0.8]]) {
        const coral = mesh(new THREE.IcosahedronGeometry(r, 1), new THREE.MeshStandardMaterial({
            color: kCoralColors[Math.floor((x + 20) % kCoralColors.length)], roughness: 0.85, normalMap: coralRelief,
        }), x, y, z);
        coral.scale.y = 0.65;
        coral.castShadow = true;
        group.add(coral);
    }
    group.position.set(14, -11.4, -26);
    group.rotation.set(-0.05, 0.55, 0.13);
    return group;
}

/**
 * @param {import('three').Texture} relief
 */
function makeRopeDrop(relief) {
    const group = new THREE.Group();
    const rope = mesh(new THREE.CylinderGeometry(0.035, 0.042, 4.6, 8), new THREE.MeshStandardMaterial({
        color: 0x8a6f4d, roughness: 0.9, normalMap: relief,
    }), 0, 3.1, 0);
    rope.castShadow = true;
    group.add(rope);
    const dropGeometry = new THREE.SphereGeometry(0.42, 40, 28);
    const position = dropGeometry.attributes.position;
    for (let i = 0; i < position.count; ++i) {
        const x = position.getX(i), y = position.getY(i), z = position.getZ(i);
        const up = Math.max(0, y / 0.42);
        position.setXYZ(i, x * (1 - 0.3 * up * up), y * 1.1 + up * up * 0.14, z * (1 - 0.3 * up * up));
    }
    dropGeometry.computeVertexNormals();
    const drop = mesh(dropGeometry, new THREE.MeshPhysicalMaterial({
        color: 0xffffff, metalness: 0, roughness: 0.04, transmission: 1, thickness: 0.85, ior: 1.33,
        attenuationColor: 0xffd9a8, attenuationDistance: 1.8,
    }), 0, 1.18, 0);
    group.add(drop);
    // The living scene the drop holds: a small whale and coral behind it, for the refracting pass.
    const mini = new THREE.Group();
    const miniWhale = makeWhale(3.2, 0x2f363c);
    miniWhale.group.position.set(0.3, 1.12, -2.2);
    mini.add(miniWhale.group);
    for (const [x, y, z, r, color] of [[-0.45, 0.68, -2.4, 0.26, 0xcf6a48], [0.05, 0.62, -2.55, 0.2, 0x7d9c58]]) {
        const coral = mesh(new THREE.IcosahedronGeometry(r, 1), new THREE.MeshStandardMaterial({ color, roughness: 0.85 }), x, y, z);
        coral.scale.y = 0.65;
        mini.add(coral);
    }
    const miniBed = mesh(new THREE.PlaneGeometry(2.4, 1.6), new THREE.MeshStandardMaterial({ color: 0xc4ac82, roughness: 0.95 }), 0, 0.38, -2.7);
    miniBed.rotation.x = -Math.PI / 2;
    mini.add(miniBed);
    group.add(mini);
    return { group, drop, miniWhale };
}

/** Spray, bubbles and the drop's crown: one foam material, whose program no cook has. */
function makeFoam() {
    const material = new THREE.MeshPhysicalMaterial({
        color: 0xeef4f6, roughness: 0.4, metalness: 0, sheen: 1, sheenColor: 0xbfe0ff, sheenRoughness: 0.5,
        iridescence: 0.5, iridescenceIOR: 1.3, clearcoat: 0.5, clearcoatRoughness: 0.3,
        transparent: true, opacity: 0.88,
    });
    return material;
}

// ---- the timeline. Camera keys are [time, position, look-at]; actor keys are [time, position, pitch].

const kCameraKeys = [
    [0,    [0, 1.9, 16.5],    [0, 4.6, 0]],
    [8,    [1.2, 1.7, 12],    [0, 3.4, -2]],
    [11,   [1.6, -0.9, 8.5],  [0.4, -1.6, -3.5]],
    [13,   [2.5, -3.2, 7.5],  [0.5, -2.6, -4]],
    [16,   [0.5, -0.8, 4],    [-2, 0.6, -6]],
    [24,   [-4, 1.4, 8],      [-3, 0.6, -4]],
    [31,   [-7.5, 1.5, 9.5],  [-4.5, 0.8, 4.5]],
    [33.3, [-6.8, 1.4, 9],    [-4.5, 0.75, 4.5]],
    [38,   [-3, 2.5, 12],     [0, 1.2, 0]],
    [44,   [20, 0.8, -14],    [14, -7, -26]],
    [58,   [30, 3.0, -16],    [14, -8, -26]],
    [70,   [20, 8.0, -6],     [14, -5, -26]],
    [72,   [4, 9, 14],        [6, 1, -3]],
    [78,   [8, 6, 8],         [4, 1, 0]],
    [84,   [2, 3, 10],        [0, 1.7, 0]],
    [88.4, [0, 1.35, 3],      [0, 1.18, 0]],
    [93,   [0.9, 1.5, 3.5],   [0, 0.9, 0]],
    [97,   [1.6, 1.2, 4.6],   [0, 0.3, 0]],
    [101,  [2.2, 1.4, 5.6],   [0, 0.2, 0]],
];

const kMotherKeys = [
    [0,    [0, -7.5, 0],     -1.0],
    [2.2,  [0, 1.6, 0],      -0.6],
    [4.1,  [0, 5.4, 0],       0.1],
    [6.2,  [0, 2.4, -1.5],    0.65],
    [7.6,  [0, -4, -3],       0.45],
    [9.5,  [1.5, -3, -5],     0.05],
    [13,   [0.5, -2.8, -4],   0],
    [16,   [-3, -3.5, -8],    0.1],
    [24,   [-9, -6, -16],     0],
    [40,   [-4, -8, -10],     0],
    [56,   [5, -7.5, -8],     0],
    [72,   [6, 0.5, -3],      0.08],
    [78,   [3, 0.3, 0.5],     0.05],
    [84,   [5, -1.5, -4],     0],
    [101,  [6, -2, -6],       0],
];

const kSharkKeys = [
    [29,   [-16, 0.6, 8],     0],
    [31.5, [-9, 0.7, 6],      0],
    [33.3, [-4.5, 0.75, 4.5], 0],
    [35.5, [2, 0.9, 2],       0],
    [38,   [10, 1, 0],        0],
];

const kTurtleKeys = [
    [20,   [-11, -1.6, -11],  0],
    [24.5, [-4, -0.9, -4],    0],
    [29,   [2, -0.6, 1.5],    0],
];

/**
 * @param {import('three').Scene} scene
 * @param {import('@lucia/web').LuciaRenderer} renderer
 * @param {import('three').PerspectiveCamera} camera
 */
export function buildFilm(scene, renderer, camera) {
    const split = new URLSearchParams(window.location.search).get('view') === 'split';
    const theEnd = /** @type {HTMLElement} */ (document.getElementById('the-end'));
    const at = new URLSearchParams(window.location.search).get('at');
    /** The held film time ?at= names, or null while the film plays. demo.seek writes it. */
    let held = at === null ? null : Number(at);

    // ---- light and sky.
    const sky = skyTexture();
    scene.background = sky;
    scene.environment = sky;
    const sun = new THREE.DirectionalLight(0xffd2a0, 3.4);
    sun.position.set(58, 15, -46);
    sun.castShadow = true;
    scene.add(sun, new THREE.HemisphereLight(0xffe2bc, 0x16343c, 0.85));
    const deepWater = new THREE.Color(0x0d3540);
    const fog = new THREE.FogExp2(0x9fb8b4, 0.008);
    scene.fog = fog;

    // ---- the world.
    const waveNormal = waveNormalTexture();
    const relief = reliefTexture();
    const ropeRelief = ropeTexture();
    ropeRelief.repeat.set(1, 7);
    const reliefSand = relief.clone();
    reliefSand.repeat.set(46, 46);
    const reliefCoral = relief.clone();
    reliefCoral.repeat.set(2, 2);
    const reliefWood = relief.clone();
    reliefWood.repeat.set(6, 2);
    scene.add(makeOcean(waveNormal), makeSeabed(reliefSand), makeCoast());
    const boatParts = makeBoat();
    scene.add(boatParts.boat);

    const foam = makeFoam();
    const mother = makeWhale(14, 0x39424a);
    const calf = makeWhale(5, 0x4a545e);
    scene.add(mother.group, calf.group);
    const shark = makeShark();
    scene.add(shark.group);
    const turtle = makeTurtle();
    scene.add(turtle.group);
    const schools = [makeFishSchool(130, 11), makeFishSchool(110, 29)];
    for (const school of schools) scene.add(school.school);
    const coralClusters = [
        makeCoralCluster([-4, -12.2, -6], reliefCoral, 3), makeCoralCluster([3, -12.4, -12], reliefCoral, 8),
        makeCoralCluster([-9, -12.0, -14], reliefCoral, 15), makeCoralCluster([8, -12.3, -3], reliefCoral, 21),
        makeCoralCluster([-1, -12.1, -18], reliefCoral, 27), makeCoralCluster([12, -12.2, -14], reliefCoral, 33),
        makeCoralCluster([-14, -12.0, -6], reliefCoral, 39), makeCoralCluster([5, -12.3, -20], reliefCoral, 45),
    ];
    for (const cluster of coralClusters) scene.add(cluster);
    scene.add(makeGalleon(reliefWood));
    const ropeDrop = makeRopeDrop(ropeRelief);
    scene.add(ropeDrop.group);

    // ---- the spray, bubbles and crown.
    const rand = seeded(77);
    /** @type {Array<any>} */
    const spray = [];
    const sprayGeometry = new THREE.SphereGeometry(1, 8, 6);
    for (let i = 0; i < 40; ++i) {
        const drop = mesh(sprayGeometry, foam);
        drop.visible = false;
        scene.add(drop);
        spray.push({ drop, born: 2.4 + rand() * 5.4, origin: [rand() * 2 - 1, 0.4 + rand() * 1.4, rand() * 2 - 1],
                     velocity: [(rand() - 0.5) * 5, 3.5 + rand() * 4.5, (rand() - 0.5) * 5], size: 0.08 + rand() * 0.2 });
    }
    /** @type {Array<any>} */
    const bubbles = [];
    const bubbleGeometry = new THREE.SphereGeometry(1, 8, 6);
    const bubbleMaterial = new THREE.MeshStandardMaterial({ color: 0xcfe8ea, roughness: 0.15, transparent: true, opacity: 0.5 });
    for (let i = 0; i < 26; ++i) {
        const bubble = mesh(bubbleGeometry, bubbleMaterial);
        bubble.visible = false;
        scene.add(bubble);
        bubbles.push({ bubble, phase: rand(), x: 0.6 + (rand() - 0.5) * 2.4, z: 3.6 + (rand() - 0.5) * 2.4, size: 0.03 + rand() * 0.06 });
    }
    const crown = mesh(new THREE.TorusGeometry(1, 0.07, 10, 40), foam, 0, 0.06, 0);
    crown.rotation.x = -Math.PI / 2;
    crown.visible = false;
    scene.add(crown);
    /** @type {Array<any>} */
    const crownDrops = [];
    for (let i = 0; i < 14; ++i) {
        const drop = mesh(sprayGeometry, foam);
        drop.visible = false;
        scene.add(drop);
        const angle = (i / 14) * 2 * Math.PI;
        crownDrops.push({ drop, angle, speed: 1.1 + rand() * 0.9, up: 2.2 + rand() * 1.4, size: 0.035 + rand() * 0.03 });
    }

    // ---- the sailboat's render pass: a second view of the scene from below the waterline near
    // the boat, into a target the water samples. The facade draws one scene per engine frame and
    // many views of it, so the pass is a camera of this scene, not a scene of its own; split view
    // shows that camera in a viewport of its own beside the main view.
    const boatTarget = new THREE.WebGLRenderTarget(512, 512);
    const boatCamera = new THREE.PerspectiveCamera(35, 1, 0.1, 400);
    boatCamera.position.set(26, -2.4, -29.5);
    boatCamera.lookAt(26, 1.6, -40);
    const reflection = mesh(new THREE.PlaneGeometry(13, 13), new THREE.MeshBasicMaterial({
        map: boatTarget.texture, transparent: true, opacity: 0.5, depthWrite: false,
    }), 26, 0.4, -40);
    reflection.rotation.x = -Math.PI / 2;
    scene.add(reflection);

    // ---- the timeline.
    let currentT = 0;
    const lastTarget = [0, 0, 0];

    /**
     * @param {{group: import('three').Group; flukes: import('three').Group}} actor
     * @param {Array<any>} keys
     * @param {number} t
     * @param {number} beatRate
     * @param {number} beatAmp
     * @param {number} scaleOffset
     */
    function placeWhale(actor, keys, t, beatRate, beatAmp, scaleOffset) {
        const [position, pitch] = sampleKeys(keys, t);
        const [ahead] = sampleKeys(keys, t + 0.4);
        const yaw = Math.atan2(ahead[0] - position[0], ahead[2] - position[2]);
        actor.group.position.set(position[0], position[1], position[2]);
        actor.group.rotation.set(pitch, yaw, 0);
        actor.flukes.rotation.x = Math.sin(t * 2 * Math.PI * beatRate) * beatAmp;
        if (scaleOffset) {
            actor.group.position.x -= Math.sin(yaw) * scaleOffset;
            actor.group.position.z -= Math.cos(yaw) * scaleOffset;
        }
    }

    /**
     * @param {number} t
     */
    function placeActors(t) {
        placeWhale(mother, kMotherKeys, t, 0.5, t < 9 ? 0.55 : 0.4, 0);
        placeWhale(calf, kMotherKeys, t - 0.35, 0.75, 0.5, -2.6);
        const [sharkPos] = sampleKeys(kSharkKeys, t);
        const [sharkAhead] = sampleKeys(kSharkKeys, t + 0.4);
        shark.group.position.set(sharkPos[0], sharkPos[1], sharkPos[2]);
        shark.group.rotation.y = Math.atan2(sharkAhead[0] - sharkPos[0], sharkAhead[2] - sharkPos[2]);
        shark.tail.rotation.y = Math.sin(t * 2 * Math.PI * 0.9) * 0.45;
        const [turtlePos] = sampleKeys(kTurtleKeys, t);
        const [turtleAhead] = sampleKeys(kTurtleKeys, t + 0.4);
        turtle.group.position.set(turtlePos[0], turtlePos[1], turtlePos[2]);
        turtle.group.rotation.y = Math.atan2(turtleAhead[0] - turtlePos[0], turtleAhead[2] - turtlePos[2]);
        turtle.group.rotation.z = Math.sin(t * 0.4) * 0.12;
        for (const { pivot, side, front } of turtle.flippers) {
            const stroke = Math.sin(t * 2 * Math.PI * 0.55 + (front > 0 ? (side < 0 ? 0 : Math.PI) : Math.PI * 0.5));
            pivot.rotation.z = side * stroke * (front > 0 ? 0.65 : 0.25);
            pivot.rotation.x = front > 0 ? 0 : stroke * 0.2;
        }
        const matrix = new THREE.Matrix4();
        const quaternion = new THREE.Quaternion();
        const scale = new THREE.Vector3();
        const look = new THREE.Vector3();
        const centers = [[-4, -11.2, -6], [3, -11.4, -12]];
        for (let s = 0; s < schools.length; ++s) {
            const { school, members } = schools[s];
            const center = centers[s];
            let instance = 0;
            for (const member of members) {
                const angle = member.angle + t * member.speed;
                const r = member.radius + 1.6 * Math.max(0, Math.cos(angle - 0.8));
                const x = center[0] + Math.cos(angle) * r;
                const z = center[2] + Math.sin(angle) * r;
                const y = center[1] + member.y + Math.sin(t * 1.3 + member.phase) * 0.25;
                look.set(x - Math.sin(angle), y, z + Math.cos(angle));
                quaternion.setFromRotationMatrix(matrix.lookAt(new THREE.Vector3(x, y, z), look, new THREE.Vector3(0, 1, 0)));
                scale.setScalar(member.scale);
                matrix.compose(new THREE.Vector3(x, y, z), quaternion, scale);
                school.setMatrixAt(instance++, matrix);
            }
            school.instanceMatrix.needsUpdate = true;
        }
        ropeDrop.miniWhale.group.rotation.y = t * 0.4;
        ropeDrop.miniWhale.group.position.x = 0.3 + Math.sin(t * 0.4) * 0.4;
    }

    /**
     * @param {number} t
     */
    function placeCamera(t) {
        const [position, target] = sampleKeys(kCameraKeys, t);
        if (position[1] > -0.4) {
            position[1] += waveHeight(position[0], position[2], t) * 0.55;
        }
        camera.position.set(position[0], position[1], position[2]);
        camera.lookAt(target[0], target[1], target[2]);
        lastTarget[0] = target[0]; lastTarget[1] = target[1]; lastTarget[2] = target[2];
        return position[1];
    }

    /**
     * @param {number} t
     */
    function placeBoat(t) {
        const [x, , z] = boatParts.boat.position.toArray();
        const h = waveHeight(x, z, t);
        const [sx, sz] = waveSlope(x, z, t);
        boatParts.boat.position.y = h * 0.85;
        boatParts.boat.rotation.x = sz * 0.7;
        boatParts.boat.rotation.z = -sx * 0.7;
        reflection.position.y = h + 0.4;
    }

    /**
     * @param {number} t
     */
    function placeSplash(t) {
        for (const particle of spray) {
            const age = t - particle.born;
            const alive = age > 0 && age < 1.6;
            particle.drop.visible = alive;
            if (!alive) continue;
            particle.drop.position.set(
                particle.origin[0] + particle.velocity[0] * age,
                particle.origin[1] + particle.velocity[1] * age - 4.9 * age * age,
                particle.origin[2] + particle.velocity[2] * age);
            particle.drop.scale.setScalar(particle.size * (1 - age / 1.6));
        }
        for (const bubble of bubbles) {
            const cycle = (t * 0.55 + bubble.phase) % 1;
            bubble.bubble.visible = t > 8.5 && t < 16.5;
            bubble.bubble.position.set(bubble.x + Math.sin(cycle * 9 + bubble.phase * 7) * 0.2, -0.4 + cycle * 3.6, bubble.z);
            bubble.bubble.scale.setScalar(bubble.size * (0.6 + cycle * 0.5));
        }
        const crownAge = t - 93.6;
        const crowning = crownAge > 0 && crownAge < 1.9;
        crown.visible = crowning;
        if (crowning) {
            crown.scale.setScalar(0.3 + crownAge * 1.5);
            crown.material.opacity = 0.88 * (1 - crownAge / 1.9);
        } else {
            crown.material.opacity = 0.88;
        }
        for (const particle of crownDrops) {
            const alive = crowning && crownAge < 1.4;
            particle.drop.visible = alive;
            if (!alive) continue;
            particle.drop.position.set(
                Math.cos(particle.angle) * particle.speed * crownAge,
                0.1 + particle.up * crownAge - 4.9 * crownAge * crownAge,
                Math.sin(particle.angle) * particle.speed * crownAge);
            particle.drop.scale.setScalar(particle.size);
        }
        const falling = t > 91;
        ropeDrop.group.visible = t > 79;
        ropeDrop.drop.visible = t < 93.7;
        if (falling) {
            const fall = smoothstep(91, 93.6, t);
            ropeDrop.drop.position.y = lerp(1.18, 0.16, fall * fall);
        }
        theEnd.classList.toggle('show', t >= 94.8);
    }

    /**
     * @param {number} cameraY
     * @param {number} t
     */
    function placeWaterAndAir(cameraY, t) {
        waveNormal.offset.set(t * 0.004, t * 0.0026);
        const underwater = cameraY < 0;
        fog.density = lerp(0.05, 0.008, smoothstep(-3.5, 0.5, cameraY));
        scene.background = underwater ? deepWater : sky;
    }

    function renderFrame() {
        renderer.setRenderTarget(boatTarget);
        renderer.render(scene, boatCamera);
        renderer.setRenderTarget(null);
        if (!split) {
            renderer.render(scene, camera);
            return;
        }
        const width = window.innerWidth, height = window.innerHeight;
        boatCamera.aspect = width / 2 / height;
        boatCamera.updateProjectionMatrix();
        renderer.setScissorTest(true);
        renderer.setViewport(0, 0, width / 2, height);
        renderer.setScissor(0, 0, width / 2, height);
        renderer.render(scene, camera);
        renderer.setViewport(width / 2, 0, width / 2, height);
        renderer.setScissor(width / 2, 0, width / 2, height);
        renderer.render(scene, boatCamera);
        renderer.setScissorTest(false);
    }

    /**
     * @param {number} timeSec
     */
    function tick(timeSec) {
        const t = held === null ? timeSec : held;
        currentT = t;
        const cameraY = placeCamera(t);
        placeActors(t);
        placeBoat(t);
        placeSplash(t);
        placeWaterAndAir(cameraY, t);
        renderFrame();
    }

    // ---- what the page and the gate reach.
    async function cacheKeys() {
        if (typeof caches === 'undefined') return ['Cache Storage is not available'];
        const cache = await caches.open('lucia-shader-programs');
        const keys = await cache.keys();
        return keys.map((key) => key.url.split('/').pop());
    }

    /** The TSL node-material slice over a whale-skin material: what N2 would hand the renderer. */
    async function tsl() {
        const webgpu = /** @type {any} */ (await import('three/webgpu'));
        // The TSL module's path is a variable so a checkout without the TSL slice still checks.
        const builderPath = '../../ts/dist/ts/src/three/nodes/lucia-node-builder.js';
        const { buildNodeMaterial } = await import(builderPath);
        const material = new webgpu.MeshStandardNodeMaterial();
        material.colorNode = webgpu.mix(webgpu.color(0x39424a), webgpu.color(0x5a646e),
            webgpu.sin(webgpu.positionWorld.y * 7 + webgpu.positionWorld.z * 3).mul(0.5).add(0.5));
        material.positionNode = webgpu.positionLocal.add(
            webgpu.normalLocal.mul(webgpu.sin(webgpu.positionLocal.y * 14).mul(0.035)));
        const node = new webgpu.Mesh(new webgpu.BoxGeometry(1, 0.4, 0.4, 8, 4, 8), material);
        const result = buildNodeMaterial(webgpu, node);
        if (!result.program) return { refused: result.diagnostics.map(/** @param {any} each */ (each) => each.feature) };
        return {
            shading: result.program.shading,
            surfaceLines: result.program.surface.length,
            vertexModifierLines: result.program.vertexModifier ? result.program.vertexModifier.length : 0,
            properties: result.program.properties.map(/** @param {any} each */ (each) => each.name),
            textures: result.program.textures.map(/** @param {any} each */ (each) => each.name),
            discards: result.program.discards,
        };
    }

    const demo = {
        /** Holds the film at `t` and draws that moment now, so a gate step's frame matches it. */
        /** @param {number} t */
        seek(t) { held = t; tick(0); return demo.pose(); },
        pose() {
            return {
                t: currentT,
                camera: camera.position.toArray().map((v) => Math.round(v * 1000) / 1000),
                target: lastTarget.slice(),
                fov: camera.fov,
                fogDensity: fog.density,
                boat: boatParts.boat.position.toArray(),
                whale: mother.group.position.toArray(),
                split,
            };
        },
        cacheKeys,
        tsl,
    };

    return { tick, demo };
}
