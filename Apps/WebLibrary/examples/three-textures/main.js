// A plain three.js application with textures, drawn by the engine. Only the renderer line differs
// from a WebGLRenderer page. Every image is drawn on a canvas here, so the page needs no files:
// a tiled checker floor, lettering that shows which way up an image lands, a canvas redrawn every
// frame, mirrored tiling, a generated normal map, packed roughness and metalness, and an alpha map.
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
const camera = new THREE.PerspectiveCamera(50, window.innerWidth / window.innerHeight, 0.1, 200);
camera.position.set(5, 4, 8);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 1, 0);
controls.update();

scene.add(new THREE.HemisphereLight(0xdde8ff, 0x403020, 0.8));
const sun = new THREE.DirectionalLight(0xffffff, 2.5);
sun.position.set(4, 10, 6);
sun.castShadow = true;
scene.add(sun);

/** @typedef {(context: CanvasRenderingContext2D, size: number) => void} Draw */

/** The 2D context of `canvas`. */
function context2d(/** @type {HTMLCanvasElement} */ canvas) {
    const context = canvas.getContext('2d');
    if (!context) throw new Error('this browser has no 2D canvas');
    return context;
}

/**
 * A canvas texture drawn by `draw(context, size)`.
 * @param {number} size
 * @param {Draw} draw
 * @param {THREE.ColorSpace} colorSpace
 */
function canvasTexture(size, draw, colorSpace = THREE.SRGBColorSpace) {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = size;
    draw(context2d(canvas), size);
    const texture = new THREE.CanvasTexture(canvas);
    texture.colorSpace = colorSpace;
    return texture;
}

const checker = canvasTexture(64, /** @type {Draw} */ (c, s) => {
    for (let y = 0; y < 8; ++y) for (let x = 0; x < 8; ++x) {
        c.fillStyle = (x + y) % 2 ? '#d8d0c0' : '#6a7480';
        c.fillRect((x * s) / 8, (y * s) / 8, s / 8, s / 8);
    }
});
checker.wrapS = checker.wrapT = THREE.RepeatWrapping;
checker.repeat.set(6, 6);
const ground = new THREE.Mesh(new THREE.PlaneGeometry(20, 20), new THREE.MeshStandardMaterial({ map: checker, roughness: 0.8 }));
ground.rotation.x = -Math.PI / 2;
ground.receiveShadow = true;
scene.add(ground);

// Lettering with a mark in one corner: it reads correctly only when rows and UVs agree with three.js.
const label = canvasTexture(256, /** @type {Draw} */ (c, s) => {
    c.fillStyle = '#f4efe6';
    c.fillRect(0, 0, s, s);
    c.fillStyle = '#c0392b';
    c.fillRect(0, 0, s / 4, s / 4);
    c.fillStyle = '#1f2d3d';
    c.font = 'bold 72px sans-serif';
    c.textAlign = 'center';
    c.fillText('UP', s / 2, s / 2 + 24);
});
const sign = new THREE.Mesh(new THREE.BoxGeometry(1.6, 1.6, 1.6), new THREE.MeshBasicMaterial({ map: label }));
sign.position.set(-2.4, 0.8, 0);
sign.castShadow = true;
scene.add(sign);

// A canvas redrawn every frame: the counter must advance on screen.
const clockCanvas = document.createElement('canvas');
clockCanvas.width = clockCanvas.height = 128;
const clockTexture = new THREE.CanvasTexture(clockCanvas);
clockTexture.colorSpace = THREE.SRGBColorSpace;
const clockContext = context2d(clockCanvas);
function drawClock(/** @type {number} */ seconds) {
    const c = clockContext;
    c.fillStyle = '#20313f';
    c.fillRect(0, 0, 128, 128);
    c.fillStyle = '#7fd1ff';
    c.font = 'bold 44px monospace';
    c.textAlign = 'center';
    c.fillText(seconds.toFixed(1), 64, 80);
    clockTexture.needsUpdate = true;
}
drawClock(0);
const screen = new THREE.Mesh(new THREE.PlaneGeometry(1.4, 1.4), new THREE.MeshBasicMaterial({ map: clockTexture }));
screen.position.set(0, 2.9, -1.5);
scene.add(screen);

// Mirrored tiling of an arrow: neighbouring tiles point the other way.
const arrow = canvasTexture(64, /** @type {Draw} */ (c, s) => {
    c.fillStyle = '#efe3c2';
    c.fillRect(0, 0, s, s);
    c.fillStyle = '#8e44ad';
    c.beginPath();
    c.moveTo(s * 0.15, s * 0.5);
    c.lineTo(s * 0.85, s * 0.2);
    c.lineTo(s * 0.85, s * 0.8);
    c.fill();
});
arrow.wrapS = arrow.wrapT = THREE.MirroredRepeatWrapping;
arrow.repeat.set(4, 2);
const banner = new THREE.Mesh(new THREE.PlaneGeometry(3, 1.5), new THREE.MeshStandardMaterial({ map: arrow, side: THREE.DoubleSide }));
banner.position.set(2.6, 1.2, -1.2);
banner.rotation.y = -0.5;
scene.add(banner);

// A bumpy sphere from a generated normal map, with roughness and metalness from two maps.
const normalMap = canvasTexture(128, /** @type {Draw} */ (c, s) => {
    const image = c.createImageData(s, s);
    for (let y = 0; y < s; ++y) for (let x = 0; x < s; ++x) {
        const nx = Math.sin((x / s) * Math.PI * 16) * 0.5;
        const ny = Math.sin((y / s) * Math.PI * 16) * 0.5;
        const nz = Math.sqrt(Math.max(0, 1 - nx * nx - ny * ny));
        const i = (y * s + x) * 4;
        image.data.set([(nx * 0.5 + 0.5) * 255, (ny * 0.5 + 0.5) * 255, nz * 255, 255], i);
    }
    c.putImageData(image, 0, 0);
}, THREE.NoColorSpace);
const stripes = (/** @type {boolean} */ horizontal) => canvasTexture(64, /** @type {Draw} */ (c, s) => {
    for (let i = 0; i < 8; ++i) {
        c.fillStyle = i % 2 ? '#ffffff' : '#202020';
        if (horizontal) c.fillRect(0, (i * s) / 8, s, s / 8);
        else c.fillRect((i * s) / 8, 0, s / 8, s);
    }
}, THREE.NoColorSpace);
const ball = new THREE.Mesh(new THREE.SphereGeometry(0.9, 64, 32), new THREE.MeshStandardMaterial({
    color: 0xc8a060, normalMap, roughnessMap: stripes(true), metalnessMap: stripes(false),
}));
ball.position.set(0, 1.1, 1.2);
ball.castShadow = true;
scene.add(ball);

// A leaf cut out by an alpha map.
const leafAlpha = canvasTexture(128, /** @type {Draw} */ (c, s) => {
    c.fillStyle = '#000';
    c.fillRect(0, 0, s, s);
    c.fillStyle = '#fff';
    c.beginPath();
    c.ellipse(s / 2, s / 2, s * 0.45, s * 0.25, Math.PI / 4, 0, Math.PI * 2);
    c.fill();
}, THREE.NoColorSpace);
const leaf = new THREE.Mesh(new THREE.PlaneGeometry(1.6, 1.6),
    new THREE.MeshStandardMaterial({ color: 0x3fa34d, alphaMap: leafAlpha, alphaTest: 0.5, side: THREE.DoubleSide }));
leaf.position.set(-0.4, 1.4, 3);
leaf.castShadow = true;
scene.add(leaf);

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

const clock = new THREE.Clock();
renderer.setAnimationLoop(() => {
    const t = clock.getElapsedTime();
    drawClock(t);
    ball.rotation.y = t * 0.3;
    controls.update();
    renderer.render(scene, camera);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, camera };
