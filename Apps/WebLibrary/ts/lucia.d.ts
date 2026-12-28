// The web library's public API: the hand-written half of the declarations.
//
// Every object is a handle on an engine entity and every property is a reflected component
// field, read from the engine on access and written to it on assignment; the library keeps
// no copy of the world. The component types themselves (`Light`, `Camera`, ...) are in
// components.d.ts, which imports the shared value types below.
//
// Conventions: left-handed, +X right, +Y up, +Z forward; meters; degrees for every angle in
// this file (the component views keep the engine's radians); seconds for time steps.

export * from './components.js';

/** A reflected component, passed to `entity.get / set / add / remove / has`. */
export interface ComponentType<T extends object = object> {
    /** The reflected component name (`Light`). */
    readonly name: string;
    /** The engine's ComponentTypeId; null until an engine has been created. */
    readonly typeId: bigint | null;
    /** Type-only marker carrying the component's fields; never present at runtime. */
    readonly __values?: T;
}

/** Marks a component every entity always has (`Transform`): it cannot be added or removed. */
export interface NoAdd {
    readonly noAdd: true;
}

/** A component `entity.add` and `entity.remove` accept. */
export type AddableComponentType<T extends object = object> = ComponentType<T> & { readonly noAdd?: false };

/**
 * A live view of one component on one entity. Every property read calls into the engine and
 * every assignment writes through to it; nothing is cached, so a change made by the engine
 * (physics, animation, the sky) is what the next read returns. Tuple and object fields read
 * as fresh values: assign the whole value to change them.
 */
export type ComponentView<T extends object> = T;

/** A 3D vector value: meters for positions. */
export interface Vec3 {
    x: number;
    y: number;
    z: number;
}

/** A linear RGBA color, each channel 0..1 unless a field says otherwise. */
export interface Color {
    r: number;
    g: number;
    b: number;
    a: number;
}

/** A reference to an asset by its GUID (32 lowercase hexadecimal digits). */
export interface AssetRef {
    readonly guid: string;
}

/** A plain 3D vector owned by the page (for example `OrbitControls.target`). */
export declare class Vector3 implements Vec3 {
    constructor(x?: number, y?: number, z?: number);
    x: number;
    y: number;
    z: number;
    set(x: number, y: number, z: number): this;
    copy(v: Vec3): this;
}

/**
 * A live vector inside a component: reading `x` reads the engine, assigning `x` writes it.
 * `set` and `copy` write all three components in one engine call.
 */
export interface Vector3View extends Vec3 {
    x: number;
    y: number;
    z: number;
    set(x: number, y: number, z: number): this;
    copy(v: Vec3): this;
}

/** A live rotation as Euler angles in degrees, the editor inspector's X, Y, Z convention. */
export interface EulerView extends Vector3View {}

/** A live unit quaternion (x, y, z, w). */
export interface QuaternionView {
    x: number;
    y: number;
    z: number;
    w: number;
    set(x: number, y: number, z: number, w: number): this;
}

/**
 * The entity's Transform, local to its parent (world space for a root entity). Each
 * property reads the engine's position (doubles) and basis (floats) on access; nothing is cached.
 */
export interface TransformView {
    /** Meters. */
    readonly position: Vector3View;
    /** Degrees. */
    readonly rotation: EulerView;
    readonly quaternion: QuaternionView;
    readonly scale: Vector3View;
    /** The parent entity, or null for a root. Assigning reparents; null makes it a root. */
    parent: Entity | null;
    /**
     * The entities whose parent is this one, read from the engine at access. A loaded model's
     * meshes are its children (or deeper descendants), each with a MeshRenderer.
     */
    readonly children: Entity[];
    /** Rotates about the entity's own X axis by `degrees`; a positive turn takes +Y toward +Z. */
    rotateX(degrees: number): this;
    /** Rotates about the entity's own Y axis by `degrees`; a positive turn takes +Z toward +X. */
    rotateY(degrees: number): this;
    /** Rotates about the entity's own Z axis by `degrees`; a positive turn takes +X toward +Y. */
    rotateZ(degrees: number): this;
    /**
     * Rotates about the world's up axis (+Y) through the entity's position by `degrees`, whatever
     * the entity's own rotation and its parents' rotations and mirroring: a turntable or a
     * character's yaw. A positive turn takes +Z toward +X, clockwise seen from above. Under a
     * parent with non-uniform scale the entity stays unsheared, so the turn is close to, not
     * exactly, a turn about world up. Under a parent scaled to zero or flattened (a zero scale
     * on any axis) the turn does nothing.
     */
    rotateWorldY(degrees: number): this;
}

/**
 * An axis-aligned box in the entity's parent space, read from its LocalBounds at access.
 * Hand-written: the box has no reflected kind, so the engine module reads it for the facade.
 */
export interface Bounds {
    readonly center: Vector3;
    readonly size: Vector3;
    readonly min: Vector3;
    readonly max: Vector3;
}

/**
 * A loaded model's animation clips, played one at a time and looping. Works on the entity
 * `scene.load` returned for a skinned model with clips; on any other entity every member throws.
 * A change takes effect on the next frame.
 */
export interface AnimationView {
    /** The model's clip names, in the model's order. */
    readonly clips: string[];
    /**
     * Plays the clip named `clipName`, looping, at `speed` times its authored rate (default 1; 0
     * holds the pose). Playing the clip that is already playing keeps its time: call it again to
     * change the speed, or to resume after `pause()`. Another clip starts from its beginning.
     * Throws naming the model's clips when it has no clip by that name.
     */
    play(clipName: string, options?: { speed?: number }): void;
    /** Holds the model at its current pose; `play` resumes. */
    pause(): void;
}

/** A handle on one engine entity. */
export interface Entity {
    /**
     * The entity's text, "index:version" in decimal (for example "5123:1"): the form the engine's
     * logs and error messages use. Compare entities as objects or by this text, never as numbers.
     */
    readonly id: string;
    /** The same text as `id`. */
    toString(): string;
    /** The entity's name, or '' when it has none. */
    readonly name: string;
    readonly transform: TransformView;
    /**
     * The entity's LocalBounds transformed into its parent's space, or null when it has none.
     */
    readonly bounds: Bounds | null;
    /** The entity's animation clips, when it is a skinned model with clips. */
    readonly animation: AnimationView;
    /** A live view of `component`, or undefined when the entity does not have it. */
    get<T extends object>(component: ComponentType<T>): ComponentView<T> | undefined;
    /**
     * Adds `component` when the entity lacks it, then writes `values` over the engine's
     * defaults (creates or updates). Unnamed fields keep their current values.
     */
    set<T extends object>(component: ComponentType<T>, values: Partial<T>): ComponentView<T>;
    /** Adds `component` with the engine's defaults. Throws when the entity already has it; use `set` to update. */
    add<T extends object>(component: AddableComponentType<T>): ComponentView<T>;
    /** Removes `component`; does nothing when the entity lacks it. */
    remove(component: AddableComponentType): void;
    has(component: ComponentType): boolean;
    /** Destroys the entity and its children. Using the handle afterwards throws. */
    destroy(): void;
}

/** A loaded model's root entity: its bounds enclose the whole model. */
export interface Model extends Entity {
    readonly bounds: Bounds;
}

/** The sun: the directional light the sky drives. */
export interface SunView {
    readonly entity: Entity;
    /** Lux on a surface facing the sun; 100 000 is a clear noon. */
    intensity: number;
    /** Linear RGB, 0..1. While the sky drives the sun's color, the sky overwrites this each frame. */
    color: [number, number, number];
    castsShadows: boolean;
}

/** The physical sky. The sun's direction follows from these fields. */
export interface SkyView {
    readonly entity: Entity;
    /** Local solar time in hours, 0..24; 12 is solar noon. */
    timeOfDay: number;
    /** Degrees north (positive) or south of the equator, -90..90. */
    latitude: number;
    /** 1 = 1 January, 172 = 21 June, 355 = 21 December. */
    dayOfYear: number;
    /** Degrees clockwise seen from above where north points: 0 = +Z, 90 = +X. */
    northHeading: number;
}

/** A mesh the engine builds in, for `scene.create({ mesh })`. */
export type BuiltInMesh = 'plane' | 'cube' | 'sphere' | 'capsule';

/** What `scene.create` makes. */
export interface CreateOptions {
    name?: string;
    /** A built-in mesh the entity draws, with its MeshRenderer and LocalBounds. */
    mesh?: BuiltInMesh;
}

/** The engine's world. */
export interface Scene {
    /**
     * Fetches a glTF or GLB model from a URL and instantiates it; resolves to the model's root
     * entity, whose bounds enclose the whole model. Loads run one at a time: a second call
     * waits for the first. Called from an `onFrame` callback, the load starts after that frame.
     * The engine keeps running while a load fetches; the promise resolves on the first frame
     * after the model is ready, and also completes before `engine.run()`. Each call places
     * another copy of the model; a URL is fetched once, and later calls reuse what it loaded.
     * `options.onProgress` reports the file's download in the `'model'` phase; a URL already
     * loaded reports nothing.
     */
    load(url: string, options?: LoadOptions): Promise<Model>;
    /**
     * Creates an entity with an identity transform: empty, or named (a string, or `options.name`),
     * or drawing a built-in mesh with the engine's default material (`options.mesh`). The meshes
     * are unit-sized at the origin: the plane is 1 m square in XZ facing +Y, the cube and the
     * sphere fit a 1 m box, the capsule is 1 m wide and 2 m tall; scale them through the transform.
     */
    create(nameOrOptions?: string | CreateOptions): Entity;
    /** The camera the canvas renders from. */
    readonly camera: Entity;
    readonly sun: SunView;
    readonly sky: SkyView;
    /**
     * The entities that have every component in `read` and in `options.write`, walked a chunk
     * at a time with `forEachChunk`: one engine call per chunk of entities rather than one per
     * entity per field. Make the query once and run it every frame. A component in `write` is
     * written in place and the engine sees the write (a moved `Transform` moves the entity on
     * the next frame); a component in `read` is handed out as a copy. Every entity a walk visits
     * counts as changed in each `write` component, assigned or not, so list a component the page
     * only reads in `read`. Name each component once; at most 16 components.
     */
    query(read: readonly ComponentType[], options?: { write?: readonly ComponentType[] }): Query;
}

/** A query over the entities that have a set of components (`scene.query`). */
export interface Query {
    /**
     * Calls `visit` once for each chunk of entities the query matches. While it runs the world
     * holds still: creating or destroying entities, adding or removing components, reparenting
     * and `engine` frames are refused with an error; make them after `forEachChunk` returns.
     */
    forEachChunk(visit: (chunk: QueryChunk) => void): void;
}

/** Up to a chunk of the entities a query matches, as `forEachChunk` hands them to its callback. */
export interface QueryChunk {
    /** How many entities the chunk holds. */
    readonly count: number;
    /** The chunk's entity at `index` (0 to `count - 1`). */
    entity(index: number): Entity;
    /**
     * The field `field` of `component` for every entity in the chunk, as 32-bit floats: element
     * `k` of entity `i` is `values[offset + i * stride + k]`. For a component the query writes,
     * changes to the field are applied when the callback exits. For a
     * component it reads, `values` is a copy. Valid until the callback returns or calls into the
     * engine. Read-only fields require a read component. The field must hold floats (`Float`, `Vec2`, `Vec3`, `Vec4`, `Quat`, `Color`, `Mat4`;
     * a `Mat4` and a Transform's `basis` are column-major). A `Double` field, and a `WorldPosition`
     * such as a Transform's `position`, is read with `doubles`.
     */
    floats(component: ComponentType, field: string): FloatColumn;
    /**
     * The field `field` of `component` for every entity in the chunk, as 64-bit floats, laid out
     * and valid as `floats` gives them. The field must hold doubles: a `Double`, or a `WorldPosition`
     * (three doubles, x, y, z) such as a Transform's `position`. The values keep their full precision.
     */
    doubles(component: ComponentType, field: string): DoubleColumn;
}

/** Floats strided across a chunk's entities (`QueryChunk.floats`). */
export interface FloatColumn {
    readonly values: Float32Array;
    /** The index of entity 0's first element. */
    readonly offset: number;
    /** Elements from one entity's field to the next's. */
    readonly stride: number;
}

/** Doubles strided across a chunk's entities (`QueryChunk.doubles`). */
export interface DoubleColumn {
    readonly values: Float64Array;
    /** The index of entity 0's first element. */
    readonly offset: number;
    /** Elements from one entity's field to the next's. */
    readonly stride: number;
}

/**
 * Which engine build `Engine.create` loads. `'auto'` (the default): the threaded build when
 * the page is cross-origin isolated, else the single-threaded one. `'single'`: the
 * single-threaded build, which works on any host. `'multi'`: the threaded build, which needs a
 * cross-origin isolated page (COOP/COEP headers or the service worker shim).
 */
export type ThreadsOption = 'auto' | 'single' | 'multi';

export interface EngineOptions {
    /**
     * The canvas the engine draws into. The page sizes it: its CSS size, or its `width` and
     * `height` attributes when no CSS sizes it. The engine tracks that size, and the drawing
     * buffer is that size times devicePixelRatio, lowered to fit `maxDrawingBufferPixels`.
     */
    canvas: HTMLCanvasElement;
    threads?: ThreadsOption;
    /**
     * The most pixels the canvas's drawing buffer may hold; the engine lowers the pixel ratio
     * it draws at to fit. A phone draws a full-screen canvas at a devicePixelRatio near 3, which
     * is several megapixels its GPU cannot afford. Default: 1,000,000 on a phone or tablet
     * (navigator.userAgentData.mobile, an Android or iOS user agent string, or an iPad), no limit
     * elsewhere. `Infinity` draws at the full devicePixelRatio everywhere. Anything but a number
     * above 0 or `Infinity` is refused.
     */
    maxDrawingBufferPixels?: number;
    /** URL of the folder holding lucia-core.st/mt.js and .wasm; defaults to the folder of the library's own module. */
    coreUrl?: string;
    /**
     * Reports the engine's download while `Engine.create` runs: the `'pack'` phase (the engine
     * pack, when the folder serves it as parts) and the `'wasm'` phase (the engine module).
     * Both phases report their first progress, with `loaded` 0 and their totals, before either
     * reports bytes, so a page can add them up from the start (the package knows its own
     * files' sizes, so these phases always have a total).
     */
    onProgress?: (progress: LoadProgress) => void;
    /** Optional adaptive quality tier preset (`'auto'` steps down under sustained slow frames). */
    quality?: QualityTier;
    /** Optional HDR canvas preference (`'off'` by default; `'available'` enables reporting when supported). */
    hdr?: HdrOutputModeOption;
}

/** Adaptive quality tier choice for `EngineOptions.quality`. */
export type QualityTier = 'auto' | 'low' | 'medium' | 'high';

/** Concrete quality tier selected directly or by `'auto'`. */
export type ResolvedQualityTier = 'low' | 'medium' | 'high';

/** Live quality tier state exposed on `Engine.quality`. */
export interface QualityTierState {
    readonly mode: QualityTier;
    readonly active: ResolvedQualityTier;
    setTier(tier: QualityTier): ResolvedQualityTier;
}

/** Requested HDR output behavior for `EngineOptions.hdr`. */
export type HdrOutputModeOption = 'off' | 'available';

/** Reported HDR display state exposed on `Engine.hdr`. */
export interface HdrOutputStatus {
    readonly requested: HdrOutputModeOption;
    readonly available: boolean;
    readonly active: boolean;
    readonly reason: string;
}

/** What a download is fetching: the engine pack, the engine module, or a model. */
export type LoadPhase = 'pack' | 'wasm' | 'model';

/**
 * A download's progress in bytes: network bytes when the server sends Content-Length (a file
 * it compresses counts its compressed size), otherwise the file's decompressed bytes.
 * `loaded / total` is the fraction done either way; show it as a percentage, since the bytes
 * are not always the network's. `total` is 0 while a phase's size is unknown: a compressed
 * model, whose decompressed size the library cannot know beforehand, has none until it has
 * arrived. `loaded` never decreases, and a phase's last report has `loaded` equal to `total`.
 */
export interface LoadProgress {
    phase: LoadPhase;
    loaded: number;
    total: number;
}

export interface LoadOptions {
    /** Reports the model's download in the `'model'` phase. */
    onProgress?: (progress: LoadProgress) => void;
    /**
     * Multiplies the brightness of the model's emissive materials, 0 or more (default 1: as the
     * file gives it). The materials belong to the URL, so every copy of the model shows the
     * strength of its latest load.
     */
    emissiveStrength?: number;
}

/** The running engine. */
export interface Engine {
    readonly scene: Scene;
    readonly quality: QualityTierState;
    readonly hdr: HdrOutputStatus;
    /**
     * Starts ticking: once per animation frame while the tab is visible, every 33 ms while it
     * is hidden.
     */
    run(): void;
    /** Stops ticking; `run` resumes. */
    pause(): void;
    /**
     * Calls `callback` once per frame before the engine's systems run, with the frame's time
     * step in seconds. Returns a function that unsubscribes.
     */
    onFrame(callback: (dt: number) => void): () => void;
    /** Re-reads the canvas size and devicePixelRatio. Called automatically when the canvas resizes. */
    resize(): void;
    /**
     * Stops the engine and releases the GPU device and the module's memory; resolves when the
     * engine is gone. Every handle throws from the moment it is called.
     */
    dispose(): Promise<void>;
}

export interface EngineStatic {
    /**
     * Loads the engine module, brings up WebGPU on the canvas and creates a world with a
     * camera, a sun and a sky. Rejects when the browser has no WebGPU, and when the library
     * and the engine module come from different releases.
     */
    create(options: EngineOptions): Promise<Engine>;
}
export declare const Engine: EngineStatic;

/** Mouse orbit, zoom and pan around a target, written into a camera entity's transform. */
export interface OrbitControls {
    /** The point the camera orbits and looks at. */
    readonly target: Vector3;
    /** Meters from the target. */
    distance: number;
    /**
     * The camera's elevation over the target, degrees: negative looks down, held within ±89.
     * Setting it drops any drag still settling toward another elevation. Throws InvalidArgument
     * for a value that is not a finite number.
     */
    pitch: number;
    /** Meters. */
    minDistance: number;
    /** Meters. */
    maxDistance: number;
    /** Smooths motion; on by default. */
    enableDamping: boolean;
    /** Fraction of the remaining motion applied per 1/60 s, 0..1. */
    dampingFactor: number;
    rotateSpeed: number;
    zoomSpeed: number;
    panSpeed: number;
    /** Writes the camera's transform. Called every frame automatically; call it after changing a property by hand. */
    update(dt?: number): void;
    /** Removes the pointer and wheel listeners and stops updating. */
    dispose(): void;
}

export interface OrbitControlsStatic {
    /**
     * Orbits `camera` with the pointer on `domElement`: left drag rotates, right drag or
     * shift-drag pans, the wheel zooms. Starts from the camera's current position, orbiting
     * the origin.
     */
    new (camera: Entity, domElement: HTMLElement): OrbitControls;
}
export declare const OrbitControls: OrbitControlsStatic;

export type CompatSeverity = 'info' | 'warning' | 'error';

export type CompatDrawPath = 'mesh' | 'instanced' | 'batched' | 'skinned' | 'points' | 'line' | 'sprite';

export interface CompatFindingInput {
    code: string;
    stage: string;
    severity: CompatSeverity;
    objectName: string;
    materialType: string;
    message: string;
    fix: string;
}

export interface CompatFinding extends CompatFindingInput {
    firstFrame: number;
    lastFrame: number;
    occurrences: number;
}

export interface CompatObjectSummary {
    name: string;
    drawPath: CompatDrawPath;
    materialTypes: string[];
    firstFrame: number;
    lastFrame: number;
    framesSeen: number;
}

export interface CompatFrameDrift {
    frame: number;
    addedFindings: number;
    resolvedFindings: number;
    objectCount: number;
}

export interface CompatAuditReport {
    schemaVersion: 1;
    framesAnalyzed: number;
    totalObjects: number;
    drawPaths: Record<CompatDrawPath, number>;
    counts: {
        info: number;
        warning: number;
        error: number;
    };
    findings: CompatFinding[];
    drift: CompatFrameDrift[];
}

export declare class CompatAuditor {
    beginFrame(frameIndex: number): void;
    recordObject(name: string, drawPath: CompatDrawPath, materialTypes: readonly string[]): void;
    recordFinding(input: CompatFindingInput): void;
    endFrame(): void;
    report(): CompatAuditReport;
    reset(): void;
}

export interface LuciaRendererOptions {
    /** The canvas to draw into; a new one when left out (append `renderer.domElement` to the page). */
    canvas?: HTMLCanvasElement;
    /** An engine the page already made: the renderer draws through it and takes its canvas. Do not call its `run`. */
    engine?: Engine;
    /** Where the engine module is served (EngineOptions.coreUrl). */
    coreUrl?: string;
    threads?: ThreadsOption;
    /** Enables structured compatibility and scene-health auditing from the first render. */
    audit?: boolean;
}

/** three.js `Vector4`, which the viewport and scissor calls take and write. */
export interface LuciaVector4 { x: number; y: number; z: number; w: number; set(x: number, y: number, z: number, w: number): unknown }
/** three.js `Vector2`, which getSize and getDrawingBufferSize write. */
export interface LuciaVector2 { set(x: number, y: number): unknown }

/**
 * Draws a three.js scene with the engine, in the place of three.js's WebGLRenderer. The
 * application keeps its three.js objects; each `render` writes what changed to the engine and
 * records a view into the canvas or a render target. When the JS task ends, one engine frame
 * draws the task's views in order. docs/development/threejs-compatibility.mdx lists the
 * supported three.js features and the differences that stay.
 */
export declare class LuciaRenderer {
    constructor(options?: LuciaRendererOptions);
    readonly domElement: HTMLCanvasElement;
    /** The linear exposure of the picture (three.js toneMappingExposure). */
    toneMappingExposure: number;
    /** `enabled` false turns every light's shadows off; the engine picks the shadow technique. */
    readonly shadowMap: { enabled: boolean; autoUpdate: boolean; needsUpdate: boolean; type: number };
    /** Kept for three.js code that sets them; the engine's own color pipeline applies. */
    outputColorSpace: string;
    toneMapping: number;
    /** Whether a render clears its destination first. Without it the render composites over what the destination holds. */
    autoClear: boolean;
    /** With autoClear: whether the clear covers color. */
    autoClearColor: boolean;
    /** Kept for three.js code; each render has its own depth and stencil. */
    autoClearDepth: boolean;
    autoClearStencil: boolean;
    /** three.js `xr`, which PMREMGenerator turns off and on; the renderer has no XR. */
    readonly xr: { enabled: boolean };
    readonly info: { render: { frame: number } };
    /** The engine behind the renderer, for engine features three.js has no API for; null before init resolves. */
    readonly lucia: Engine | null;
    /** Starts the engine on `domElement`, which must be in the page and have a size. render and setAnimationLoop call it. */
    init(): Promise<this>;
    /**
     * Writes the scene to the engine and records a view of it through `camera` into the render
     * target, or into the canvas's viewport. The engine draws the task's views in one frame when the
     * task ends, so a render target that a material samples shows the render of the same task.
     * Before init resolves, starts it and draws nothing. PMREMGenerator results light the scene as
     * `scene.environment` with their source image. After `dispose()`, render throws an
     * `LuciaError` whose code is `'Disposed'`.
     */
    render(scene: object, camera: object): void;
    /** Calls `loop` once per animation frame with the time in milliseconds; null stops it. */
    setAnimationLoop(loop: ((time: number) => void) | null): void;
    /** Sets the canvas's CSS size; the engine sizes the drawing buffer from it. The viewport becomes the whole canvas. */
    setSize(width: number, height: number, updateStyle?: boolean): void;
    /** Writes the canvas's CSS size into `target`. */
    getSize<T extends LuciaVector2>(target: T): T;
    /** Writes the canvas's drawing-buffer size in pixels into `target`. */
    getDrawingBufferSize<T extends LuciaVector2>(target: T): T;
    /** The rect of the canvas that later canvas renders draw into, in CSS pixels from the bottom left. */
    setViewport(x: number | LuciaVector4, y?: number, width?: number, height?: number): void;
    getViewport<T extends LuciaVector4>(target: T): T;
    /** The rect of the canvas that later canvas renders may write while the scissor test is on, in CSS pixels from the bottom left. */
    setScissor(x: number | LuciaVector4, y?: number, width?: number, height?: number): void;
    getScissor<T extends LuciaVector4>(target: T): T;
    setScissorTest(enabled: boolean): void;
    getScissorTest(): boolean;
    /** Writes the viewport the next render draws into, in pixels from the bottom left, into `target`. */
    getCurrentViewport<T extends LuciaVector4>(target: T): T;
    /** Kept for three.js code; the engine draws at the device's pixel ratio within its pixel cap. */
    setPixelRatio(ratio: number): void;
    getPixelRatio(): number;
    /** The background when the scene has none and the color a clear writes: a three.js Color, or an sRGB hex number. `alpha` is the clear alpha. */
    setClearColor(color: { r: number; g: number; b: number } | number, alpha?: number): void;
    /** Writes the clear color's linear r, g and b into `target`, a three.js Color, and returns it. */
    getClearColor<T extends { r: number; g: number; b: number }>(target: T): T;
    setClearAlpha(alpha: number): void;
    getClearAlpha(): number;
    /** Clears the destination of the next render first when `color` is set; depth and stencil are each render's own. */
    clear(color?: boolean, depth?: boolean, stencil?: boolean): void;
    clearColor(): void;
    /** Kept for three.js code; each render has its own depth. */
    clearDepth(): void;
    /** Kept for three.js code; each render has its own stencil. */
    clearStencil(): void;
    /**
     * The render target later renders draw into; null draws into the canvas. A WebGLRenderTarget
     * draws; a cube, 3D, array or multiple render target is not drawn.
     */
    setRenderTarget(target: { texture: object } | null, activeCubeFace?: number, activeMipmapLevel?: number): void;
    getRenderTarget(): { texture: object } | null;
    getActiveCubeFace(): number;
    getActiveMipmapLevel(): number;
    /** Kept for three.js code; the engine compiles its own programs. */
    compile(): void;
    /** Kept for three.js code; the engine makes a render target at its first use. */
    initRenderTarget(target?: object): void;
    /** Stops the animation loop and the engine; resolves when the engine is gone. */
    dispose(): Promise<void>;
    /** Enables or disables structured compatibility and scene-health auditing. */
    setCompatAuditEnabled(enabled: boolean): void;
    /** Returns the accumulated compatibility audit report, or null while auditing is disabled. */
    getCompatReport(): CompatAuditReport | null;
    /** Clears accumulated audit findings, object summaries, and drift history. */
    resetCompatAudit(): void;
}

/**
 * What went wrong, so a page can branch on it. `'NoWebGPU'`: the browser has no WebGPU.
 * `'VersionMismatch'`: the library and the engine module are from different releases.
 * `'Engine'`: the engine refused a call; the message is the engine's. `'CallOrder'`: a call
 * broke the library's call order (for example a field write while the engine is starting).
 * `'Disposed'`: the engine or the entity was disposed or destroyed. `'InvalidArgument'`: a
 * component, field or value the engine does not have (a misspelled field, an unknown
 * enumerator).
 */
export type LuciaErrorCode = 'NoWebGPU' | 'VersionMismatch' | 'Engine' | 'CallOrder' | 'Disposed' | 'InvalidArgument';

/** Every error the library throws or rejects with. The message states the fix. */
export declare class LuciaError extends Error {
    constructor(code: LuciaErrorCode, message: string);
    readonly code: LuciaErrorCode;
}

export interface ClusterLodPageDescriptor {
    pageIndex: number;
    lodLevel: number;
    offset: number;
    byteLength: number;
    vertexBytes: number;
    indexBytes: number;
    fnv1a64?: string;
    crc32?: string;
    boundsMin?: [number, number, number];
    boundsMax?: [number, number, number];
    url?: string;
}

export interface ClusterLodManifest {
    format?: string;
    version?: number;
    containerUrl?: string;
    pageCount: number;
    pages: ClusterLodPageDescriptor[];
}

export interface ClusterLodResidencyStats {
    residentPages: number;
    residentBytes: number;
    queuedBytes: number;
    evictedPages: number;
    droppedPages: number;
    budgetBytes: number;
    pageCount: number;
    assetCount: number;
}

export interface ClusterLodTarget {
    name?: string;
    userData?: Record<string, unknown>;
}

export interface ClusterLodStreamOptions {
    abi: unknown;
    manifest: ClusterLodManifest;
    byteBudget: number;
    maxConcurrency?: number;
    fetch?: typeof globalThis.fetch;
    onPageLoaded?: (page: ClusterLodPageDescriptor, payload: Uint8Array) => void;
    onPageEvicted?: (pageIndex: number) => void;
    target?: ClusterLodTarget;
}

/**
 * Progressive ClusterLOD page streamer for Three.js meshes and groups. Fetches pages with a
 * concurrency cap, enforces LRU eviction under a byte budget, forwards payloads through the
 * WebLibrary C ABI, and reports residency statistics.
 */
export declare class ClusterLodStream {
    constructor(options: ClusterLodStreamOptions);
    readonly handle: number;
    readonly disposed: boolean;
    isPageResident(pageIndex: number): boolean;
    requestPages(pageIndices: readonly number[]): Promise<ClusterLodResidencyStats>;
    evictPage(pageIndex: number): void;
    getStats(): ClusterLodResidencyStats;
    abort(): void;
    dispose(): void;
}

export interface Vec2 {
    x: number;
    y: number;
}

export interface Quat {
    w: number;
    x: number;
    y: number;
    z: number;
}

export declare const SdfOpcode: {
    readonly Sphere: 0;
    readonly Box: 1;
    readonly Capsule: 2;
    readonly Torus: 3;
    readonly Union: 4;
    readonly Subtract: 5;
    readonly Intersect: 6;
    readonly SmoothUnion: 7;
    readonly Transform: 8;
    readonly MaterialTag: 9;
    readonly RoundedBox: 10;
    readonly Cylinder: 11;
    readonly SmoothSubtract: 12;
    readonly SmoothIntersect: 13;
    readonly ChamferUnion: 14;
    readonly ChamferSubtract: 15;
    readonly ChamferIntersect: 16;
    readonly Bend: 17;
    readonly Twist: 18;
    readonly GridRepeat: 19;
    readonly PolarRepeat: 20;
    readonly Extrude: 21;
    readonly Revolve: 22;
    readonly Sweep: 23;
};

export type SdfOpcodeValue = (typeof SdfOpcode)[keyof typeof SdfOpcode];

export declare const SdfBrushMode: {
    readonly Add: 'add';
    readonly Subtract: 'subtract';
    readonly SmoothAdd: 'smoothAdd';
    readonly SmoothSubtract: 'smoothSubtract';
};

export type SdfBrushModeValue = (typeof SdfBrushMode)[keyof typeof SdfBrushMode];

export interface SdfRecord {
    opcode: SdfOpcodeValue;
    materialId: number;
    endIndex: number;
    params: [number, number, number, number];
    invQuat: [number, number, number, number];
}

export interface SdfProgram {
    records: SdfRecord[];
    profiles: Vec2[][];
    sweepPaths: Vec3[][];
}

export interface SdfEvalResult {
    distance: number;
    materialId: number;
}

export interface SdfSculptBrush {
    mode: SdfBrushModeValue;
    center: Vec3;
    radius: number;
    blendRadius?: number;
    strength?: number;
    materialId?: number;
}

export interface DualContourSettings {
    boundsMin: Vec3;
    boundsMax: Vec3;
    resolution?: number;
    qefRegularization?: number;
    clampToCellBounds?: boolean;
    rootFindIterations?: number;
    normalEpsilon?: number;
    dropDegenerateTriangles?: boolean;
    degenerateAreaEpsilon?: number;
}

export interface DualContourStats {
    activeCells: number;
    clampedVertices: number;
    emittedQuads: number;
    droppedDegenerateTriangles: number;
    droppedZeroQuads: number;
}

export interface DualContourMeshData {
    positions: Float32Array;
    normals: Float32Array;
    uvs: Float32Array;
    indices: Uint32Array;
    materialIds: Uint32Array;
    stats: DualContourStats;
}

export interface MeshTopologyStats {
    boundaryEdges: number;
    nonManifoldEdges: number;
    inconsistentEdges: number;
    degenerateTriangles: number;
    isWatertight: boolean;
}

export interface QefSample {
    position: Vec3;
    normal: Vec3;
}

export interface QefSolveResult {
    position: Vec3;
    residual: number;
    clamped: boolean;
    sampleCount: number;
}

export interface BufferAttributeLike {
    array: ArrayLike<number>;
    itemSize: number;
}

export interface BufferGeometryLike {
    setAttribute(name: string, attribute: BufferAttributeLike): unknown;
    setIndex(index: ArrayLike<number> | BufferAttributeLike): unknown;
    computeBoundingBox?(): unknown;
    computeBoundingSphere?(): unknown;
}

export interface ThreeGeometryConstructors<TGeometry extends BufferGeometryLike = BufferGeometryLike> {
    BufferGeometry: new () => TGeometry;
    BufferAttribute: new (array: Float32Array | Uint32Array, itemSize: number) => BufferAttributeLike;
}

export declare class SdfSceneBuilder {
    sphere(radius: number, materialId?: number): this;
    box(halfExtents: Vec3, materialId?: number): this;
    roundedBox(halfExtents: Vec3, cornerRadius: number, materialId?: number): this;
    capsule(halfHeight: number, radius: number, materialId?: number): this;
    cylinder(halfHeight: number, radius: number, bevelRadius?: number, materialId?: number): this;
    torus(majorRadius: number, minorRadius: number, materialId?: number): this;
    extrude(profile: readonly Vec2[], halfDepth: number, bevelRadius?: number, materialId?: number): this;
    revolve(profile: readonly Vec2[], radialOffset?: number, bevelRadius?: number, materialId?: number): this;
    sweep(pathPoints: readonly Vec3[], radius: number, closed?: boolean, materialId?: number): this;
    beginUnion(): this;
    beginSubtract(): this;
    beginIntersect(): this;
    beginSmoothUnion(blendRadiusK: number): this;
    beginSmoothSubtract(blendRadiusK: number): this;
    beginSmoothIntersect(blendRadiusK: number): this;
    beginChamferUnion(chamferSize: number): this;
    beginChamferSubtract(chamferSize: number): this;
    beginChamferIntersect(chamferSize: number): this;
    beginTransform(translation: Vec3, rotation?: Quat, uniformScale?: number): this;
    beginMaterialTag(materialId: number): this;
    beginBend(curvaturePerMeter: number): this;
    beginTwist(radiansPerMeter: number): this;
    beginGridRepeat(period: Vec3, halfRepeatCount?: Vec3): this;
    beginPolarRepeat(sectorCount: number): this;
    end(): this;
    build(): SdfProgram;
}

export declare function finalizeSdfProgram(program: SdfProgram): void;
export declare function isSdfProgramValid(program: SdfProgram): boolean;
export declare function evaluateSdfProgram(program: SdfProgram, point: Vec3): SdfEvalResult;
export declare function estimateSdfNormal(program: SdfProgram, point: Vec3, epsilon?: number): Vec3;
export declare function applySculptBrush(baseProgram: SdfProgram, brush: SdfSculptBrush): SdfProgram;
export declare function solveHermiteQef(
    samples: readonly QefSample[],
    cellMin: Vec3,
    cellMax: Vec3,
    regularization?: number,
    clampToCellBounds?: boolean,
): QefSolveResult;
export declare function extractDualContourMesh(
    program: SdfProgram,
    rawSettings: DualContourSettings,
): DualContourMeshData;
export declare function analyzeMeshTopology(
    mesh: Pick<DualContourMeshData, 'positions' | 'indices'>,
): MeshTopologyStats;
export declare function createThreeBufferGeometry<TGeometry extends BufferGeometryLike>(
    mesh: DualContourMeshData,
    constructors: ThreeGeometryConstructors<TGeometry>,
): TGeometry;

export declare const ValueKind: {
    readonly Null: 0;
    readonly Bool: 1;
    readonly Int64: 2;
    readonly Float64: 3;
    readonly String: 4;
    readonly Bytes: 5;
};
export type ValueKind = (typeof ValueKind)[keyof typeof ValueKind];

export declare const TransactionStatus: {
    readonly Committed: 0;
    readonly Conflict: 1;
    readonly InvalidPath: 2;
    readonly SchemaMismatch: 3;
    readonly Aborted: 4;
    readonly NoActiveScope: 5;
};
export type TransactionStatus = (typeof TransactionStatus)[keyof typeof TransactionStatus];

export type StateValue =
    | { readonly kind: typeof ValueKind.Null }
    | { readonly kind: typeof ValueKind.Bool; readonly value: boolean }
    | { readonly kind: typeof ValueKind.Int64; readonly value: bigint }
    | { readonly kind: typeof ValueKind.Float64; readonly value: number }
    | { readonly kind: typeof ValueKind.String; readonly value: string }
    | { readonly kind: typeof ValueKind.Bytes; readonly value: Uint8Array };

export interface SchemaField {
    readonly path: string;
    readonly kind: ValueKind;
}

export interface ChangeEvent {
    readonly path: string;
    readonly pathHash: bigint;
    readonly version: bigint;
    readonly removed: boolean;
    readonly previousValue: StateValue;
    readonly newValue: StateValue;
}

export interface TransactionResult {
    readonly status: TransactionStatus;
    readonly commitVersion: bigint;
    readonly conflictPath: string;
    readonly expectedVersion: bigint;
    readonly actualVersion: bigint;
}

export interface ReplayFrameRecord {
    readonly tick: bigint;
    readonly inputBytes: Uint8Array;
    readonly stateDigest: bigint;
    readonly rngState: bigint;
    readonly frameDigest: bigint;
}

export interface ReplayDesyncReport {
    readonly diverged: boolean;
    readonly schemaMismatch: boolean;
    readonly seedMismatch: boolean;
    readonly tickRateMismatch: boolean;
    readonly lengthMismatch: boolean;
    readonly firstDivergentTick: bigint;
    readonly expectedDigest: bigint;
    readonly actualDigest: bigint;
    readonly expectedRngState: bigint;
    readonly actualRngState: bigint;
}

export type ChangeListener = (events: readonly ChangeEvent[]) => void;

export declare function nullValue(): StateValue;
export declare function boolValue(value: boolean): StateValue;
export declare function int64Value(value: bigint): StateValue;
export declare function float64Value(value: number): StateValue;
export declare function stringValue(value: string): StateValue;
export declare function bytesValue(value: Uint8Array): StateValue;
export declare function isValidStatePath(path: string): boolean;
export declare function computeSchemaDigest(fields: readonly SchemaField[]): bigint;

export declare class TickClock {
    constructor(tickRateHz?: number, startTick?: bigint);
    reset(startTick?: bigint): void;
    advanceTicks(count?: bigint): bigint;
    advanceNanoseconds(deltaNs: bigint): bigint;
    readonly tick: bigint;
    readonly tickRateHz: number;
    readonly subTickRemainder: bigint;
    readonly fixedDeltaSeconds: number;
}

export declare class DeterministicRng {
    static readonly kDefaultSeed: bigint;
    constructor(seed?: bigint);
    seed(seed: bigint): void;
    nextU64(): bigint;
    nextU32(): number;
    nextUnitFloat64(): number;
    nextRange(minInclusive: bigint, maxExclusive: bigint): bigint;
    state: bigint;
}

export declare class Transaction {
    readonly owner: TransactionalState;
    readonly baseVersion: bigint;
    constructor(owner: TransactionalState, baseVersion: bigint);
    read(path: string): StateValue | undefined;
    expectVersion(path: string, expectedVersion: bigint): TransactionStatus;
    write(path: string, value: StateValue): TransactionStatus;
    remove(path: string): TransactionStatus;
    beginAttempt(): number;
    commitAttempt(): boolean;
    rollbackAttempt(): boolean;
    attempt(operation: () => boolean): boolean;
    readonly attemptDepth: number;
    readonly isCommitted: boolean;
    readonly hasPendingWrites: boolean;
}

export declare class TransactionalState {
    setSchema(fields: readonly SchemaField[], expectedDigest?: bigint): boolean;
    clearSchema(): void;
    readonly hasSchema: boolean;
    readonly schemaDigest: bigint;
    validateSchemaDigest(expectedDigest: bigint): boolean;
    beginTransaction(): Transaction;
    tryCommit(transaction: Transaction): TransactionResult;
    get(path: string): StateValue | undefined;
    getVersion(path: string): bigint;
    readonly storeVersion: bigint;
    readonly entryCount: number;
    getSortedPaths(): string[];
    computeStateDigest(): bigint;
    addListener(pathPrefix: string, callback: ChangeListener): bigint;
    removeListener(listenerId: bigint): boolean;
}

export declare class ReplayVerifier {
    constructor(seed?: bigint, schemaDigest?: bigint, tickRateHz?: number);
    reset(seed: bigint, schemaDigest: bigint, tickRateHz?: number): void;
    recordFrame(tick: bigint, inputBytes: Uint8Array, stateDigest: bigint, rngState: bigint): bigint;
    verify(actual: ReplayVerifier): ReplayDesyncReport;
    verifyFrame(
        frameIndex: number,
        tick: bigint,
        inputBytes: Uint8Array,
        stateDigest: bigint,
        rngState: bigint,
    ): ReplayDesyncReport;
    validateSchemaDigest(expectedSchemaDigest: bigint): boolean;
    serialize(): Uint8Array;
    deserialize(data: Uint8Array): boolean;
    readonly seed: bigint;
    readonly schemaDigest: bigint;
    readonly tickRateHz: number;
    readonly rollingDigest: bigint;
    readonly frameCount: number;
    readonly frames: readonly ReplayFrameRecord[];
}
