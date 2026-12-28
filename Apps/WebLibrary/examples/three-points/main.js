// A plain three.js application with points, lines and sprites, drawn by the engine. Only the
// renderer line differs from a WebGLRenderer page. A spiral of textured points turns over a grid,
// with one-pixel stars around it and a cluster of points that keep their size on screen. A helix
// (Line), a ring (LineLoop), box edges and axes (LineSegments) and three sprites stand beside it.
// Add ?t=<seconds> to the address to hold the scene at one time.
// Needs: WebGPU; @lucia/web and three (the package's development dependency) served as the import map says.
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { LuciaRenderer } from '@lucia/web';

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
document.body.appendChild(renderer.domElement);

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x0b1020);
const camera = new THREE.PerspectiveCamera(50, window.innerWidth / window.innerHeight, 0.1, 200);
camera.position.set(7, 5, 9);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 0.5, 0);
controls.update();

/**
 * A white disc that fades at its edge, `size` texels across, as a texture for points and sprites.
 * @param {number} size
 */
function discTexture(size) {
    const pixels = new Uint8Array(size * size * 4);
    for (let y = 0; y < size; ++y) {
        for (let x = 0; x < size; ++x) {
            const r = Math.hypot(x + 0.5 - size / 2, y + 0.5 - size / 2) / (size / 2);
            const at = 4 * (y * size + x);
            pixels.set([255, 255, 255, Math.round(255 * Math.max(0, Math.min(1, (1 - r) * 3)))], at);
        }
    }
    const texture = new THREE.DataTexture(pixels, size, size);
    texture.colorSpace = THREE.SRGBColorSpace;
    texture.needsUpdate = true;
    return texture;
}
const disc = discTexture(64);

// A spiral of 6,000 points, colored from the center out.
const kSpiralPoints = 6000;
const spiralPositions = [];
const spiralColors = [];
const color = new THREE.Color();
for (let i = 0; i < kSpiralPoints; ++i) {
    const f = i / kSpiralPoints;
    const arm = (i % 3) * (Math.PI * 2 / 3);
    const angle = arm + f * Math.PI * 4 + Math.sin(i * 12.9898) * 0.25;
    const radius = 0.3 + f * 4;
    spiralPositions.push(Math.cos(angle) * radius, Math.sin(i * 78.233) * 0.15 * (1 - f), Math.sin(angle) * radius);
    color.setHSL(0.6 - f * 0.5, 0.8, 0.6);
    spiralColors.push(color.r, color.g, color.b);
}
const spiralGeometry = new THREE.BufferGeometry();
spiralGeometry.setAttribute('position', new THREE.Float32BufferAttribute(spiralPositions, 3));
spiralGeometry.setAttribute('color', new THREE.Float32BufferAttribute(spiralColors, 3));
const spiral = new THREE.Points(spiralGeometry, new THREE.PointsMaterial({
    size: 0.12, map: disc, vertexColors: true, transparent: true, depthWrite: false, blending: THREE.AdditiveBlending,
}));
spiral.position.y = 0.5;
scene.add(spiral);

// Stars one pixel across, on a sphere around the scene.
const starPositions = [];
for (let i = 0; i < 3000; ++i) {
    const v = new THREE.Vector3(Math.sin(i * 12.9898) * 43758.5453 % 1, Math.sin(i * 78.233) * 43758.5453 % 1,
        Math.sin(i * 37.719) * 43758.5453 % 1).normalize().multiplyScalar(60);
    starPositions.push(v.x, v.y, v.z);
}
const starGeometry = new THREE.BufferGeometry();
starGeometry.setAttribute('position', new THREE.Float32BufferAttribute(starPositions, 3));
scene.add(new THREE.Points(starGeometry, new THREE.PointsMaterial({ color: 0xffffff, size: 1, sizeAttenuation: false })));

// A cluster of points six pixels across at every distance.
const clusterPositions = [];
for (let i = 0; i < 40; ++i) clusterPositions.push(-4 + (i % 8) * 0.25, 2.5, -2 + Math.floor(i / 8) * 0.25);
const clusterGeometry = new THREE.BufferGeometry();
clusterGeometry.setAttribute('position', new THREE.Float32BufferAttribute(clusterPositions, 3));
scene.add(new THREE.Points(clusterGeometry, new THREE.PointsMaterial({ color: 0xffd040, size: 6, sizeAttenuation: false })));

const grid = new THREE.GridHelper(12, 24, 0x6080ff, 0x304060);
scene.add(grid);
const axes = new THREE.AxesHelper(1.5);
axes.position.set(-5, 0.01, 4);
scene.add(axes);

// A helix as one Line.
const helix = [];
for (let i = 0; i <= 200; ++i) {
    const a = i * 0.15;
    helix.push(new THREE.Vector3(Math.cos(a) * 0.6, i * 0.015, Math.sin(a) * 0.6));
}
const helixLine = new THREE.Line(new THREE.BufferGeometry().setFromPoints(helix), new THREE.LineBasicMaterial({ color: 0x40ffa0 }));
helixLine.position.set(4, 0, -3);
scene.add(helixLine);

// A ring as a LineLoop of 48 points.
const ring = [];
for (let i = 0; i < 48; ++i) ring.push(new THREE.Vector3(Math.cos(i / 48 * Math.PI * 2) * 1.2, 0, Math.sin(i / 48 * Math.PI * 2) * 1.2));
const ringLine = new THREE.LineLoop(new THREE.BufferGeometry().setFromPoints(ring), new THREE.LineBasicMaterial({ color: 0xff6080 }));
ringLine.position.set(4, 1.5, -3);
ringLine.rotation.x = 0.4;
scene.add(ringLine);

const box = new THREE.LineSegments(new THREE.EdgesGeometry(new THREE.BoxGeometry(1.2, 1.2, 1.2)),
    new THREE.LineBasicMaterial({ color: 0xffffff }));
box.position.set(-4, 0.6, -2.5);
scene.add(box);

// Sprites: one that shrinks with distance, one turned, and one that keeps its size on screen.
const sprites = [
    new THREE.Sprite(new THREE.SpriteMaterial({ map: disc, color: 0xff8040 })),
    new THREE.Sprite(new THREE.SpriteMaterial({ map: disc, color: 0x80c0ff, rotation: Math.PI / 4 })),
    new THREE.Sprite(new THREE.SpriteMaterial({ map: disc, color: 0xa0ff80, sizeAttenuation: false })),
];
sprites[0].position.set(-2, 2, 3);
sprites[1].position.set(0, 2, 3.5);
sprites[1].scale.set(1.5, 0.6, 1);
sprites[2].position.set(2, 2, 3);
sprites[2].scale.setScalar(0.08);
for (const sprite of sprites) scene.add(sprite);

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

const heldTime = new URLSearchParams(window.location.search).get('t');
const clock = new THREE.Clock();
renderer.setAnimationLoop(() => {
    const time = heldTime === null ? clock.getElapsedTime() : Number(heldTime);
    spiral.rotation.y = time * 0.2;
    box.rotation.y = time * 0.5;
    controls.update();
    renderer.render(scene, camera);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, camera };
