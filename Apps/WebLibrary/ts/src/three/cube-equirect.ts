// A three.js CubeTexture as the equirectangular image that the engine's sky reads. For an engine
// direction e, the image holds u = atan(e.z, -e.x) / 2pi + 0.5 and v = acos(e.y) / pi, so row 0
// is the zenith. three.js samples a CubeTexture at (-t.x, t.y, t.z) for a three.js direction t,
// and the bridge maps t to e = (-t.x, t.y, t.z), so each texel samples the cube at e.

import { halfBits, halfValue, kHalfOne, PixelFormat, type TexturePixels } from './texture-pixels.js';

/** The widest image the conversion makes: 4 texels per face texel at the equator, up to this width. */
const kMaxWidth = 4096;
/** The steps of the table that encodes linear values to 8-bit sRGB. */
const kEncodeSteps = 65535;

function srgbToLinear(c: number): number {
    return c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4;
}

function linearToSrgb(c: number): number {
    return c <= 0.0031308 ? c * 12.92 : 1.055 * c ** (1 / 2.4) - 0.055;
}

/** The linear value of each stored channel value of `format`: a byte, or the bits of a half float. */
function decodeTable(format: PixelFormat, srgb: boolean): Float32Array {
    if (format === PixelFormat.Rgba16Float) return Float32Array.from({ length: 65536 }, (_, bits) => halfValue(bits));
    return Float32Array.from({ length: 256 }, (_, byte) => (srgb ? srgbToLinear(byte / 255) : byte / 255));
}

/**
 * The stored value of linear `value`: half-float bits, or a byte through `toSrgb` (sRGB) or scaled
 * linearly when `toSrgb` is null.
 */
function encodeChannel(value: number, half: boolean, toSrgb: Uint8Array | null): number {
    if (half) return halfBits(value);
    const clamped = Math.min(Math.max(value, 0), 1);
    return toSrgb ? toSrgb[Math.round(clamped * kEncodeSteps)] : Math.round(clamped * 255);
}

/** The channel values of a face: bytes, or half-float bits. */
function channelsOf(face: TexturePixels): Uint8Array | Uint16Array {
    if (face.format === PixelFormat.Rgba8) return face.rgba;
    return new Uint16Array(face.rgba.buffer, face.rgba.byteOffset, face.rgba.byteLength / 2);
}

/**
 * The equirectangular image of six cube faces (three.js order px, nx, py, ny, pz, nz; row 0 at
 * t = 0), 4N x 2N for faces of N x N up to kMaxWidth wide, in the faces' format. Each texel
 * filters its face bilinearly in linear values; sRGB faces are encoded back to sRGB.
 */
export function equirectFromCube(faces: TexturePixels[], srgb: boolean): TexturePixels {
    const size = faces[0].width;
    const format = faces[0].format;
    const width = Math.min(4 * size, kMaxWidth);
    const height = width / 2;
    const decode = decodeTable(format, srgb);
    const sources = faces.map(channelsOf);
    const half = format === PixelFormat.Rgba16Float;
    const out = half ? new Uint16Array(width * height * 4) : new Uint8Array(width * height * 4);
    const alpha = half ? kHalfOne : 255;
    const toSrgb = srgb && !half
        ? Uint8Array.from({ length: kEncodeSteps + 1 }, (_, i) => Math.round(linearToSrgb(i / kEncodeSteps) * 255)) : null;
    const cosPhi = new Float64Array(width);
    const sinPhi = new Float64Array(width);
    for (let x = 0; x < width; ++x) {
        const phi = 2 * Math.PI * ((x + 0.5) / width - 0.5);
        cosPhi[x] = Math.cos(phi);
        sinPhi[x] = Math.sin(phi);
    }
    for (let y = 0; y < height; ++y) {
        const theta = (Math.PI * (y + 0.5)) / height;
        const sinTheta = Math.sin(theta);
        const ey = Math.cos(theta);
        for (let x = 0; x < width; ++x) {
            const ex = -sinTheta * cosPhi[x];
            const ez = sinTheta * sinPhi[x];
            const ax = Math.abs(ex);
            const ay = Math.abs(ey);
            const az = Math.abs(ez);
            // The face GL selects by the major axis, and its (sc, tc) coordinates.
            let face: number;
            let sc: number;
            let tc: number;
            let major: number;
            if (ax >= ay && ax >= az) {
                face = ex > 0 ? 0 : 1;
                sc = ex > 0 ? -ez : ez;
                tc = -ey;
                major = ax;
            } else if (ay >= az) {
                face = ey > 0 ? 2 : 3;
                sc = ex;
                tc = ey > 0 ? ez : -ez;
                major = ay;
            } else {
                face = ez > 0 ? 4 : 5;
                sc = ez > 0 ? ex : -ex;
                tc = -ey;
                major = az;
            }
            const fx = Math.min(Math.max(((sc / major + 1) / 2) * size - 0.5, 0), size - 1);
            const fy = Math.min(Math.max(((tc / major + 1) / 2) * size - 0.5, 0), size - 1);
            const x0 = Math.floor(fx);
            const y0 = Math.floor(fy);
            const x1 = Math.min(x0 + 1, size - 1);
            const y1 = Math.min(y0 + 1, size - 1);
            const wx = fx - x0;
            const wy = fy - y0;
            const source = sources[face];
            const t00 = (y0 * size + x0) * 4;
            const t10 = (y0 * size + x1) * 4;
            const t01 = (y1 * size + x0) * 4;
            const t11 = (y1 * size + x1) * 4;
            const target = (y * width + x) * 4;
            for (let c = 0; c < 3; ++c) {
                const top = decode[source[t00 + c]] * (1 - wx) + decode[source[t10 + c]] * wx;
                const bottom = decode[source[t01 + c]] * (1 - wx) + decode[source[t11 + c]] * wx;
                out[target + c] = encodeChannel(top * (1 - wy) + bottom * wy, half, toSrgb);
            }
            out[target + 3] = alpha;
        }
    }
    return { width, height, format, rgba: new Uint8Array(out.buffer) };
}
