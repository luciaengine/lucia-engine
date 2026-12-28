// A plain three.js application drawn by the engine. Only the renderer line differs from a
// WebGLRenderer page: meshes with standard, Lambert, Phong and basic materials, a box with a
// material per face, vertex colors, a directional light with shadows, a spot light, a
// hemisphere light, a color background and OrbitControls from three/addons.
// Needs: WebGPU; @lucia/web and three (the package's development dependency) served as the import map says.
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { LuciaRenderer } from '@lucia/web';

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
document.body.appendChild(renderer.domElement);
renderer.shadowMap.enabled = true;

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x8fb3d9);

const camera = new THREE.PerspectiveCamera(50, window.innerWidth / window.innerHeight, 0.1, 200);
camera.position.set(6, 4, 8);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 1, 0);
controls.update();

scene.add(new THREE.HemisphereLight(0xdde8ff, 0x403020, 0.6));
const sun = new THREE.DirectionalLight(0xffffff, 3);
sun.position.set(5, 10, 4);
sun.castShadow = true;
scene.add(sun);
const spot = new THREE.SpotLight(0xffa040, 60, 0, Math.PI / 6, 0.4);
spot.position.set(-4, 5, 2);
spot.target.position.set(-2, 0, 0);
scene.add(spot, spot.target);

const ground = new THREE.Mesh(new THREE.PlaneGeometry(20, 20), new THREE.MeshStandardMaterial({ color: 0x777777, roughness: 0.9 }));
ground.rotation.x = -Math.PI / 2;
ground.receiveShadow = true;
scene.add(ground);

const knot = new THREE.Mesh(new THREE.TorusKnotGeometry(0.8, 0.28, 160, 24),
    new THREE.MeshStandardMaterial({ color: 0xd4a017, metalness: 1, roughness: 0.3 }));
knot.position.set(0, 1.6, 0);
knot.castShadow = true;
scene.add(knot);

const faces = [0xe74c3c, 0x2ecc71, 0x3498db, 0xf1c40f, 0x9b59b6, 0x1abc9c].map((color) => new THREE.MeshLambertMaterial({ color }));
const box = new THREE.Mesh(new THREE.BoxGeometry(1.2, 1.2, 1.2), faces);
box.position.set(2.8, 0.6, 0);
box.castShadow = true;
scene.add(box);

const shiny = new THREE.Mesh(new THREE.SphereGeometry(0.7, 48, 24), new THREE.MeshPhongMaterial({ color: 0x2255ff, shininess: 120 }));
shiny.position.set(-2.6, 0.7, 1.5);
shiny.castShadow = true;
scene.add(shiny);

const glow = new THREE.Mesh(new THREE.IcosahedronGeometry(0.4), new THREE.MeshBasicMaterial({ color: 0xff3366 }));
glow.position.set(0, 3.4, 0);
scene.add(glow);

// A triangle fan with a color per vertex.
const fan = new THREE.CylinderGeometry(0.9, 0.9, 0.2, 6);
const colors = [];
for (let i = 0; i < fan.attributes.position.count; ++i) colors.push(...new THREE.Color().setHSL(i / fan.attributes.position.count, 0.8, 0.5).toArray());
fan.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
const hex = new THREE.Mesh(fan, new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.6 }));
hex.position.set(0.5, 0.1, 3);
hex.castShadow = true;
scene.add(hex);

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

const clock = new THREE.Clock();
renderer.setAnimationLoop(() => {
    const t = clock.getElapsedTime();
    knot.rotation.set(t * 0.4, t * 0.6, 0);
    box.rotation.y = t * 0.5;
    glow.position.y = 3.4 + Math.sin(t * 2) * 0.3;
    controls.update();
    renderer.render(scene, camera);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, camera };
