// A plain three.js application with skinning and morph targets, drawn by the engine. Only the
// renderer line differs from a WebGLRenderer page. An AnimationMixer plays the run clip of the
// skinned Fox from the glTF sample assets. A sphere blends two morph targets every frame. Add
// ?t=<seconds> to the address to hold the animation at one time.
// Needs: WebGPU; network access to the glTF sample assets; @openengine/web and three (the
// package's development dependency) served as the import map says.
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { LuciaRenderer } from '@openengine/web';

const kFoxUrl = 'https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/Fox/glTF-Binary/Fox.glb';
const kFoxScale = 0.02;

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
document.body.appendChild(renderer.domElement);
renderer.shadowMap.enabled = true;

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x9cb8d8);
const camera = new THREE.PerspectiveCamera(45, window.innerWidth / window.innerHeight, 0.1, 100);
camera.position.set(3, 2.2, 5);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 0.8, 0);
controls.update();

scene.add(new THREE.HemisphereLight(0xdde8ff, 0x403020, 0.8));
const sun = new THREE.DirectionalLight(0xffffff, 2.5);
sun.position.set(4, 8, 3);
sun.castShadow = true;
scene.add(sun);

const floor = new THREE.Mesh(new THREE.PlaneGeometry(20, 20), new THREE.MeshStandardMaterial({ color: 0x8a8478 }));
floor.rotation.x = -Math.PI / 2;
floor.receiveShadow = true;
scene.add(floor);

// Two absolute morph targets: a stretched sphere and a flattened sphere.
const blobGeometry = new THREE.SphereGeometry(0.5, 48, 24);
const base = blobGeometry.attributes.position;
const tall = base.clone();
const flat = base.clone();
for (let i = 0; i < base.count; ++i) {
    tall.setXYZ(i, base.getX(i) * 0.7, base.getY(i) * 1.8, base.getZ(i) * 0.7);
    flat.setXYZ(i, base.getX(i) * 1.5, base.getY(i) * 0.4, base.getZ(i) * 1.5);
}
blobGeometry.morphAttributes.position = [tall, flat];
const blob = new THREE.Mesh(blobGeometry, new THREE.MeshStandardMaterial({ color: 0xd05a3a, roughness: 0.35 }));
blob.position.set(-1.6, 0.9, 0.5);
blob.castShadow = true;
scene.add(blob);
// The Mesh constructor sizes the influences from the morph attributes.
const influences = /** @type {number[]} */ (blob.morphTargetInfluences);

const heldTime = new URLSearchParams(window.location.search).get('t');
const clock = new THREE.Clock();
/** @type {THREE.AnimationMixer | null} */
let mixer = null;
new GLTFLoader().load(kFoxUrl, (gltf) => {
    const fox = gltf.scene;
    fox.scale.setScalar(kFoxScale);
    fox.rotation.y = Math.PI / 4;
    fox.traverse((object) => { object.castShadow = true; });
    scene.add(fox);
    mixer = new THREE.AnimationMixer(fox);
    const runClip = THREE.AnimationClip.findByName(gltf.animations, 'Run');
    if (runClip) mixer.clipAction(runClip).play();
});

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

renderer.setAnimationLoop(() => {
    const time = heldTime === null ? clock.getElapsedTime() : Number(heldTime);
    mixer?.setTime(time);
    influences[0] = Math.max(0, Math.sin(time * 2));
    influences[1] = Math.max(0, -Math.sin(time * 2));
    renderer.render(scene, camera);
});
