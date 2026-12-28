// A plain three.js application with physical materials and blending, drawn by the engine. Only the
// renderer line differs from a WebGLRenderer page. The back row shows one lobe per sphere: clear
// coat, sheen, iridescence, anisotropy and transmission. The front row shows blending and depth
// state: normal, additive and multiply blending, a sphere that does not write depth, and a box
// seen from inside through its BackSide faces.
// Needs: WebGPU; @lucia/web and three (the package's development dependency) served as the import map says.
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { LuciaRenderer } from '@lucia/web';

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
document.body.appendChild(renderer.domElement);
renderer.shadowMap.enabled = true;

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x9cb8d8);
const camera = new THREE.PerspectiveCamera(45, window.innerWidth / window.innerHeight, 0.1, 200);
camera.position.set(0, 3.2, 9);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 0.9, 0);
controls.update();

scene.add(new THREE.HemisphereLight(0xdde8ff, 0x403020, 0.8));
const sun = new THREE.DirectionalLight(0xffffff, 2.5);
sun.position.set(4, 10, 6);
sun.castShadow = true;
scene.add(sun);

const floor = new THREE.Mesh(new THREE.PlaneGeometry(20, 20), new THREE.MeshStandardMaterial({ color: 0x8a8478 }));
floor.rotation.x = -Math.PI / 2;
floor.receiveShadow = true;
scene.add(floor);

// A striped wall behind the glass sphere, so refraction shows.
for (let i = 0; i < 6; ++i) {
    const stripe = new THREE.Mesh(new THREE.BoxGeometry(0.25, 3, 0.1),
        new THREE.MeshStandardMaterial({ color: i % 2 ? 0x202020 : 0xe0e0e0 }));
    stripe.position.set(2.6 + i * 0.25, 1.5, -1.6);
    scene.add(stripe);
}

const sphere = new THREE.SphereGeometry(0.6, 64, 32);
/**
 * Adds a mesh of `geometry` with `material` at (x, y, z).
 * @param {THREE.BufferGeometry} geometry
 * @param {THREE.Material} material
 * @param {number} x
 * @param {number} y
 * @param {number} z
 */
function place(geometry, material, x, y, z) {
    const mesh = new THREE.Mesh(geometry, material);
    mesh.position.set(x, y, z);
    mesh.castShadow = true;
    scene.add(mesh);
    return mesh;
}

const lobes = [
    new THREE.MeshPhysicalMaterial({ color: 0x9a0f12, metalness: 0.4, roughness: 0.5, clearcoat: 1, clearcoatRoughness: 0.05 }),
    new THREE.MeshPhysicalMaterial({ color: 0x1b2a6b, roughness: 0.9, sheen: 1, sheenColor: 0xff9fd0, sheenRoughness: 0.4 }),
    new THREE.MeshPhysicalMaterial({ color: 0x202020, metalness: 1, roughness: 0.15, iridescence: 1, iridescenceIOR: 1.8,
        iridescenceThicknessRange: [100, 500] }),
    new THREE.MeshPhysicalMaterial({ color: 0xc8c8c8, metalness: 1, roughness: 0.35, anisotropy: 0.9, anisotropyRotation: 0.5 }),
    new THREE.MeshPhysicalMaterial({ color: 0xffffff, roughness: 0.05, transmission: 1, thickness: 1.2, ior: 1.5,
        attenuationColor: 0x60c0a0, attenuationDistance: 1.5 }),
];
lobes.forEach((material, i) => place(sphere, material, -3 + i * 1.5, 0.6, -0.4));

const quad = new THREE.PlaneGeometry(1.1, 1.1);
const blended = [
    new THREE.MeshBasicMaterial({ color: 0x2080ff, transparent: true, opacity: 0.5, side: THREE.DoubleSide }),
    new THREE.MeshBasicMaterial({ color: 0xff6020, blending: THREE.AdditiveBlending, side: THREE.DoubleSide }),
    new THREE.MeshBasicMaterial({ color: 0x40ff40, blending: THREE.MultiplyBlending, side: THREE.DoubleSide }),
];
blended.forEach((material, i) => place(quad, material, -3 + i * 1.5, 0.9, 1.6).castShadow = false);

const noDepthWrite = new THREE.MeshStandardMaterial({ color: 0xffd040, transparent: true, opacity: 0.6, depthWrite: false });
place(new THREE.SphereGeometry(0.5, 48, 24), noDepthWrite, 1.5, 0.5, 1.6);

// Only the far inside faces of the box draw: it reads as an open room.
const room = new THREE.MeshStandardMaterial({ color: 0xd0a070, side: THREE.BackSide });
place(new THREE.BoxGeometry(1, 1, 1), room, 3, 0.52, 1.6).castShadow = false;

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

renderer.setAnimationLoop(() => {
    controls.update();
    renderer.render(scene, camera);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, camera };
