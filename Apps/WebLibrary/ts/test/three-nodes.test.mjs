// The TSL node-material core over the real three/webgpu: the engine GLSL that LuciaNodeBuilder
// writes for the surface contract, the slot mapping, the uniform lanes and the refusals.

import assert from 'node:assert/strict';
import test from 'node:test';
import { buildNodeMaterial } from '../dist/src/three/nodes/lucia-node-builder.js';
import { NodeUniformLanes } from '../dist/src/three/nodes/node-uniform-lanes.js';

// three/webgpu reads `self.GPUShaderStage` when it loads; node has no `self`.
globalThis.self ??= globalThis;
const THREE = await import('three/webgpu');

function build(material, geometry = new THREE.BoxGeometry()) {
    return buildNodeMaterial(THREE, new THREE.Mesh(geometry, material));
}

function program(material, geometry) {
    const result = build(material, geometry);
    assert.deepEqual(result.diagnostics, [], 'no diagnostics');
    return result.program;
}

function refusedFeatures(material) {
    const result = build(material);
    assert.equal(result.program, null, 'a refused material has no program');
    return result.diagnostics.filter((each) => each.refused).map((each) => each.feature);
}

/** A sequential lane layout: each property at the next free float. */
function sequentialOffsets(program) {
    const sizes = { float: 1, int: 1, bool: 1, vec2: 2, vec3: 3, vec4: 4 };
    const offsets = new Map();
    let next = 0;
    for (const property of program.properties) {
        offsets.set(property.name, next);
        next += sizes[property.type];
    }
    return { offsets, floats: next };
}

/** A NodeFrame at `time` seconds, drawing `material`, as three.js's renderer sets one per object. */
function frameAt(time, material) {
    const frame = new THREE.NodeFrame();
    frame.material = material;
    frame.time = time;
    frame.renderId = Math.round(time * 1000);
    frame.frameId = frame.renderId;
    return frame;
}

test('a textured, tinted, displaced MeshStandardNodeMaterial gives this surface and vertex modifier', () => {
    const map = new THREE.Texture();
    map.colorSpace = THREE.SRGBColorSpace;
    const material = new THREE.MeshStandardNodeMaterial();
    material.colorNode = THREE.texture(map).mul(THREE.uniform(new THREE.Color(1, 0.5, 0.25)));
    material.positionNode = THREE.positionLocal.add(THREE.normalLocal.mul(THREE.sin(THREE.time)));
    const built = program(material);
    assert.equal(built.shading, 'standard');
    assert.equal(built.surface, [
        '// @property vec3 tslU1_c0 hidden',
        '// @property vec3 tslU1_c1 hidden',
        '// @property vec3 tslU1_c2 hidden',
        '// @property vec3 tslU2 hidden',
        '// @property float tslU3 hidden',
        '// @property float tslU4 hidden',
        '// @property float tslU5 hidden',
        '// @property vec3 tslU6 hidden',
        '// @property float tslU7 hidden',
        '// @texture tslT0 srgb',
        '',
        'SurfaceOutput EvaluateSurface(SurfaceInput sIn)',
        '{',
        '    SurfaceOutput o = DefaultSurfaceOutput();',
        '    vec4 nodeVar0;',
        '    nodeVar0 = texture(GE_USER_TEXTURE(tslT0), ( mat3(Props.tslU1_c0, Props.tslU1_c1, Props.tslU1_c2) * vec3( sIn.uv0, 1.0 ) ).xy);',
        '    o.baseColor = ( nodeVar0 * vec4( Props.tslU2, 1.0 ) ).xyz * sIn.custom0.rgb;',
        '    o.opacity = ( ( nodeVar0 * vec4( Props.tslU2, 1.0 ) ).w * Props.tslU3 );',
        '    o.metallic = Props.tslU4;',
        '    o.roughness = Props.tslU5;',
        '    o.emissive = ( Props.tslU6 * vec3( Props.tslU7 ) );',
        '    return o;',
        '}',
        '',
    ].join('\n'));
    assert.equal(built.vertexModifier, [
        '// @property float tslU0 hidden',
        '',
        'vec3 GE_NodeNormal()',
        '{',
        '#ifdef HAS_NORMAL',
        '    return GE_ThreeMirror(aNormal);',
        '#else',
        '    return vec3(0.0, 1.0, 0.0);',
        '#endif',
        '}',
        '',
        'vec3 ModifyVertex(vec3 position, InstanceData inst)',
        '{',
        '    vec3 normalLocal;',
        '    vec3 positionLocal;',
        '    positionLocal = GE_ThreeMirror(position);',
        '    normalLocal = GE_NodeNormal();',
        '    return GE_ThreeMirror(( positionLocal + ( normalLocal * vec3( sin( Props.tslU0 ) ) ) ));',
        '}',
        '',
    ].join('\n'));
    assert.deepEqual(built.textures.map(({ name, colorSpace }) => [name, colorSpace]), [['tslT0', 'srgb']]);
    assert.equal(built.textures[0].uniform.value, map, 'the texture slot binds the node\'s texture');
    assert.equal(built.discards, false);
});

test('three.js built-ins read SurfaceInput and the three_space names, never a lane', () => {
    const material = new THREE.MeshBasicNodeMaterial();
    material.colorNode = THREE.vec3(THREE.positionWorld.x, THREE.normalWorld.y, THREE.cameraPosition.z);
    const built = program(material);
    assert.equal(built.shading, 'unlit');
    assert.match(built.surface, /GE_ThreeMirror\(sIn\.positionWS\)\.x/);
    assert.match(built.surface, /normalWorld = normalize\( GE_ThreeMirror\(sIn\.normalWS\) \);/);
    assert.match(built.surface, /GE_ThreeCameraPosition\.z/);
    assert.deepEqual(built.properties.map((p) => p.name), ['tslU0'], 'only the material opacity takes a lane');
    assert.equal(built.vertexModifier, null);
});

test('vertex colors, uv sets and the view direction map to SurfaceInput', () => {
    const geometry = new THREE.BoxGeometry();
    geometry.setAttribute('color', new THREE.BufferAttribute(new Float32Array(geometry.attributes.position.count * 3), 3));
    geometry.setAttribute('uv1', geometry.attributes.uv.clone());
    const material = new THREE.MeshBasicNodeMaterial({ vertexColors: true });
    material.colorNode = THREE.vec3(THREE.uv(1), THREE.positionViewDirection.z);
    const built = program(material, geometry);
    assert.match(built.surface, /vec3\( sIn\.uv1, /);
    assert.match(built.surface, /\(-\(GE_ThreeViewMatrix \* vec4\(GE_ThreeMirror\(sIn\.positionWS\), 1\.0\)\)\.xyz\)/);
    assert.match(built.surface, /\* sIn\.vertexColor\.rgb/);
});

test('fragmentNode draws unlit: its rgb is the base color and its alpha the opacity', () => {
    const material = new THREE.MeshStandardNodeMaterial();
    material.fragmentNode = THREE.vec4(1, 0, 0, 0.5);
    const built = program(material);
    assert.equal(built.shading, 'unlit');
    assert.match(built.surface, /o\.baseColor = vec4\( 1\.0, 0\.0, 0\.0, 0\.5 \)\.xyz \* sIn\.custom0\.rgb;/);
    assert.match(built.surface, /o\.opacity = vec4\( 1\.0, 0\.0, 0\.0, 0\.5 \)\.w;/);
    assert.doesNotMatch(built.surface, /o\.metallic/);
});

test('slots map to their SurfaceOutput fields, and the lobes choose the shading', () => {
    const material = new THREE.MeshPhysicalNodeMaterial();
    material.roughnessNode = THREE.float(0.25);
    material.metalnessNode = THREE.float(0.75);
    material.emissiveNode = THREE.vec3(0, 1, 0);
    material.normalNode = THREE.vec3(0, 0, 1);
    material.clearcoatNode = THREE.float(0.5);
    const layered = program(material);
    assert.equal(layered.shading, 'layered');
    for (const line of [
        'o.roughness = 0.25;', 'o.metallic = 0.75;', 'o.emissive = vec3( 0.0, 1.0, 0.0 );', 'o.clearCoat = 0.5;',
        'o.normalWS = normalize(GE_ThreeMirror(mat3(GE_ThreeCameraWorldMatrix) * vec3( 0.0, 0.0, 1.0 )));',
    ]) assert.ok(layered.surface.includes(line), line);
    assert.match(layered.surface, /o\.clearCoatRoughness = /);
    assert.doesNotMatch(layered.surface, /o\.sheenColor/, 'an unused lobe writes nothing');

    const glass = new THREE.MeshPhysicalNodeMaterial();
    glass.transmissionNode = THREE.float(1);
    const transmissive = program(glass);
    assert.equal(transmissive.shading, 'transmissive');
    assert.ok(transmissive.surface.includes('o.transmissionWeight = 1.0;'));
    assert.match(transmissive.surface, /o\.refractionDistance = /);
});

test('an alpha test discards at or under the cutoff, and the program says it discards', () => {
    const material = new THREE.MeshBasicNodeMaterial();
    material.alphaTestNode = THREE.float(0.5);
    const built = program(material);
    assert.equal(built.discards, true);
    assert.match(built.surface, /if \(o\.opacity <= 0\.5\)\n {8}discard;/);
    assert.ok(built.surface.indexOf('o.opacity =') < built.surface.indexOf('discard'), 'opacity is written before the test');
});

test('glslFn is inlined above EvaluateSurface', () => {
    const doubled = THREE.glslFn('float doubled(float x) { return x * 2.0; }');
    const material = new THREE.MeshBasicNodeMaterial();
    material.colorNode = THREE.vec3(doubled({ x: THREE.float(0.25) }));
    const built = program(material);
    const surface = built.surface;
    // three.js's GLSL function parser prints the declaration again with its own spacing.
    assert.ok(surface.includes('float doubled ( float x ) { return x * 2.0; }'));
    assert.ok(surface.indexOf('float doubled') < surface.indexOf('SurfaceOutput EvaluateSurface'));
    assert.match(surface, /doubled\( 0\.25 \)/);
});

test('a TSL Fn with a layout becomes a GLSL function', () => {
    const scale = THREE.Fn(([value]) => value.mul(3)).setLayout({ name: 'scaleThree', type: 'float', inputs: [{ name: 'value', type: 'float' }] });
    const material = new THREE.MeshBasicNodeMaterial();
    material.colorNode = THREE.vec3(scale(THREE.float(0.5)));
    const surface = program(material).surface;
    assert.match(surface, /float scaleThree \( float value \)\n\{\n[\s\S]*return \( value \* 3\.0 \);\n\}/);
    assert.match(surface, /scaleThree\( 0\.5 \)/);
});

test('uniform lanes: the first render writes every value, then only what changed', () => {
    const strength = THREE.uniform(0.5);
    const offset = THREE.uniform(new THREE.Vector3(1, 2, 3));
    const transform = THREE.uniform(new THREE.Matrix4().makeTranslation(4, 5, 6));
    const material = new THREE.MeshBasicNodeMaterial();
    material.colorNode = transform.mul(THREE.vec4(offset.mul(strength), 1)).xyz;
    const built = program(material);
    assert.deepEqual(built.properties.map(({ name, type, column }) => [name, type, column]), [
        ['tslU0_c0', 'vec4', 0], ['tslU0_c1', 'vec4', 1], ['tslU0_c2', 'vec4', 2], ['tslU0_c3', 'vec4', 3],
        ['tslU1', 'vec3', -1], ['tslU2', 'float', -1], ['tslU3', 'float', -1],
    ]);
    const { offsets, floats } = sequentialOffsets(built);
    const lanes = new NodeUniformLanes(built, offsets, floats);
    assert.deepEqual(lanes.update(frameAt(0, material)), { first: 0, end: floats }, 'the first render writes every lane');
    assert.deepEqual([...lanes.values.slice(12, 16)], [4, 5, 6, 1], 'the matrix columns are three.js\'s column-major elements');
    assert.deepEqual([...lanes.values.slice(16, 20)], [1, 2, 3, 0.5]);
    assert.equal(lanes.update(frameAt(1, material)), null, 'unchanged values write nothing');
    strength.value = 0.75;
    assert.deepEqual(lanes.update(frameAt(2, material)), { first: 19, end: 20 }, 'one changed uniform writes its own floats');
    assert.equal(lanes.values[19], 0.75);
    material.opacity = 0.25;
    assert.deepEqual(lanes.update(frameAt(3, material)), { first: 20, end: 21 }, 'a material parameter reaches its lane through its reference node');
    assert.equal(lanes.values[20], 0.25);
});

test('uniform lanes: TSL time updates at each render through NodeFrame', () => {
    const material = new THREE.MeshBasicNodeMaterial();
    material.colorNode = THREE.vec3(THREE.sin(THREE.time));
    const built = program(material);
    const { offsets, floats } = sequentialOffsets(built);
    const lanes = new NodeUniformLanes(built, offsets, floats);
    const timeAt = offsets.get('tslU0');
    assert.deepEqual(lanes.update(frameAt(0, material)), { first: 0, end: floats }, 'the first render writes a value of 0 too');
    lanes.update(frameAt(1.5, material));
    assert.equal(lanes.values[timeAt], 1.5);
    assert.deepEqual(lanes.update(frameAt(2.25, material)), { first: timeAt, end: timeAt + 1 });
    assert.equal(lanes.values[timeAt], 2.25);
});

test('uniform lanes refuse a layout without room for a property', () => {
    const material = new THREE.MeshBasicNodeMaterial();
    material.colorNode = THREE.vec3(THREE.uniform(1));
    const built = program(material);
    assert.throws(() => new NodeUniformLanes(built, new Map([['tslU0', 0]]), 4), /tslU1/);
    assert.throws(() => new NodeUniformLanes(built, new Map([['tslU0', 0], ['tslU1', 4]]), 4), /tslU1/, 'past the end');
});

test('slots the engine cannot honor refuse the material, each with its own reason', () => {
    const cases = [
        ['outputNode', (m) => { m.outputNode = THREE.vec4(1); }],
        ['mrtNode', (m) => { m.mrtNode = THREE.mrt({ output: THREE.vec4(1) }); }],
        ['vertexNode', (m) => { m.vertexNode = THREE.vec4(0, 0, 0, 1); }],
        ['backdropNode', (m) => { m.backdropNode = THREE.vec3(1); }],
        ['envNode', (m) => { m.envNode = THREE.vec3(1); }],
    ];
    for (const [feature, set] of cases) {
        const material = new THREE.MeshStandardNodeMaterial();
        set(material);
        assert.deepEqual(refusedFeatures(material), [feature], feature);
    }
});

test('nodes the engine cannot draw refuse the material', () => {
    const cases = [
        ['storage', () => THREE.storage(new THREE.StorageBufferAttribute(new Float32Array(4), 1), 'float', 4).element(0)],
        ['ViewportTextureNode', () => THREE.viewportTexture().rgb],
        ['wgslFn', () => THREE.wgslFn('fn f(x: f32) -> f32 { return x; }')({ x: THREE.float(1) })],
        ['instanceIndex', () => THREE.float(THREE.instanceIndex)],
        ['screen position', () => THREE.vec3(THREE.screenUV, 0)],
        ['cubeTexture', () => THREE.cubeTexture(new THREE.CubeTexture()).rgb],
        ['uniformArray', () => THREE.uniformArray([1, 2, 3]).element(0)],
    ];
    for (const [feature, make] of cases) {
        const material = new THREE.MeshBasicNodeMaterial();
        material.colorNode = THREE.vec3(make());
        assert.ok(refusedFeatures(material).includes(feature), `${feature}: ${JSON.stringify(build(material).diagnostics)}`);
    }
});

test('values the fragment stage has no source for wait for user varyings (E2)', () => {
    const local = new THREE.MeshBasicNodeMaterial();
    local.colorNode = THREE.positionLocal;
    assert.deepEqual(refusedFeatures(local), ['varying positionLocal']);
    const user = new THREE.MeshBasicNodeMaterial();
    user.colorNode = THREE.vec3(THREE.varying(THREE.positionLocal.x.mul(2), 'vHeight'));
    assert.deepEqual(refusedFeatures(user), ['varying vHeight']);
    const model = new THREE.MeshBasicNodeMaterial();
    model.colorNode = THREE.modelWorldMatrix.mul(THREE.vec4(1)).xyz;
    assert.deepEqual(refusedFeatures(model), ['fragment built-in']);
});

test('the same built-ins are fine in the vertex stage', () => {
    const material = new THREE.MeshBasicNodeMaterial();
    material.positionNode = THREE.positionLocal.add(THREE.vec3(0, THREE.positionWorld.y, 0));
    const built = program(material);
    assert.match(built.vertexModifier, /v_positionWorld = \( GE_ThreeModelMatrix \* vec4\( positionLocal, 1\.0 \) \)\.xyz;/);
});

test('unsupported material types and a second copy of three refuse; ignored slots only warn', () => {
    assert.deepEqual(refusedFeatures(new THREE.MeshToonNodeMaterial()), ['MeshToonNodeMaterial']);
    class ForeignMaterial { isNodeMaterial = true; type = 'MeshStandardNodeMaterial'; }
    assert.deepEqual(refusedFeatures(new ForeignMaterial()), ['three module']);

    const glass = new THREE.MeshPhysicalNodeMaterial();
    glass.dispersionNode = THREE.float(1);
    const result = build(glass);
    assert.notEqual(result.program, null, 'an ignored slot still draws');
    assert.deepEqual(result.diagnostics.map(({ feature, refused }) => [feature, refused]), [['dispersionNode', false]]);
});
