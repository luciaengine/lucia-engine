// A slice of the Open Water film on the engine: the ocean's wave modes with a camera and a
// sailboat sampling them, the sailboat's own render pass reflected in the water, breaching and
// diving whales, a reef channel with a shark pass and a school of fish, a sunken galleon, and
// the refracting drop of the finale — at the challenge's timestamps. Only the renderer line
// differs from a WebGLRenderer page.
//   ?at=<seconds>&paused holds one moment; a direct jump matches playback at that time.
//   ?view=split shows the boat's render pass beside the main view.
// License: procedural geometry and textures; no external content.
// Needs: WebGPU; @lucia/web and three (the package's development dependency) served as the
// import map says.
import * as THREE from 'three';
import { LuciaRenderer } from '@lucia/web';
import { buildFilm } from './film.js';

const renderer = new LuciaRenderer();
renderer.setSize(window.innerWidth, window.innerHeight);
renderer.shadowMap.enabled = true;
document.body.appendChild(renderer.domElement);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(50, window.innerWidth / window.innerHeight, 0.1, 4000);
const film = buildFilm(scene, renderer, camera);

window.addEventListener('resize', () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
});

let booted = false;
renderer.setAnimationLoop((time) => {
    film.tick(time / 1000);
    if (!booted) {
        booted = true;
        /** @type {HTMLElement | null} */
        const status = document.querySelector('output[name="status"]');
        if (status) status.hidden = true;
    }
});

/** @type {any} */ (globalThis).demo = { renderer, scene, camera, ...film.demo };
