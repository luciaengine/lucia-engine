import * as THREE from 'three';
import { connectLuciaSession } from 'lucia:session';

export function startGame({ scene, renderer, camera, entities }) {
    const cube = entities.get('cube');
    cube.material.color.set(0xf34a30);
    const sphere = new THREE.Mesh(
        new THREE.SphereGeometry(0.45, 28, 20),
        new THREE.MeshStandardMaterial({ color: 0x199de0 }),
    );
    sphere.castShadow = true;
    scene.add(sphere);

    const session = connectLuciaSession();
    session.bind('1', cube);
    session.bind('2', sphere);

    const button = document.createElement('button');
    button.type = 'button';
    button.textContent = 'Move sphere';
    button.style.cssText = 'position:fixed;left:1rem;bottom:1rem;padding:.65rem 1rem';
    button.disabled = true;
    button.addEventListener('click', () => session.sendCommand('2', 1));
    document.body.append(button);

    const status = document.createElement('output');
    status.style.cssText = 'top:auto;bottom:1.55rem;left:8.5rem;color:#111;background:#fff;padding:.25rem';
    status.textContent = 'Connecting to Lucia';
    document.body.append(status);

    const baseFov = camera.fov * THREE.MathUtils.DEG2RAD;
    let previous;
    let previousAspect;
    let connection = 'connecting';
    let jump = false;
    let detour = false;
    let settled = false;
    renderer.setAnimationLoop(time => {
        session.update(previous === undefined ? 0 : (time - previous) / 1000);
        previous = time;
        if (previousAspect !== camera.aspect) {
            previousAspect = camera.aspect;
            camera.fov = 2 * Math.atan(Math.tan(baseFov / 2) / Math.min(1, camera.aspect)) * THREE.MathUtils.RAD2DEG;
            camera.updateProjectionMatrix();
        }
        if (connection !== session.state) {
            connection = session.state;
            button.disabled = connection !== 'connected';
            status.dataset.peer = String(session.peerId);
            status.textContent = connection === 'connected' ? 'Connected to Lucia' : 'Session disconnected';
        }
        const cubePosition = session.getEntity('1')?.position;
        const spherePosition = session.getEntity('2')?.position;
        if (cubePosition && spherePosition) {
            jump ||= cubePosition[1] > 1.25;
            detour ||= Math.abs(spherePosition[2] - 1.5) > 0.75;
            if (!settled && jump && detour && Math.abs(cubePosition[1] - 0.5) < 0.02 && spherePosition[0] > 4.4) {
                settled = true;
                status.dataset.settled = 'true';
                status.textContent = 'Cube landed. Sphere arrived.';
            }
        }
        renderer.render(scene, camera);
    });
}
