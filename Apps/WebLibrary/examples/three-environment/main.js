// A plain three.js application lit by an environment, drawn by the engine. Only the renderer line
// differs from a WebGLRenderer page. A row of spheres from smooth to rough, metal above and
// plastic below, and a torus knot stand in the scene's environment with no lights.
// ?sky= picks the environment and the background:
//   hdr    (default) an RGBE .hdr panorama as scene.environment and scene.background
//   pmrem  the same panorama through PMREMGenerator as the environment, and as the background
//   color  the panorama as the environment, with a color background
//   cube   a CubeTexture with a labeled color on each face, as environment and background
// ?turn=<degrees> turns the environment and the background about Y.
// Needs: WebGPU; @lucia/web and three (the package's development dependency) served as the
// import map says; the panorama loads from the three.js repository (ASSET_PROVENANCE.md).
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import { RGBELoader } from 'three/addons/loaders/RGBELoader.js';
import { LuciaRenderer } from '@lucia/web';

const kPanoramaUrl = 'https://raw.githubusercontent.com/mrdoob/three.js/r170/examples/textures/equirectangular/royal_esplanade_1k.hdr';
const kFaceSize = 256;
const kFaces = [
    { label: '+X', color: '#c04040' }, { label: '-X', color: '#40c0c0' }, { label: '+Y', color: '#40c040' },
    { label: '-Y', color: '#c040c0' }, { label: '+Z', color: '#4060d0' }, { label: '-Z', color: '#d0b040' },
];

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
renderer.toneMapping = THREE.ACESFilmicToneMapping;
document.body.appendChild(renderer.domElement);

const parameters = new URLSearchParams(window.location.search);
const sky = parameters.get('sky') ?? 'hdr';
const turn = THREE.MathUtils.degToRad(Number(parameters.get('turn') ?? 0));

const scene = new THREE.Scene();
scene.environmentRotation.y = turn;
scene.backgroundRotation.y = turn;

const camera = new THREE.PerspectiveCamera(50, window.innerWidth / window.innerHeight, 0.1, 100);
camera.position.set(0, 1.5, 7);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 1, 0);
controls.update();

// Seven spheres from roughness 0 to 1: metal in the upper row, white plastic in the lower row.
const sphere = new THREE.SphereGeometry(0.4, 48, 24);
for (let i = 0; i < 7; ++i) {
    const roughness = i / 6;
    const metal = new THREE.Mesh(sphere, new THREE.MeshStandardMaterial({ color: 0xffffff, metalness: 1, roughness }));
    metal.position.set((i - 3) * 1, 2, 0);
    const plastic = new THREE.Mesh(sphere, new THREE.MeshStandardMaterial({ color: 0xf0f0f0, metalness: 0, roughness }));
    plastic.position.set((i - 3) * 1, 1, 0);
    scene.add(metal, plastic);
}
const knot = new THREE.Mesh(new THREE.TorusKnotGeometry(0.5, 0.18, 160, 24),
    new THREE.MeshStandardMaterial({ color: 0xd08040, metalness: 0.6, roughness: 0.25 }));
knot.position.set(0, 0, 1.5);
scene.add(knot);

/**
 * A cube face: its color, its label, and a bar that points to its top row.
 * @param {{ label: string, color: string }} face
 */
function faceCanvas({ label, color }) {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = kFaceSize;
    const context = /** @type {CanvasRenderingContext2D} */ (canvas.getContext('2d'));
    context.fillStyle = color;
    context.fillRect(0, 0, kFaceSize, kFaceSize);
    context.fillStyle = '#ffffff';
    context.font = `bold ${kFaceSize / 3}px sans-serif`;
    context.textAlign = 'center';
    context.textBaseline = 'middle';
    context.fillText(label, kFaceSize / 2, kFaceSize / 2);
    context.fillRect(kFaceSize / 2 - 8, 8, 16, kFaceSize / 5);
    return canvas;
}

function labeledCube() {
    const cube = new THREE.CubeTexture(kFaces.map(faceCanvas));
    cube.colorSpace = THREE.SRGBColorSpace;
    cube.needsUpdate = true;
    return cube;
}

async function setSky() {
    if (sky === 'cube') {
        scene.environment = scene.background = labeledCube();
        return;
    }
    const panorama = await new RGBELoader().loadAsync(kPanoramaUrl);
    panorama.mapping = THREE.EquirectangularReflectionMapping;
    if (sky === 'pmrem') {
        // PMREMGenerator's declaration names WebGLRenderer; LuciaRenderer has the calls it makes.
        const generator = new THREE.PMREMGenerator(/** @type {THREE.WebGLRenderer} */ (/** @type {unknown} */ (renderer)));
        scene.environment = generator.fromEquirectangular(panorama).texture;
        generator.dispose();
        scene.background = panorama;
    } else if (sky === 'color') {
        scene.environment = panorama;
        scene.background = new THREE.Color(0x303840);
    } else {
        scene.environment = scene.background = panorama;
    }
}

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

await setSky();
renderer.setAnimationLoop(() => {
    controls.update();
    renderer.render(scene, camera);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, camera };
