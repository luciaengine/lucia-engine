// What a node graph uses that the engine cannot draw. A refused feature makes the material draw
// nothing, as a WebGPU pipeline that fails to build does; an ignored one draws without it. Each
// message says what the page can do instead.

export interface NodeDiagnostic {
    /** The slot, node kind or function that the message is about. */
    readonly feature: string;
    /** True when the material draws nothing; false when it draws without the feature. */
    readonly refused: boolean;
    readonly message: string;
}

/** The fields of a node that tell its kind. */
export interface NodeKindFields {
    readonly isStorageBufferNode?: boolean;
    readonly isStorageTextureNode?: boolean;
    readonly isComputeNode?: boolean;
    readonly isPassNode?: boolean;
    readonly isBufferNode?: boolean;
    readonly isCubeTextureNode?: boolean;
    readonly isCodeNode?: boolean;
    readonly language?: string;
    readonly scope?: string;
    readonly constructor: { readonly type?: string };
}

const kViewportTypes = new Set(['ViewportTextureNode', 'ViewportSharedTextureNode', 'ViewportDepthTextureNode', 'ViewportDepthNode']);

/** The refusal for a node of a kind the engine cannot draw; null for every other node. */
export function refusalOfNode(node: NodeKindFields): NodeDiagnostic | null {
    const type = node.constructor.type ?? '';
    const refuse = (feature: string, message: string): NodeDiagnostic => ({ feature, refused: true, message });
    if (node.isComputeNode) return refuse('compute', 'compute nodes are not supported');
    if (node.isStorageBufferNode) return refuse('storage', 'storage buffers are not supported');
    if (node.isStorageTextureNode) return refuse('storageTexture', 'storage textures are not supported');
    if (node.isPassNode) return refuse('pass', 'pass() belongs to post-processing, which slice 9 brings');
    if (kViewportTypes.has(type)) return refuse(type, `${type} reads the screen, which a material cannot do; post-processing comes in slice 9`);
    if (node.isCodeNode && node.language === 'wgsl') return refuse('wgslFn', 'wgslFn is not supported; write the function with glslFn or TSL');
    if (node.isCubeTextureNode) return refuse('cubeTexture', 'cube textures in a node material wait for page cube textures (slice 7 E3)');
    if (type === 'Texture3DNode') return refuse('texture3D', '3D textures are not supported');
    if (node.isBufferNode) return refuse('uniformArray', 'uniform arrays and buffer nodes are not supported; use separate uniforms');
    if ((type === 'Object3DNode' || type === 'ModelNode') && node.scope !== 'worldMatrix') {
        return refuse(`model ${node.scope}`, `the object's ${node.scope} is not supported in a node material; pass it as a uniform`);
    }
    return null;
}
