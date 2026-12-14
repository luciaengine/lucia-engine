// One engine camera entity per three.js camera. The first camera a page renders with takes the
// scene's own camera entity; each other camera gets an entity of its own, which goes when no frame
// has drawn it for kRetireFrames frames. A write sends only what changed since the camera's last one.

import { Camera, Transform } from '../components.js';
import type { EntityImpl } from '../entity.js';
import type { SceneImpl } from '../scene.js';
import { engineCameraTransformOf } from './convert.js';
import type { ThreeCamera } from './three-types.js';

/** A camera entity that no frame draws for this many frames goes, as an engine view does (HostViews::kRetireFrames). */
export const kRetireFrames = 60;

interface CameraEntry {
    entity: EntityImpl;
    /** The world matrix last written; NaN until the first write. */
    matrix: Float64Array;
    /** The projection, clip planes and exposure last written, as a key. */
    key: string;
    /** The frame that last drew the camera. */
    frame: number;
}

function sameMatrix(a: Float64Array, b: ArrayLike<number>): boolean {
    for (let i = 0; i < 16; ++i) if (a[i] !== b[i]) return false;
    return true;
}

/**
 * The world matrix of an orthographic camera moved to the center of its frustum. An engine
 * orthographic view is centered on its camera, and moving an orthographic camera in its view
 * plane moves its frustum the same distance, so the view is the same.
 */
function centeredFrustumMatrix(camera: ThreeCamera): Float64Array {
    const world = camera.matrixWorld.elements;
    const x = (camera.left! + camera.right!) / (2 * camera.zoom);
    const y = (camera.top! + camera.bottom!) / (2 * camera.zoom);
    const out = Float64Array.from(Array.from(world));
    for (let row = 0; row < 3; ++row) out[12 + row] = world[12 + row] + world[row] * x + world[4 + row] * y;
    return out;
}

export class CameraCache {
    private readonly m_Scene: SceneImpl;
    private readonly m_Entries = new Map<ThreeCamera, CameraEntry>();
    /** The three.js camera that holds the scene's own camera entity; null until the first write. */
    private m_SceneCamera: ThreeCamera | null = null;

    constructor(scene: SceneImpl) {
        this.m_Scene = scene;
    }

    /** Writes `camera` to its engine entity, drawn in frame `frame`, and returns the entity. The caller
     *  has synced the scene, so `camera.matrixWorld` is current. */
    write(camera: ThreeCamera, exposure: number, frame: number): EntityImpl {
        const entry = this.entry(camera);
        entry.frame = frame;
        const cameraMatrix = camera.isOrthographicCamera ? centeredFrustumMatrix(camera) : camera.matrixWorld.elements;
        if (!sameMatrix(entry.matrix, cameraMatrix)) {
            entry.matrix.set(Array.from(cameraMatrix));
            const { position, basis } = engineCameraTransformOf(cameraMatrix);
            entry.entity.set(Transform, { position, basis: basis as never });
        }
        const projection = camera.isOrthographicCamera
            ? { perspective: false, orthographicSize: (camera.top! - camera.bottom!) / camera.zoom }
            : { perspective: true, fovY: camera.fov };
        const key = JSON.stringify([projection, camera.near, camera.far, exposure]);
        if (key !== entry.key) {
            entry.key = key;
            entry.entity.set(Camera, { ...projection, nearZ: camera.near, farZ: camera.far, exposureControl: 'Fixed', exposure });
        }
        return entry.entity;
    }

    /** Destroys the entities of the cameras, other than the scene's own, that no frame drew for kRetireFrames frames. */
    retire(frame: number): void {
        for (const [camera, entry] of this.m_Entries) {
            if (camera === this.m_SceneCamera || frame - entry.frame < kRetireFrames) continue;
            entry.entity.destroy();
            this.m_Entries.delete(camera);
        }
    }

    /** Forgets every camera without destroying its entity: the engine is gone. */
    abandon(): void {
        this.m_Entries.clear();
        this.m_SceneCamera = null;
    }

    private entry(camera: ThreeCamera): CameraEntry {
        let entry = this.m_Entries.get(camera);
        if (entry) return entry;
        this.m_SceneCamera ??= camera;
        const entity = camera === this.m_SceneCamera ? this.m_Scene.camera : this.m_Scene.create('three.js camera');
        entry = { entity, matrix: new Float64Array(16).fill(Number.NaN), key: '', frame: 0 };
        this.m_Entries.set(camera, entry);
        return entry;
    }
}
