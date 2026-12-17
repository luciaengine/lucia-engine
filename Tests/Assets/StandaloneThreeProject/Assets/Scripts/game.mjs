import * as THREE from 'three';
import { sphereColor } from './palette.mjs';

export function startGame({ scene, renderer, camera, host }) {
    scene.background = new THREE.Color(0x15243a);
    const sphere = new THREE.Mesh(
        new THREE.SphereGeometry(0.94, 40, 28),
        new THREE.MeshStandardMaterial({ color: sphereColor, roughness: 0.42 }));
    sphere.name = 'Three.js Coral Sphere';
    sphere.castShadow = true;
    sphere.receiveShadow = true;
    host.add(sphere);

    renderer.setAnimationLoop(time => {
        sphere.position.set(0.2 + Math.sin(time / 1600) * 0.22, 1.04, -1.25);
        renderer.render(scene, camera);
    });
}
