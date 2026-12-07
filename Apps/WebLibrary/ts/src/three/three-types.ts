// The parts of three.js objects the bridge reads, typed structurally. The bridge never imports
// three: the application's own copy of three.js is the one whose objects arrive here, and the
// `is*` flags three.js sets on each class tell the kinds apart.

export interface ThreeColor { r: number; g: number; b: number }

export interface ThreeMatrix4 { elements: ArrayLike<number> }

export interface ThreeBufferAttribute {
    readonly array: ArrayLike<number>;
    readonly itemSize: number;
    readonly count: number;
    readonly normalized: boolean;
    readonly isInterleavedBufferAttribute?: boolean;
    version?: number;
    /** Interleaved attributes keep the version on their buffer. */
    readonly data?: { version: number };
    getX(index: number): number;
    getY(index: number): number;
    getZ(index: number): number;
    getW(index: number): number;
}

export interface ThreeGroup { start: number; count: number; materialIndex?: number }

export interface ThreeBufferGeometry {
    readonly isBufferGeometry: true;
    readonly id: number;
    index: ThreeBufferAttribute | null;
    attributes: Record<string, ThreeBufferAttribute | undefined>;
    groups: ThreeGroup[];
    drawRange: { start: number; count: number };
    clone(): ThreeBufferGeometry;
    computeVertexNormals(): void;
    addEventListener(type: 'dispose', listener: () => void): void;
    removeEventListener(type: 'dispose', listener: () => void): void;
}

export interface ThreeMaterial {
    readonly isMaterial: true;
    readonly type: string;
    readonly id: number;
    version: number;
    visible: boolean;
    transparent: boolean;
    opacity: number;
    alphaTest: number;
    side: number;
    vertexColors: boolean;
    color?: ThreeColor;
    emissive?: ThreeColor;
    emissiveIntensity?: number;
    metalness?: number;
    roughness?: number;
    shininess?: number;
    addEventListener(type: 'dispose', listener: () => void): void;
    removeEventListener(type: 'dispose', listener: () => void): void;
}

export interface ThreeObject3D {
    readonly isObject3D: true;
    readonly id: number;
    readonly type: string;
    visible: boolean;
    castShadow: boolean;
    receiveShadow: boolean;
    matrixWorld: ThreeMatrix4;
    parent: ThreeObject3D | null;
    children: ThreeObject3D[];
    updateMatrixWorld(force?: boolean): void;
    // Present on the kinds the bridge draws.
    readonly isMesh?: boolean;
    readonly isLight?: boolean;
    readonly isCamera?: boolean;
    readonly isPerspectiveCamera?: boolean;
    readonly isDirectionalLight?: boolean;
    readonly isPointLight?: boolean;
    readonly isSpotLight?: boolean;
    readonly isAmbientLight?: boolean;
    readonly isHemisphereLight?: boolean;
    geometry?: ThreeBufferGeometry;
    material?: ThreeMaterial | ThreeMaterial[];
}

export interface ThreeLight extends ThreeObject3D {
    color: ThreeColor;
    intensity: number;
    groundColor?: ThreeColor;
    distance?: number;
    decay?: number;
    angle?: number;
    penumbra?: number;
    target?: ThreeObject3D;
}

export interface ThreeCamera extends ThreeObject3D {
    fov?: number;
    near: number;
    far: number;
}

export interface ThreeScene extends ThreeObject3D {
    readonly isScene: true;
    background: ThreeColor & { isColor?: boolean } | object | null;
}

/** three.js `DoubleSide`. */
export const kThreeDoubleSide = 2;
