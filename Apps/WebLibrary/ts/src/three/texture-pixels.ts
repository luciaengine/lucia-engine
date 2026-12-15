// The pixels of a three.js texture as the engine takes them: RGBA, 8 bits per channel, rows in
// the order three.js's WebGL upload gives them. Row 0 is sampled at v = 0 in WebGL and in the
// engine, so the bridge flips rows where three.js flips them (flipY) and passes UVs unchanged.
// An environment image is the exception: the engine's sky reads its row 0 at the zenith, where
// three.js reads the last uploaded row, so its rows are in the reverse order. It also takes half
// floats.

import type { ThreeTexture } from './three-types.js';

/** three.js `format` values the bridge reads. */
const kRedFormat = 1028;
const kRgFormat = 1030;
const kRgbFormat = 1022;
const kRgbaFormat = 1023;
/** three.js `type` values of the data the bridge reads. */
const kUnsignedByteType = 1009;
const kFloatType = 1015;
const kHalfFloatType = 1016;

/** How an image's texels are stored. The values are the ABI's (PageTextureFormat). */
export enum PixelFormat {
    /** 8 bits per channel, 4 bytes per texel. */
    Rgba8 = 0,
    /** IEEE half floats, 8 bytes per texel, linear. */
    Rgba16Float = 1,
}

/** An RGBA image, `width * height` texels of `format` in `rgba`, row 0 first. */
export interface TexturePixels {
    width: number;
    height: number;
    format: PixelFormat;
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

/** The largest finite half float. */
const kMaxHalf = 65504;
/** The bits of half float 1. */
export const kHalfOne = 0x3c00;
const s_Float = new Float32Array(1);
const s_FloatBits = new Uint32Array(s_Float.buffer);

/** The bits of the half float nearest to `value` (ties to even), clamped to +-65504; NaN is a quiet NaN. */
export function halfBits(value: number): number {
    if (Number.isNaN(value)) return 0x7e00;
    s_Float[0] = Math.max(-kMaxHalf, Math.min(kMaxHalf, value));
    const bits = s_FloatBits[0];
    const sign = (bits >>> 16) & 0x8000;
    const exponent = (bits >>> 23) & 0xff;
    // Float exponents 113 and up are normal halves; 102 to 112 round to subnormal halves; below that is 0.
    if (exponent < 102) return sign;
    const significand = (bits & 0x7fffff) | 0x800000;
    const shift = exponent < 113 ? 126 - exponent : 13;
    let half = exponent < 113 ? significand >>> shift : ((exponent - 112) << 10) | ((significand >>> shift) & 0x3ff);
    const rest = significand & ((1 << shift) - 1);
    const halfway = 1 << (shift - 1);
    if (rest > halfway || (rest === halfway && (half & 1) !== 0)) ++half;
    return sign | half;
}

/** The value of a half float's bits. */
export function halfValue(bits: number): number {
    const exponent = (bits >> 10) & 0x1f;
    const fraction = bits & 0x3ff;
    const sign = bits & 0x8000 ? -1 : 1;
    if (exponent === 0) return sign * fraction * 2 ** -24;
    if (exponent === 31) return fraction ? Number.NaN : sign * Number.POSITIVE_INFINITY;
    return sign * (1 + fraction / 1024) * 2 ** (exponent - 15);
}

/** Expands `channels`-wide float or half-float data to RGBA half floats, with alpha 1 and missing color channels 0. */
function expandToHalfRgba(data: ArrayLike<number>, channels: number, texels: number, floats: boolean): Uint8Array {
    const out = new Uint16Array(texels * 4);
    for (let texel = 0; texel < texels; ++texel) {
        for (let c = 0; c < 3; ++c) {
            const value = c < channels ? data[texel * channels + c] : 0;
            out[texel * 4 + c] = floats ? halfBits(value) : value;
        }
        out[texel * 4 + 3] = channels !== 4 ? kHalfOne : floats ? halfBits(data[texel * 4 + 3]) : data[texel * 4 + 3];
    }
    return new Uint8Array(out.buffer);
}

/** Reverses the row order of an image of `height` rows in place. */
export function flipRows(rgba: Uint8Array, height: number): void {
    const rowBytes = rgba.byteLength / height;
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

type ImageData = { data?: ArrayLike<number>; width?: number; height?: number } | null | undefined;

/**
 * The pixels of a DataTexture's image of `format` and `type`, rows reversed when `flip` is set.
 * Float and half-float data become half floats when `halves` is set; otherwise only 8-bit data reads.
 */
function dataPixelsOf(image: ImageData, format: number, type: number, flip: boolean, halves: boolean): TexturePixelsResult {
    if (!image?.data || !image.width || !image.height) return { pixels: null, reason: 'it has no data' };
    const channels = kChannelsOfFormat.get(format);
    if (channels === undefined) return { pixels: null, reason: `format ${format} is not Red, RG, RGB or RGBA` };
    const half = halves && (type === kHalfFloatType || type === kFloatType);
    if (type !== kUnsignedByteType && !half) {
        return { pixels: null, reason: `type ${type} is not UnsignedByteType${halves ? ', HalfFloatType or FloatType' : ''}` };
    }
    const { width, height } = image;
    if (image.data.length < width * height * channels) {
        return { pixels: null, reason: `its data holds ${image.data.length} values, not ${width * height * channels}` };
    }
    const rgba = half ? expandToHalfRgba(image.data, channels, width * height, type === kFloatType)
        : expandToRgba(image.data, channels, width * height);
    if (flip) flipRows(rgba, height);
    return { pixels: { width, height, format: half ? PixelFormat.Rgba16Float : PixelFormat.Rgba8, rgba }, reason: null };
}

/** The pixels of a drawable image, rows reversed when `flip` is set. */
function drawablePixelsOf(image: unknown, flip: boolean): TexturePixelsResult {
    const size = drawableSize(image);
    if (!size) return { pixels: null, reason: 'its image has not loaded' };
    const nativeRgba = (image as { __luciaRgba?: unknown } | null)?.__luciaRgba;
    const expectedBytes = size.width * size.height * 4;
    if (nativeRgba instanceof Uint8Array && nativeRgba.byteLength >= expectedBytes) {
        const rgba = nativeRgba.slice(0, expectedBytes);
        if (flip) flipRows(rgba, size.height);
        return { pixels: { ...size, format: PixelFormat.Rgba8, rgba }, reason: null };
    }
    const rgba = readDrawable(image as CanvasImageSource, size.width, size.height, flip);
    return { pixels: { ...size, format: PixelFormat.Rgba8, rgba }, reason: null };
}

/** The texture's pixels in upload order, 8 bits per channel, or the reason it has none the bridge can upload. */
export function texturePixelsOf(texture: ThreeTexture): TexturePixelsResult {
    if (texture.isDataTexture) return dataPixelsOf(texture.image as ImageData, texture.format, texture.type, texture.flipY, false);
    return drawablePixelsOf(texture.image, texture.flipY);
}

/** An equirectangular environment's pixels, zenith row first; float data as half floats. */
export function environmentPixelsOf(texture: ThreeTexture): TexturePixelsResult {
    if (texture.isDataTexture) return dataPixelsOf(texture.image as ImageData, texture.format, texture.type, !texture.flipY, true);
    return drawablePixelsOf(texture.image, !texture.flipY);
}

/**
 * The six faces of a CubeTexture in three.js order (px, nx, py, ny, pz, nz), each in upload
 * order: row 0 is the face's t = 0. Every face is square, of one size and one format.
 */
export function cubeFacePixelsOf(texture: ThreeTexture): { faces: TexturePixels[]; reason: null } | { faces: null; reason: string } {
    const images = texture.image as Array<{ isDataTexture?: boolean; image?: ImageData }> | null;
    if (!Array.isArray(images) || images.length !== 6) return { faces: null, reason: 'it does not have six images' };
    const faces: TexturePixels[] = [];
    for (const image of images) {
        // HDRCubeTextureLoader's faces are DataTextures of the cube's format and type.
        const result = image?.isDataTexture
            ? dataPixelsOf(image.image, texture.format, texture.type, false, true) : drawablePixelsOf(image, false);
        if (!result.pixels) return { faces: null, reason: result.reason };
        faces.push(result.pixels);
    }
    const [first] = faces;
    if (faces.some((face) => face.width !== first.width || face.height !== first.width || face.format !== first.format)) {
        return { faces: null, reason: 'its six images are not squares of one size and format' };
    }
    return { faces, reason: null };
}
