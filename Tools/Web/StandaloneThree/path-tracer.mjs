import * as THREE from 'three';

const kMaxLights = 16;
const kAtlasMaxDim = 1024;
const kFloatEps = 1e-6;

function clamp(v, lo, hi) {
    return Math.min(hi, Math.max(lo, v));
}

function srgbToLinear(c) {
    return Math.pow(clamp(c, 0, 1), 2.2);
}

function packTextureAtlas(meshes) {
    const uniqueImages = [];
    const imageToIndex = new Map();
    for (const entry of meshes) {
        const map = entry.material?.map;
        if (!map || !map.image) continue;
        const img = map.image;
        const w = img.width || 0;
        const h = img.height || 0;
        if (w <= 0 || h <= 0) continue;
        if (!imageToIndex.has(img)) {
            imageToIndex.set(img, uniqueImages.length);
            uniqueImages.push({ img, w: Math.min(256, w), h: Math.min(256, h), x: 0, y: 0 });
        }
    }
    if (uniqueImages.length === 0) {
        return { canvas: null, rects: new Map(), width: 1, height: 1 };
    }
    let curX = 0;
    let curY = 0;
    let rowH = 0;
    let maxW = 1;
    for (const item of uniqueImages) {
        if (curX > 0 && curX + item.w > kAtlasMaxDim) {
            curX = 0;
            curY += rowH;
            rowH = 0;
        }
        item.x = curX;
        item.y = curY;
        curX += item.w;
        rowH = Math.max(rowH, item.h);
        maxW = Math.max(maxW, curX);
    }
    const atlasW = Math.max(1, maxW);
    const atlasH = Math.max(1, curY + rowH);
    const canvas = document.createElement('canvas');
    canvas.width = atlasW;
    canvas.height = atlasH;
    const ctx = canvas.getContext('2d');
    const rects = new Map();
    if (ctx) {
        for (const item of uniqueImages) {
            try {
                ctx.drawImage(item.img, item.x, item.y, item.w, item.h);
                rects.set(item.img, [item.x / atlasW, item.y / atlasH, item.w / atlasW, item.h / atlasH]);
            } catch {
                // Skip tainted/unreadable images gracefully.
            }
        }
    }
    return { canvas, rects, width: atlasW, height: atlasH };
}

function buildSceneBvh(scene) {
    scene.updateMatrixWorld(true);
    const meshEntries = [];
    const lights = [];
    const ambient = [0, 0, 0];

    scene.traverseVisible(node => {
        if (node.isMesh && node.geometry && node.material && !node.isPoints) {
            const mat = Array.isArray(node.material) ? node.material[0] : node.material;
            if (mat && mat.visible !== false) meshEntries.push({ node, material: mat });
        } else if (node.isDirectionalLight) {
            const me = node.matrixWorld.elements;
            const te = node.target?.matrixWorld?.elements;
            let dx = me[12] - (te ? te[12] : 0);
            let dy = me[13] - (te ? te[13] : 0);
            let dz = me[14] - (te ? te[14] : 0);
            const len = Math.hypot(dx, dy, dz) || 1;
            const c = node.color || { r: 1, g: 1, b: 1 };
            const intensity = node.intensity ?? 1;
            lights.push({
                type: 0,
                posOrDir: [dx / len, dy / len, dz / len, 0],
                color: [c.r * intensity, c.g * intensity, c.b * intensity, 0],
                dirAndCone: [0, -1, 0, -1],
            });
        } else if (node.isPointLight) {
            const me = node.matrixWorld.elements;
            const c = node.color || { r: 1, g: 1, b: 1 };
            const intensity = node.intensity ?? 1;
            lights.push({
                type: 1,
                posOrDir: [me[12], me[13], me[14], node.distance ?? 0],
                color: [c.r * intensity, c.g * intensity, c.b * intensity, 1],
                dirAndCone: [0, -1, 0, -1],
            });
        } else if (node.isSpotLight) {
            const me = node.matrixWorld.elements;
            const te = node.target?.matrixWorld?.elements;
            let fx = (te ? te[12] : 0) - me[12];
            let fy = (te ? te[13] : 0) - me[13];
            let fz = (te ? te[14] : 0) - me[14];
            const len = Math.hypot(fx, fy, fz) || 1;
            const outer = node.angle ?? Math.PI / 3;
            const penumbra = node.penumbra ?? 0.1;
            const inner = outer * Math.max(0, 1 - penumbra);
            const c = node.color || { r: 1, g: 1, b: 1 };
            const intensity = node.intensity ?? 1;
            lights.push({
                type: 2,
                posOrDir: [me[12], me[13], me[14], node.distance ?? 0],
                color: [c.r * intensity, c.g * intensity, c.b * intensity, 2],
                dirAndCone: [fx / len, fy / len, fz / len, Math.cos(outer)],
                cosInner: Math.cos(inner),
            });
        } else if (node.isAmbientLight || node.isHemisphereLight) {
            const c = node.color || { r: 1, g: 1, b: 1 };
            const intensity = node.intensity ?? 1;
            ambient[0] += c.r * intensity;
            ambient[1] += c.g * intensity;
            ambient[2] += c.b * intensity;
        }
    });

    const atlas = packTextureAtlas(meshEntries);
    const tris = [];
    const materials = [];
    const v0 = new THREE.Vector3();
    const v1 = new THREE.Vector3();
    const v2 = new THREE.Vector3();
    const n0 = new THREE.Vector3();
    const n1 = new THREE.Vector3();
    const n2 = new THREE.Vector3();
    const e1 = new THREE.Vector3();
    const e2 = new THREE.Vector3();
    const fn = new THREE.Vector3();
    const normalMat = new THREE.Matrix3();
    const instWorld = new THREE.Matrix4();
    const instLocal = new THREE.Matrix4();
    const tmpColor = new THREE.Color();

    const emitMeshTris = (geom, worldMat, matData, matIdx) => {
        const pos = geom.attributes?.position;
        if (!pos) return;
        const norm = geom.attributes?.normal;
        const uv = geom.attributes?.uv;
        const idx = geom.index;
        const triCount = idx ? Math.floor(idx.count / 3) : Math.floor(pos.count / 3);
        normalMat.getNormalMatrix(worldMat);

        for (let t = 0; t < triCount; ++t) {
            const i0 = idx ? idx.getX(t * 3 + 0) : t * 3 + 0;
            const i1 = idx ? idx.getX(t * 3 + 1) : t * 3 + 1;
            const i2 = idx ? idx.getX(t * 3 + 2) : t * 3 + 2;
            v0.fromBufferAttribute(pos, i0).applyMatrix4(worldMat);
            v1.fromBufferAttribute(pos, i1).applyMatrix4(worldMat);
            v2.fromBufferAttribute(pos, i2).applyMatrix4(worldMat);
            e1.subVectors(v1, v0);
            e2.subVectors(v2, v0);
            fn.crossVectors(e1, e2);
            if (fn.lengthSq() < 1e-12) continue;
            fn.normalize();
            if (norm) {
                n0.fromBufferAttribute(norm, i0).applyMatrix3(normalMat).normalize();
                n1.fromBufferAttribute(norm, i1).applyMatrix3(normalMat).normalize();
                n2.fromBufferAttribute(norm, i2).applyMatrix3(normalMat).normalize();
            } else {
                n0.copy(fn); n1.copy(fn); n2.copy(fn);
            }
            const u0 = uv ? uv.getX(i0) : 0, uv0 = uv ? uv.getY(i0) : 0;
            const u1 = uv ? uv.getX(i1) : 0, uv1 = uv ? uv.getY(i1) : 0;
            const u2 = uv ? uv.getX(i2) : 0, uv2 = uv ? uv.getY(i2) : 0;
            const minX = Math.min(v0.x, v1.x, v2.x), maxX = Math.max(v0.x, v1.x, v2.x);
            const minY = Math.min(v0.y, v1.y, v2.y), maxY = Math.max(v0.y, v1.y, v2.y);
            const minZ = Math.min(v0.z, v1.z, v2.z), maxZ = Math.max(v0.z, v1.z, v2.z);
            tris.push({
                p0: [v0.x, v0.y, v0.z],
                p1: [v1.x, v1.y, v1.z],
                p2: [v2.x, v2.y, v2.z],
                n0: [n0.x, n0.y, n0.z],
                n1: [n1.x, n1.y, n1.z],
                n2: [n2.x, n2.y, n2.z],
                uv0: [u0, uv0],
                uv1: [u1, uv1],
                uv2: [u2, uv2],
                min: [minX, minY, minZ],
                max: [maxX, maxY, maxZ],
                cx: (minX + maxX) * 0.5,
                cy: (minY + maxY) * 0.5,
                cz: (minZ + maxZ) * 0.5,
                matIdx,
            });
        }
    };

    for (const { node, material } of meshEntries) {
        const col = material.color || { r: 0.8, g: 0.8, b: 0.8 };
        const em = material.emissive || { r: 0, g: 0, b: 0 };
        const emI = material.emissiveIntensity ?? 1;
        const map = material.map || null;
        if (map && map.matrixAutoUpdate !== false) map.updateMatrix();
        const me = map?.matrix?.elements;
        const uvMat = me ? [me[0], me[3], me[6], me[1], me[4], me[7]] : [1, 0, 0, 0, 1, 0];
        const rect = map?.image ? (atlas.rects.get(map.image) || null) : null;

        const baseMat = {
            albedo: [srgbToLinear(col.r), srgbToLinear(col.g), srgbToLinear(col.b)],
            roughness: clamp(material.roughness ?? (material.isMeshBasicMaterial ? 0.9 : 0.5), 0.04, 1),
            metalness: clamp(material.metalness ?? 0, 0, 1),
            emissive: [srgbToLinear(em.r) * emI, srgbToLinear(em.g) * emI, srgbToLinear(em.b) * emI],
            transmission: clamp(material.transmission ?? 0, 0, 1),
            ior: Math.max(1.01, material.ior ?? 1.5),
            alphaCutoff: material.alphaTest ?? 0,
            clearcoat: clamp(material.clearcoat ?? 0, 0, 1),
            clearcoatRoughness: clamp(material.clearcoatRoughness ?? 0.08, 0.04, 1),
            atlasRect: rect || [-1, 0, 0, 0],
            uvMat,
        };

        if (node.isInstancedMesh && node.count > 0) {
            for (let k = 0; k < node.count; ++k) {
                node.getMatrixAt(k, instLocal);
                instWorld.multiplyMatrices(node.matrixWorld, instLocal);
                let matCopy = baseMat;
                if (node.instanceColor) {
                    node.getColorAt(k, tmpColor);
                    matCopy = {
                        ...baseMat,
                        albedo: [
                            baseMat.albedo[0] * srgbToLinear(tmpColor.r),
                            baseMat.albedo[1] * srgbToLinear(tmpColor.g),
                            baseMat.albedo[2] * srgbToLinear(tmpColor.b),
                        ],
                    };
                }
                const matIdx = materials.length;
                materials.push(matCopy);
                emitMeshTris(node.geometry, instWorld, matCopy, matIdx);
            }
        } else {
            const matIdx = materials.length;
            materials.push(baseMat);
            emitMeshTris(node.geometry, node.matrixWorld, baseMat, matIdx);
        }
    }

    // Iterative SAH-binned / midpoint BVH build over triangle indices.
    const nodes = [];
    const indices = new Uint32Array(tris.length);
    for (let i = 0; i < tris.length; ++i) indices[i] = i;

    const buildBounds = (start, end) => {
        let minX = Infinity, minY = Infinity, minZ = Infinity;
        let maxX = -Infinity, maxY = -Infinity, maxZ = -Infinity;
        for (let i = start; i < end; ++i) {
            const t = tris[indices[i]];
            if (t.min[0] < minX) minX = t.min[0];
            if (t.min[1] < minY) minY = t.min[1];
            if (t.min[2] < minZ) minZ = t.min[2];
            if (t.max[0] > maxX) maxX = t.max[0];
            if (t.max[1] > maxY) maxY = t.max[1];
            if (t.max[2] > maxZ) maxZ = t.max[2];
        }
        return [minX, minY, minZ, maxX, maxY, maxZ];
    };

    const stack = [{ start: 0, end: tris.length, nodeIdx: 0 }];
    if (tris.length > 0) {
        nodes.push({ b: buildBounds(0, tris.length), left: -1, right: -1, start: 0, count: tris.length });
    } else {
        nodes.push({ b: [-1, -1, -1, 1, 1, 1], left: -1, right: -1, start: 0, count: 0 });
    }

    while (stack.length > 0) {
        const { start, end, nodeIdx } = stack.pop();
        const count = end - start;
        if (count <= 4) {
            nodes[nodeIdx].start = start;
            nodes[nodeIdx].count = count;
            continue;
        }
        const b = nodes[nodeIdx].b;
        const ex = b[3] - b[0], ey = b[4] - b[1], ez = b[5] - b[2];
        const axis = ex >= ey && ex >= ez ? 0 : (ey >= ez ? 1 : 2);
        const midVal = (b[axis] + b[axis + 3]) * 0.5;
        let left = start;
        let right = end - 1;
        while (left <= right) {
            const t = tris[indices[left]];
            const c = axis === 0 ? t.cx : (axis === 1 ? t.cy : t.cz);
            if (c < midVal) {
                ++left;
            } else {
                const tmp = indices[left];
                indices[left] = indices[right];
                indices[right] = tmp;
                --right;
            }
        }
        if (left === start || left === end) left = start + (count >> 1);
        const leftIdx = nodes.length;
        nodes.push({ b: buildBounds(start, left), left: -1, right: -1, start, count: left - start });
        const rightIdx = nodes.length;
        nodes.push({ b: buildBounds(left, end), left: -1, right: -1, start: left, count: end - left });
        nodes[nodeIdx].left = leftIdx;
        nodes[nodeIdx].right = rightIdx;
        nodes[nodeIdx].count = 0;
        stack.push({ start: left, end, nodeIdx: rightIdx });
        stack.push({ start, end: left, nodeIdx: leftIdx });
    }

    // Pack BVH nodes: 3 RGBA32F texels per node (width = 3 * count).
    const bvhTexW = Math.max(1, nodes.length * 3);
    const bvhData = new Float32Array(bvhTexW * 4);
    for (let i = 0; i < nodes.length; ++i) {
        const n = nodes[i];
        const o = i * 12;
        bvhData[o + 0] = n.b[0]; bvhData[o + 1] = n.b[1]; bvhData[o + 2] = n.b[2]; bvhData[o + 3] = n.left;
        bvhData[o + 4] = n.b[3]; bvhData[o + 5] = n.b[4]; bvhData[o + 6] = n.b[5]; bvhData[o + 7] = n.right;
        bvhData[o + 8] = n.start; bvhData[o + 9] = n.count; bvhData[o + 10] = 0; bvhData[o + 11] = 0;
    }

    // Pack triangles: 2D RGBA32F textures (512 wide rows) -> 6 texels per tri (p0,p1,p2,n0,n1,n2) + 2 texels uv+mat
    const triCount = Math.max(1, tris.length);
    const triCols = Math.min(2048, Math.max(1, Math.ceil(Math.sqrt(triCount))));
    const triRows = Math.ceil(triCount / triCols);
    const posData = new Float32Array(triCols * triRows * 3 * 4);
    const normData = new Float32Array(triCols * triRows * 3 * 4);
    const uvMatData = new Float32Array(triCols * triRows * 2 * 4);
    for (let i = 0; i < tris.length; ++i) {
        const t = tris[indices[i]];
        const po = i * 12;
        posData[po + 0] = t.p0[0]; posData[po + 1] = t.p0[1]; posData[po + 2] = t.p0[2]; posData[po + 3] = t.matIdx;
        posData[po + 4] = t.p1[0]; posData[po + 5] = t.p1[1]; posData[po + 6] = t.p1[2]; posData[po + 7] = t.uv0[0];
        posData[po + 8] = t.p2[0]; posData[po + 9] = t.p2[1]; posData[po + 10] = t.p2[2]; posData[po + 11] = t.uv0[1];
        normData[po + 0] = t.n0[0]; normData[po + 1] = t.n0[1]; normData[po + 2] = t.n0[2]; normData[po + 3] = t.uv1[0];
        normData[po + 4] = t.n1[0]; normData[po + 5] = t.n1[1]; normData[po + 6] = t.n1[2]; normData[po + 7] = t.uv1[1];
        normData[po + 8] = t.n2[0]; normData[po + 9] = t.n2[1]; normData[po + 10] = t.n2[2]; normData[po + 11] = t.uv2[0];
        const uo = i * 8;
        uvMatData[uo + 0] = t.uv2[1];
        uvMatData[uo + 1] = t.matIdx;
    }

    // Pack materials: 4 RGBA32F texels per material
    const matCount = Math.max(1, materials.length);
    const matData = new Float32Array(matCount * 5 * 4);
    for (let i = 0; i < materials.length; ++i) {
        const m = materials[i];
        const mo = i * 20;
        matData[mo + 0] = m.albedo[0]; matData[mo + 1] = m.albedo[1]; matData[mo + 2] = m.albedo[2]; matData[mo + 3] = m.roughness;
        matData[mo + 4] = m.emissive[0]; matData[mo + 5] = m.emissive[1]; matData[mo + 6] = m.emissive[2]; matData[mo + 7] = m.metalness;
        matData[mo + 8] = m.transmission; matData[mo + 9] = m.ior; matData[mo + 10] = m.alphaCutoff; matData[mo + 11] = m.clearcoat;
        matData[mo + 12] = m.atlasRect[0]; matData[mo + 13] = m.atlasRect[1]; matData[mo + 14] = m.atlasRect[2]; matData[mo + 15] = m.atlasRect[3];
        matData[mo + 16] = m.clearcoatRoughness; matData[mo + 17] = 0; matData[mo + 18] = 0; matData[mo + 19] = 0;
    }

    return {
        nodeCount: nodes.length,
        triCount: tris.length,
        bvhTexW,
        bvhData,
        triCols,
        triRows,
        posData,
        normData,
        uvMatData,
        matCount,
        matData,
        atlas,
        lights: lights.slice(0, kMaxLights),
        ambient,
        hasBg: Boolean(scene.background?.isColor),
        bg: scene.background?.isColor
            ? [srgbToLinear(scene.background.r), srgbToLinear(scene.background.g), srgbToLinear(scene.background.b)]
            : [0, 0, 0],
    };
}

const kQuadVert = `#version 300 es
precision highp float;
const vec2 kVerts[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 vUv;
void main() {
    vec2 p = kVerts[gl_VertexID];
    vUv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}`;

const kPathFrag = `#version 300 es
precision highp float;
precision highp sampler2D;

in vec2 vUv;
out vec4 outColor;

uniform sampler2D uPrevAccum;
uniform sampler2D uBvh;
uniform sampler2D uTriPos;
uniform sampler2D uTriNorm;
uniform sampler2D uTriUv;
uniform sampler2D uMaterials;
uniform sampler2D uAtlas;

uniform mat4 uInvViewProj;
uniform vec2 uResolution;
uniform int uTriCount;
uniform int uTriCols;
uniform int uBvhWidth;
uniform int uFrameIndex;
uniform int uSampleCount;
uniform int uMaxBounces;
uniform int uSamplesPerPixel;
uniform int uAccumulate;
uniform float uSkyIntensity;
uniform float uRadianceClamp;
uniform float uAperture;
uniform float uFocusDistance;
uniform vec3 uBgColor;
uniform float uHasBg;
uniform vec3 uAmbient;
uniform int uLightCount;
uniform vec4 uLightPos[16];
uniform vec4 uLightColor[16];
uniform vec4 uLightDirCone[16];
uniform float uLightInner[16];

const float kPi = 3.14159265359;

uint pcgHash(uint v) {
    uint s = v * 747796405u + 2891336453u;
    uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}

float rand01(inout uint rng) {
    rng = pcgHash(rng);
    return float(rng & 0x00FFFFFFu) / 16777216.0;
}

void buildBasis(vec3 n, out vec3 t, out vec3 b) {
    vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

vec3 sampleCosine(vec3 n, float u1, float u2) {
    float r = sqrt(u1);
    float phi = 2.0 * kPi * u2;
    vec3 t, b;
    buildBasis(n, t, b);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1.0 - u1)));
}

vec3 sampleGgx(vec3 n, float rough, float u1, float u2) {
    float a = max(0.02, rough * rough);
    float a2 = a * a;
    float phi = 2.0 * kPi * u2;
    float cosT = sqrt((1.0 - u1) / max(1e-5, 1.0 + (a2 - 1.0) * u1));
    float sinT = sqrt(max(0.0, 1.0 - cosT * cosT));
    vec3 t, b;
    buildBasis(n, t, b);
    return normalize(t * (sinT * cos(phi)) + b * (sinT * sin(phi)) + n * cosT);
}

vec3 fresnel(float cosT, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosT, 0.0, 1.0), 5.0);
}

float distGgx(float ndh, float rough) {
    float a = max(0.02, rough * rough);
    float a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / max(1e-5, kPi * d * d);
}

float geomSmith(float ndv, float ndl, float rough) {
    float r = rough + 1.0;
    float k = (r * r) * 0.125;
    return (ndv / max(1e-5, ndv * (1.0 - k) + k)) * (ndl / max(1e-5, ndl * (1.0 - k) + k));
}

bool hitAabb(vec3 ro, vec3 invDir, vec3 bMin, vec3 bMax, float tMax) {
    vec3 t0 = (bMin - ro) * invDir;
    vec3 t1 = (bMax - ro) * invDir;
    vec3 tNear = min(t0, t1);
    vec3 tFar = max(t0, t1);
    float tEnter = max(max(tNear.x, tNear.y), max(tNear.z, 0.001));
    float tExit = min(min(tFar.x, tFar.y), min(tFar.z, tMax));
    return tExit >= tEnter;
}

ivec2 triCoord(int idx, int sub, int stride) {
    int lin = idx * stride + sub;
    int w = uTriCols * stride;
    return ivec2(lin % w, lin / w);
}

struct HitInfo {
    bool hit;
    float t;
    vec3 pos;
    vec3 norm;
    vec3 geomN;
    vec2 uv;
    int matIdx;
    bool front;
};

HitInfo traceScene(vec3 ro, vec3 rd, float maxT, bool anyHit) {
    HitInfo res;
    res.hit = false;
    res.t = maxT;
    if (uTriCount <= 0) return res;

    vec3 invDir = 1.0 / (rd + vec3(${kFloatEps}) * sign(rd + vec3(1e-9)));
    int stack[32];
    int sp = 0;
    stack[sp++] = 0;

    while (sp > 0) {
        int ni = stack[--sp];
        vec4 n0 = texelFetch(uBvh, ivec2(ni * 3 + 0, 0), 0);
        vec4 n1 = texelFetch(uBvh, ivec2(ni * 3 + 1, 0), 0);
        if (!hitAabb(ro, invDir, n0.xyz, n1.xyz, res.t)) continue;

        vec4 n2 = texelFetch(uBvh, ivec2(ni * 3 + 2, 0), 0);
        int count = int(n2.y + 0.5);
        if (count > 0) {
            int start = int(n2.x + 0.5);
            for (int i = 0; i < count; ++i) {
                int ti = start + i;
                vec4 p0m = texelFetch(uTriPos, triCoord(ti, 0, 3), 0);
                vec4 p1u = texelFetch(uTriPos, triCoord(ti, 1, 3), 0);
                vec4 p2v = texelFetch(uTriPos, triCoord(ti, 2, 3), 0);
                vec3 e1 = p1u.xyz - p0m.xyz;
                vec3 e2 = p2v.xyz - p0m.xyz;
                vec3 pvec = cross(rd, e2);
                float det = dot(e1, pvec);
                if (abs(det) < 1e-7) continue;
                float invDet = 1.0 / det;
                vec3 tvec = ro - p0m.xyz;
                float u = dot(tvec, pvec) * invDet;
                if (u < 0.0 || u > 1.0) continue;
                vec3 qvec = cross(tvec, e1);
                float v = dot(rd, qvec) * invDet;
                if (v < 0.0 || u + v > 1.0) continue;
                float t = dot(e2, qvec) * invDet;
                if (t > 0.0015 && t < res.t) {
                    res.hit = true;
                    res.t = t;
                    if (anyHit) return res;
                    vec4 nt0 = texelFetch(uTriNorm, triCoord(ti, 0, 3), 0);
                    vec4 nt1 = texelFetch(uTriNorm, triCoord(ti, 1, 3), 0);
                    vec4 nt2 = texelFetch(uTriNorm, triCoord(ti, 2, 3), 0);
                    vec4 ut = texelFetch(uTriUv, triCoord(ti, 0, 2), 0);
                    float w = 1.0 - u - v;
                    res.pos = ro + rd * t;
                    vec3 gn = normalize(cross(e1, e2));
                    res.front = dot(gn, -rd) >= 0.0;
                    res.geomN = res.front ? gn : -gn;
                    vec3 sn = normalize(nt0.xyz * w + nt1.xyz * u + nt2.xyz * v);
                    res.norm = dot(sn, res.geomN) >= 0.0 ? sn : -sn;
                    res.uv = vec2(p1u.w, p2v.w) * w + vec2(nt0.w, nt1.w) * u + vec2(nt2.w, ut.x) * v;
                    res.matIdx = int(p0m.w + 0.5);
                }
            }
        } else {
            int left = int(n0.w + 0.5);
            int right = int(n1.w + 0.5);
            if (left >= 0 && sp < 31) stack[sp++] = left;
            if (right >= 0 && sp < 31) stack[sp++] = right;
        }
    }
    return res;
}

vec3 evalSky(vec3 dir) {
    if (uHasBg > 0.5) return uBgColor * max(0.05, uSkyIntensity);
    vec3 ground = vec3(0.08, 0.09, 0.10);
    vec3 horizon = vec3(0.45, 0.56, 0.72);
    vec3 zenith = vec3(0.14, 0.28, 0.58);
    vec3 sky = dir.y >= 0.0 ? mix(horizon, zenith, pow(dir.y, 0.65)) : mix(horizon, ground, clamp(-dir.y * 2.5, 0.0, 1.0));
    return sky * max(0.05, uSkyIntensity);
}

void main() {
    uint px = uint(gl_FragCoord.x) + uint(gl_FragCoord.y) * uint(uResolution.x);
    uint rng = px * 1973u + uint(uFrameIndex) * 9277u + 26699u;

    vec3 acc = vec3(0.0);
    int spp = max(1, uSamplesPerPixel);
    int bounces = max(1, uMaxBounces);

    for (int s = 0; s < spp; ++s) {
        vec2 jitter = (uAccumulate != 0 || spp > 1) ? (vec2(rand01(rng), rand01(rng)) - 0.5) : vec2(0.0);
        vec2 uv = (gl_FragCoord.xy + jitter) / uResolution;
        vec2 ndc = uv * 2.0 - 1.0;
        vec4 pNear = uInvViewProj * vec4(ndc, -1.0, 1.0);
        vec4 pFar = uInvViewProj * vec4(ndc, 1.0, 1.0);
        pNear.xyz /= pNear.w;
        pFar.xyz /= pFar.w;
        vec3 ro = pNear.xyz;
        vec3 rd = normalize(pFar.xyz - pNear.xyz);

        if (uAperture > 1e-5 && uFocusDistance > 1e-3) {
            vec4 cNear = uInvViewProj * vec4(0.0, 0.0, -1.0, 1.0);
            vec4 cFar = uInvViewProj * vec4(0.0, 0.0, 1.0, 1.0);
            vec4 rNear = uInvViewProj * vec4(1.0, 0.0, -1.0, 1.0);
            vec4 uNear = uInvViewProj * vec4(0.0, 1.0, -1.0, 1.0);
            cNear.xyz /= cNear.w;
            cFar.xyz /= cFar.w;
            rNear.xyz /= rNear.w;
            uNear.xyz /= uNear.w;
            vec3 camFwd = normalize(cFar.xyz - cNear.xyz);
            vec3 camRight = normalize(rNear.xyz - cNear.xyz);
            vec3 camUp = normalize(uNear.xyz - cNear.xyz);
            float diskR = sqrt(rand01(rng)) * uAperture;
            float diskTheta = 2.0 * kPi * rand01(rng);
            vec3 focusPt = ro + rd * (uFocusDistance / max(0.05, dot(rd, camFwd)));
            ro += camRight * (diskR * cos(diskTheta)) + camUp * (diskR * sin(diskTheta));
            rd = normalize(focusPt - ro);
        }

        vec3 throughput = vec3(1.0);
        vec3 rad = vec3(0.0);

        for (int b = 0; b < bounces; ++b) {
            HitInfo hit = traceScene(ro, rd, 10000.0, false);
            if (!hit.hit) {
                rad += throughput * evalSky(rd);
                break;
            }
            vec4 m0 = texelFetch(uMaterials, ivec2(hit.matIdx * 5 + 0, 0), 0);
            vec4 m1 = texelFetch(uMaterials, ivec2(hit.matIdx * 5 + 1, 0), 0);
            vec4 m2 = texelFetch(uMaterials, ivec2(hit.matIdx * 5 + 2, 0), 0);
            vec4 m3 = texelFetch(uMaterials, ivec2(hit.matIdx * 5 + 3, 0), 0);
            vec4 m4 = texelFetch(uMaterials, ivec2(hit.matIdx * 5 + 4, 0), 0);
            vec3 albedo = m0.rgb;
            if (m3.x >= 0.0) {
                vec2 fuv = fract(hit.uv);
                vec4 tx = texture(uAtlas, vec2(m3.x + fuv.x * m3.z, m3.y + (1.0 - fuv.y) * m3.w));
                albedo *= pow(clamp(tx.rgb, 0.0, 1.0), vec3(2.2));
            }
            float rough = clamp(m0.a, 0.04, 1.0);
            vec3 emissive = m1.rgb;
            float metal = clamp(m1.a, 0.0, 1.0);
            float trans = clamp(m2.x, 0.0, 1.0);
            float ior = max(1.01, m2.y);
            float clearcoat = clamp(m2.w, 0.0, 1.0);
            float ccRough = clamp(m4.x, 0.04, 1.0);
            vec3 V = -rd;
            rad += throughput * emissive;

            if (trans > 0.01) {
                float eta = hit.front ? (1.0 / ior) : ior;
                float cosI = clamp(dot(hit.norm, V), 0.0, 1.0);
                float f0s = (1.0 - ior) / (1.0 + ior);
                f0s *= f0s;
                float reflProb = f0s + (1.0 - f0s) * pow(1.0 - cosI, 5.0);
                vec3 refr = refract(-V, hit.norm, eta);
                if (dot(refr, refr) < 1e-6 || rand01(rng) < reflProb) {
                    vec3 hn = sampleGgx(hit.norm, rough * 0.35, rand01(rng), rand01(rng));
                    rd = normalize(reflect(-V, hn));
                    ro = hit.pos + hit.geomN * 0.0025;
                } else {
                    throughput *= mix(vec3(1.0), albedo, hit.front ? trans * 0.5 : trans);
                    rd = normalize(refr);
                    ro = hit.pos - hit.geomN * 0.0025;
                }
                continue;
            }

            vec3 F0 = mix(vec3(0.04), albedo, metal);
            rad += throughput * albedo * (1.0 - metal) * uAmbient * 0.25;

            for (int li = 0; li < uLightCount; ++li) {
                int lt = int(uLightColor[li].w + 0.5);
                vec3 L;
                float maxDist = 10000.0;
                float atten = 1.0;
                if (lt == 0) {
                    L = normalize(uLightPos[li].xyz);
                } else {
                    vec3 toL = uLightPos[li].xyz - hit.pos;
                    float d2 = max(1e-4, dot(toL, toL));
                    maxDist = sqrt(d2);
                    L = toL / maxDist;
                    if (uLightPos[li].w > 0.0 && maxDist > uLightPos[li].w) continue;
                    atten = 1.0 / d2;
                    if (lt == 2) {
                        float ca = dot(-L, normalize(uLightDirCone[li].xyz));
                        float co = uLightDirCone[li].w;
                        float ci = max(co + 0.001, uLightInner[li]);
                        float cone = clamp((ca - co) / (ci - co), 0.0, 1.0);
                        if (cone <= 0.0) continue;
                        atten *= cone;
                    }
                }
                float ndl = dot(hit.norm, L);
                if (ndl <= 0.0) continue;
                if (traceScene(hit.pos + hit.geomN * 0.0025, L, maxDist - 0.003, true).hit) continue;
                vec3 H = normalize(V + L);
                float ndv = max(1e-4, dot(hit.norm, V));
                vec3 F = fresnel(max(0.0, dot(V, H)), F0);
                vec3 spec = (distGgx(max(0.0, dot(hit.norm, H)), rough) * geomSmith(ndv, ndl, rough) * F) / max(1e-4, 4.0 * ndv * ndl);
                vec3 brdf = (vec3(1.0) - F) * (1.0 - metal) * (albedo / kPi) + spec;
                if (clearcoat > 0.01) {
                    vec3 ccF = fresnel(max(0.0, dot(V, H)), vec3(0.04));
                    vec3 ccSpec = (distGgx(max(0.0, dot(hit.norm, H)), ccRough) * geomSmith(ndv, ndl, ccRough) * ccF) / max(1e-4, 4.0 * ndv * ndl);
                    brdf = brdf * (1.0 - clearcoat * ccF.r) + clearcoat * ccSpec;
                }
                rad += throughput * brdf * uLightColor[li].rgb * ndl * atten;
            }

            float ndv = max(1e-4, dot(hit.norm, V));
            vec3 Fv = fresnel(ndv, F0);
            float sp = clamp(mix(0.15, 0.9, max(Fv.r, max(Fv.g, Fv.b))), 0.1, 0.95);
            if (rand01(rng) < sp) {
                vec3 H = sampleGgx(hit.norm, rough, rand01(rng), rand01(rng));
                vec3 nd = reflect(-V, H);
                float ndl = dot(hit.norm, nd);
                if (ndl <= 0.0) break;
                float ndh = max(1e-4, dot(hit.norm, H));
                float vdh = max(1e-4, dot(V, H));
                throughput *= (fresnel(vdh, F0) * geomSmith(ndv, ndl, rough) * vdh) / max(1e-4, ndv * ndh * sp);
                rd = nd;
            } else {
                rd = sampleCosine(hit.norm, rand01(rng), rand01(rng));
                throughput *= (vec3(1.0) - Fv) * (1.0 - metal) * albedo / max(1e-4, 1.0 - sp);
            }
            ro = hit.pos + hit.geomN * 0.0025;
            if (b >= 2) {
                float p = clamp(max(throughput.r, max(throughput.g, throughput.b)), 0.05, 0.95);
                if (rand01(rng) > p) break;
                throughput /= p;
            }
        }
        acc += clamp(rad, vec3(0.0), vec3(max(1.0, uRadianceClamp)));
    }
    acc /= float(spp);

    if (uAccumulate != 0 && uSampleCount > 0) {
        vec3 prev = texture(uPrevAccum, vUv).rgb;
        float w = 1.0 / float(uSampleCount + 1);
        acc = mix(prev, acc, w);
    }
    outColor = vec4(acc, 1.0);
}`;

const kDisplayFrag = `#version 300 es
precision highp float;
in vec2 vUv;
out vec4 outColor;
uniform sampler2D uAccum;
uniform float uExposure;
vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
void main() {
    vec3 c = aces(texture(uAccum, vUv).rgb * max(0.05, uExposure));
    outColor = vec4(pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);
}`;

function compileProgram(gl, vsSrc, fsSrc) {
    const compile = (type, src) => {
        const s = gl.createShader(type);
        gl.shaderSource(s, src);
        gl.compileShader(s);
        if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) {
            const msg = gl.getShaderInfoLog(s) || 'shader compile failed';
            gl.deleteShader(s);
            throw new Error(msg);
        }
        return s;
    };
    const vs = compile(gl.VERTEX_SHADER, vsSrc);
    const fs = compile(gl.FRAGMENT_SHADER, fsSrc);
    const prog = gl.createProgram();
    gl.attachShader(prog, vs);
    gl.attachShader(prog, fs);
    gl.linkProgram(prog);
    gl.deleteShader(vs);
    gl.deleteShader(fs);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
        const msg = gl.getProgramInfoLog(prog) || 'program link failed';
        gl.deleteProgram(prog);
        throw new Error(msg);
    }
    return prog;
}

function makeFloatTex(gl, data, w, h) {
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA32F, w, h, 0, gl.RGBA, gl.FLOAT, data);
    return tex;
}

function mountRtTogglePill(initialOn, onToggle) {
    if (typeof document === 'undefined' || !document.body) return null;
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.dataset.luciaRtToggle = 'true';
    btn.style.cssText = 'position:fixed;top:12px;right:12px;z-index:1000;padding:6px 12px;' +
        'border-radius:999px;border:1px solid rgba(255,255,255,0.22);font:600 12px system-ui,sans-serif;' +
        'cursor:pointer;background:rgba(20,24,30,0.82);color:#e5e7eb;backdrop-filter:blur(6px);';
    const sync = on => {
        btn.textContent = on ? 'RT On' : 'RT Off';
        btn.style.borderColor = on ? 'rgba(251,191,36,0.7)' : 'rgba(255,255,255,0.22)';
    };
    let state = initialOn;
    sync(state);
    btn.addEventListener('click', () => {
        state = !state;
        sync(state);
        onToggle(state);
    });
    document.body.appendChild(btn);
    return btn;
}

export class PathTracedRenderer {
    constructor({ canvas, pathTracing = {}, exposure = 1.0, showToggle = true } = {}) {
        this.domElement = canvas;
        this.toneMapping = THREE.ACESFilmicToneMapping;
        this.toneMappingExposure = exposure;
        this.shadowMap = { enabled: true, type: THREE.PCFShadowMap };
        this._rtEnabled = pathTracing.enabled !== false;
        this._cfg = {
            enabled: this._rtEnabled,
            maxBounces: clamp(pathTracing.maxBounces ?? 4, 1, 12),
            samplesPerPixel: clamp(pathTracing.samplesPerPixel ?? 1, 1, 16),
            accumulate: pathTracing.accumulate !== false,
            denoise: pathTracing.denoise !== false,
            denoiseStrength: pathTracing.denoiseStrength ?? 1.0,
            denoiseIterations: pathTracing.denoiseIterations ?? 3,
            skyIntensity: pathTracing.skyIntensity ?? 1.0,
            radianceClamp: pathTracing.radianceClamp ?? 32.0,
            aperture: pathTracing.aperture ?? 0.0,
            focusDistance: pathTracing.focusDistance ?? 10.0,
            exposure,
        };
        this._nativeMode = typeof globalThis.__luciaGlSetPathTracing === 'function';
        this._width = canvas?.width || 1280;
        this._height = canvas?.height || 720;
        this._dpr = 1;
        this._renderTarget = null;
        this._rafCb = null;
        this._rafId = 0;
        this._samples = 0;
        this._frameIdx = 0;
        this._lastVp = '';
        this._sceneDirty = true;
        this._bvh = null;
        this._raster = null;
        this._gl = null;
        this._toggleBtn = null;

        if (this._nativeMode) {
            this._raster = new THREE.WebGLRenderer({ canvas, antialias: true });
            this._raster.toneMapping = THREE.ACESFilmicToneMapping;
            this._raster.toneMappingExposure = exposure;
            this._raster.setPathTracing(this._cfg);
        } else {
            this._initBrowserGl();
        }
        if (showToggle && !this._nativeMode) {
            this._toggleBtn = mountRtTogglePill(this._rtEnabled, on => {
                this.setPathTracing({ enabled: on });
            });
        }
    }

    _initBrowserGl() {
        const gl = this.domElement?.getContext('webgl2', { antialias: false, preserveDrawingBuffer: false });
        const floatExt = gl?.getExtension('EXT_color_buffer_float');
        if (!gl || !floatExt) {
            this._rtEnabled = false;
            this._cfg.enabled = false;
            this._raster = new THREE.WebGLRenderer({ canvas: this.domElement, antialias: true });
            return;
        }
        this._gl = gl;
        this._ptProg = compileProgram(gl, kQuadVert, kPathFrag);
        this._dispProg = compileProgram(gl, kQuadVert, kDisplayFrag);
        this._vao = gl.createVertexArray();
        this._accumTex = [null, null];
        this._accumFbo = [null, null];
        this._ping = 0;
        this._ensureAccumTargets();
    }

    _ensureAccumTargets() {
        const gl = this._gl;
        if (!gl) return;
        const w = Math.max(1, Math.round(this._width * this._dpr));
        const h = Math.max(1, Math.round(this._height * this._dpr));
        if (this._accumW === w && this._accumH === h && this._accumTex[0]) return;
        this._accumW = w;
        this._accumH = h;
        for (let i = 0; i < 2; ++i) {
            if (this._accumTex[i]) gl.deleteTexture(this._accumTex[i]);
            if (this._accumFbo[i]) gl.deleteFramebuffer(this._accumFbo[i]);
            const tex = makeFloatTex(gl, null, w, h);
            const fbo = gl.createFramebuffer();
            gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
            gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
            this._accumTex[i] = tex;
            this._accumFbo[i] = fbo;
        }
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        this.resetAccumulation();
    }

    _uploadBvh(scene) {
        const gl = this._gl;
        if (!gl) return;
        const bvh = buildSceneBvh(scene);
        for (const key of ['_bvhTex', '_posTex', '_normTex', '_uvTex', '_matTex', '_atlasTex']) {
            if (this[key]) { gl.deleteTexture(this[key]); this[key] = null; }
        }
        this._bvhTex = makeFloatTex(gl, bvh.bvhData, bvh.bvhTexW, 1);
        this._posTex = makeFloatTex(gl, bvh.posData, bvh.triCols * 3, bvh.triRows);
        this._normTex = makeFloatTex(gl, bvh.normData, bvh.triCols * 3, bvh.triRows);
        this._uvTex = makeFloatTex(gl, bvh.uvMatData, bvh.triCols * 2, bvh.triRows);
        this._matTex = makeFloatTex(gl, bvh.matData, bvh.matCount * 5, 1);
        this._atlasTex = gl.createTexture();
        gl.bindTexture(gl.TEXTURE_2D, this._atlasTex);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
        if (bvh.atlas.canvas) {
            gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, bvh.atlas.canvas);
        } else {
            gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array([255, 255, 255, 255]));
        }
        this._bvh = bvh;
        this._sceneDirty = false;
        this.resetAccumulation();
    }

    setPathTracing(opts = {}) {
        const cfg = typeof opts === 'boolean' ? { enabled: opts } : opts;
        Object.assign(this._cfg, cfg);
        this._rtEnabled = Boolean(this._cfg.enabled);
        if (this._nativeMode && this._raster) {
            this._raster.setPathTracing(this._cfg);
        } else if (!this._rtEnabled && !this._raster && this.domElement) {
            this._raster = new THREE.WebGLRenderer({ canvas: this.domElement, antialias: true });
            this._raster.toneMapping = THREE.ACESFilmicToneMapping;
            this._raster.toneMappingExposure = this.toneMappingExposure;
            this._raster.setPixelRatio(this._dpr);
            this._raster.setSize(this._width, this._height, false);
        }
        this.resetAccumulation();
    }

    getPathTracingStats() {
        if (this._nativeMode && this._raster) return this._raster.getPathTracingStats();
        return {
            supported: Boolean(this._gl),
            enabled: this._rtEnabled,
            samples: this._samples,
            maxBounces: this._cfg.maxBounces,
            samplesPerPixel: this._cfg.samplesPerPixel,
        };
    }

    resetAccumulation() {
        this._samples = 0;
        if (this._nativeMode && this._raster?.resetAccumulation) this._raster.resetAccumulation();
    }

    setPixelRatio(r) {
        this._dpr = r > 0 ? r : 1;
        if (this._raster) this._raster.setPixelRatio(this._dpr);
        this._ensureAccumTargets();
    }

    getPixelRatio() { return this._dpr; }

    setSize(w, h, updateStyle = true) {
        this._width = Math.max(1, w);
        this._height = Math.max(1, h);
        if (this.domElement) {
            this.domElement.width = Math.round(this._width * this._dpr);
            this.domElement.height = Math.round(this._height * this._dpr);
            if (updateStyle !== false) {
                this.domElement.style.width = `${this._width}px`;
                this.domElement.style.height = `${this._height}px`;
            }
        }
        if (this._raster) this._raster.setSize(this._width, this._height, updateStyle);
        this._ensureAccumTargets();
    }

    setRenderTarget(rt) {
        this._renderTarget = rt;
        if (this._raster) this._raster.setRenderTarget(rt);
    }

    getRenderTarget() { return this._renderTarget; }

    setAnimationLoop(cb) {
        if (this._nativeMode && this._raster) {
            this._raster.setAnimationLoop(cb);
            return;
        }
        this._rafCb = cb;
        if (this._rafId) {
            cancelAnimationFrame(this._rafId);
            this._rafId = 0;
        }
        if (typeof cb === 'function') {
            const tick = now => {
                if (!this._rafCb) return;
                this._rafId = requestAnimationFrame(tick);
                this._rafCb(now);
            };
            this._rafId = requestAnimationFrame(tick);
        }
    }

    render(scene, camera) {
        if (this._nativeMode && this._raster) {
            this._raster.render(scene, camera);
            return;
        }
        if (!this._rtEnabled || !this._gl || this._renderTarget) {
            if (!this._raster) {
                this._raster = new THREE.WebGLRenderer({ canvas: this.domElement, antialias: true });
                this._raster.setPixelRatio(this._dpr);
                this._raster.setSize(this._width, this._height, false);
            }
            this._raster.toneMappingExposure = this.toneMappingExposure;
            this._raster.render(scene, camera);
            return;
        }
        const gl = this._gl;
        this._ensureAccumTargets();
        if (this._sceneDirty || !this._bvh) this._uploadBvh(scene);

        camera.updateMatrixWorld(true);
        const vp = new THREE.Matrix4().multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse);
        const vpKey = vp.elements.map(x => x.toFixed(4)).join(',');
        if (vpKey !== this._lastVp) {
            this._lastVp = vpKey;
            this._samples = 0;
        }
        const invVp = vp.clone().invert();
        const prevSlot = this._ping;
        const curSlot = prevSlot ^ 1;
        this._ping = curSlot;

        gl.bindVertexArray(this._vao);
        gl.useProgram(this._ptProg);
        gl.bindFramebuffer(gl.FRAMEBUFFER, this._accumFbo[curSlot]);
        gl.viewport(0, 0, this._accumW, this._accumH);

        const bindTex = (unit, tex, name) => {
            gl.activeTexture(gl.TEXTURE0 + unit);
            gl.bindTexture(gl.TEXTURE_2D, tex);
            gl.uniform1i(gl.getUniformLocation(this._ptProg, name), unit);
        };
        bindTex(0, this._accumTex[prevSlot], 'uPrevAccum');
        bindTex(1, this._bvhTex, 'uBvh');
        bindTex(2, this._posTex, 'uTriPos');
        bindTex(3, this._normTex, 'uTriNorm');
        bindTex(4, this._uvTex, 'uTriUv');
        bindTex(5, this._matTex, 'uMaterials');
        bindTex(6, this._atlasTex, 'uAtlas');

        gl.uniformMatrix4fv(gl.getUniformLocation(this._ptProg, 'uInvViewProj'), false, invVp.elements);
        gl.uniform2f(gl.getUniformLocation(this._ptProg, 'uResolution'), this._accumW, this._accumH);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uTriCount'), this._bvh.triCount);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uTriCols'), this._bvh.triCols);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uBvhWidth'), this._bvh.bvhTexW);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uFrameIndex'), ++this._frameIdx);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uSampleCount'), this._samples);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uMaxBounces'), this._cfg.maxBounces);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uSamplesPerPixel'), this._cfg.samplesPerPixel);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uAccumulate'), this._cfg.accumulate ? 1 : 0);
        gl.uniform1f(gl.getUniformLocation(this._ptProg, 'uSkyIntensity'), this._cfg.skyIntensity);
        gl.uniform1f(gl.getUniformLocation(this._ptProg, 'uRadianceClamp'), this._cfg.radianceClamp);
        gl.uniform1f(gl.getUniformLocation(this._ptProg, 'uAperture'), Math.max(0.0, this._cfg.aperture || 0.0));
        gl.uniform1f(gl.getUniformLocation(this._ptProg, 'uFocusDistance'), Math.max(0.05, this._cfg.focusDistance || 10.0));
        gl.uniform3fv(gl.getUniformLocation(this._ptProg, 'uBgColor'), this._bvh.bg);
        gl.uniform1f(gl.getUniformLocation(this._ptProg, 'uHasBg'), this._bvh.hasBg ? 1 : 0);
        gl.uniform3fv(gl.getUniformLocation(this._ptProg, 'uAmbient'), this._bvh.ambient);
        gl.uniform1i(gl.getUniformLocation(this._ptProg, 'uLightCount'), this._bvh.lights.length);
        for (let i = 0; i < this._bvh.lights.length; ++i) {
            const l = this._bvh.lights[i];
            gl.uniform4fv(gl.getUniformLocation(this._ptProg, `uLightPos[${i}]`), l.posOrDir);
            gl.uniform4fv(gl.getUniformLocation(this._ptProg, `uLightColor[${i}]`), l.color);
            gl.uniform4fv(gl.getUniformLocation(this._ptProg, `uLightDirCone[${i}]`), l.dirAndCone);
            gl.uniform1f(gl.getUniformLocation(this._ptProg, `uLightInner[${i}]`), l.cosInner ?? -1);
        }
        gl.drawArrays(gl.TRIANGLES, 0, 3);

        gl.useProgram(this._dispProg);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.viewport(0, 0, this._accumW, this._accumH);
        gl.activeTexture(gl.TEXTURE0);
        gl.bindTexture(gl.TEXTURE_2D, this._accumTex[curSlot]);
        gl.uniform1i(gl.getUniformLocation(this._dispProg, 'uAccum'), 0);
        gl.uniform1f(gl.getUniformLocation(this._dispProg, 'uExposure'), this.toneMappingExposure);
        gl.drawArrays(gl.TRIANGLES, 0, 3);

        if (this._cfg.accumulate) ++this._samples;
        else this._samples = this._cfg.samplesPerPixel;
    }

    dispose() {
        this.setAnimationLoop(null);
        this._toggleBtn?.remove();
        this._toggleBtn = null;
        this._raster?.dispose?.();
        if (this._gl) {
            const gl = this._gl;
            for (const key of ['_bvhTex', '_posTex', '_normTex', '_uvTex', '_matTex', '_atlasTex']) {
                if (this[key]) gl.deleteTexture(this[key]);
            }
            for (let i = 0; i < 2; ++i) {
                if (this._accumTex?.[i]) gl.deleteTexture(this._accumTex[i]);
                if (this._accumFbo?.[i]) gl.deleteFramebuffer(this._accumFbo[i]);
            }
            if (this._ptProg) gl.deleteProgram(this._ptProg);
            if (this._dispProg) gl.deleteProgram(this._dispProg);
            if (this._vao) gl.deleteVertexArray(this._vao);
        }
    }
}

export function createLuciaPathTracedRenderer(options = {}) {
    return new PathTracedRenderer(options);
}
