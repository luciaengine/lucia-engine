// The three.js built-ins a node graph reads, as engine GLSL. A built-in never takes a material
// lane: it reads the camera, the instance and the vertex streams the engine already has. Names
// that start with GE_Three come from Includes/three_space.glsl (slice 8 E2). They are three.js-space
// values: mirrored X, GL-convention matrices. GE_ThreeMirror(v) mirrors X, both ways.

import type { TslModule, TslNode } from './tsl-module.js';

/** A built-in's GLSL in each stage; null in a stage where the engine has no such value. */
export interface StageExpressions {
    readonly vertex: string | null;
    readonly fragment: string | null;
}

/** The built-in uniforms of three.js, by raw node. */
export function builtinUniformsOf(tsl: TslModule): Map<object, StageExpressions> {
    const both = (name: string): StageExpressions => ({ vertex: name, fragment: name });
    const vertexOnly = (name: string): StageExpressions => ({ vertex: name, fragment: null });
    const modelWorldMatrix = tsl.modelWorldMatrix as TslNode & { readonly _uniformNode: TslNode };
    return new Map<object, StageExpressions>([
        [tsl.cameraPosition.getSelf(), both('GE_ThreeCameraPosition')],
        [tsl.cameraViewMatrix.getSelf(), both('GE_ThreeViewMatrix')],
        [tsl.cameraProjectionMatrix.getSelf(), both('GE_ThreeProjectionMatrix')],
        [tsl.cameraProjectionMatrixInverse.getSelf(), both('GE_ThreeProjectionMatrixInverse')],
        [tsl.cameraWorldMatrix.getSelf(), both('GE_ThreeCameraWorldMatrix')],
        [tsl.cameraNormalMatrix.getSelf(), both('GE_ThreeCameraNormalMatrix')],
        [tsl.cameraNear.getSelf(), both('GE_ThreeCameraNear')],
        [tsl.cameraFar.getSelf(), both('GE_ThreeCameraFar')],
        [modelWorldMatrix._uniformNode, vertexOnly('GE_ThreeModelMatrix')],
        [tsl.modelNormalMatrix.getSelf(), vertexOnly('GE_ThreeModelNormalMatrix')],
        [tsl.modelWorldMatrixInverse.getSelf(), vertexOnly('GE_ThreeModelMatrixInverse')],
    ]);
}

/**
 * The fragment value of three.js's named varyings, from SurfaceInput. A named varying missing here
 * (positionLocal, v_positionWorldDirection) has no fragment value until user varyings arrive (E2).
 */
export const kBuiltinFragmentVaryings: ReadonlyMap<string, string> = new Map([
    ['v_positionWorld', 'GE_ThreeMirror(sIn.positionWS)'],
    ['v_normalWorld', 'GE_ThreeMirror(sIn.normalWS)'],
    ['v_normalView', '(mat3(GE_ThreeViewMatrix) * GE_ThreeMirror(sIn.normalWS))'],
    ['v_positionView', '(GE_ThreeViewMatrix * vec4(GE_ThreeMirror(sIn.positionWS), 1.0)).xyz'],
    ['v_positionViewDirection', '(-(GE_ThreeViewMatrix * vec4(GE_ThreeMirror(sIn.positionWS), 1.0)).xyz)'],
]);

/** Vertex streams in the fragment stage, from SurfaceInput, by three.js attribute name. */
export function fragmentAttributeOf(name: string, type: string): string | null {
    if (name === 'uv') return 'sIn.uv0';
    const uvSet = /^uv([1-7])$/.exec(name);
    if (uvSet) return `sIn.uv${uvSet[1]}`;
    if (name === 'color') return type === 'vec4' ? 'sIn.vertexColor' : 'sIn.vertexColor.rgb';
    return null;
}

/** A vertex-stage attribute: the helper the vertex modifier reads it through, and the helper's body. */
export interface VertexAttribute {
    readonly expression: string;
    readonly helper: string | null;
}

function streamHelper(name: string, type: string, define: string, stream: string, fallback: string): string {
    return `${type} ${name}()\n{\n#ifdef ${define}\n    return ${stream};\n#else\n    return ${fallback};\n#endif\n}\n`;
}

/** Vertex streams in the vertex stage, by three.js attribute name; `position` is ModifyVertex's input. */
export function vertexAttributeOf(name: string): VertexAttribute | null {
    switch (name) {
        case 'position': return { expression: 'GE_ThreeMirror(position)', helper: null };
        case 'normal': return { expression: 'GE_NodeNormal()', helper: streamHelper('GE_NodeNormal', 'vec3', 'HAS_NORMAL', 'GE_ThreeMirror(aNormal)', 'vec3(0.0, 1.0, 0.0)') };
        case 'uv': return { expression: 'GE_NodeUv0()', helper: streamHelper('GE_NodeUv0', 'vec2', 'HAS_UV0', 'aUV0', 'vec2(0.0)') };
        case 'uv1': return { expression: 'GE_NodeUv1()', helper: streamHelper('GE_NodeUv1', 'vec2', 'HAS_UV1', 'aUV1', 'vec2(0.0)') };
        case 'color': return { expression: 'GE_NodeColor()', helper: streamHelper('GE_NodeColor', 'vec4', 'HAS_COLOR', 'aColor', 'vec4(1.0)') };
        case 'tangent': return { expression: 'GE_NodeTangent()', helper: streamHelper('GE_NodeTangent', 'vec4', 'HAS_TANGENT', 'vec4(GE_ThreeMirror(aTangent.xyz), -aTangent.w)', 'vec4(1.0, 0.0, 0.0, 1.0)') };
        default: return null;
    }
}
