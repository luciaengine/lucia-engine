// three.js textures to engine textures. A texture uploads once per use (color or normal map) and
// again when its or its source's version rises: in place at the same size, as a new engine
// texture at a new size. Textures the engine reads in another layout than three.js (roughness and
// metalness in one image, the alpha map in the base color's alpha) are derived on the page and
// cached by their sources' versions. An environment or background image uploads once more in the
// layout the engine's sky reads (environmentHandle). Every engine texture goes when a source is
// disposed. Each engine texture is also named by a GUID (pageTextureGuid), which a Skybox takes.
// The texture of a render target is the engine render target that its views write (render-targets.ts).

import type { Bridge } from '../bridge.js';
import { fnv1a64 } from '../reflection.js';
import { equirectFromCube } from './cube-equirect.js';
import { cubeFacePixelsOf, environmentPixelsOf, PixelFormat, texturePixelsOf, type TexturePixels,
    type TexturePixelsResult } from './texture-pixels.js';
import type { RenderTargets } from './render-targets.js';
import { kThreeCubeUVMapping, type ThreeTexture } from './three-types.js';

/** Bytes of the description ge_texture_create reads (PageTextureDesc, PageTextures.h). */
export const kTextureDescBytes = 32;

/** What a texture's pixels hold, as PageTextureUsage numbers it. */
export enum TextureUsage {
    Color = 0,
    Normal = 1,
}

/** three.js minification filters that read mips. */
const kMipmapFilters = new Set([1004, 1005, 1007, 1008]);
const kSrgbColorSpace = 'srgb';
/** GUID::Derive's separator between the parent GUID and the key. */
const kGuidSeparator = 0x7c;

/** The SplitMix64 output function (Hashing::SplitMix64, Types/Fnv1a.h). */
function splitMix64(value: bigint): bigint {
    const kMask = 0xffffffffffffffffn;
    value = (value + 0x9e3779b97f4a7c15n) & kMask;
    value = ((value ^ (value >> 30n)) * 0xbf58476d1ce4e5b9n) & kMask;
    value = ((value ^ (value >> 27n)) * 0x94d049bb133111ebn) & kMask;
    return value ^ (value >> 31n);
}

/**
 * The GUID that names page texture `handle` as an asset GUID names an asset, as text:
 * GUID::Derive(GUID::Null(), "web/page-texture/{handle}") (PageResourceGuid, PageRenderResources.cpp).
 */
export function pageTextureGuid(handle: number): string {
    let lower = fnv1a64(new Uint8Array(16));
    lower = fnv1a64(Uint8Array.of(kGuidSeparator), lower);
    lower = fnv1a64(new TextEncoder().encode(`web/page-texture/${handle}`), lower);
    const upper = splitMix64(lower);
    const bytes = new Uint8Array(16);
    for (let i = 0; i < 8; ++i) {
        bytes[i] = Number((lower >> BigInt(8 * i)) & 0xffn);
        bytes[8 + i] = Number((upper >> BigInt(8 * i)) & 0xffn);
    }
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    const hex = Array.from(bytes, (byte) => byte.toString(16).padStart(2, '0')).join('');
    return `${hex.slice(0, 8)}-${hex.slice(8, 12)}-${hex.slice(12, 16)}-${hex.slice(16, 20)}-${hex.slice(20)}`;
}

interface Upload {
    handle: number;
    width: number;
    height: number;
    /** The versions of the sources the pixels came from. */
    versions: string;
}

/** How an engine texture's pixels are made and described. */
interface UploadSpec {
    sources: ThreeTexture[];
    srgb: boolean;
    usage: TextureUsage;
    mips: boolean;
    pixels: () => TexturePixelsResult;
    /** What the page sees while the texture has no pixels, for the warning. */
    unusable: string;
}

const kMaterialDefault = 'a texture draws as its material\'s default';

/** A CubeTexture's faces as one equirectangular image. */
function equirectPixelsOf(texture: ThreeTexture): TexturePixelsResult {
    const { faces, reason } = cubeFacePixelsOf(texture);
    if (!faces) return { pixels: null, reason };
    return { pixels: equirectFromCube(faces, texture.colorSpace === kSrgbColorSpace), reason: null };
}

function versionsOf(sources: ThreeTexture[]): string {
    return sources.map((t) => `${t.version}:${t.source.version}`).join('/');
}

export function readsMips(texture: ThreeTexture): boolean {
    return texture.generateMipmaps && kMipmapFilters.has(texture.minFilter);
}

/** Reads `channel` of `pixels` at the texel nearest to (x, y) of a `width` x `height` image. */
function sampleNearest(pixels: TexturePixels, width: number, height: number, x: number, y: number, channel: number): number {
    const sx = Math.min(pixels.width - 1, Math.floor(((x + 0.5) * pixels.width) / width));
    const sy = Math.min(pixels.height - 1, Math.floor(((y + 0.5) * pixels.height) / height));
    return pixels.rgba[(sy * pixels.width + sx) * 4 + channel];
}

/**
 * One image from channels of others, at the largest source size. Each output channel takes
 * `channel` of `source`, or `fill` where the entry has no source.
 */
function combine(entries: Array<{ source: TexturePixels | null; channel: number; fill: number }>): TexturePixels {
    const width = Math.max(...entries.map((e) => e.source?.width ?? 1));
    const height = Math.max(...entries.map((e) => e.source?.height ?? 1));
    const rgba = new Uint8Array(width * height * 4);
    for (let y = 0; y < height; ++y) {
        for (let x = 0; x < width; ++x) {
            const out = (y * width + x) * 4;
            entries.forEach((entry, c) => {
                rgba[out + c] = entry.source ? sampleNearest(entry.source, width, height, x, y, entry.channel) : entry.fill;
            });
        }
    }
    return { width, height, format: PixelFormat.Rgba8, rgba };
}

/** The pixels of every texture in `textures`, or the first reason one has none. */
function allPixels(textures: Array<ThreeTexture | null>): { pixels: Array<TexturePixels | null>; reason: string | null } {
    const pixels: Array<TexturePixels | null> = [];
    for (const texture of textures) {
        if (!texture) {
            pixels.push(null);
            continue;
        }
        const result = texturePixelsOf(texture);
        if (!result.pixels) return { pixels: [], reason: result.reason };
        pixels.push(result.pixels);
    }
    return { pixels, reason: null };
}

export class TextureCache {
    private readonly m_Bridge: Bridge;
    /** Uploads by key: a texture's id and use, or a derived image's source ids. */
    private readonly m_Uploads = new Map<string, Upload>();
    /** The upload keys each texture feeds, and its dispose listener. */
    private readonly m_Sources = new Map<ThreeTexture, { keys: Set<string>; onDispose: () => void }>();
    private readonly m_Reported = new Set<string>();
    private readonly m_RenderTargets: RenderTargets;

    constructor(bridge: Bridge, renderTargets: RenderTargets) {
        this.m_Bridge = bridge;
        this.m_RenderTargets = renderTargets;
    }

    /** The engine texture of `texture` read as `usage`; 0 while it has no pixels. */
    handle(texture: ThreeTexture, usage: TextureUsage, linear = false): number {
        // A PMREMGenerator result has no engine target: the environment takes its source (pmrem-sources.ts).
        if (texture.isRenderTargetTexture && texture.mapping !== kThreeCubeUVMapping) return this.m_RenderTargets.handle(texture);
        // An ORM atlas needs all channels unchanged, even if it is also a color map.
        const srgb = !linear && usage === TextureUsage.Color && texture.colorSpace === kSrgbColorSpace;
        return this.upload(`${texture.id}/${usage}/${srgb}`, {
            sources: [texture],
            srgb,
            usage,
            mips: readsMips(texture),
            pixels: () => texturePixelsOf(texture),
            unusable: kMaterialDefault,
        });
    }

    /**
     * The engine texture of an environment or background: an equirectangular image with the
     * zenith in row 0, a CubeTexture converted to one, float data as half floats; 0 while it has
     * no pixels. It always has mips, which the sky's capture samples, so an update makes a new GPU
     * texture and the environment bakes again.
     */
    environmentHandle(texture: ThreeTexture): number {
        return this.upload(`${texture.id}/environment`, {
            sources: [texture],
            srgb: texture.colorSpace === kSrgbColorSpace,
            usage: TextureUsage.Color,
            mips: true,
            pixels: () => (texture.isCubeTexture ? equirectPixelsOf(texture) : environmentPixelsOf(texture)),
            unusable: 'the scene\'s environment or background texture is not drawn',
        });
    }

    /** roughnessMap G and metalnessMap B in one image, the layout the engine reads; 0 while a source has no pixels. */
    metallicRoughnessHandle(roughnessMap: ThreeTexture | null, metalnessMap: ThreeTexture | null): number {
        const sources = [roughnessMap, metalnessMap].filter((t): t is ThreeTexture => t !== null);
        return this.upload(`mr/${roughnessMap?.id ?? '-'}/${metalnessMap?.id ?? '-'}`, {
            sources,
            srgb: false,
            usage: TextureUsage.Color,
            mips: sources.some(readsMips),
            unusable: kMaterialDefault,
            pixels: () => {
                const { pixels, reason } = allPixels([roughnessMap, metalnessMap]);
                if (reason !== null) return { pixels: null, reason };
                const [roughness, metalness] = pixels;
                return {
                    pixels: combine([
                        { source: null, channel: 0, fill: 255 }, { source: roughness, channel: 1, fill: 255 },
                        { source: metalness, channel: 2, fill: 255 }, { source: null, channel: 0, fill: 255 },
                    ]),
                    reason: null,
                };
            },
        });
    }

    /** The base color map with alphaMap G as its alpha, or white with that alpha without a map; 0 while a source has no pixels. */
    alphaMappedHandle(map: ThreeTexture | null, alphaMap: ThreeTexture): number {
        const sources = map ? [map, alphaMap] : [alphaMap];
        return this.upload(`alpha/${map?.id ?? '-'}/${alphaMap.id}`, {
            sources,
            srgb: map !== null && map.colorSpace === kSrgbColorSpace,
            usage: TextureUsage.Color,
            mips: sources.some(readsMips),
            unusable: kMaterialDefault,
            pixels: () => {
                const { pixels, reason } = allPixels([map, alphaMap]);
                if (reason !== null) return { pixels: null, reason };
                const [color, alpha] = pixels;
                return {
                    pixels: combine([
                        { source: color, channel: 0, fill: 255 }, { source: color, channel: 1, fill: 255 },
                        { source: color, channel: 2, fill: 255 }, { source: alpha, channel: 1, fill: 255 },
                    ]),
                    reason: null,
                };
            },
        });
    }

    /** Releases every engine texture `texture` feeds. */
    release(texture: ThreeTexture): void {
        const source = this.m_Sources.get(texture);
        if (!source) return;
        texture.removeEventListener('dispose', source.onDispose);
        this.m_Sources.delete(texture);
        for (const key of source.keys) {
            const upload = this.m_Uploads.get(key);
            if (!upload) continue;
            this.m_Uploads.delete(key);
            this.m_Bridge.check(this.m_Bridge.abi.ge_texture_destroy(upload.handle), 'texture.dispose');
        }
    }

    /** Forgets every texture without releasing it: the engine is gone. */
    clear(): void {
        for (const [texture, source] of this.m_Sources) texture.removeEventListener('dispose', source.onDispose);
        this.m_Sources.clear();
        this.m_Uploads.clear();
    }

    private upload(key: string, spec: UploadSpec): number {
        // A VideoTexture marks itself changed when its video shows a new frame.
        for (const texture of spec.sources) if (texture.isVideoTexture) texture.update?.();
        const versions = versionsOf(spec.sources);
        const existing = this.m_Uploads.get(key);
        if (existing && existing.versions === versions) return existing.handle;
        const result = spec.pixels();
        if (!result.pixels) {
            this.report(key, spec.unusable, result.reason);
            return existing?.handle ?? 0;
        }
        const { width, height, rgba } = result.pixels;
        if (existing && existing.width === width && existing.height === height) {
            this.withPixels(rgba, (pointer) => this.m_Bridge.check(
                this.m_Bridge.abi.ge_texture_update(existing.handle, pointer, rgba.byteLength), 'LuciaRenderer.render'));
            existing.versions = versions;
            return existing.handle;
        }
        if (existing) this.m_Bridge.check(this.m_Bridge.abi.ge_texture_destroy(existing.handle), 'LuciaRenderer.render');
        const handle = this.create(result.pixels, spec);
        this.m_Uploads.set(key, { handle, width, height, versions });
        for (const texture of spec.sources) this.track(texture, key);
        return handle;
    }

    private create(pixels: TexturePixels, spec: UploadSpec): number {
        const abi = this.m_Bridge.abi;
        return this.withPixels(pixels.rgba, (pointer) => {
            const desc = this.m_Bridge.scratch(kTextureDescBytes);
            new Uint32Array(abi.HEAPU8.buffer, desc, kTextureDescBytes / 4).set(
                [pixels.width, pixels.height, spec.srgb && pixels.format === PixelFormat.Rgba8 ? 1 : 0, spec.usage,
                    spec.mips ? 1 : 0, pixels.format, 0, 0]);
            const handle = abi.ge_texture_create(desc, pointer, pixels.rgba.byteLength);
            if (handle === 0) throw this.m_Bridge.failure('LuciaRenderer.render');
            return handle;
        });
    }

    /** Runs `call` with `rgba` copied into the module's heap. */
    private withPixels<T>(rgba: Uint8Array, call: (pointer: number) => T): T {
        const abi = this.m_Bridge.abi;
        const pointer = abi._malloc(rgba.byteLength);
        try {
            abi.HEAPU8.set(rgba, pointer);
            return call(pointer);
        } finally {
            abi._free(pointer);
        }
    }

    private track(texture: ThreeTexture, key: string): void {
        let source = this.m_Sources.get(texture);
        if (!source) {
            const onDispose = () => this.release(texture);
            texture.addEventListener('dispose', onDispose);
            source = { keys: new Set(), onDispose };
            this.m_Sources.set(texture, source);
        }
        source.keys.add(key);
    }

    /** Warns once per upload and reason; an image that has not loaded yet draws without its texture silently. */
    private report(key: string, unusable: string, reason: string): void {
        if (reason === 'its image has not loaded' || this.m_Reported.has(`${key}:${reason}`)) return;
        this.m_Reported.add(`${key}:${reason}`);
        console.warn(`LuciaRenderer: ${unusable} because ${reason}.`);
    }
}
