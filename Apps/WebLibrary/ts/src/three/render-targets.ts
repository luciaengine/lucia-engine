// three.js render targets as engine render targets: one page texture of kind render target per
// render target's texture, made at the target's first use (a render into it or a material that
// samples it) at the texture's image size. A material slot binds it like any page texture, and the
// views a frame records into it write it. three.js `setSize` disposes the target after it changes
// the size: the engine target then takes the new size and keeps its handle. `dispose()` at the same
// size releases it.

import type { Bridge } from '../bridge.js';
import { kTextureDescBytes, readsMips } from './texture-cache.js';
import type { ThreeRenderTarget, ThreeTexture } from './three-types.js';

const kUnsignedByteType = 1009;
const kFloatType = 1015;
const kHalfFloatType = 1016;
const kSrgbColorSpace = 'srgb';

/** The engine formats of a render target, as PageTextureFormat numbers them. */
enum TargetFormat {
    Rgba8 = 0,
    Rgba16Float = 1,
}

interface TargetEntry {
    handle: number;
    width: number;
    height: number;
    onDispose: () => void;
    /** The render targets whose dispose the entry listens to. */
    targets: Set<ThreeRenderTarget>;
}

function imageSizeOf(texture: ThreeTexture): { width: number; height: number } {
    const image = texture.image as { width?: number; height?: number } | null;
    return { width: Math.max(1, Math.floor(image?.width ?? 1)), height: Math.max(1, Math.floor(image?.height ?? 1)) };
}

export class RenderTargets {
    private readonly m_Bridge: Bridge;
    private readonly m_Entries = new Map<ThreeTexture, TargetEntry>();
    private readonly m_Warned = new Set<string>();

    constructor(bridge: Bridge) {
        this.m_Bridge = bridge;
    }

    /** The engine render target of `texture`, the texture of a render target, made or resized to its image size. */
    handle(texture: ThreeTexture): number {
        const { width, height } = imageSizeOf(texture);
        const entry = this.m_Entries.get(texture);
        if (!entry) return this.create(texture, width, height).handle;
        if (entry.width !== width || entry.height !== height) this.resize(entry, width, height);
        return entry.handle;
    }

    /** The engine render target that a render into `target` writes. */
    handleOf(target: ThreeRenderTarget): number {
        const handle = this.handle(target.texture);
        const entry = this.m_Entries.get(target.texture)!;
        if (!entry.targets.has(target)) {
            entry.targets.add(target);
            target.addEventListener('dispose', entry.onDispose);
        }
        return handle;
    }

    /** Forgets every render target without releasing it: the engine is gone. */
    abandon(): void {
        for (const [texture, entry] of this.m_Entries) this.unlisten(texture, entry);
        this.m_Entries.clear();
    }

    private create(texture: ThreeTexture, width: number, height: number): TargetEntry {
        const abi = this.m_Bridge.abi;
        const half = texture.type === kHalfFloatType || texture.type === kFloatType;
        if (!half && texture.type !== kUnsignedByteType) {
            this.warn(`type ${texture.type}`, `a render target of type ${texture.type} stores RGBA8; use UnsignedByteType, HalfFloatType or FloatType`);
        }
        const format = half ? TargetFormat.Rgba16Float : TargetFormat.Rgba8;
        const srgb = format === TargetFormat.Rgba8 && texture.colorSpace === kSrgbColorSpace;
        const desc = this.m_Bridge.scratch(kTextureDescBytes);
        new Uint32Array(abi.HEAPU8.buffer, desc, kTextureDescBytes / 4).set(
            [width, height, srgb ? 1 : 0, 0, readsMips(texture) ? 1 : 0, format, 0, 0]);
        const handle = abi.ge_render_target_create(desc);
        if (handle === 0) throw this.m_Bridge.failure('LuciaRenderer.render');
        const entry: TargetEntry = { handle, width, height, onDispose: () => this.onDispose(texture), targets: new Set() };
        texture.addEventListener('dispose', entry.onDispose);
        this.m_Entries.set(texture, entry);
        return entry;
    }

    private resize(entry: TargetEntry, width: number, height: number): void {
        this.m_Bridge.check(this.m_Bridge.abi.ge_render_target_resize(entry.handle, width, height), 'WebGLRenderTarget.setSize');
        entry.width = width;
        entry.height = height;
    }

    /** setSize disposes its target after the size changes: a new size resizes, the same size releases. */
    private onDispose(texture: ThreeTexture): void {
        const entry = this.m_Entries.get(texture);
        if (!entry) return;
        const { width, height } = imageSizeOf(texture);
        if (entry.width !== width || entry.height !== height) {
            this.resize(entry, width, height);
            return;
        }
        this.unlisten(texture, entry);
        this.m_Entries.delete(texture);
        this.m_Bridge.check(this.m_Bridge.abi.ge_texture_destroy(entry.handle), 'WebGLRenderTarget.dispose');
    }

    private unlisten(texture: ThreeTexture, entry: TargetEntry): void {
        texture.removeEventListener('dispose', entry.onDispose);
        for (const target of entry.targets) target.removeEventListener('dispose', entry.onDispose);
    }

    private warn(key: string, message: string): void {
        if (this.m_Warned.has(key)) return;
        this.m_Warned.add(key);
        console.warn(`LuciaRenderer: ${message}.`);
    }
}
