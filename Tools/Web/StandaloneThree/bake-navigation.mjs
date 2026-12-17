import { pathToFileURL } from 'node:url';
import { setAuthoredTransform } from './scene-values.mjs';

function worldObjects(THREE, rows) {
    const scene = new THREE.Scene();
    const objects = new Map(rows.map(row => {
        const object = new THREE.Group();
        setAuthoredTransform(object, row);
        return [row.id, object];
    }));
    for (const row of rows) {
        const parent = row.parent === null ? scene : objects.get(row.parent);
        if (!parent) throw new Error('Missing navigation source parent for ' + row.id);
        parent.add(objects.get(row.id));
    }
    scene.updateMatrixWorld(true);
    return objects;
}

function admitsMesh(row, byId) {
    let authoredPolicy = false;
    let depth = 0;
    for (let ancestor = row; ancestor; ancestor = byId.get(ancestor.parent)) {
        if (++depth > byId.size) throw new Error('Cyclic navigation source hierarchy at ' + row.id);
        const policy = authoredPolicy ? undefined : ancestor.navigationPolicy;
        if (policy === 2) return false;
        if (policy === 1) return true;
        authoredPolicy ||= policy !== undefined;
        if (ancestor.movesOnItsOwn) return false;
    }
    return true;
}

function appendGeometry(geometry, matrix, collection, point) {
    const { positions, indices, min, max } = collection;
    try {
        const base = positions.length / 3;
        const source = geometry.getAttribute('position');
        for (let index = 0; index < source.count; ++index) {
            point.fromBufferAttribute(source, index).applyMatrix4(matrix);
            positions.push(point.x, point.y, point.z);
            min.min(point);
            max.max(point);
        }
        const winding = matrix.determinant() < 0;
        const index = geometry.getIndex();
        for (let i = 0; i < index.count; i += 3) {
            indices.push(base + index.getX(i), base + index.getX(i + (winding ? 2 : 1)),
                base + index.getX(i + (winding ? 1 : 2)));
        }
    } finally {
        geometry.dispose();
    }
}

function collectGeometry(THREE, rows) {
    const byId = new Map(rows.map(row => [row.id, row]));
    const objects = worldObjects(THREE, rows);
    const geometry = {
        positions: [], indices: [], objects,
        min: new THREE.Vector3(Infinity, Infinity, Infinity),
        max: new THREE.Vector3(-Infinity, -Infinity, -Infinity),
    };
    const point = new THREE.Vector3();
    const matrix = new THREE.Matrix4();
    const unitScale = new THREE.Vector3(1, 1, 1);
    for (const row of rows) {
        const object = objects.get(row.id);
        if (row.body && !row.body.moving) {
            const collider = row.body.halfExtents
                ? new THREE.BoxGeometry(...row.body.halfExtents.map(half => half * 2))
                : new THREE.SphereGeometry(row.body.radius, 16, 12);
            // The body collider dimensions already include the authored root scale.
            matrix.compose(object.position, object.quaternion, unitScale);
            appendGeometry(collider, matrix, geometry, point);
        }
        if (row.mesh && admitsMesh(row, byId)) {
            const mesh = row.mesh.primitive === 'Cube'
                ? new THREE.BoxGeometry()
                : new THREE.SphereGeometry(0.5, 16, 12);
            appendGeometry(mesh, object.matrixWorld, geometry, point);
        }
    }
    return geometry;
}

export async function bakeNavigation(scene, require) {
    const { navigation } = scene.simulation;
    const [core, generators] = await Promise.all(['@recast-navigation/core', '@recast-navigation/generators']
        .map(name => import(pathToFileURL(require.resolve(name)).href)));
    const geometry = collectGeometry(require('three'), scene.entities);
    if (!geometry.indices.length) throw new Error('NavigationSurface has no static box or sphere geometry');
    const { cellSize, agentHeight, agentRadius, stepHeight, maxSlope } = navigation;
    const heightCell = cellSize / 2;
    const span = geometry.max.clone().sub(geometry.min);
    if (!Number.isFinite(span.lengthSq()) || Math.ceil(span.x / cellSize) * Math.ceil(span.z / cellSize) > 1024 * 1024 ||
        span.y / heightCell > 8192 || geometry.indices.length > 300000)
        throw new Error('NavigationSurface exceeds the browser export bake limits');

    await core.init();
    // Pad the top so a flat floor at the highest input point still has headroom in the heightfield.
    const bottom = geometry.min.toArray();
    const top = geometry.max.toArray();
    top[1] += agentHeight + heightCell;
    const result = generators.generateSoloNavMesh(geometry.positions, geometry.indices, {
        bounds: [bottom, top],
        cs: cellSize,
        ch: heightCell,
        walkableHeight: Math.max(3, Math.ceil(agentHeight / heightCell)),
        walkableClimb: Math.floor(stepHeight / heightCell),
        walkableRadius: Math.ceil(agentRadius / cellSize),
        walkableSlopeAngle: maxSlope,
    });
    if (!result.success) throw new Error('NavigationSurface bake failed: ' + result.error);
    const mesh = result.navMesh;
    const query = new core.NavMeshQuery(mesh);
    try {
        for (const row of scene.entities.filter(entity => entity.agent)) {
            const point = geometry.objects.get(row.id).position;
            const { radius, height } = row.agent;
            const nearest = query.findClosestPoint(point, { halfExtents: { x: radius, y: height, z: radius } });
            if (!nearest.success || !nearest.polyRef)
                throw new Error('NavigationAgent ' + row.id + ' starts outside the baked surface');
        }
        navigation.data = Buffer.from(core.exportNavMesh(mesh)).toString('base64');
    } finally {
        query.destroy();
        mesh.destroy();
    }
}
