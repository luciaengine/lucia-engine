// Store the upstream relief and detail together as one native, paintable mesh.
// Each triangle has a small independent texture tile. This also carries coverage
// on render paths which only consume three channels of vertex color.
import { deflateSync, inflateSync } from 'node:zlib';
import { createHash } from 'node:crypto';
import { Vector3 } from 'three';

function png(width, height, rgba) {
    const crcTable = Array.from({ length: 256 }, (_, i) => {
        for (let bit = 0; bit < 8; ++bit) i = (i >>> 1) ^ (i & 1 ? 0xedb88320 : 0);
        return i;
    });
    function chunk(tag, data) {
        const payload = Buffer.concat([Buffer.from(tag), data]);
        let crc = ~0;
        for (const byte of payload) crc = (crc >>> 8) ^ crcTable[(crc ^ byte) & 255];
        const out = Buffer.alloc(payload.length + 8);
        out.writeUInt32BE(data.length);
        payload.copy(out, 4);
        out.writeUInt32BE(~crc >>> 0, out.length - 4);
        return out;
    }
    const header = Buffer.alloc(13);
    header.writeUInt32BE(width);
    header.writeUInt32BE(height, 4);
    header[8] = 8;
    header[9] = 6;
    const stride = 4 * width,
        rows = Buffer.alloc((stride + 1) * height);
    for (let y = 0; y < height; ++y) rgba.copy(rows, y * (stride + 1) + 1, y * stride, (y + 1) * stride);
    return Buffer.concat([
        Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
        chunk('IHDR', header),
        chunk('IDAT', deflateSync(rows)),
        chunk('IEND', Buffer.alloc(0))
    ]);
}
const srgb = (x) =>
    Math.round(255 * Math.min(1, x <= 0.0031308 ? 12.92 * x : 1.055 * Math.pow(x, 1 / 2.4) - 0.055));
// Copying a chart from the previous bake preserves its texels exactly, including
// charts that acquire a different owning patch at a stroke boundary.
export class CoatCharts {
    constructor() {
        this.tiles = new Map();
        this.remainingBytes = 96 * 1024 * 1024;
    }
    load(file) {
        const end = 20 + file.readUInt32LE(12);
        const doc = JSON.parse(file.subarray(20, end));
        const keys = doc.asset.extras?.mossCharts;
        if (!Array.isArray(keys) || !keys.length) return;
        const channels = doc.images.map(image => {
            const view = doc.bufferViews[image.bufferView], start = end + 8 + view.byteOffset;
            const png = file.subarray(start, start + view.byteLength);
            // The coat writer emits one unfiltered RGBA8 IDAT immediately after IHDR.
            const width = png.readUInt32BE(16), height = png.readUInt32BE(20);
            const stride = 4 * width + 1;
            if (width % 32 || height % 32 || stride * height > this.remainingBytes ||
                png.toString('ascii', 37, 41) !== 'IDAT') return null;
            const rows = inflateSync(png.subarray(41, 41 + png.readUInt32BE(33)), {maxOutputLength: stride * height});
            if (rows.length !== stride * height || keys.length > width * height / 1024) throw Error('Invalid cached moss atlas');
            this.remainingBytes -= rows.length;
            return { rows, width, stride };
        });
        if (channels.length !== 3 || channels.some(channel => !channel)) return;
        keys.forEach((key, index) => this.tiles.set(key, {channels, index}));
    }
    copy(key, destination, x, y, width) {
        const tile = this.tiles.get(key);
        if (!tile) return false;
        tile.channels.forEach(({rows, width: sourceWidth, stride}, channel) => {
            const columns = sourceWidth / 32;
            const sourceX = tile.index % columns * 32;
            const sourceY = Math.floor(tile.index / columns) * 32;
            for (let row = 0; row < 32; ++row) {
                const start = (sourceY + row) * stride + 1 + 4 * sourceX;
                rows.copy(destination[channel], 4 * ((y + row) * width + x), start, start + 128);
            }
        });
        return true;
    }
}
function chartKey(vertices) {
    const values = [];
    for (const v of vertices)
        values.push(...v.p.toArray(), ...v.n.toArray(), ...v.print.toArray(), ...v.axis.toArray(), ...v.rgba, v.moisture, v.mass, v.crust);
    return createHash('sha256').update('WeedsJS coat chart v3').update(Buffer.from(new Float64Array(values).buffer)).digest('hex');
}
export function encodePatch(triangles, stamp, surfaceInk, tufts, charts) {
    const keys = [];
    const coatCount = triangles.findIndex((triangle) => triangle[0].mass === undefined);
    const coats = coatCount < 0 ? triangles.length : coatCount;
    const coatTile = 32,
        detailTile = 4;
    const width = coatTile * Math.max(1, Math.ceil(Math.sqrt(coats + (triangles.length - coats) * (detailTile / coatTile) ** 2)));
    const coatHeight = Math.ceil(coats / (width / coatTile)) * coatTile;
    const height = coatHeight + Math.ceil((triangles.length - coats) / (width / detailTile)) * detailTile;
    const pixels = Buffer.alloc(width * height * 4),
        normals = Buffer.alloc(pixels.length),
        roughness = Buffer.alloc(pixels.length);
    for (let i = 0; i < pixels.length; i += 4) {
        normals[i] = 128;
        normals[i + 1] = 128;
        normals[i + 2] = 255;
        normals[i + 3] = 255;
        roughness[i] = 255;
        roughness[i + 1] = 217;
        roughness[i + 2] = 0;
        roughness[i + 3] = 255;
    }
    const isCoat = coats > 0;
    let sumR = 0,
        sumG = 0,
        sumB = 0,
        rgbCount = 0;
    const accumulateTileMean = (ox, oy, tile) => {
        for (let y = 0; y < tile; ++y)
            for (let x = 0; x < tile; ++x) {
                const j = 4 * ((oy + y) * width + ox + x);
                if (isCoat && pixels[j + 3] === 0) continue;
                sumR += pixels[j];
                sumG += pixels[j + 1];
                sumB += pixels[j + 2];
                ++rgbCount;
            }
    };
    const pos = [],
        norm = [],
        uv = [],
        boundsMin = [Infinity, Infinity, Infinity],
        boundsMax = boundsMin.map((x) => -x);
    const point = new Vector3(),
        normal = new Vector3();
    for (let t = 0; t < triangles.length; ++t) {
        const vertices = triangles[t],
            coat = t < coats,
            tile = coat ? coatTile : detailTile;
        const cell = coat ? t : t - coats,
            cols = width / tile;
        const ox = (cell % cols) * tile,
            oy = Math.floor(cell / cols) * tile + (coat ? 0 : coatHeight);
        // The GLB loader mirrors X when converting to the native mesh frame.
        // Invert that import transform so every triangle returns to its sampled host position.
        for (const i of [0, 2, 1]) {
            const v = vertices[i];
            point.copy(v.p).sub(stamp.center).applyMatrix3(stamp.inverse);
            normal.copy(v.n).applyMatrix3(stamp.toLocalNormal).normalize();
            point.x = -point.x;
            normal.x = -normal.x;
            pos.push(point.x, point.y, point.z);
            norm.push(normal.x, normal.y, normal.z);
            uv.push(
                (ox + (i === 1 ? tile - 1.5 : 1.5)) / width,
                (oy + (i === 2 ? tile - 1.5 : 1.5)) / height
            );
            for (let c = 0; c < 3; ++c) {
                boundsMin[c] = Math.min(boundsMin[c], point.getComponent(c));
                boundsMax[c] = Math.max(boundsMax[c], point.getComponent(c));
            }
        }
        if (coat) {
            const key = chartKey(vertices);
            keys.push(key);
            if (charts?.copy(key, [pixels, normals, roughness], ox, oy, width)) {
                accumulateTileMean(ox, oy, tile);
                continue;
            }
        }
        const uAxis = new Vector3().subVectors(vertices[1].p, vertices[0].p);
        const vAxis = new Vector3().subVectors(vertices[2].p, vertices[0].p);
        for (let y = 0; y < tile; ++y)
            for (let x = 0; x < tile; ++x) {
                let b = Math.max(0, (x - 1) / (tile - 3)),
                    c = Math.max(0, (y - 1) / (tile - 3));
                const sum = Math.max(1, b + c);
                b /= sum;
                c /= sum;
                const a = 1 - b - c,
                    j = 4 * ((oy + y) * width + ox + x);
                const ink = coat ? surfaceInk(vertices, [a, b, c]) : null;
                for (let k = 0; k < 4; ++k) {
                    const value = Math.max(
                        0,
                        ink
                            ? ink.rgba[k]
                            : vertices[0].rgba[k] * a + vertices[1].rgba[k] * b + vertices[2].rgba[k] * c
                    );
                    pixels[j + k] = k === 3 ? Math.round(255 * Math.min(1, value)) : srgb(value);
                }
                let tangentNormal = new Vector3(0, 0, 1);
                if (ink) {
                    const axis = new Vector3()
                        .addScaledVector(vertices[0].n, a)
                        .addScaledVector(vertices[1].n, b)
                        .addScaledVector(vertices[2].n, c)
                        .normalize();
                    const tangent = uAxis.clone().addScaledVector(axis, -uAxis.dot(axis)).normalize();
                    const bitangent = new Vector3().crossVectors(axis, tangent);
                    if (bitangent.dot(vAxis) < 0) bitangent.negate();
                    const n = ink.normal;
                    // glTF 2.0 normal maps point +G toward -V (image up), opposite vAxis (+V).
                    tangentNormal.set(n.dot(tangent), -n.dot(bitangent), n.dot(axis));
                }
                for (let k = 0; k < 3; ++k)
                    normals[j + k] = Math.round(127.5 * (1 + tangentNormal.getComponent(k)));
                normals[j + 3] = 255;
                roughness[j] = 255;
                roughness[j + 1] = Math.round(255 * (ink?.roughness ?? 0.851));
                roughness[j + 2] = 0;
                roughness[j + 3] = 255;
            }
        accumulateTileMean(ox, oy, tile);
    }
    const meanR = rgbCount ? Math.round(sumR / rgbCount) : 0;
    const meanG = rgbCount ? Math.round(sumG / rgbCount) : 0;
    const meanB = rgbCount ? Math.round(sumB / rgbCount) : 0;
    const fillAlpha = isCoat ? 0 : 255;
    // Fill every unused grid cell with mean RGB and appropriate alpha so filtering never bleeds zeros.
    const coatCols = width / coatTile;
    const coatCells = (coatHeight / coatTile) * coatCols;
    for (let cell = coats; cell < coatCells; ++cell) {
        const ox = (cell % coatCols) * coatTile;
        const oy = Math.floor(cell / coatCols) * coatTile;
        for (let y = 0; y < coatTile; ++y)
            for (let x = 0; x < coatTile; ++x) {
                const j = 4 * ((oy + y) * width + ox + x);
                pixels[j] = meanR;
                pixels[j + 1] = meanG;
                pixels[j + 2] = meanB;
                pixels[j + 3] = fillAlpha;
            }
    }
    const detailCount = triangles.length - coats;
    const detailCols = width / detailTile;
    const detailCells = ((height - coatHeight) / detailTile) * detailCols;
    for (let cell = detailCount; cell < detailCells; ++cell) {
        const ox = (cell % detailCols) * detailTile;
        const oy = coatHeight + Math.floor(cell / detailCols) * detailTile;
        for (let y = 0; y < detailTile; ++y)
            for (let x = 0; x < detailTile; ++x) {
                const j = 4 * ((oy + y) * width + ox + x);
                pixels[j] = meanR;
                pixels[j + 1] = meanG;
                pixels[j + 2] = meanB;
                pixels[j + 3] = fillAlpha;
            }
    }
    const blocks = [],
        views = [];
    let offset = 0;
    function append(bytes) {
        const data = Buffer.from(bytes);
        views.push({ buffer: 0, byteOffset: offset, byteLength: data.length });
        blocks.push(data);
        const pad = (4 - (data.length % 4)) % 4;
        blocks.push(Buffer.alloc(pad));
        offset += data.length + pad;
        return views.length - 1;
    }
    const attributes = [pos, norm, uv].map((a) => append(new Float32Array(a).buffer));
    const images = [pixels, normals, roughness].map((buffer) => ({
        bufferView: append(png(width, height, buffer)),
        mimeType: 'image/png'
    }));
    const json = {
        asset: { version: '2.0', generator: 'Lucia WeedsJS surface brush', ...(keys.length ? { extras: { mossCharts: keys, mossTufts: tufts ?? [] } } : {}) },
        scene: 0,
        scenes: [{ nodes: [0] }],
        nodes: [{ mesh: 0 }],
        meshes: [{ primitives: [{ attributes: { POSITION: 0, NORMAL: 1, TEXCOORD_0: 2 }, material: 0 }] }],
        materials: [
            {
                name: isCoat ? 'Surface moss' : 'Moss tuft',
                alphaMode: isCoat ? 'BLEND' : 'OPAQUE',
                doubleSided: true,
                normalTexture: { index: 1 },
                pbrMetallicRoughness: {
                    baseColorTexture: { index: 0 },
                    metallicRoughnessTexture: { index: 2 },
                    metallicFactor: 0,
                    roughnessFactor: 1
                }
            }
        ],
        samplers: [{ magFilter: 9729, minFilter: isCoat ? 9987 : 9729, wrapS: 33071, wrapT: 33071 }],
        textures: images.map((_, source) => ({ source, sampler: 0 })),
        images,
        buffers: [{ byteLength: offset }],
        bufferViews: views,
        accessors: attributes.map((bufferView, i) => ({
            bufferView,
            componentType: 5126,
            count: pos.length / 3,
            type: i === 2 ? 'VEC2' : 'VEC3',
            ...(i === 0 ? { min: boundsMin, max: boundsMax } : {})
        }))
    };
    const text = Buffer.from(JSON.stringify(json)),
        padded = Buffer.concat([text, Buffer.alloc((4 - (text.length % 4)) % 4, 32)]);
    const header = Buffer.alloc(20),
        bin = Buffer.alloc(8);
    header.write('glTF');
    header.writeUInt32LE(2, 4);
    header.writeUInt32LE(28 + padded.length + offset, 8);
    header.writeUInt32LE(padded.length, 12);
    header.write('JSON', 16);
    bin.writeUInt32LE(offset);
    bin.write('BIN\0', 4);
    return Buffer.concat([header, padded, bin, ...blocks]);
}
