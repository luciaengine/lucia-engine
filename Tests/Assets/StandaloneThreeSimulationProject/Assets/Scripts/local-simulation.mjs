import * as THREE from 'three';

export function startGame({ scene, renderer, camera, entities, simulation }) {
    const cube = entities.get('cube');
    cube.material.color.set(0xf34a30);
    const walker = entities.get('walker');
    const sphereRadius = 0.45;
    const wall = new THREE.Box3().setFromObject(entities.get('wall'));
    const sphere = new THREE.Mesh(
        new THREE.SphereGeometry(sphereRadius, 28, 20),
        new THREE.MeshStandardMaterial({ color: 0x199de0 }),
    );
    sphere.position.y = 0.45;
    sphere.castShadow = true;
    walker.add(sphere);

    const button = document.createElement('button');
    button.type = 'button';
    button.textContent = 'Start simulation';
    button.style.cssText = 'position:fixed;left:1rem;bottom:1rem;padding:.65rem 1rem';
    const status = document.createElement('output');
    status.style.cssText = 'top:auto;bottom:1.55rem;left:10rem;color:#111;background:#fff;padding:.25rem';
    status.textContent = 'Local simulation ready';
    document.body.append(button, status);
    renderer.setAnimationLoop(null);

    button.addEventListener('click', () => {
        if (!simulation.setDestination('walker', [4, 0, -1.5])) {
            status.textContent = 'Could not find a path';
            return;
        }
        button.disabled = true;
        status.textContent = 'Simulation running';
        let crossingZ;
        let closestToWall = Infinity;
        renderer.setAnimationLoop(() => {
            const { x, z } = walker.position;
            const wallDistance = Math.hypot(
                x - THREE.MathUtils.clamp(x, wall.min.x, wall.max.x),
                z - THREE.MathUtils.clamp(z, wall.min.z, wall.max.z),
            );
            closestToWall = Math.min(closestToWall, wallDistance);
            if (wallDistance < sphereRadius)
                throw new Error('The sphere overlapped the wall');
            if (x >= 0) crossingZ ??= z;
            if (crossingZ !== undefined && Math.abs(cube.position.y - 0.5) < 0.03 &&
                Math.hypot(walker.position.x - 4, walker.position.z + 1.5) < 0.16 &&
                status.dataset.settled !== 'true') {
                status.dataset.cubeY = String(cube.position.y);
                status.dataset.spherePosition = walker.position.toArray().join(',');
                status.dataset.crossingZ = String(crossingZ);
                status.dataset.closestToWall = String(closestToWall);
                status.dataset.settled = 'true';
                status.textContent = 'Cube landed. Sphere arrived.';
            }
            renderer.render(scene, camera);
        });
    });
}
