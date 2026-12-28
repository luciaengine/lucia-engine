// A plain three.js application with fog, drawn by the engine. Only the renderer line differs
// from a WebGLRenderer page. Two rows of columns run from the camera into a fog of the
// background's color, over a ground that fades into it. The scene uses Fog, which thickens
// from `near` to `far`; add ?fog=exp2 to the address for FogExp2, which thickens with the square
// of the distance, or ?fog=none for no fog. Add ?t=<seconds> to hold the scene at one time.
// Needs: WebGPU; @lucia/web and three (the package's development dependency) served as the import map says.
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { LuciaRenderer } from '@lucia/web';

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
renderer.shadowMap.enabled = true;
document.body.appendChild(renderer.domElement);

const kFogColor = new THREE.Color(0xa8b8c8);
const scene = new THREE.Scene();
scene.background = kFogColor;
const fogKind = new URLSearchParams(window.location.search).get('fog') ?? 'linear';
if (fogKind === 'linear') scene.fog = new THREE.Fog(kFogColor, 10, 80);
else if (fogKind === 'exp2') scene.fog = new THREE.FogExp2(kFogColor, 0.025);

const camera = new THREE.PerspectiveCamera(55, window.innerWidth / window.innerHeight, 0.1, 300);
camera.position.set(0, 3, 12);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 2, 0);
controls.update();

scene.add(new THREE.HemisphereLight(0xe0ecff, 0x404030, 1.5));
const sun = new THREE.DirectionalLight(0xfff0d8, 2);
sun.position.set(10, 20, 10);
sun.castShadow = true;
scene.add(sun);

const ground = new THREE.Mesh(new THREE.PlaneGeometry(400, 400), new THREE.MeshStandardMaterial({ color: 0x607050 }));
ground.rotation.x = -Math.PI / 2;
ground.receiveShadow = true;
scene.add(ground);

// Two rows of columns, one every 6 meters, out to 150 meters from the camera.
const columnGeometry = new THREE.CylinderGeometry(0.6, 0.8, 6, 24);
const columnMaterials = [new THREE.MeshStandardMaterial({ color: 0xd06040 }), new THREE.MeshStandardMaterial({ color: 0x4070d0 })];
for (let i = 0; i < 26; ++i) {
    for (const side of [-1, 1]) {
        const column = new THREE.Mesh(columnGeometry, columnMaterials[(i + (side > 0 ? 1 : 0)) % 2]);
        column.position.set(side * 4, 3, 6 - i * 6);
        column.castShadow = true;
        scene.add(column);
    }
}

// A cube that turns near the camera, inside the clear range of the linear fog.
const cube = new THREE.Mesh(new THREE.BoxGeometry(1.5, 1.5, 1.5), new THREE.MeshStandardMaterial({ color: 0xf0d040 }));
cube.position.set(0, 1.5, 4);
cube.castShadow = true;
scene.add(cube);

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

const heldTime = new URLSearchParams(window.location.search).get('t');
const clock = new THREE.Clock();
renderer.setAnimationLoop(() => {
    const time = heldTime === null ? clock.getElapsedTime() : Number(heldTime);
    cube.rotation.set(time * 0.3, time * 0.5, 0);
    controls.update();
    renderer.render(scene, camera);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, camera };
