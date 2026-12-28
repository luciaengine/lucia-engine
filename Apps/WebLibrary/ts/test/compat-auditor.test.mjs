import assert from 'node:assert/strict';
import test from 'node:test';
import * as THREE from 'three';
import { CompatAuditor } from '../dist/src/three/compat-auditor.js';
import { LuciaRenderer } from '../dist/src/three/lucia-renderer.js';
import { startEngine } from '../dist/test/harness.js';

async function startRenderer(options = {}) {
    const started = await startEngine();
    const renderer = new LuciaRenderer({ engine: started.engine, ...options });
    return { ...started, renderer };
}

test('compat auditing is disabled by default and returns null', async () => {
    const { renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(60, 1, 0.1, 100);
    renderer.render(scene, camera);
    assert.equal(renderer.getCompatReport(), null);
});

test('clean scene emits zero findings and records draw-path histogram', async () => {
    const { renderer } = await startRenderer({ audit: true });
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(60, 1, 0.1, 100);

    const mesh = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial({ color: 0x336699 }));
    mesh.name = 'Crate';
    scene.add(mesh);

    const inst = new THREE.InstancedMesh(new THREE.BoxGeometry(0.5, 0.5, 0.5), new THREE.MeshStandardMaterial(), 4);
    inst.name = 'Pebbles';
    scene.add(inst);

    const points = new THREE.Points(new THREE.BufferGeometry().setAttribute('position', new THREE.Float32BufferAttribute([0, 0, 0], 3)), new THREE.PointsMaterial());
    points.name = 'Sparks';
    scene.add(points);

    const line = new THREE.Line(new THREE.BufferGeometry().setAttribute('position', new THREE.Float32BufferAttribute([0, 0, 0, 1, 0, 0], 3)), new THREE.LineBasicMaterial());
    line.name = 'Guide';
    scene.add(line);

    const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ color: 0xffffff }));
    sprite.name = 'Marker';
    scene.add(sprite);

    renderer.render(scene, camera);
    const report = renderer.getCompatReport();
    assert.ok(report);
    assert.equal(report.schemaVersion, 1);
    assert.equal(report.framesAnalyzed, 1);
    assert.equal(report.totalObjects, 5);
    assert.equal(report.drawPaths.mesh, 1);
    assert.equal(report.drawPaths.instanced, 1);
    assert.equal(report.drawPaths.points, 1);
    assert.equal(report.drawPaths.line, 1);
    assert.equal(report.drawPaths.sprite, 1);
    assert.deepEqual(report.counts, { info: 0, warning: 0, error: 0 });
});

test('auditor flags ShaderMaterial fallback, unmapped uniform, and unsupported physical map', async () => {
    const { renderer } = await startRenderer({ audit: true });
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(60, 1, 0.1, 100);

    const customTex = new THREE.DataTexture(new Uint8Array([255, 0, 0, 255]), 1, 1);
    const shaderMat = new THREE.ShaderMaterial({
        uniforms: { uNoiseMap: { value: customTex } },
    });
    const customMesh = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), shaderMat);
    customMesh.name = 'CustomSurface';
    scene.add(customMesh);

    const physMat = new THREE.MeshPhysicalMaterial({ clearcoat: 1, clearcoatMap: customTex });
    const physMesh = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), physMat);
    physMesh.name = 'CoatPanel';
    scene.add(physMesh);

    renderer.render(scene, camera);
    const report = renderer.getCompatReport();
    assert.ok(report);
    const codes = new Set(report.findings.map((f) => f.code));
    assert.ok(codes.has('LUCIA-THREE-MAT-FALLBACK'));
    assert.ok(codes.has('LUCIA-THREE-MAT-UNMAPPED-UNIFORM'));
    assert.ok(codes.has('LUCIA-THREE-MAT-UNSUPPORTED-PART'));
    for (const finding of report.findings) {
        assert.ok(finding.fix.length > 0, `${finding.code} must include fix guidance`);
    }
});

test('auditor flags NaN transform, zero-scale transform, and empty geometry', async () => {
    const { renderer } = await startRenderer({ audit: true });
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(60, 1, 0.1, 100);

    const zeroScale = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial());
    zeroScale.name = 'FlatCard';
    zeroScale.scale.set(1, 0, 1);
    scene.add(zeroScale);

    const emptyGeom = new THREE.Mesh(new THREE.BufferGeometry(), new THREE.MeshStandardMaterial());
    emptyGeom.name = 'EmptyMesh';
    scene.add(emptyGeom);

    const nanMesh = new THREE.Mesh(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial());
    nanMesh.name = 'BrokenTransform';
    nanMesh.position.set(Number.NaN, 0, 0);
    scene.add(nanMesh);

    renderer.render(scene, camera);
    const report = renderer.getCompatReport();
    assert.ok(report);
    const codes = new Map(report.findings.map((f) => [f.code, f]));
    assert.equal(codes.get('LUCIA-THREE-OBJECT-NAN-TRANSFORM')?.severity, 'error');
    assert.equal(codes.get('LUCIA-THREE-OBJECT-ZERO-SCALE')?.severity, 'warning');
    assert.equal(codes.get('LUCIA-THREE-GEOM-EMPTY')?.severity, 'warning');
});

test('auditor flags multi-scene renders and autoClear=false overlays', async () => {
    const { renderer } = await startRenderer({ audit: true });
    const sceneA = new THREE.Scene();
    sceneA.name = 'Main';
    const sceneB = new THREE.Scene();
    sceneB.name = 'Second';
    const camera = new THREE.PerspectiveCamera(60, 1, 0.1, 100);

    renderer.setRenderTarget(new THREE.WebGLRenderTarget(64, 64));
    renderer.render(sceneA, camera);
    renderer.autoClear = false;
    renderer.render(sceneA, camera);
    renderer.render(sceneB, camera);

    const report = renderer.getCompatReport();
    assert.ok(report);
    const codes = new Set(report.findings.map((f) => f.code));
    assert.ok(codes.has('LUCIA-THREE-SCENE-AUTOCLEAR-OVERLAY'));
    assert.ok(codes.has('LUCIA-THREE-SCENE-MULTI-RENDER'));
});

test('CompatAuditor tracks multi-frame persistence and drift', () => {
    const auditor = new CompatAuditor();
    const findingA = {
        code: 'LUCIA-TEST-A',
        stage: 'test',
        severity: 'warning',
        objectName: 'Obj',
        materialType: 'Mat',
        message: 'A',
        fix: 'Fix A',
    };
    const findingB = { ...findingA, code: 'LUCIA-TEST-B', message: 'B', fix: 'Fix B' };

    auditor.beginFrame(0);
    auditor.recordObject('Obj', 'mesh', ['Mat']);
    auditor.recordFinding(findingA);
    auditor.endFrame();

    auditor.beginFrame(1);
    auditor.recordObject('Obj', 'mesh', ['Mat']);
    auditor.recordFinding(findingA);
    auditor.recordFinding(findingB);
    auditor.endFrame();

    auditor.beginFrame(2);
    auditor.recordObject('Obj', 'mesh', ['Mat']);
    auditor.recordFinding(findingB);
    auditor.endFrame();

    const report = auditor.report();
    assert.equal(report.framesAnalyzed, 3);
    assert.deepEqual(report.drift, [
        { frame: 0, addedFindings: 1, resolvedFindings: 0, objectCount: 1 },
        { frame: 1, addedFindings: 1, resolvedFindings: 0, objectCount: 1 },
        { frame: 2, addedFindings: 0, resolvedFindings: 1, objectCount: 1 },
    ]);
    const byCode = new Map(report.findings.map((f) => [f.code, f]));
    assert.equal(byCode.get('LUCIA-TEST-A').firstFrame, 0);
    assert.equal(byCode.get('LUCIA-TEST-A').lastFrame, 1);
    assert.equal(byCode.get('LUCIA-TEST-A').occurrences, 2);
    assert.equal(byCode.get('LUCIA-TEST-B').firstFrame, 1);
    assert.equal(byCode.get('LUCIA-TEST-B').lastFrame, 2);
    assert.equal(byCode.get('LUCIA-TEST-B').occurrences, 2);
});
