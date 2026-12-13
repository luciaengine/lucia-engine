// The parts of the page's `three/webgpu` module and of its node objects that the node-material
// bridge reads, typed structurally. The bridge never imports three statically: a node graph builds
// only with the NodeBuilder of the module that made its nodes, so the page's own module is used.

/** A TSL value: a node, or the proxy that TSL wraps around one. */
export interface TslNode {
    readonly isNode: true;
    getSelf(): TslNode;
    getNodeType(builder: unknown): string;
    readonly rgb: TslNode;
    readonly xyz: TslNode;
    readonly a: TslNode;
    readonly x: TslNode;
    readonly y: TslNode;
    mul(other: TslNode): TslNode;
    length(): TslNode;
}

/** The `three/webgpu` exports the bridge reads. */
export interface TslModule {
    readonly REVISION: string;
    readonly NodeBuilder: new (object: unknown, renderer: unknown, parser: unknown) => object;
    readonly GLSLNodeParser: new () => object;
    readonly NodeMaterial: abstract new () => object;
    readonly SRGBColorSpace: string;
    readonly vec3: (node: TslNode) => TslNode;
    readonly vec4: (rgbOrNode: TslNode, a?: TslNode) => TslNode;
    readonly float: (node: TslNode) => TslNode;
    readonly vec2: (node: TslNode) => TslNode;
    readonly atan2: (y: TslNode, x: TslNode) => TslNode;
    readonly attribute: (name: string, type: string) => TslNode;
    readonly materialColor: TslNode;
    readonly materialOpacity: TslNode;
    readonly materialAlphaTest: TslNode;
    readonly materialMetalness: TslNode;
    readonly materialRoughness: TslNode;
    readonly materialEmissive: TslNode;
    readonly materialNormal: TslNode;
    readonly materialAOMap: TslNode;
    readonly materialClearcoat: TslNode;
    readonly materialClearcoatRoughness: TslNode;
    readonly materialSheen: TslNode;
    readonly materialSheenRoughness: TslNode;
    readonly materialIridescence: TslNode;
    readonly materialIridescenceIOR: TslNode;
    readonly materialIridescenceThickness: TslNode;
    readonly materialSpecularIntensity: TslNode;
    readonly materialSpecularColor: TslNode;
    readonly materialIOR: TslNode;
    readonly materialTransmission: TslNode;
    readonly materialThickness: TslNode;
    readonly materialAttenuationDistance: TslNode;
    readonly materialAttenuationColor: TslNode;
    readonly materialAnisotropy: TslNode;
    readonly cameraNear: TslNode;
    readonly cameraFar: TslNode;
    readonly cameraPosition: TslNode;
    readonly cameraViewMatrix: TslNode;
    readonly cameraProjectionMatrix: TslNode;
    readonly cameraProjectionMatrixInverse: TslNode;
    readonly cameraWorldMatrix: TslNode;
    readonly cameraNormalMatrix: TslNode;
    readonly modelWorldMatrix: TslNode;
    readonly modelNormalMatrix: TslNode;
    readonly modelWorldMatrixInverse: TslNode;
}

/** A three.js NodeMaterial: its slot nodes and the parameters its default nodes read. */
export interface ThreeNodeMaterial {
    readonly isNodeMaterial: true;
    readonly type: string;
    readonly vertexColors: boolean;
    readonly alphaTest: number;
    readonly normalMap?: unknown;
    readonly bumpMap?: unknown;
    readonly aoMap?: unknown;
    readonly emissive?: { readonly isColor?: boolean };
    readonly useClearcoat?: boolean;
    readonly useSheen?: boolean;
    readonly useIridescence?: boolean;
    readonly useAnisotropy?: boolean;
    readonly useTransmission?: boolean;
    readonly useDispersion?: boolean;
    readonly [slot: string]: unknown;
}

/** The three.js object a node material draws on. */
export interface ThreeNodeObject {
    readonly material: ThreeNodeMaterial;
    readonly geometry: { hasAttribute(name: string): boolean };
}
