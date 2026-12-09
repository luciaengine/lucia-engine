// The pixels of a three.js texture as the engine takes them: RGBA, 8 bits per channel, rows in
// the order three.js's WebGL upload gives them. Row 0 is sampled at v = 0 in WebGL and in the
// engine, so the bridge flips rows where three.js flips them (flipY) and passes UVs unchanged.

import type { ThreeTexture } from './three-types.js';

/** three.js `format` values the bridge reads. */
const kRedFormat = 1028;
const kRgFormat = 1030;
const kRgbFormat = 1022;
const kRgbaFormat = 1023;
/** three.js `type` of 8-bit data. */
const kUnsignedByteType = 1009;

/** An RGBA8 image, `width * height * 4` bytes, rows top to bottom in upload order. */
export interface TexturePixels {
    width: number;
    height: number;
    rgba: Uint8Array;
}

/** Why a texture has no pixels the bridge can upload; null when it has them. */
export type TexturePixelsResult = { pixels: TexturePixels; reason: null } | { pixels: null; reason: string };

const kChannelsOfFormat = new Map<number, number>([[kRedFormat, 1], [kRgFormat, 2], [kRgbFormat, 3], [kRgbaFormat, 4]]);

/** Expands `channels`-wide 8-bit data to RGBA8, with alpha 1 and missing color channels 0, as WebGL samples them. */
function expandToRgba(data: ArrayLike<number>, channels: number, texels: number): Uint8Array {
    if (channels === 4 && data instanceof Uint8Array) return data.slice(0, texels * 4);
    const out = new Uint8Array(texels * 4);
    for (let texel = 0; texel < texels; ++texel) {
        for (let c = 0; c < 3; ++c) out[texel * 4 + c] = c < channels ? data[texel * channels + c] : 0;
        out[texel * 4 + 3] = channels === 4 ? data[texel * 4 + 3] : 255;
    }
    return out;
}

/** Reverses the row order of an RGBA8 image in place. */
export function flipRows(rgba: Uint8Array, width: number, height: number): void {
    const rowBytes = width * 4;
    const row = new Uint8Array(rowBytes);
    for (let top = 0, bottom = height - 1; top < bottom; ++top, --bottom) {
        row.set(rgba.subarray(top * rowBytes, (top + 1) * rowBytes));
        rgba.copyWithin(top * rowBytes, bottom * rowBytes, (bottom + 1) * rowBytes);
        rgba.set(row, bottom * rowBytes);
    }
}

/** The size of a drawable image source, or null when it is not one or has no pixels yet. */
function drawableSize(image: unknown): { width: number; height: number } | null {
    const source = image as { videoWidth?: number; videoHeight?: number; displayWidth?: number; displayHeight?: number;
        naturalWidth?: number; naturalHeight?: number; width?: number; height?: number; complete?: boolean } | null;
    if (!source || typeof source !== 'object') return null;
    if (typeof source.videoWidth === 'number') return source.videoWidth > 0 ? { width: source.videoWidth, height: source.videoHeight! } : null;
    if (typeof source.displayWidth === 'number') return { width: source.displayWidth, height: source.displayHeight! };
    if (typeof source.naturalWidth === 'number') {
        return source.complete && source.naturalWidth > 0 ? { width: source.naturalWidth, height: source.naturalHeight! } : null;
    }
    if (typeof source.width === 'number' && typeof source.height === 'number' && source.width > 0 && source.height > 0) {
        return { width: source.width, height: source.height };
    }
    return null;
}

let s_Scratch: OffscreenCanvasRenderingContext2D | null = null;

/** Reads a drawable source through a 2D canvas, flipped when `flipY` is set. */
function readDrawable(image: CanvasImageSource, width: number, height: number, flipY: boolean): Uint8Array {
    if (!s_Scratch) s_Scratch = new OffscreenCanvas(width, height).getContext('2d', { willReadFrequently: true })!;
    const canvas = s_Scratch.canvas;
    if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
    }
    s_Scratch.setTransform(1, 0, 0, flipY ? -1 : 1, 0, flipY ? height : 0);
    s_Scratch.clearRect(0, 0, width, height);
    s_Scratch.drawImage(image, 0, 0, width, height);
    return new Uint8Array(s_Scratch.getImageData(0, 0, width, height).data.buffer);
}

/** The texture's pixels, or the reason it has none the bridge can upload. */
export function texturePixelsOf(texture: ThreeTexture): TexturePixelsResult {
    const image = texture.image as { data?: ArrayLike<number>; width?: number; height?: number } | null | undefined;
    if (texture.isDataTexture) {
        if (!image?.data || !image.width || !image.height) return { pixels: null, reason: 'it has no data' };
        const channels = kChannelsOfFormat.get(texture.format);
        if (channels === undefined) return { pixels: null, reason: `format ${texture.format} is not Red, RG, RGB or RGBA` };
        if (texture.type !== kUnsignedByteType) return { pixels: null, reason: `type ${texture.type} is not UnsignedByteType` };
        const { width, height } = image;
        if (image.data.length < width * height * channels) {
            return { pixels: null, reason: `its data holds ${image.data.length} values, not ${width * height * channels}` };
        }
        const rgba = expandToRgba(image.data, channels, width * height);
        if (texture.flipY) flipRows(rgba, width, height);
        return { pixels: { width, height, rgba }, reason: null };
    }
    const size = drawableSize(image);
    if (!size) return { pixels: null, reason: 'its image has not loaded' };
    return { pixels: { ...size, rgba: readDrawable(image as CanvasImageSource, size.width, size.height, texture.flipY) }, reason: null };
}
