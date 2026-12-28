import assert from 'node:assert/strict';
import test from 'node:test';
import * as THREE from 'three';
import {
    SdfBrushMode,
    SdfSceneBuilder,
    analyzeMeshTopology,
    applySculptBrush,
    createThreeBufferGeometry,
    estimateSdfNormal,
    evaluateSdfProgram,
    extractDualContourMesh,
    isSdfProgramValid,
    solveHermiteQef,
} from '../dist/src/three/sdf-sculpt.js';

const kEps = 1e-4;

function near(actual, expected, tol = kEps, message = '') {
    assert.ok(Math.abs(actual - expected) <= tol, `${message}: expected ${expected}, got ${actual}`);
}

test('primitives evaluate exact signed distances', () => {
    const roundedBox = new SdfSceneBuilder().roundedBox({ x: 1, y: 1, z: 1 }, 0.2, 3).build();
    assert.ok(isSdfProgramValid(roundedBox));
    near(evaluateSdfProgram(roundedBox, { x: 1, y: 0, z: 0 }).distance, 0, kEps, 'roundedBox face');
    near(evaluateSdfProgram(roundedBox, { x: 0, y: 0, z: 0 }).distance, -1, kEps, 'roundedBox center');
    near(evaluateSdfProgram(roundedBox, { x: 1, y: 1, z: 1 }).distance, 0.2 * Math.sqrt(3) - 0.2, kEps, 'roundedBox corner');

    const cyl = new SdfSceneBuilder().cylinder(1.5, 0.5, 0.0, 4).build();
    near(evaluateSdfProgram(cyl, { x: 0.5, y: 0, z: 0 }).distance, 0, kEps, 'cylinder side');
    near(evaluateSdfProgram(cyl, { x: 0, y: 1.5, z: 0 }).distance, 0, kEps, 'cylinder top');
    near(evaluateSdfProgram(cyl, { x: 0, y: 0, z: 0 }).distance, -0.5, kEps, 'cylinder center');
});

test('smooth and chamfer CSG booleans match expected blend geometry', () => {
    const chamferUnion = new SdfSceneBuilder()
        .beginChamferUnion(0.5)
        .beginTransform({ x: -0.5, y: 0, z: 0 }).box({ x: 0.5, y: 0.5, z: 0.5 }, 1).end()
        .beginTransform({ x: 0.5, y: 0, z: 0 }).box({ x: 0.5, y: 0.5, z: 0.5 }, 2).end()
        .end()
        .build();
    assert.ok(isSdfProgramValid(chamferUnion));
    near(evaluateSdfProgram(chamferUnion, { x: 0, y: 0, z: 0 }).distance, -0.5 * Math.SQRT1_2, 1e-3, 'chamfer interior');

    const smoothSub = new SdfSceneBuilder()
        .beginSmoothSubtract(0.3)
        .box({ x: 1, y: 1, z: 1 }, 1)
        .beginTransform({ x: 0, y: 0, z: 1 }).sphere(0.6, 2).end()
        .end()
        .build();
    const hardSub = new SdfSceneBuilder()
        .beginSubtract()
        .box({ x: 1, y: 1, z: 1 }, 1)
        .beginTransform({ x: 0, y: 0, z: 1 }).sphere(0.6, 2).end()
        .end()
        .build();
    assert.ok(
        evaluateSdfProgram(smoothSub, { x: 0, y: 0.6, z: 1.0 }).distance >
            evaluateSdfProgram(hardSub, { x: 0, y: 0.6, z: 1.0 }).distance,
        'smooth subtract rounds cavity lip outward',
    );

    const chamferIntersect = new SdfSceneBuilder()
        .beginChamferIntersect(0.4)
        .box({ x: 1, y: 1, z: 1 }, 1)
        .beginTransform({ x: 0.5, y: 0, z: 0 }).box({ x: 1, y: 1, z: 1 }, 2).end()
        .end()
        .build();
    const chamferEdge = evaluateSdfProgram(chamferIntersect, { x: 1.0, y: 0.0, z: 0.0 }).distance;
    near(chamferEdge, 0.0, 1e-3, 'chamfer intersect face');
});

test('domain modifiers Bend, Twist, GridRepeat, and PolarRepeat transform space accurately', () => {
    const bent = new SdfSceneBuilder()
        .beginBend(1.0)
        .box({ x: Math.PI / 2, y: 0.1, z: 0.2 }, 1)
        .end()
        .build();
    near(evaluateSdfProgram(bent, { x: Math.sin(0.5), y: 1 - Math.cos(0.5), z: 0 }).distance, -0.1, 1e-3, 'bent bar centerline');
    near(evaluateSdfProgram(bent, { x: 1, y: 1, z: 0 }).distance, 0, 1e-3, 'bent bar cap');

    const twisted = new SdfSceneBuilder()
        .beginTwist(Math.PI / 2)
        .box({ x: 1.0, y: 2.0, z: 0.2 }, 1)
        .end()
        .build();
    near(evaluateSdfProgram(twisted, { x: 0, y: 1, z: -1 }).distance, 0, 1e-3, 'twisted box rotated 90 deg at y=1');

    const grid = new SdfSceneBuilder()
        .beginGridRepeat({ x: 2, y: 0, z: 0 }, { x: 1, y: 0, z: 0 })
        .sphere(0.4, 1)
        .end()
        .build();
    near(evaluateSdfProgram(grid, { x: 2, y: 0, z: 0 }).distance, -0.4, kEps, 'grid repeat copy +1');
    near(evaluateSdfProgram(grid, { x: -2, y: 0, z: 0 }).distance, -0.4, kEps, 'grid repeat copy -1');
    near(evaluateSdfProgram(grid, { x: 4, y: 0, z: 0 }).distance, 1.6, kEps, 'grid repeat finite clamp');

    const polar = new SdfSceneBuilder()
        .beginPolarRepeat(4)
        .beginTransform({ x: 2, y: 0, z: 0 }).sphere(0.25, 1).end()
        .end()
        .build();
    for (const [px, pz] of [[2, 0], [0, 2], [-2, 0], [0, -2]]) {
        near(evaluateSdfProgram(polar, { x: px, y: 0, z: pz }).distance, -0.25, 1e-3, `polar sector (${px},${pz})`);
    }
});

test('2D-to-3D Extrude, Revolve, and Sweep generators match analytic geometry', () => {
    const square = [
        { x: -1, y: -1 },
        { x: 1, y: -1 },
        { x: 1, y: 1 },
        { x: -1, y: 1 },
    ];
    const extruded = new SdfSceneBuilder().extrude(square, 2, 0, 5).build();
    assert.ok(isSdfProgramValid(extruded));
    near(evaluateSdfProgram(extruded, { x: 0, y: 0, z: 0 }).distance, -1, kEps, 'extrude interior');
    near(evaluateSdfProgram(extruded, { x: 0, y: 0, z: 2 }).distance, 0, kEps, 'extrude cap');
    near(evaluateSdfProgram(extruded, { x: 2, y: 0, z: 3 }).distance, Math.SQRT2, kEps, 'extrude corner');

    const revolved = new SdfSceneBuilder()
        .revolve([
            { x: 0, y: -1 },
            { x: 1, y: -1 },
            { x: 1, y: 1 },
            { x: 0, y: 1 },
        ], 0, 0, 6)
        .build();
    near(evaluateSdfProgram(revolved, { x: 1, y: 0, z: 0 }).distance, 0, kEps, 'revolve cylinder wall');
    near(evaluateSdfProgram(revolved, { x: 0.5, y: 0.5, z: 0 }).distance, -0.5, kEps, 'revolve cylinder core');

    const swept = new SdfSceneBuilder()
        .sweep([{ x: -1, y: 0, z: 0 }, { x: 1, y: 0, z: 0 }, { x: 1, y: 1, z: 0 }], 0.25, false, 7)
        .build();
    near(evaluateSdfProgram(swept, { x: 0, y: 0, z: 0 }).distance, -0.25, kEps, 'sweep segment 1');
    near(evaluateSdfProgram(swept, { x: 1, y: 0.5, z: 0.25 }).distance, 0, kEps, 'sweep segment 2 surface');
});

test('sculpt brushes compose flatly without exceeding eval depth', () => {
    let scene = new SdfSceneBuilder().sphere(0.6, 1).build();
    for (let step = 0; step < 40; ++step) {
        scene = applySculptBrush(scene, {
            mode: SdfBrushMode.SmoothAdd,
            center: { x: 0.05 * step, y: 0, z: 0 },
            radius: 0.25,
            blendRadius: 0.1,
            materialId: 2,
        });
    }
    assert.ok(isSdfProgramValid(scene));
    assert.ok(evaluateSdfProgram(scene, { x: 1.95, y: 0, z: 0 }).distance < 0, '40th sculpt stroke is active');

    const carved = applySculptBrush(scene, {
        mode: SdfBrushMode.Subtract,
        center: { x: 0, y: 0, z: 0 },
        radius: 0.4,
        materialId: 3,
    });
    assert.ok(evaluateSdfProgram(carved, { x: 0, y: 0, z: 0 }).distance > 0.3, 'subtract brush carves interior');
});

test('QEF solver recovers exact sharp corner and clamps runaway intersections', () => {
    const cornerSamples = [
        { position: { x: 0.5, y: 0.2, z: 0.3 }, normal: { x: 1, y: 0, z: 0 } },
        { position: { x: 0.1, y: 0.5, z: 0.2 }, normal: { x: 0, y: 1, z: 0 } },
        { position: { x: 0.2, y: 0.1, z: 0.5 }, normal: { x: 0, y: 0, z: 1 } },
    ];
    const solved = solveHermiteQef(cornerSamples, { x: 0, y: 0, z: 0 }, { x: 1, y: 1, z: 1 }, 0.0, true);
    near(solved.position.x, 0.5, 1e-4, 'corner X');
    near(solved.position.y, 0.5, 1e-4, 'corner Y');
    near(solved.position.z, 0.5, 1e-4, 'corner Z');
    assert.equal(solved.clamped, false);

    const farSamples = [
        { position: { x: 5, y: 0, z: 0 }, normal: { x: 1, y: 0, z: 0 } },
        { position: { x: 0, y: 5, z: 0 }, normal: { x: 0, y: 1, z: 0 } },
        { position: { x: 0, y: 0, z: 5 }, normal: { x: 0, y: 0, z: 1 } },
    ];
    const clamped = solveHermiteQef(farSamples, { x: 0, y: 0, z: 0 }, { x: 1, y: 1, z: 1 }, 0.01, true);
    assert.equal(clamped.clamped, true);
    assert.ok(clamped.position.x <= 1 && clamped.position.y <= 1 && clamped.position.z <= 1);
});

test('dual contouring extracts watertight sharp box mesh and builds Three BufferGeometry', () => {
    const boxProgram = new SdfSceneBuilder().box({ x: 0.9, y: 0.9, z: 0.9 }, 2).build();
    const mesh = extractDualContourMesh(boxProgram, {
        boundsMin: { x: -1.6, y: -1.6, z: -1.6 },
        boundsMax: { x: 1.6, y: 1.6, z: 1.6 },
        resolution: 12,
        qefRegularization: 0.01,
        clampToCellBounds: true,
        rootFindIterations: 6,
    });
    assert.ok(mesh.positions.length > 0);
    assert.ok(mesh.indices.length > 0);
    const topology = analyzeMeshTopology(mesh);
    assert.equal(topology.isWatertight, true, JSON.stringify(topology));
    assert.equal(topology.degenerateTriangles, 0);

    // At least one vertex should sit right at a sharp box corner near (0.9, 0.9, 0.9).
    let bestCornerDist = Number.POSITIVE_INFINITY;
    for (let i = 0; i < mesh.positions.length; i += 3) {
        const d = Math.hypot(
            Math.abs(mesh.positions[i]) - 0.9,
            Math.abs(mesh.positions[i + 1]) - 0.9,
            Math.abs(mesh.positions[i + 2]) - 0.9,
        );
        if (d < bestCornerDist) bestCornerDist = d;
    }
    assert.ok(bestCornerDist < 0.03, `sharp corner error too large: ${bestCornerDist}`);

    const normal = estimateSdfNormal(boxProgram, { x: 0.9, y: 0, z: 0 });
    near(normal.x, 1, 1e-3, 'box face normal');

    const geometry = createThreeBufferGeometry(mesh, THREE);
    assert.ok(geometry.getAttribute('position'));
    assert.ok(geometry.getAttribute('normal'));
    assert.ok(geometry.getAttribute('uv'));
    assert.ok(geometry.getIndex());
    assert.ok(geometry.boundingBox);
});
