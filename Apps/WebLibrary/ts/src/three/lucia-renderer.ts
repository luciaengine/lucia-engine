// LuciaRenderer: the engine in the place of three.js's WebGLRenderer. The application keeps its
// three.js scene, cameras, geometries, materials and lights. Each render writes what changed to
// the engine and records a view: its camera, the canvas or a render target, the viewport, the
// scissor and the clear (frame-recorder.ts). At the end of the JS task one engine frame draws the
// task's views in record order, so a view samples what an earlier view wrote into a render target.
// A render into a PMREMGenerator target draws nothing: it records the generator's source draws
// (pmrem-sources.ts), so its results can light the scene.

import type { Engine as EngineApi, ThreadsOption } from '../../lucia.js';
import { Engine, type EngineImpl } from '../engine.js';
import { LuciaError } from '../errors.js';
import { CameraCache } from './camera-cache.js';
import { CompatAuditor, type CompatAuditReport } from './compat-auditor.js';
import { FrameRecorder, type FrameView, type ViewRect } from './frame-recorder.js';
import { PmremSources } from './pmrem-sources.js';
import { RenderTargets } from './render-targets.js';
import { SceneSync } from './scene-sync.js';
import { kThreeCubeUVMapping, type ThreeCamera, type ThreeColor, type ThreeRenderTarget, type ThreeScene,
    type ThreeVector4 } from './three-types.js';

export interface LuciaRendererOptions {
    /** The canvas to draw into; a new one when left out (append `renderer.domElement` to the page). */
    canvas?: HTMLCanvasElement;
    /** An engine the page already made: the renderer draws through it and takes its canvas. */
    engine?: EngineApi;
    /** Where the engine module is served (EngineOptions.coreUrl). */
    coreUrl?: string;
    /** EngineOptions.threads. */
    threads?: ThreadsOption;
    /** Enables structured compatibility and scene-health auditing from the first render. */
    audit?: boolean;
}

type AnimationLoop = (time: number) => void;

/** three.js `Vector4`, which getViewport and getScissor write. */
interface Vector4Target { set(x: number, y: number, z: number, w: number): unknown }
/** three.js `Vector2`, which getSize and getDrawingBufferSize write. */
interface Vector2Target { set(x: number, y: number): unknown }

/** A rect in three.js's convention: x, y from the bottom left, width, height. */
interface GlRect { x: number; y: number; width: number; height: number }

function rectOf(x: number | ThreeVector4, y?: number, width?: number, height?: number): GlRect {
    if (typeof x === 'object') return { x: x.x, y: x.y, width: x.z, height: x.w };
    return { x, y: y ?? 0, width: width ?? 0, height: height ?? 0 };
}

/** A render target's rect (pixels, row 0 the bottom) as the engine reads it: row 0 is the bottom too. */
function targetRect(rect: ThreeVector4): ViewRect {
    return [Math.round(rect.x), Math.round(rect.y), Math.round(rect.z), Math.round(rect.w)];
}

/** three.js `Color.setHex`, without three: an sRGB hex to linear RGB. */
function linearFromSrgbHex(hex: number): ThreeColor {
    const toLinear = (c: number) => (c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4);
    return { r: toLinear(((hex >> 16) & 255) / 255), g: toLinear(((hex >> 8) & 255) / 255), b: toLinear((hex & 255) / 255) };
}

export class LuciaRenderer {
    readonly domElement: HTMLCanvasElement;
    /** three.js `toneMappingExposure`: the linear exposure of the picture. */
    toneMappingExposure = 1;
    /** three.js `shadowMap`. The engine picks the shadow technique; `enabled` false turns shadows off. */
    readonly shadowMap = { enabled: true, autoUpdate: true, needsUpdate: false, type: 1 };
    /** Kept for three.js code that sets them; the engine's own color pipeline applies. */
    outputColorSpace = 'srgb';
    toneMapping = 0;
    /** Whether a render clears its destination first. Without it the render composites over what the destination holds. */
    autoClear = true;
    /** With autoClear: whether the clear covers color. Without it the render composites over what the destination holds. */
    autoClearColor = true;
    /** Kept for three.js code; each render has its own depth and stencil. */
    autoClearDepth = true;
    autoClearStencil = true;
    /** three.js `xr`, which PMREMGenerator turns off and on; the renderer has no XR. */
    readonly xr = { enabled: false };
    readonly info = { render: { frame: 0 } };

    private readonly m_Options: LuciaRendererOptions;
    private m_Engine: EngineImpl | null = null;
    private m_Init: Promise<this> | null = null;
    private m_Sync: SceneSync | null = null;
    private m_Loop: AnimationLoop | null = null;
    private m_LoopHandle = 0;
    private m_PixelRatio = 1;
    private m_ClearColor: ThreeColor = { r: 0, g: 0, b: 0 };
    private m_ClearAlpha = 1;
    /** A clear() of color that the next render applies. */
    private m_ClearRequested = false;
    private m_Disposed = false;
    private m_RenderTarget: ThreeRenderTarget | null = null;
    private m_ActiveCubeFace = 0;
    private m_ActiveMipmapLevel = 0;
    /** The canvas viewport and scissor in CSS pixels from the bottom left; null is the whole canvas. */
    private m_Viewport: GlRect | null = null;
    private m_Scissor: GlRect | null = null;
    private m_ScissorTest = false;
    private readonly m_Pmrem = new PmremSources();
    private m_Targets: RenderTargets | null = null;
    private m_Cameras: CameraCache | null = null;
    private m_Recorder: FrameRecorder | null = null;
    /** The scene the task's renders draw; null before the task's first render. */
    private m_TaskScene: ThreeScene | null = null;
    /** The views the task has recorded, to find a view with no clear over an earlier one. */
    private readonly m_TaskViews: FrameView[] = [];
    private readonly m_Warned = new Set<string>();
    private m_Auditor: CompatAuditor | null = null;

    constructor(options: LuciaRendererOptions = {}) {
        this.m_Options = options;
        const engine = options.engine as EngineImpl | undefined;
        this.domElement = engine?.canvas ?? options.canvas ?? document.createElement('canvas');
        if (options.audit) this.m_Auditor = new CompatAuditor();
        if (engine) this.adopt(engine);
    }

    /** Enables or disables structured compatibility and scene-health auditing. */
    setCompatAuditEnabled(enabled: boolean): void {
        if (enabled) {
            this.m_Auditor ??= new CompatAuditor();
        } else {
            this.m_Auditor = null;
        }
        this.m_Sync?.setAuditor(this.m_Auditor);
    }

    /** Returns the accumulated compatibility audit report, or null while auditing is disabled. */
    getCompatReport(): CompatAuditReport | null {
        return this.m_Auditor ? this.m_Auditor.report() : null;
    }

    /** Clears accumulated audit findings, object summaries, and drift history. */
    resetCompatAudit(): void {
        this.m_Auditor?.reset();
    }

    /** The engine behind the renderer, for engine features three.js has no API for; null before init resolves. */
    get lucia(): EngineApi | null {
        return this.m_Engine;
    }

    /**
     * Starts the engine on `domElement`. The canvas must be in the page and have a size. render
     * and setAnimationLoop call it themselves; await it to know when the first frame can draw.
     */
    init(): Promise<this> {
        this.m_Init ??= this.start();
        return this.m_Init;
    }

    /**
     * Writes the scene to the engine and records a view of it through `camera` into the render
     * target, or into the canvas's viewport. The engine draws the task's views in one frame when the
     * task ends. Before init resolves, starts it and draws nothing.
     */
    render(scene: ThreeScene, camera: ThreeCamera): void {
        if (this.m_Disposed) throw new LuciaError('Disposed', 'LuciaRenderer.render was called after dispose().');
        const target = this.m_RenderTarget;
        if (target && target.texture.mapping === kThreeCubeUVMapping) {
            this.m_Pmrem.record(target.texture, scene);
            return;
        }
        if (!this.m_Engine || !this.m_Sync || !this.m_Cameras || !this.m_Recorder) {
            void this.init();
            return;
        }
        if (target && !this.drawsInto(target)) return;
        if (this.m_TaskScene && this.m_TaskScene !== scene) {
            this.warn('scenes', 'a render of a second scene in one frame is skipped; draw one scene per frame, and show or hide objects or use layers within it');
            if (this.m_Auditor) {
                this.m_Auditor.beginFrame(this.info.render.frame);
                this.m_Auditor.recordFinding({
                    code: 'LUCIA-THREE-SCENE-MULTI-RENDER',
                    stage: 'render',
                    severity: 'warning',
                    objectName: scene.name || 'Scene',
                    materialType: '',
                    message: 'A second scene render in the same frame was skipped.',
                    fix: 'Combine drawable objects into one scene per frame using visibility flags or layers.',
                });
                this.m_Auditor.endFrame();
            }
            return;
        }
        const auditor = this.m_Auditor;
        if (auditor) auditor.beginFrame(this.info.render.frame);
        try {
            this.m_TaskScene = scene;
            this.m_Sync.sync(scene, camera, {
                shadows: this.shadowMap.enabled, clearColor: this.m_ClearColor,
                height: this.domElement.clientHeight, pixelRatio: this.domElement.height / Math.max(1, this.domElement.clientHeight),
            });
            const entity = this.m_Cameras.write(camera, this.toneMappingExposure, this.info.render.frame);
            const view = this.viewOf(entity.engineId, scene, target);
            if (!view.clear && this.m_TaskViews.some((earlier) => overlaps(earlier, view))) {
                this.warn('overlay', 'a render with autoClear = false does not composite over an earlier render yet: the sky behind it is opaque and hides what it overlaps');
                if (auditor) {
                    auditor.recordFinding({
                        code: 'LUCIA-THREE-SCENE-AUTOCLEAR-OVERLAY',
                        stage: 'render',
                        severity: 'warning',
                        objectName: scene.name || 'Scene',
                        materialType: '',
                        message: 'A render with autoClear = false overlaps an earlier view and is obscured by the opaque sky.',
                        fix: 'Keep autoClear enabled or render overlays into a separate composited UI pass.',
                    });
                }
            }
            this.m_TaskViews.push(view);
            this.m_Recorder.record(view);
        } finally {
            if (auditor) auditor.endFrame();
        }
    }

    /** Calls `loop` once per animation frame with the time in milliseconds; null stops it. */
    setAnimationLoop(loop: AnimationLoop | null): void {
        this.m_Loop = loop;
        cancelAnimationFrame(this.m_LoopHandle);
        if (!loop) return;
        const frame = (time: number) => {
            if (this.m_Loop !== loop || this.m_Disposed) return;
            this.m_LoopHandle = requestAnimationFrame(frame);
            if (!this.m_Engine) return;
            loop(time);
            if (!this.m_Disposed) this.m_Recorder?.flush();
        };
        void this.init().then(() => { this.m_LoopHandle = requestAnimationFrame(frame); });
    }

    /** Sets the canvas's CSS size; the engine sizes the drawing buffer from it. The viewport becomes the whole canvas. */
    setSize(width: number, height: number, updateStyle = true): void {
        if (updateStyle) {
            this.domElement.style.width = `${width}px`;
            this.domElement.style.height = `${height}px`;
        }
        this.m_Viewport = null;
        this.m_Engine?.resize();
    }

    /** Writes the canvas's CSS size into `target`, a three.js Vector2. */
    getSize<T extends Vector2Target>(target: T): T {
        target.set(this.domElement.clientWidth, this.domElement.clientHeight);
        return target;
    }

    /** Writes the canvas's drawing-buffer size in pixels into `target`, a three.js Vector2. */
    getDrawingBufferSize<T extends Vector2Target>(target: T): T {
        target.set(this.domElement.width, this.domElement.height);
        return target;
    }

    /** The rect of the canvas that later canvas renders draw into, in CSS pixels from the bottom left. */
    setViewport(x: number | ThreeVector4, y?: number, width?: number, height?: number): void {
        this.m_Viewport = rectOf(x, y, width, height);
    }

    /** Writes the canvas viewport (CSS pixels from the bottom left) into `target`, a three.js Vector4. */
    getViewport<T extends Vector4Target>(target: T): T {
        const { x, y, width, height } = this.m_Viewport ?? this.wholeCanvas();
        target.set(x, y, width, height);
        return target;
    }

    /** The rect of the canvas that later canvas renders may write while the scissor test is on, in CSS pixels from the bottom left. */
    setScissor(x: number | ThreeVector4, y?: number, width?: number, height?: number): void {
        this.m_Scissor = rectOf(x, y, width, height);
    }

    getScissor<T extends Vector4Target>(target: T): T {
        const { x, y, width, height } = this.m_Scissor ?? this.wholeCanvas();
        target.set(x, y, width, height);
        return target;
    }

    setScissorTest(enabled: boolean): void {
        this.m_ScissorTest = enabled;
    }

    getScissorTest(): boolean {
        return this.m_ScissorTest;
    }

    /** Writes the viewport the next render draws into, in pixels from the bottom left, into `target`, a three.js Vector4. */
    getCurrentViewport<T extends Vector4Target>(target: T): T {
        const renderTarget = this.m_RenderTarget;
        if (renderTarget) {
            target.set(renderTarget.viewport.x, renderTarget.viewport.y, renderTarget.viewport.z, renderTarget.viewport.w);
            return target;
        }
        const [x, y, width, height] = this.canvasPixels(this.m_Viewport ?? this.wholeCanvas());
        target.set(x, y, width, height);
        return target;
    }

    /** Kept for three.js code; the engine draws at the device's pixel ratio within its pixel cap. */
    setPixelRatio(ratio: number): void {
        this.m_PixelRatio = ratio;
    }

    getPixelRatio(): number {
        return this.m_PixelRatio;
    }

    /**
     * The color of the background when the scene has none, and the color a clear writes: a three.js
     * Color (linear), or an sRGB hex number. `alpha` is the clear alpha.
     */
    setClearColor(color: ThreeColor | number, alpha = 1): void {
        this.m_ClearColor = typeof color === 'number' ? linearFromSrgbHex(color) : { r: color.r, g: color.g, b: color.b };
        this.m_ClearAlpha = alpha;
    }

    setClearAlpha(alpha: number): void {
        this.m_ClearAlpha = alpha;
    }

    getClearAlpha(): number {
        return this.m_ClearAlpha;
    }

    /** Clears the destination of the next render first when `color` is set; depth and stencil are each render's own. */
    clear(color = true): void {
        if (color) this.m_ClearRequested = true;
    }

    clearColor(): void {
        this.clear(true);
    }

    /** Kept for three.js code; each render has its own depth. */
    clearDepth(): void {}

    /** Kept for three.js code; each render has its own stencil. */
    clearStencil(): void {}

    /** The clear color as a three.js Color writes it: `target` takes its linear r, g and b. */
    getClearColor<T extends ThreeColor>(target: T): T {
        target.r = this.m_ClearColor.r;
        target.g = this.m_ClearColor.g;
        target.b = this.m_ClearColor.b;
        return target;
    }

    /** The render target later renders draw into; null draws into the canvas. */
    setRenderTarget(target: ThreeRenderTarget | null, activeCubeFace = 0, activeMipmapLevel = 0): void {
        this.m_RenderTarget = target;
        this.m_ActiveCubeFace = activeCubeFace;
        this.m_ActiveMipmapLevel = activeMipmapLevel;
    }

    getRenderTarget(): ThreeRenderTarget | null {
        return this.m_RenderTarget;
    }

    getActiveCubeFace(): number {
        return this.m_ActiveCubeFace;
    }

    getActiveMipmapLevel(): number {
        return this.m_ActiveMipmapLevel;
    }

    /** Kept for three.js code; the engine compiles its own programs. */
    compile(): void {}

    /** Kept for three.js code; the engine makes a render target at its first use. */
    initRenderTarget(): void {}

    /** Stops the animation loop and the engine; resolves when the engine is gone. */
    async dispose(): Promise<void> {
        if (this.m_Disposed) return;
        this.m_Disposed = true;
        this.setAnimationLoop(null);
        await this.m_Init?.catch(() => undefined);
        this.m_Recorder?.abandon();
        this.m_Sync?.abandon();
        this.m_Cameras?.abandon();
        this.m_Targets?.abandon();
        await this.m_Engine?.dispose();
    }

    private async start(): Promise<this> {
        const { canvas, coreUrl, threads } = this.m_Options;
        const engine = await Engine.create({ canvas: canvas ?? this.domElement, coreUrl, threads });
        if (this.m_Disposed) {
            await engine.dispose();
            throw new LuciaError('Disposed', 'LuciaRenderer.dispose() ran before init finished.');
        }
        this.adopt(engine as EngineImpl);
        return this;
    }

    /** Takes the engine's world for three.js: the engine's own sun goes, and the scene's lights replace it. */
    private adopt(engine: EngineImpl): void {
        this.m_Engine = engine;
        this.m_Init ??= Promise.resolve(this);
        const sun = engine.scene.sun.entity;
        engine.scene.sky.entity.writeField(engine.bridge.reflection.component('SkyEnvironment'), 'sunLight', null);
        sun.destroy();
        this.m_Targets = new RenderTargets(engine.bridge);
        this.m_Sync = new SceneSync(engine.scene, this.m_Pmrem, this.m_Targets);
        this.m_Sync.setAuditor(this.m_Auditor);
        this.m_Cameras = new CameraCache(engine.scene);
        this.m_Recorder = new FrameRecorder(engine.bridge, () => this.endFrame());
    }

    /** One engine frame draws the task's views. */
    private endFrame(): void {
        this.m_TaskScene = null;
        this.m_TaskViews.length = 0;
        this.m_Engine!.tick('LuciaRenderer.render');
        this.m_Cameras!.retire(this.info.render.frame);
        this.info.render.frame++;
    }

    /** Whether the engine draws a render into `target`; warns once for each kind it does not draw. */
    private drawsInto(target: ThreeRenderTarget): boolean {
        if (target.isWebGLCubeRenderTarget) {
            this.warn('cube', 'a render into a WebGLCubeRenderTarget (CubeCamera) is not drawn yet');
            return false;
        }
        if (target.isWebGL3DRenderTarget || target.isWebGLArrayRenderTarget || (target.textures?.length ?? 1) > 1) {
            this.warn('layers', 'a render into a 3D, array or multiple render target is not drawn; use a WebGLRenderTarget');
            return false;
        }
        if (target.depthTexture) this.warn('depthTexture', 'a render target\'s depthTexture is not written');
        if (this.m_ActiveMipmapLevel !== 0) this.warn('mip', 'a render draws into mip 0 of its target; activeMipmapLevel is ignored');
        return true;
    }

    /** The view a render records: its destination, rects and clear. */
    private viewOf(camera: bigint, scene: ThreeScene, target: ThreeRenderTarget | null): FrameView {
        const clears = (this.autoClear && this.autoClearColor) || this.m_ClearRequested;
        this.m_ClearRequested = false;
        const background = scene.background as (ThreeColor & { isColor?: boolean }) | null;
        const color = background?.isColor ? background : this.m_ClearColor;
        const alpha = background?.isColor ? 1 : this.m_ClearAlpha;
        const clear = clears ? [color.r, color.g, color.b, alpha] as const : null;
        if (target) {
            return {
                camera, target: this.m_Targets!.handleOf(target), viewport: targetRect(target.viewport),
                scissor: target.scissorTest ? targetRect(target.scissor) : null, clear, samples: target.samples > 0 ? 4 : 1,
            };
        }
        return {
            camera, target: 0, viewport: this.canvasRect(this.m_Viewport ?? this.wholeCanvas()),
            scissor: this.m_ScissorTest ? this.canvasRect(this.m_Scissor ?? this.wholeCanvas()) : null, clear, samples: 1,
        };
    }

    private wholeCanvas(): GlRect {
        return { x: 0, y: 0, width: this.domElement.clientWidth, height: this.domElement.clientHeight };
    }

    /** A rect in CSS pixels as drawing-buffer pixels, still from the bottom left (three.js's current viewport). */
    private canvasPixels(rect: GlRect): ViewRect {
        const sx = this.domElement.width / Math.max(1, this.domElement.clientWidth);
        const sy = this.domElement.height / Math.max(1, this.domElement.clientHeight);
        return [Math.round(rect.x * sx), Math.round(rect.y * sy), Math.round(rect.width * sx), Math.round(rect.height * sy)];
    }

    /** A canvas rect as the engine reads it: drawing-buffer pixels with row 0 at the top. */
    private canvasRect(rect: GlRect): ViewRect {
        const [x, y, width, height] = this.canvasPixels(rect);
        return [x, this.domElement.height - y - height, width, height];
    }

    private warn(key: string, message: string): void {
        if (this.m_Warned.has(key)) return;
        this.m_Warned.add(key);
        console.warn(`LuciaRenderer: ${message}.`);
    }
}

/** The pixels a view writes: its viewport, cut by its scissor. */
function writtenRect(view: FrameView): ViewRect {
    const [x, y, width, height] = view.viewport;
    if (!view.scissor) return view.viewport;
    const [sx, sy, sw, sh] = view.scissor;
    const left = Math.max(x, sx);
    const top = Math.max(y, sy);
    return [left, top, Math.min(x + width, sx + sw) - left, Math.min(y + height, sy + sh) - top];
}

/** Whether two views write a pixel in common of one destination. */
function overlaps(a: FrameView, b: FrameView): boolean {
    if (a.target !== b.target) return false;
    const [ax, ay, aw, ah] = writtenRect(a);
    const [bx, by, bw, bh] = writtenRect(b);
    return aw > 0 && ah > 0 && bw > 0 && bh > 0 && ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}
