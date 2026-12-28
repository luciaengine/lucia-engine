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
    /** Morph targets by attribute name (position, normal), one attribute per target. */
    morphAttributes: Record<string, ThreeBufferAttribute[] | undefined>;
    /** True when a morph target holds offsets from the base; false when it holds the target values. */
    morphTargetsRelative: boolean;
    clone(): ThreeBufferGeometry;
    computeVertexNormals(): void;
    addEventListener(type: 'dispose', listener: () => void): void;
    removeEventListener(type: 'dispose', listener: () => void): void;
}

/** The shared image of one or more textures; `version` rises when its pixels change. */
export interface ThreeSource {
    readonly uuid: string;
    data: unknown;
    version: number;
}

export interface ThreeTexture {
    readonly isTexture: true;
    readonly isDataTexture?: boolean;
    readonly isCompressedTexture?: boolean;
    readonly isCubeTexture?: boolean;
    readonly isVideoTexture?: boolean;
    /** True on the texture of a render target, such as a PMREMGenerator result. */
    readonly isRenderTargetTexture?: boolean;
    readonly id: number;
    readonly source: ThreeSource;
    /** The source's data. */
    readonly image: unknown;
    version: number;
    format: number;
    type: number;
    /** How a material or the background samples the texture (UVMapping, the equirectangular and cube mappings). */
    mapping: number;
    colorSpace: string;
    flipY: boolean;
    wrapS: number;
    wrapT: number;
    magFilter: number;
    minFilter: number;
    generateMipmaps: boolean;
    channel: number;
    matrixAutoUpdate: boolean;
    /** The UV transform, a column-major 3x3 matrix. */
    readonly matrix: { elements: ArrayLike<number> };
    updateMatrix(): void;
    /** A VideoTexture's per-frame check for a new video frame. */
    update?(): void;
    addEventListener(type: 'dispose', listener: () => void): void;
    removeEventListener(type: 'dispose', listener: () => void): void;
}

/** three.js `Euler`: rotations in radians about X, Y and Z. */
export interface ThreeEuler { x: number; y: number; z: number }

export interface ThreeMaterial {
    readonly isMaterial: true;
    /** MeshStandardMaterial and MeshPhysicalMaterial: the materials that read `scene.environment`. */
    readonly isMeshStandardMaterial?: boolean;
    readonly type: string;
    readonly id: number;
    name: string;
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
    map?: ThreeTexture | null;
    normalMap?: ThreeTexture | null;
    normalScale?: { x: number; y: number };
    roughnessMap?: ThreeTexture | null;
    metalnessMap?: ThreeTexture | null;
    emissiveMap?: ThreeTexture | null;
    aoMap?: ThreeTexture | null;
    aoMapIntensity?: number;
    alphaMap?: ThreeTexture | null;
    blending: number;
    blendSrc: number;
    blendDst: number;
    blendEquation: number;
    blendSrcAlpha: number | null;
    blendDstAlpha: number | null;
    blendEquationAlpha: number | null;
    premultipliedAlpha: boolean;
    depthWrite: boolean;
    depthTest: boolean;
    depthFunc?: number;
    ior?: number;
    specularIntensity?: number;
    specularColor?: ThreeColor;
    clearcoat?: number;
    clearcoatRoughness?: number;
    sheen?: number;
    sheenColor?: ThreeColor;
    sheenRoughness?: number;
    iridescence?: number;
    iridescenceIOR?: number;
    iridescenceThicknessRange?: [number, number];
    anisotropy?: number;
    anisotropyRotation?: number;
    transmission?: number;
    thickness?: number;
    attenuationColor?: ThreeColor;
    attenuationDistance?: number;
    dispersion?: number;
    clearcoatMap?: ThreeTexture | null;
    clearcoatRoughnessMap?: ThreeTexture | null;
    clearcoatNormalMap?: ThreeTexture | null;
    sheenColorMap?: ThreeTexture | null;
    sheenRoughnessMap?: ThreeTexture | null;
    iridescenceMap?: ThreeTexture | null;
    iridescenceThicknessMap?: ThreeTexture | null;
    anisotropyMap?: ThreeTexture | null;
    transmissionMap?: ThreeTexture | null;
    thicknessMap?: ThreeTexture | null;
    specularIntensityMap?: ThreeTexture | null;
    specularColorMap?: ThreeTexture | null;
    /** PointsMaterial: the point size in pixels. */
    size?: number;
    /** PointsMaterial and SpriteMaterial: false keeps the size in pixels at every depth. */
    sizeAttenuation?: boolean;
    /** SpriteMaterial: the sprite's turn about the view direction, in radians. */
    rotation?: number;
    /** The environment of this material; null leaves `scene.environment` to a standard material. */
    envMap?: ThreeTexture | null;
    envMapIntensity?: number;
    envMapRotation?: ThreeEuler;
    /** ShaderMaterial's uniforms; PMREMGenerator's materials hold their source in `envMap`. */
    uniforms?: Record<string, { value: unknown }>;
    addEventListener(type: 'dispose', listener: () => void): void;
    removeEventListener(type: 'dispose', listener: () => void): void;
}

export interface ThreeObject3D {
    readonly isObject3D: true;
    readonly id: number;
    readonly type: string;
    name?: string;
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
    readonly isOrthographicCamera?: boolean;
    readonly isInstancedMesh?: boolean;
    readonly isBatchedMesh?: boolean;
    readonly isSkinnedMesh?: boolean;
    readonly isDirectionalLight?: boolean;
    readonly isPointLight?: boolean;
    readonly isSpotLight?: boolean;
    readonly isAmbientLight?: boolean;
    readonly isHemisphereLight?: boolean;
    readonly isLine?: boolean;
    readonly isLineSegments?: boolean;
    readonly isLineLoop?: boolean;
    readonly isPoints?: boolean;
    readonly isSprite?: boolean;
    geometry?: ThreeBufferGeometry;
    material?: ThreeMaterial | ThreeMaterial[];
    /** A mesh's morph target weights, one per morph target of its geometry. */
    morphTargetInfluences?: number[];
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
    /** An orthographic camera's frustum and zoom. */
    left?: number;
    right?: number;
    top?: number;
    bottom?: number;
    zoom: number;
}

export interface ThreeSprite extends ThreeObject3D {
    readonly isSprite: true;
    /** The point of the sprite that sits at its position: 0 to 1 across, (0.5, 0.5) the middle. */
    center: { x: number; y: number };
}

export interface ThreeInstancedMesh extends ThreeObject3D {
    readonly isInstancedMesh: true;
    count: number;
    /** 16 floats per instance, column-major. */
    instanceMatrix: ThreeBufferAttribute;
    /** 3 linear floats per instance; null until setColorAt. */
    instanceColor: ThreeBufferAttribute | null;
}

/** A matrix or color target that BatchedMesh fills through `fromArray`. */
export interface ThreeArrayTarget { fromArray(array: ArrayLike<number>, offset: number): unknown }

/** The vertices and indices of one BatchedMesh geometry in its shared geometry; indexStart is -1 without an index. */
export interface ThreeGeometryRange { vertexStart: number; vertexCount: number; indexStart: number; indexCount: number }

export interface ThreeBatchedMesh extends ThreeObject3D {
    readonly isBatchedMesh: true;
    readonly maxInstanceCount: number;
    /** three.js leaves it null until setColorAt, and getColorAt reads it unchecked. */
    readonly _colorsTexture: object | null;
    getGeometryIdAt(instanceId: number): number;
    getVisibleAt(instanceId: number): boolean;
    getMatrixAt(instanceId: number, target: ThreeArrayTarget): unknown;
    getColorAt(instanceId: number, target: ThreeArrayTarget): unknown;
    getGeometryRangeAt(geometryId: number, target?: object): ThreeGeometryRange | null;
}

export interface ThreeSkeleton {
    bones: ThreeObject3D[];
    /** 16 floats per bone, column-major: the bone's world matrix times its inverse bind matrix. */
    boneMatrices: Float32Array | null;
    /** Computes boneMatrices from the bones' world matrices. */
    update(): void;
}

export interface ThreeSkinnedMesh extends ThreeObject3D {
    readonly isSkinnedMesh: true;
    skeleton: ThreeSkeleton | undefined;
    /** The mesh's matrix when it was bound to the skeleton, and its inverse. */
    bindMatrix: ThreeMatrix4;
    bindMatrixInverse: ThreeMatrix4;
}

export interface ThreeScene extends ThreeObject3D {
    readonly isScene: true;
    background: ThreeColor & { isColor?: boolean } | ThreeTexture | object | null;
    backgroundBlurriness: number;
    backgroundIntensity: number;
    backgroundRotation: ThreeEuler;
    environment: ThreeTexture | null;
    environmentIntensity: number;
    environmentRotation: ThreeEuler;
    fog: ThreeFog | null;
}

/** three.js `Vector4`: a render target's viewport and scissor (x, y, width, height). */
export interface ThreeVector4 {
    x: number;
    y: number;
    z: number;
    w: number;
}

/** The parts of a three.js render target that the bridge reads. */
export interface ThreeRenderTarget {
    readonly texture: ThreeTexture;
    readonly isWebGLCubeRenderTarget?: boolean;
    readonly isWebGL3DRenderTarget?: boolean;
    readonly isWebGLArrayRenderTarget?: boolean;
    readonly width: number;
    readonly height: number;
    /** In pixels; row 0 is the bottom of the image. */
    readonly viewport: ThreeVector4;
    readonly scissor: ThreeVector4;
    scissorTest: boolean;
    /** 0: no multisampling. */
    samples: number;
    /** The render target's own texture list; more than one is MultipleRenderTargets. */
    readonly textures?: readonly ThreeTexture[];
    depthTexture?: ThreeTexture | null;
    addEventListener(type: 'dispose', listener: () => void): void;
    removeEventListener(type: 'dispose', listener: () => void): void;
}

/** three.js `Fog` (linear between `near` and `far`) or `FogExp2` (exponential squared). */
export interface ThreeFog {
    readonly isFog?: true;
    readonly isFogExp2?: true;
    color: ThreeColor;
    near?: number;
    far?: number;
    density?: number;
}

/** three.js `BackSide`. */
export const kThreeBackSide = 1;
/** three.js `DoubleSide`. */
export const kThreeDoubleSide = 2;
/** three.js `CubeReflectionMapping` and `CubeRefractionMapping`: a CubeTexture. */
export const kThreeCubeMappings: ReadonlySet<number> = new Set([301, 302]);
/** three.js `EquirectangularReflectionMapping` and `EquirectangularRefractionMapping`. */
export const kThreeEquirectangularMappings: ReadonlySet<number> = new Set([303, 304]);
/** three.js `CubeUVReflectionMapping`: the layout of a PMREMGenerator result. */
export const kThreeCubeUVMapping = 306;
