import * as THREE from 'three';
import { connectLuciaSession } from 'lucia:session';

const cubeId = '1';
const sphereId = '2';
const sphereRadius = 0.45;
const cubeStartHeight = 3;
const cubeFloorHeight = 0.5;
const sphereStartX = -4.5;
const sphereGoal = new THREE.Vector3(4.5, 0.45, -1.5);
const arrivalTolerance = 0.04;

export function startGame({ scene, renderer, camera, entities }) {
    const cube = entities.get('cube');
    cube.material.color.set(0xf34a30);
    const sphere = entities.get('sphere');
    sphere.material.color.set(0x199de0);
    const wall = new THREE.Box3().setFromObject(entities.get('wall'));
    const wallCenterX = (wall.min.x + wall.max.x) / 2;

    const session = connectLuciaSession();
    session.bind(cubeId, cube);
    session.bind(sphereId, sphere);
    window.addEventListener('pagehide', event => {
        if (!event.persisted) session.close();
    });

    const button = document.createElement('button');
    button.type = 'button';
    button.textContent = 'Start shared simulation';
    button.style.cssText = 'position:fixed;left:1rem;bottom:1rem;padding:.65rem 1rem';
    button.disabled = true;

    const status = document.createElement('output');
    status.style.cssText = 'top:auto;bottom:1.55rem;left:14rem;color:#111;background:#fff;padding:.25rem';
    status.textContent = 'Connecting to Lucia';
    document.body.append(button, status);

    button.addEventListener('click', () => session.sendCommand(sphereId, 1));

    const baseFov = camera.fov * THREE.MathUtils.DEG2RAD;
    let previous;
    let previousAspect;
    let sawInitialPoses = false;
    let sawFall = false;
    let crossingZ;
    let closestToWall = Infinity;
    let settled = false;
    renderer.setAnimationLoop(time => {
        session.update(previous === undefined ? 0 : (time - previous) / 1000);
        previous = time;
        if (previousAspect !== camera.aspect) {
            previousAspect = camera.aspect;
            camera.fov = 2 * Math.atan(Math.tan(baseFov / 2) / Math.min(1, camera.aspect)) * THREE.MathUtils.RAD2DEG;
            camera.updateProjectionMatrix();
        }

        const cubePosition = session.getEntity(cubeId)?.position;
        const spherePosition = session.getEntity(sphereId)?.position;
        if (session.state === 'disconnected') {
            button.disabled = true;
            status.textContent = 'Session disconnected';
        } else if (cubePosition && spherePosition) {
            const atStart = Math.abs(cubePosition[1] - cubeStartHeight) < 0.02 &&
                Math.abs(spherePosition[0] - sphereStartX) < 0.02;
            sawInitialPoses ||= atStart;
            button.disabled = !atStart;
            status.dataset.peer = String(session.peerId);
            if (!settled) {
                status.textContent = atStart ? 'Connected to Lucia' : 'Server simulation running';
                sawFall ||= sawInitialPoses && cube.position.y > 1 && cube.position.y < 2;
                if (sawInitialPoses && sphere.position.x >= wallCenterX) crossingZ ??= sphere.position.z;
                const wallDistance = Math.hypot(
                    sphere.position.x - THREE.MathUtils.clamp(sphere.position.x, wall.min.x, wall.max.x),
                    sphere.position.z - THREE.MathUtils.clamp(sphere.position.z, wall.min.z, wall.max.z),
                );
                closestToWall = Math.min(closestToWall, wallDistance);

                if (Math.abs(cube.position.y - cubeFloorHeight) < arrivalTolerance &&
                    sphere.position.distanceTo(sphereGoal) < arrivalTolerance) {
                    settled = true;
                    status.dataset.settled = 'true';
                    status.dataset.cubeY = String(cubePosition[1]);
                    status.dataset.spherePosition = spherePosition.join(',');
                    status.dataset.renderedSpherePosition = sphere.position.toArray().join(',');
                    status.dataset.sawFall = String(sawFall);
                    if (crossingZ !== undefined) status.dataset.crossingZ = String(crossingZ);
                    status.dataset.closestToWall = String(closestToWall);
                    status.textContent = 'Cube landed. Sphere arrived.';
                }
            }
        }
        renderer.render(scene, camera);
    });
}
