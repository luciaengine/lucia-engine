// LuciaRenderer: the engine in the place of three.js's WebGLRenderer. The application keeps its
// three.js scene, camera, geometries, materials and lights; each render writes what changed to
// the engine and runs one engine frame. A render into a render target draws nothing: it records
// PMREMGenerator's source draws (pmrem-sources.ts), so its results can light the scene.

import type { Engine as EngineApi, ThreadsOption } from '../../opengine.js';
import { Engine, type EngineImpl } from '../engine.js';
import { OpenEngineError } from '../errors.js';
import { PmremSources } from './pmrem-sources.js';
import { SceneSync } from './scene-sync.js';
import type { ThreeCamera, ThreeColor, ThreeRenderTarget, ThreeScene } from './three-types.js';

export interface LuciaRendererOptions {
    /** The canvas to draw into; a new one when left out (append `renderer.domElement` to the page). */
    canvas?: HTMLCanvasElement;
    /** An engine the page already made: the renderer draws through it and takes its canvas. */
    engine?: EngineApi;
    /** Where the engine module is served (EngineOptions.coreUrl). */
    coreUrl?: string;
    /** EngineOptions.threads. */
    threads?: ThreadsOption;
}

type AnimationLoop = (time: number) => void;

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
    /** Kept for three.js code that sets it, such as PMREMGenerator; the engine clears each frame itself. */
    autoClear = true;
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
    private m_Disposed = false;
    private m_RenderTarget: ThreeRenderTarget | null = null;
    private m_ActiveCubeFace = 0;
    private m_ActiveMipmapLevel = 0;
    private readonly m_Pmrem = new PmremSources();

    constructor(options: LuciaRendererOptions = {}) {
        this.m_Options = options;
        const engine = options.engine as EngineImpl | undefined;
        this.domElement = engine?.canvas ?? options.canvas ?? document.createElement('canvas');
        if (engine) this.adopt(engine);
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
     * Writes the scene to the engine and draws one frame. Before init resolves, starts it and draws
     * nothing. With a render target set it draws nothing and records PMREMGenerator's source draws.
     */
    render(scene: ThreeScene, camera: ThreeCamera): void {
        if (this.m_Disposed) throw new OpenEngineError('Disposed', 'LuciaRenderer.render was called after dispose().');
        if (this.m_RenderTarget) {
            this.m_Pmrem.record(this.m_RenderTarget.texture, scene);
            return;
        }
        if (!this.m_Engine || !this.m_Sync) {
            void this.init();
            return;
        }
        this.m_Sync.sync(scene, camera, {
            exposure: this.toneMappingExposure, shadows: this.shadowMap.enabled, clearColor: this.m_ClearColor,
            height: this.domElement.clientHeight, pixelRatio: this.domElement.height / Math.max(1, this.domElement.clientHeight),
        });
        this.m_Engine.tick('LuciaRenderer.render');
        this.info.render.frame++;
    }

    /** Calls `loop` once per animation frame with the time in milliseconds; null stops it. */
    setAnimationLoop(loop: AnimationLoop | null): void {
        this.m_Loop = loop;
        cancelAnimationFrame(this.m_LoopHandle);
        if (!loop) return;
        const frame = (time: number) => {
            if (this.m_Loop !== loop || this.m_Disposed) return;
            this.m_LoopHandle = requestAnimationFrame(frame);
            if (this.m_Engine) loop(time);
        };
        void this.init().then(() => { this.m_LoopHandle = requestAnimationFrame(frame); });
    }

    /** Sets the canvas's CSS size; the engine sizes the drawing buffer from it. */
    setSize(width: number, height: number, updateStyle = true): void {
        if (updateStyle) {
            this.domElement.style.width = `${width}px`;
            this.domElement.style.height = `${height}px`;
        }
        this.m_Engine?.resize();
    }

    /** Kept for three.js code; the engine draws at the device's pixel ratio within its pixel cap. */
    setPixelRatio(ratio: number): void {
        this.m_PixelRatio = ratio;
    }

    getPixelRatio(): number {
        return this.m_PixelRatio;
    }

    /** The color of the background when the scene has none: a three.js Color (linear), or an sRGB hex number. */
    setClearColor(color: ThreeColor | number): void {
        this.m_ClearColor = typeof color === 'number' ? linearFromSrgbHex(color) : { r: color.r, g: color.g, b: color.b };
    }

    /** The clear color as a three.js Color writes it: `target` takes its linear r, g and b. */
    getClearColor<T extends ThreeColor>(target: T): T {
        target.r = this.m_ClearColor.r;
        target.g = this.m_ClearColor.g;
        target.b = this.m_ClearColor.b;
        return target;
    }

    /** The target later renders go to; null draws to the canvas. Render targets draw nothing yet. */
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

    /** Stops the animation loop and the engine; resolves when the engine is gone. */
    async dispose(): Promise<void> {
        if (this.m_Disposed) return;
        this.m_Disposed = true;
        this.setAnimationLoop(null);
        await this.m_Init?.catch(() => undefined);
        this.m_Sync?.abandon();
        await this.m_Engine?.dispose();
    }

    private async start(): Promise<this> {
        const { canvas, coreUrl, threads } = this.m_Options;
        const engine = await Engine.create({ canvas: canvas ?? this.domElement, coreUrl, threads });
        if (this.m_Disposed) {
            await engine.dispose();
            throw new OpenEngineError('Disposed', 'LuciaRenderer.dispose() ran before init finished.');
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
        this.m_Sync = new SceneSync(engine.scene, this.m_Pmrem);
    }
}
