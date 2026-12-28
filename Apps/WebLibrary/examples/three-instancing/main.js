// A plain three.js application with instancing, drawn by the engine. Only the renderer line differs
// from a WebGLRenderer page. A field of 2,500 instanced boxes moves in a wave every frame, each with
// its own color. A BatchedMesh draws a ring of three shapes from one buffer. Add ?camera=ortho to
// the address to look through an orthographic camera.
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
const aspect = window.innerWidth / window.innerHeight;
const orthographic = new URLSearchParams(window.location.search).get('camera') === 'ortho';
const kOrthoHeight = 24;
const camera = orthographic
    ? new THREE.OrthographicCamera(-kOrthoHeight * aspect / 2, kOrthoHeight * aspect / 2, kOrthoHeight / 2, -kOrthoHeight / 2, 0.1, 200)
    : new THREE.PerspectiveCamera(50, aspect, 0.1, 200);
camera.position.set(18, 16, 22);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 0, 0);
controls.update();

scene.add(new THREE.HemisphereLight(0xdde8ff, 0x403020, 0.8));
const sun = new THREE.DirectionalLight(0xffffff, 2.5);
sun.position.set(10, 20, 8);
sun.castShadow = true;
scene.add(sun);

const floor = new THREE.Mesh(new THREE.PlaneGeometry(60, 60), new THREE.MeshStandardMaterial({ color: 0x8a8478 }));
floor.rotation.x = -Math.PI / 2;
floor.position.y = -1;
floor.receiveShadow = true;
scene.add(floor);

const kSide = 50;
const kSpacing = 0.4;
const field = new THREE.InstancedMesh(new THREE.BoxGeometry(0.3, 0.3, 0.3), new THREE.MeshStandardMaterial({ roughness: 0.4 }),
    kSide * kSide);
field.castShadow = true;
const color = new THREE.Color();
for (let i = 0; i < field.count; ++i) {
    const x = i % kSide, z = Math.floor(i / kSide);
    field.setColorAt(i, color.setHSL((x + z) / (2 * kSide), 0.7, 0.5));
}
scene.add(field);

const batched = new THREE.BatchedMesh(24, 20000, 40000, new THREE.MeshStandardMaterial({ roughness: 0.3, metalness: 0.2 }));
const shapes = [
    batched.addGeometry(new THREE.SphereGeometry(0.6, 32, 16)),
    batched.addGeometry(new THREE.ConeGeometry(0.5, 1.2, 24)),
    batched.addGeometry(new THREE.TorusGeometry(0.45, 0.18, 16, 32)),
];
const ring = new THREE.Matrix4();
for (let i = 0; i < 24; ++i) {
    const id = batched.addInstance(shapes[i % shapes.length]);
    const angle = (i / 24) * Math.PI * 2;
    batched.setMatrixAt(id, ring.makeTranslation(Math.cos(angle) * 14, 0.5, Math.sin(angle) * 14));
    batched.setColorAt(id, color.setHSL(i / 24, 0.8, 0.55));
}
batched.castShadow = true;
scene.add(batched);

window.addEventListener('resize', () => {
    const ratio = window.innerWidth / window.innerHeight;
    if (camera instanceof THREE.OrthographicCamera) {
        camera.left = -kOrthoHeight * ratio / 2;
        camera.right = kOrthoHeight * ratio / 2;
    } else {
        camera.aspect = ratio;
    }
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

const matrix = new THREE.Matrix4();
const clock = new THREE.Clock();
renderer.setAnimationLoop(() => {
    const t = clock.getElapsedTime();
    for (let i = 0; i < field.count; ++i) {
        const x = i % kSide, z = Math.floor(i / kSide);
        const height = Math.sin(x * 0.25 + t * 2) * Math.cos(z * 0.25 + t * 1.3);
        field.setMatrixAt(i, matrix.makeTranslation((x - kSide / 2) * kSpacing, height, (z - kSide / 2) * kSpacing));
    }
    field.instanceMatrix.needsUpdate = true;
    batched.rotation.y = t * 0.2;
    controls.update();
    renderer.render(scene, camera);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, camera };
