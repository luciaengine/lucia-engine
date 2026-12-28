// A plain three.js application that draws into a render target and into two viewports, drawn by
// the engine. Only the renderer line differs from a WebGLRenderer page.
//   ?view=target (the default): a camera above the scene renders it into a WebGLRenderTarget, and
//   a screen beside the knot shows that target as its map. The screen is outside the top camera's
//   view, so the target never samples itself.
//   ?view=split: the left half of the canvas shows the scene from the front, the right half from
//   above, with setViewport, setScissor and setScissorTest.
// Add ?t=<seconds> to hold the scene at one time.
// Needs: WebGPU; @lucia/web and three (the package's development dependency) served as the import map says.
import * as THREE from 'three';
import { LuciaRenderer } from '@lucia/web';

const params = new URLSearchParams(window.location.search);
const split = params.get('view') === 'split';
const heldTime = params.get('t');

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
document.body.appendChild(renderer.domElement);

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x202830);
scene.add(new THREE.HemisphereLight(0xe0ecff, 0x303028, 1.2));
const sun = new THREE.DirectionalLight(0xfff0d8, 2.5);
sun.position.set(5, 10, 4);
scene.add(sun);

const floor = new THREE.Mesh(new THREE.PlaneGeometry(14, 14), new THREE.MeshStandardMaterial({ color: 0x6a7060 }));
floor.rotation.x = -Math.PI / 2;
scene.add(floor);
const knot = new THREE.Mesh(new THREE.TorusKnotGeometry(0.8, 0.28, 160, 24),
    new THREE.MeshStandardMaterial({ color: 0xe05030, roughness: 0.35, metalness: 0.1 }));
knot.position.y = 1.4;
scene.add(knot);
const marker = new THREE.Mesh(new THREE.BoxGeometry(0.5, 0.5, 0.5), new THREE.MeshStandardMaterial({ color: 0x3070e0 }));
marker.position.set(-1.2, 0.25, 0.8);
scene.add(marker);

const aspect = window.innerWidth / window.innerHeight;
const front = new THREE.PerspectiveCamera(50, split ? aspect / 2 : aspect, 0.1, 100);
front.position.set(0, 3, 8);
front.lookAt(1.2, 1.2, 0);
const top = new THREE.PerspectiveCamera(40, split ? aspect / 2 : 1, 0.1, 100);
top.position.set(0, 7, 0.01);
top.lookAt(0, 0, 0);

// The screen: a target the top camera renders, shown on a plane beside the knot.
const target = new THREE.WebGLRenderTarget(512, 512);
const screen = new THREE.Mesh(new THREE.PlaneGeometry(2.4, 2.4), new THREE.MeshBasicMaterial({ map: target.texture }));
screen.position.set(3.6, 1.6, 0);
screen.rotation.y = -0.5;
screen.visible = !split;
scene.add(screen);

window.addEventListener('resize', () => {
    const next = window.innerWidth / window.innerHeight;
    front.aspect = split ? next / 2 : next;
    front.updateProjectionMatrix();
    if (split) {
        top.aspect = next / 2;
        top.updateProjectionMatrix();
    }
    renderer.setSize(window.innerWidth, window.innerHeight);
});

const clock = new THREE.Clock();
renderer.setAnimationLoop(() => {
    const time = heldTime === null ? clock.getElapsedTime() : Number(heldTime);
    knot.rotation.set(time * 0.4, time * 0.6, 0);
    if (split) {
        const width = window.innerWidth / 2;
        const height = window.innerHeight;
        renderer.setScissorTest(true);
        renderer.setViewport(0, 0, width, height);
        renderer.setScissor(0, 0, width, height);
        renderer.render(scene, front);
        renderer.setViewport(width, 0, width, height);
        renderer.setScissor(width, 0, width, height);
        renderer.render(scene, top);
        renderer.setScissorTest(false);
        return;
    }
    renderer.setRenderTarget(target);
    renderer.render(scene, top);
    renderer.setRenderTarget(null);
    renderer.render(scene, front);
});
/** @type {any} */ (globalThis).demo = { renderer, scene, front, top, target };
