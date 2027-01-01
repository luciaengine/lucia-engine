#include "NativeWebGLBridge.h"

#include "NativeWebGLRenderer.h"
#include "QuickJsRuntime.h"
#include "ThreeJsSceneMirror.h"
#include "Logger/Logger.h"
#include "Types/FunctionRef.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

Rendering::TextureFormat MapThreeTextureType(int32_t threeType)
{
    if (threeType == 1015) // FloatType
        return Rendering::TextureFormat::R32G32B32A32_FLOAT;
    if (threeType == 1016) // HalfFloatType
        return Rendering::TextureFormat::R16G16B16A16_FLOAT;
    return Rendering::TextureFormat::RGBA8_UNORM;
}

// Numeric fields in one row written by writeMirrorNode in the JS renderer shim.
constexpr int kMirrorRowWidth = 76;

bool ExtractRawBytes(JSContext* ctx, JSValueConst val, const uint8_t*& outPtr, size_t& outByteLen, JSValue& outOwnedBuf)
{
    outPtr = nullptr;
    outByteLen = 0;
    outOwnedBuf = JS_UNDEFINED;

    if (uint8_t* p = JS_GetUint8Array(ctx, &outByteLen, val))
    {
        outPtr = p;
        return true;
    }

    size_t byteOffset = 0;
    size_t byteLen = 0;
    size_t elemSize = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &byteOffset, &byteLen, &elemSize);
    if (!JS_IsException(ab))
    {
        size_t abLen = 0;
        uint8_t* base = JS_GetArrayBuffer(ctx, &abLen, ab);
        if (base && byteOffset + byteLen <= abLen)
        {
            outPtr = base + byteOffset;
            outByteLen = byteLen;
            outOwnedBuf = ab;
            return true;
        }
        JS_FreeValue(ctx, ab);
        return false;
    }

    // Clear exception from JS_GetTypedArrayBuffer if val wasn't a TypedArray
    JSValue exc = JS_GetException(ctx);
    JS_FreeValue(ctx, exc);

    size_t abLen = 0;
    if (uint8_t* base = JS_GetArrayBuffer(ctx, &abLen, val))
    {
        outPtr = base;
        outByteLen = abLen;
        return true;
    }
    return false;
}

void ReadFloat32View(JSContext* context, JSValueConst view, FunctionRef<void(std::span<const uint8_t>)> read)
{
    const uint8_t* bytes = nullptr;
    size_t length = 0;
    JSValue buffer = JS_UNDEFINED;
    if (JS_GetTypedArrayTypeCtx(context, view) == JS_TYPED_ARRAY_FLOAT32 &&
        ExtractRawBytes(context, view, bytes, length, buffer))
    {
        read(std::span(bytes, length));
    }
    else
    {
        read({});
    }
    JS_FreeValue(context, buffer);
}

bool ReadInstanceMatrices(JSContext* context, JSValueConst item, JSAtom key, WebGLRecordedDraw& draw)
{
    JSValue matrices = JS_GetProperty(context, item, key);
    if (JS_IsUndefined(matrices))
    {
        JS_FreeValue(context, matrices);
        return true;
    }
    ReadFloat32View(context, matrices, [&draw](std::span<const uint8_t> bytes) {
        if (bytes.size() == static_cast<size_t>(draw.InstanceCount) * WebGLRecordedDraw::kInstanceMatrixBytes)
            draw.InstanceMatrixBytes.assign(bytes.begin(), bytes.end());
    });
    JS_FreeValue(context, matrices);
    return !draw.InstanceMatrixBytes.empty();
}

std::string GetStringProp(JSContext* ctx, JSValueConst obj, const char* name)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    std::string out;
    if (const char* s = JS_ToCString(ctx, v))
    {
        out = s;
        JS_FreeCString(ctx, s);
    }
    JS_FreeValue(ctx, v);
    return out;
}

int32_t GetIntProp(JSContext* ctx, JSValueConst obj, const char* name, int32_t fallback = 0)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    int32_t out = fallback;
    if (!JS_IsUndefined(v) && !JS_IsNull(v))
        JS_ToInt32(ctx, &out, v);
    JS_FreeValue(ctx, v);
    return out;
}

bool GetBoolProp(JSContext* ctx, JSValueConst obj, const char* name, bool fallback = false)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    bool out = fallback;
    if (!JS_IsUndefined(v))
        out = JS_ToBool(ctx, v) != 0;
    JS_FreeValue(ctx, v);
    return out;
}

int32_t GetIntAtom(JSContext* ctx, JSValueConst obj, JSAtom atom, int32_t fallback = 0)
{
    JSValue v = JS_GetProperty(ctx, obj, atom);
    int32_t out = fallback;
    if (!JS_IsUndefined(v) && !JS_IsNull(v))
        JS_ToInt32(ctx, &out, v);
    JS_FreeValue(ctx, v);
    return out;
}

bool GetBoolAtom(JSContext* ctx, JSValueConst obj, JSAtom atom, bool fallback = false)
{
    JSValue v = JS_GetProperty(ctx, obj, atom);
    bool out = fallback;
    if (!JS_IsUndefined(v))
        out = JS_ToBool(ctx, v) != 0;
    JS_FreeValue(ctx, v);
    return out;
}

float GetFloatAtom(JSContext* ctx, JSValueConst obj, JSAtom atom, float fallback = 0.0f)
{
    JSValue v = JS_GetProperty(ctx, obj, atom);
    double d = static_cast<double>(fallback);
    if (!JS_IsUndefined(v) && !JS_IsNull(v))
        JS_ToFloat64(ctx, &d, v);
    JS_FreeValue(ctx, v);
    return static_cast<float>(d);
}

void MultiplyMat4ColMajor(const float* a, const float* b, float* out)
{
    for (int col = 0; col < 4; ++col)
    {
        const float b0 = b[col * 4 + 0];
        const float b1 = b[col * 4 + 1];
        const float b2 = b[col * 4 + 2];
        const float b3 = b[col * 4 + 3];
        out[col * 4 + 0] = a[0] * b0 + a[4] * b1 + a[8] * b2 + a[12] * b3;
        out[col * 4 + 1] = a[1] * b0 + a[5] * b1 + a[9] * b2 + a[13] * b3;
        out[col * 4 + 2] = a[2] * b0 + a[6] * b1 + a[10] * b2 + a[14] * b3;
        out[col * 4 + 3] = a[3] * b0 + a[7] * b1 + a[11] * b2 + a[15] * b3;
    }
}

void InvertNormalMat4ColMajor(const float* m, float* out)
{
    const double a00 = m[0], a01 = m[1], a02 = m[2];
    const double a10 = m[4], a11 = m[5], a12 = m[6];
    const double a20 = m[8], a21 = m[9], a22 = m[10];
    const double b01 = a22 * a11 - a12 * a21;
    const double b11 = -a22 * a10 + a12 * a20;
    const double b21 = a21 * a10 - a11 * a20;
    double det = a00 * b01 + a01 * b11 + a02 * b21;
    std::memset(out, 0, 16u * sizeof(float));
    if (std::abs(det) < 1e-12)
    {
        out[0] = 1.0f;
        out[5] = 1.0f;
        out[10] = 1.0f;
        out[15] = 1.0f;
        return;
    }
    det = 1.0 / det;
    // Write transpose(inverse(M3)) into column-major out (a holds M3^T, so adj(a) transposed is (M^-1)^T).
    out[0] = static_cast<float>(b01 * det);
    out[4] = static_cast<float>((-a22 * a01 + a02 * a21) * det);
    out[8] = static_cast<float>((a12 * a01 - a02 * a11) * det);
    out[1] = static_cast<float>(b11 * det);
    out[5] = static_cast<float>((a22 * a00 - a02 * a20) * det);
    out[9] = static_cast<float>((-a12 * a00 + a02 * a10) * det);
    out[2] = static_cast<float>(b21 * det);
    out[6] = static_cast<float>((-a21 * a00 + a01 * a20) * det);
    out[10] = static_cast<float>((a11 * a00 - a01 * a10) * det);
    out[15] = 1.0f;
}

uint32_t ReadFloatArrayFast(JSContext* ctx, JSValueConst arr, JSAtom lengthAtom, float* dst, uint32_t maxN)
{
    if (!JS_IsObject(arr))
        return 0u;
    if (JS_GetTypedArrayTypeCtx(ctx, arr) == JS_TYPED_ARRAY_FLOAT32)
    {
        size_t byteOffset = 0;
        size_t byteLen = 0;
        size_t elemSize = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, arr, &byteOffset, &byteLen, &elemSize);
        if (!JS_IsException(ab))
        {
            size_t abLen = 0;
            const uint8_t* base = JS_GetArrayBuffer(ctx, &abLen, ab);
            uint32_t count = 0u;
            if (base && byteOffset + byteLen <= abLen)
            {
                count = std::min(static_cast<uint32_t>(byteLen / sizeof(float)), maxN);
                if (count > 0u)
                    std::memcpy(dst, base + byteOffset, static_cast<size_t>(count) * sizeof(float));
            }
            JS_FreeValue(ctx, ab);
            return count;
        }
        JS_FreeValue(ctx, JS_GetException(ctx));
    }

    JSValue lv = JS_GetProperty(ctx, arr, lengthAtom);
    uint32_t len = 0;
    JS_ToUint32(ctx, &len, lv);
    JS_FreeValue(ctx, lv);
    const uint32_t n = std::min(len, maxN);
    for (uint32_t i = 0; i < n; ++i)
    {
        JSValue elem = JS_GetPropertyUint32(ctx, arr, i);
        double d = 0.0;
        JS_ToFloat64(ctx, &d, elem);
        dst[i] = static_cast<float>(d);
        JS_FreeValue(ctx, elem);
    }
    return n;
}

const char* kWebGLShimPrelude = R"JS(
(function(global) {
    const _identityMat4 = new Float32Array([1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]);
    const _camPosScratch = new Float32Array(4);
    const _clearRgbaScratch = new Float32Array(4);
    const _frustumPlanes = new Float32Array(24);
    const _vpScratch = new Float32Array(16);
    function _extractFrustumPlanes(p, v, out) {
        for (let c = 0; c < 4; ++c) {
            const c4 = c * 4;
            const v0 = v[c4], v1 = v[c4 + 1], v2 = v[c4 + 2], v3 = v[c4 + 3];
            _vpScratch[c4]     = p[0] * v0 + p[4] * v1 + p[8]  * v2 + p[12] * v3;
            _vpScratch[c4 + 1] = p[1] * v0 + p[5] * v1 + p[9]  * v2 + p[13] * v3;
            _vpScratch[c4 + 2] = p[2] * v0 + p[6] * v1 + p[10] * v2 + p[14] * v3;
            _vpScratch[c4 + 3] = p[3] * v0 + p[7] * v1 + p[11] * v2 + p[15] * v3;
        }
        const m = _vpScratch;
        const setPlane = (idx, a, b, c, d) => {
            const len = Math.hypot(a, b, c);
            if (len > 1e-6) {
                const inv = 1 / len;
                out[idx] = a * inv; out[idx + 1] = b * inv; out[idx + 2] = c * inv; out[idx + 3] = d * inv;
            } else {
                out[idx] = 0; out[idx + 1] = 0; out[idx + 2] = 0; out[idx + 3] = 1;
            }
        };
        setPlane(0,  m[3] + m[0], m[7] + m[4], m[11] + m[8],  m[15] + m[12]); // left
        setPlane(4,  m[3] - m[0], m[7] - m[4], m[11] - m[8],  m[15] - m[12]); // right
        setPlane(8,  m[3] + m[1], m[7] + m[5], m[11] + m[9],  m[15] + m[13]); // bottom
        setPlane(12, m[3] - m[1], m[7] - m[5], m[11] - m[9],  m[15] - m[13]); // top
        setPlane(16, m[3] + m[2], m[7] + m[6], m[11] + m[10], m[15] + m[14]); // near
        setPlane(20, m[3] - m[2], m[7] - m[6], m[11] - m[10], m[15] - m[14]); // far
    }
    function _sphereInFrustum(planes, node) {
        if (node.frustumCulled === false || node.isInstancedMesh || node.isPoints) return true;
        const g = node.geometry;
        if (!g || g.isInstancedBufferGeometry) return true;
        let bs = g.boundingSphere;
        if (!bs && typeof g.computeBoundingSphere === 'function') {
            g.computeBoundingSphere();
            bs = g.boundingSphere;
        }
        if (!bs || !Number.isFinite(bs.radius) || bs.radius <= 0) return true;
        const me = node.matrixWorld && node.matrixWorld.elements;
        if (!me) return true;
        const lx = bs.center.x, ly = bs.center.y, lz = bs.center.z;
        const wx = me[0] * lx + me[4] * ly + me[8]  * lz + me[12];
        const wy = me[1] * lx + me[5] * ly + me[9]  * lz + me[13];
        const wz = me[2] * lx + me[6] * ly + me[10] * lz + me[14];
        const sx = me[0] * me[0] + me[1] * me[1] + me[2] * me[2];
        const sy = me[4] * me[4] + me[5] * me[5] + me[6] * me[6];
        const sz = me[8] * me[8] + me[9] * me[9] + me[10] * me[10];
        const wr = bs.radius * Math.sqrt(Math.max(sx, sy, sz));
        for (let i = 0; i < 24; i += 4) {
            if (planes[i] * wx + planes[i + 1] * wy + planes[i + 2] * wz + planes[i + 3] < -wr) {
                return false;
            }
        }
        return true;
    }
    const _editViewScratch = new Float32Array(16);
    const _editProjScratch = new Float32Array(16);
    const _editCamPosScratch = new Float32Array(4);
    const _appCamPosScratch = new Float32Array(3);
    const _appCamFwdScratch = new Float32Array(3);
    const _progSamplers = new Map();

    let _nextMirrorId = 1;
    let _nextOutlineGeoId = 1;
    const _mirrorIdToNode = new Map();
    const _nodeOffsets = new Map();
    const _nodeVisOverrides = new Map();
    const _deletedMirrorIds = new Set();

    function assignMirrorId(node) {
        if (!node.__luciaMirrorId) {
            const id = _nextMirrorId++;
            node.__luciaMirrorId = id;
            _mirrorIdToNode.set(id, node);
        }
        return node.__luciaMirrorId;
    }

    function _extractAttrF32(attr, wantSize) {
        if (!attr || !attr.count) return null;
        const count = attr.count | 0;
        if (count <= 0) return null;
        if (!attr.isInterleavedBufferAttribute && attr.itemSize === wantSize &&
            attr.array instanceof Float32Array && attr.array.length >= count * wantSize) {
            return attr.array;
        }
        if (wantSize === 3 && typeof attr.getX === 'function') {
            const out = new Float32Array(count * 3);
            for (let i = 0; i < count; ++i) {
                out[i * 3 + 0] = attr.getX(i);
                out[i * 3 + 1] = attr.getY(i);
                out[i * 3 + 2] = attr.getZ(i);
            }
            return out;
        }
        if (wantSize === 2 && typeof attr.getX === 'function') {
            const out = new Float32Array(count * 2);
            for (let i = 0; i < count; ++i) {
                out[i * 2 + 0] = attr.getX(i);
                out[i * 2 + 1] = attr.getY(i);
            }
            return out;
        }
        return null;
    }

    function _readRgb(c, fallbackR, fallbackG, fallbackB) {
        if (!c) return [fallbackR, fallbackG, fallbackB];
        if (typeof c === 'number' && Number.isFinite(c)) {
            const n = c >>> 0;
            return [((n >> 16) & 255) / 255.0, ((n >> 8) & 255) / 255.0, (n & 255) / 255.0];
        }
        if (typeof c === 'object' && typeof c.r === 'number' && typeof c.g === 'number' && typeof c.b === 'number') {
            return [Number(c.r) || 0, Number(c.g) || 0, Number(c.b) || 0];
        }
        return [fallbackR, fallbackG, fallbackB];
    }

    function _buildLightTargetWorldMatrix(node, baseWorld) {
        const nm = (baseWorld && baseWorld.length >= 16) ? baseWorld : _identityMat4;
        const target = node && node.target;
        const tm = target && target.matrixWorld && target.matrixWorld.elements;
        if (!tm) return nm;
        const lx = nm[12], ly = nm[13], lz = nm[14];
        const tx = tm[12], ty = tm[13], tz = tm[14];
        let zx = lx - tx, zy = ly - ty, zz = lz - tz;
        const zLen = Math.hypot(zx, zy, zz);
        if (!(zLen > 1e-6)) return nm;
        zx /= zLen; zy /= zLen; zz /= zLen;
        let ux = 0, uy = 1, uz = 0;
        if (Math.abs(zx * ux + zy * uy + zz * uz) > 0.999) {
            ux = 0; uy = 0; uz = 1;
        }
        let rx = uy * zz - uz * zy;
        let ry = uz * zx - ux * zz;
        let rz = ux * zy - uy * zx;
        const rLen = Math.hypot(rx, ry, rz) || 1;
        rx /= rLen; ry /= rLen; rz /= rLen;
        ux = zy * rz - zz * ry;
        uy = zz * rx - zx * rz;
        uz = zx * ry - zy * rx;
        return [rx, ry, rz, 0, ux, uy, uz, 0, zx, zy, zz, 0, lx, ly, lz, 1];
    }

    function restoreSceneMirrorEdits(savedTransforms, savedVis) {
        for (let i = savedVis.length - 1; i >= 0; --i) {
            savedVis[i].n.visible = savedVis[i].vis;
        }
        for (let i = savedTransforms.length - 1; i >= 0; --i) {
            const saved = savedTransforms[i];
            saved.n.position.set(saved.px, saved.py, saved.pz);
            saved.n.quaternion.set(saved.qx, saved.qy, saved.qz, saved.qw);
            saved.n.scale.set(saved.sx, saved.sy, saved.sz);
        }
    }

    let _inSyncMirror = false;
    let _replayPrimaryScene = null;
    global.__luciaReplayPrimaryScene = () => {
        if (_replayPrimaryScene) _replayPrimaryScene();
    };
    let _reportedStandaloneAppCam = false;

    function hasCustomMaterialHook(material, name) {
        let baseHook;
        for (let prototype = Object.getPrototypeOf(material); prototype; prototype = Object.getPrototypeOf(prototype)) {
            if (Object.hasOwn(prototype, name)) baseHook = prototype[name];
        }
        return material[name] !== baseHook;
    }

    const authoredPoseBindings = new WeakMap();

    function applyAuthoredPoseBinding(node, parentPoseChanged, readPose) {
        const id = node.userData?.luciaEntityId;
        let binding = authoredPoseBindings.get(node);
        if (typeof id !== 'string' || id.length === 0) {
            if (binding) {
                node.matrix.copy(binding.originalMatrix);
                node.matrixAutoUpdate = binding.autoUpdate;
                node.matrixWorldAutoUpdate = binding.worldAutoUpdate;
                authoredPoseBindings.delete(node);
                node.matrixWorldNeedsUpdate = true;
                node.updateWorldMatrix(false, false);
                return true;
            }
            if (parentPoseChanged) {
                node.matrixWorldNeedsUpdate = true;
                node.updateWorldMatrix(false, false);
            }
            return parentPoseChanged;
        }

        if (!binding) {
            binding = {
                originalMatrix: node.matrix.clone(), autoUpdate: node.matrixAutoUpdate,
                worldAutoUpdate: node.matrixWorldAutoUpdate, lastHostPose: null,
                parentInverse: node.matrix.clone(), warnedId: null,
            };
            authoredPoseBindings.set(node, binding);
        }
        const pose = readPose(id);
        if (pose) binding.lastHostPose = pose;
        const parentWorld = node.parent?.matrixWorld;
        if (!pose || (parentWorld && parentWorld.determinant() === 0)) {
            if (binding.warnedId !== id) {
                console.warn('Three.js could not follow Lucia entity ' + id +
                             '. Check the scene ID and the host and parent transforms.');
                binding.warnedId = id;
            }
            if (!binding.lastHostPose || (parentWorld && parentWorld.determinant() === 0)) {
                if (parentPoseChanged) {
                    node.matrixWorldNeedsUpdate = true;
                    node.updateWorldMatrix(false, false);
                }
                return parentPoseChanged;
            }
        } else {
            binding.warnedId = null;
        }
        node.matrixAutoUpdate = false;
        node.matrixWorldAutoUpdate = true;
        node.matrix.fromArray(binding.lastHostPose);
        if (parentWorld) node.matrix.premultiply(binding.parentInverse.copy(parentWorld).invert());
        node.matrixWorldNeedsUpdate = true;
        node.updateWorldMatrix(false, false);
        return true;
    }

    const mirrorRowWidth = global.__luciaMirrorRowWidth;
    let mirrorRows = new Float64Array(0);

    // Keep this field order in sync with JsSyncSceneMirror. IDs keep their full
    // integer precision, and ECS values narrow to float when Lucia reads them.
    function writeMirrorNode(rows, offset, rec) {
        rows[offset++] = rec.id | 0;
        rows[offset++] = rec.parentId | 0;
        rows[offset++] = rec.order | 0;
        rows[offset++] = rec.outlineGeoId | 0;
        rows[offset++] = Boolean(rec.visible);
        rows[offset++] = Boolean(rec.poseBound);
        rows[offset++] = rec.isInstancedMesh ? 2 : Number(rec.isDrawable);
        for (let i = 0; i < 16; ++i) {
            rows[offset++] = i < rec.localMatrix.length ? rec.localMatrix[i] : _identityMat4[i];
        }
        for (let i = 0; i < 16; ++i) {
            rows[offset++] = i < rec.worldMatrix.length ? rec.worldMatrix[i] : _identityMat4[i];
        }

        const hasBounds = Boolean(rec.boundsMin?.length >= 3 && rec.boundsMax?.length >= 3);
        rows[offset++] = hasBounds;
        if (hasBounds) {
            for (let i = 0; i < 3; ++i) rows[offset++] = rec.boundsMin[i];
            for (let i = 0; i < 3; ++i) rows[offset++] = rec.boundsMax[i];
        } else {
            offset += 6;
        }

        rows[offset++] = Boolean(rec.isCamera);
        if (rec.isCamera) {
            rows[offset++] = Boolean(rec.perspective);
            rows[offset++] = rec.fovY;
            rows[offset++] = rec.near;
            rows[offset++] = rec.far;
            rows[offset++] = rec.orthoSize;
        } else {
            offset += 5;
        }

        rows[offset++] = Boolean(rec.hasMaterial);
        if (rec.hasMaterial) {
            rows[offset++] = Boolean(rec.supportsSharedScene);
            rows[offset++] = Boolean(rec.meshCastsShadows);
            rows[offset++] = Boolean(rec.meshReceivesShadows);
            for (let i = 0; i < 4; ++i) rows[offset++] = rec.baseColor[i];
            rows[offset++] = rec.roughness;
            rows[offset++] = rec.metallic;
            for (let i = 0; i < 3; ++i) rows[offset++] = rec.emissive[i];
            rows[offset++] = rec.emissiveIntensity;
            rows[offset++] = Boolean(rec.doubleSided);
        } else {
            offset += 14;
        }

        rows[offset++] = rec.lightKind || 0;
        if (rec.lightKind) {
            for (let i = 0; i < 3; ++i) rows[offset++] = rec.lightColor[i];
            rows[offset++] = rec.lightIntensity;
            rows[offset++] = rec.lightRange;
            rows[offset++] = rec.lightInnerAngle;
            rows[offset++] = rec.lightOuterAngle;
            rows[offset++] = Boolean(rec.lightCastShadow);
        }
    }

    function _syncSceneMirrorGraph(scene, camera) {
        // A nested sync (for example, from a user getter) can use its own
        // buffer. Only return a buffer to the cache after the native call.
        let rows = mirrorRows;
        mirrorRows = null;
        rows = rows || new Float64Array(0);
        const names = [];
        const instances = [];
        let instanceColors;
        const geometryGeneration = __luciaMirrorGeometryGeneration();
        let seenCamera = false;
        let poseIndexReady = false;
        const readPose = (id) => {
            const pose = __luciaReadAuthoredPose(id, !poseIndexReady);
            poseIndexReady = true;
            return pose;
        };
        const pushNode = (node, parentId, siblingOrder, rootVisible = true, parentPoseChanged = false) => {
            if (!node) return;
            const mid = assignMirrorId(node);
            if (_deletedMirrorIds.has(mid)) return;
            if (camera && node === camera) seenCamera = true;
            const poseChanged = applyAuthoredPoseBinding(node, parentPoseChanged, readPose);
            const poseBound = authoredPoseBindings.has(node);

            let bMin = null, bMax = null;
            if (node.isMesh && node.geometry && node.geometry.attributes && node.geometry.attributes.position) {
                const g = node.geometry;
                if (g.__luciaGeometryGeneration !== geometryGeneration) {
                    g.__luciaGeometryGeneration = geometryGeneration;
                    g.__luciaOutlineGeoId = 0;
                    try {
                        if (!g.boundingBox) g.computeBoundingBox();
                        const bb = g.boundingBox;
                        if (bb && !bb.isEmpty()) {
                            const ex = bb.max.x - bb.min.x;
                            const ey = bb.max.y - bb.min.y;
                            const ez = bb.max.z - bb.min.z;
                            if (Number.isFinite(ex) && Number.isFinite(ey) && Number.isFinite(ez) &&
                                ex <= 500 && ey <= 500 && ez <= 500) {
                                g.__luciaBoundsArr = [
                                    new Float32Array([bb.min.x, bb.min.y, bb.min.z]),
                                    new Float32Array([bb.max.x, bb.max.y, bb.max.z]),
                                ];
                                if (!g.__luciaOutlineGeoId) {
                                    const posAttr = g.attributes.position;
                                    const vCount = posAttr.count | 0;
                                    if (vCount >= 3 && vCount <= 500000) {
                                        const posF32 = _extractAttrF32(posAttr, 3);
                                        if (posF32) {
                                            const normAttr = g.attributes.normal;
                                            const normF32 = (normAttr && (normAttr.count | 0) === vCount)
                                                ? _extractAttrF32(normAttr, 3) : null;
                                            const uvAttr = g.attributes.uv;
                                            const uvF32 = (uvAttr && (uvAttr.count | 0) === vCount)
                                                ? _extractAttrF32(uvAttr, 2) : null;
                                            const gid = _nextOutlineGeoId++;
                                            g.__luciaOutlineGeoId = gid;
                                            const idxArr = g.index && g.index.array ? g.index.array : null;
                                            __luciaRegisterMirrorGeometry(gid, posF32, idxArr, normF32, uvF32);
                                        }
                                    }
                                }
                            }
                        }
                    } catch {}
                }
                if (g.__luciaBoundsArr) {
                    bMin = g.__luciaBoundsArr[0];
                    bMax = g.__luciaBoundsArr[1];
                }
            }

            let worldMat = (node.matrixWorld && node.matrixWorld.elements) ? node.matrixWorld.elements : _identityMat4;
            let localMat = (node.matrix && node.matrix.elements) ? node.matrix.elements : _identityMat4;
            if ((node.isDirectionalLight || node.isSpotLight) && node.target) {
                worldMat = _buildLightTargetWorldMatrix(node, worldMat);
                if (parentId === 0) localMat = worldMat;
            }

            const rec = {
                id: mid,
                parentId,
                order: siblingOrder,
                name: deriveMirrorName(node, siblingOrder),
                localMatrix: localMat,
                worldMatrix: worldMat,
                visible: rootVisible && node.visible !== false,
                poseBound,
                isDrawable: Boolean(node.isMesh || node.isLine || node.isPoints || node.isSprite),
                isInstancedMesh: Boolean(node.isInstancedMesh),
                outlineGeoId: (node.geometry && node.geometry.__luciaOutlineGeoId) || 0,
            };
            if (bMin && bMax) {
                rec.boundsMin = bMin;
                rec.boundsMax = bMax;
            }
            if (node.isMesh && node.material) {
                const mat = Array.isArray(node.material) ? node.material[0] : node.material;
                if (mat && typeof mat === 'object') {
                    rec.hasMaterial = true;
                    // The native mirror uploads one static triangle mesh and scalar PBR properties.
                    rec.supportsSharedScene = !Array.isArray(node.material) && mat.isMeshStandardMaterial &&
                        !mat.isMeshPhysicalMaterial && !node.isSkinnedMesh &&
                        !(node.morphTargetInfluences && node.morphTargetInfluences.length) &&
                        (!node.isInstancedMesh || (!node.morphTexture && (!node.instanceColor ||
                            (node.instanceColor.array instanceof Float32Array && node.instanceColor.itemSize === 3 &&
                             node.instanceColor.meshPerAttribute === 1 && !node.instanceColor.normalized)))) &&
                        !mat.transparent && !mat.wireframe && !mat.alphaTest && !mat.alphaHash &&
                        mat.visible !== false && mat.colorWrite !== false && mat.blending === 1 &&
                        !mat.vertexColors && !mat.flatShading && !hasCustomMaterialHook(mat, 'onBeforeCompile') &&
                        !hasCustomMaterialHook(mat, 'onBeforeRender') &&
                        node.geometry && node.geometry.drawRange.start === 0 &&
                        node.geometry.drawRange.count === Infinity &&
                        mat.side !== 1 && mat.depthWrite !== false && mat.depthTest !== false &&
                        !Object.keys(mat).some(key => mat[key] && mat[key].isTexture);
                    rec.meshCastsShadows = Boolean(node.castShadow);
                    rec.meshReceivesShadows = Boolean(node.receiveShadow);
                    let rgb = mat.color ? _readRgb(mat.color, 0.8, 0.8, 0.8) : [0.8, 0.8, 0.8];
                    if (mat.colorNode && typeof mat.colorNode === 'object') {
                        const nodeColorSrc = mat.colorNode._color !== undefined ? mat.colorNode._color : mat.colorNode.value;
                        if (nodeColorSrc !== undefined && (!mat.color || (rgb[0] === 1 && rgb[1] === 1 && rgb[2] === 1))) {
                            rgb = _readRgb(nodeColorSrc, rgb[0], rgb[1], rgb[2]);
                        }
                    }
                    const opacity = (typeof mat.opacity === 'number' && Number.isFinite(mat.opacity)) ? Number(mat.opacity) : 1.0;
                    rec.baseColor = [rgb[0], rgb[1], rgb[2], opacity];
                    rec.roughness = (typeof mat.roughness === 'number' && Number.isFinite(mat.roughness))
                        ? Number(mat.roughness) : (mat.isMeshBasicMaterial ? 0.9 : 0.5);
                    rec.metallic = (typeof mat.metalness === 'number' && Number.isFinite(mat.metalness))
                        ? Number(mat.metalness) : 0.0;
                    let emRgb = mat.emissive ? _readRgb(mat.emissive, 0, 0, 0) : [0, 0, 0];
                    if (mat.emissiveNode && typeof mat.emissiveNode === 'object') {
                        const emSrc = mat.emissiveNode._color !== undefined ? mat.emissiveNode._color : mat.emissiveNode.value;
                        if (emSrc !== undefined) emRgb = _readRgb(emSrc, emRgb[0], emRgb[1], emRgb[2]);
                    }
                    rec.emissive = emRgb;
                    rec.emissiveIntensity = (typeof mat.emissiveIntensity === 'number' && Number.isFinite(mat.emissiveIntensity))
                        ? Number(mat.emissiveIntensity) : 1.0;
                    rec.doubleSided = (mat.side === 2);
                }
            }
            if (node.isDirectionalLight || node.isPointLight || node.isSpotLight || node.isAmbientLight) {
                rec.lightKind = node.isDirectionalLight ? 1 : (node.isPointLight ? 2 : (node.isSpotLight ? 3 : 4));
                rec.lightColor = _readRgb(node.color, 1, 1, 1);
                rec.lightIntensity = (typeof node.intensity === 'number' && Number.isFinite(node.intensity)) ? Number(node.intensity) : 1.0;
                rec.lightRange = (typeof node.distance === 'number' && node.distance > 0) ? Number(node.distance) : 50.0;
                const outer = (node.isSpotLight && typeof node.angle === 'number') ? Number(node.angle) : 0.785398;
                const pen = (node.isSpotLight && typeof node.penumbra === 'number') ? Math.max(0, Math.min(1, Number(node.penumbra))) : 0;
                rec.lightOuterAngle = outer;
                rec.lightInnerAngle = outer * (1 - pen);
                rec.lightCastShadow = Boolean(node.castShadow);
            }
            if (node.isCamera) {
                rec.isCamera = true;
                rec.perspective = !node.isOrthographicCamera;
                rec.fovY = Number(node.fov) || 45;
                rec.near = Number(node.near) || 0.1;
                rec.far = Number(node.far) || 1000;
                rec.orthoSize = node.isOrthographicCamera ? Math.abs((node.top || 5) - (node.bottom || -5)) : 10;
            }
            const offset = names.length * mirrorRowWidth;
            if (offset + mirrorRowWidth > rows.length) {
                const grown = new Float64Array(Math.max(mirrorRowWidth * 64, rows.length * 2));
                grown.set(rows);
                rows = grown;
            }
            writeMirrorNode(rows, offset, rec);
            if (rec.isInstancedMesh && rec.supportsSharedScene && node.instanceMatrix?.array instanceof Float32Array) {
                const count = Math.max(0, Math.trunc(node.count));
                instances[names.length] = node.instanceMatrix.array.subarray(0, count * 16);
                if (node.instanceColor) {
                    instanceColors ??= [];
                    instanceColors[names.length] = node.instanceColor.array.subarray(0, count * 3);
                }
            }
            names.push(rec.name);

            if (node.children) {
                for (let i = 0; i < node.children.length; ++i) {
                    pushNode(node.children[i], mid, i, rootVisible, poseChanged);
                }
            }
        };
        try {
            if (scene.children) {
                for (let i = 0; i < scene.children.length; ++i) {
                    pushNode(scene.children[i], 0, i, scene.visible !== false);
                }
            }
            if (camera && !seenCamera) {
                pushNode(camera, 0, scene.children ? scene.children.length : 0);
            }
            __luciaSyncSceneMirror(rows.buffer, names, instances, instanceColors);
        } finally {
            if (!mirrorRows || rows.length > mirrorRows.length) mirrorRows = rows;
        }
    }

    global.__luciaSyncMirrorFromScene = function(scene, camera) {
        if (_inSyncMirror || !scene || typeof scene !== 'object') return;
        // Shadow cascades reuse the outer render's world matrices. Mirroring
        // them again would also replace the app camera with a light camera.
        if (scene.overrideMaterial?.isShadowPassMaterial) return;
        const mirrorEnabled = __luciaMirrorEnabled();
        if (!mirrorEnabled && (!camera || _reportedStandaloneAppCam)) return;
        _inSyncMirror = true;
        try {
            if (typeof scene.updateMatrixWorld === 'function') scene.updateMatrixWorld(true);
            if (camera && typeof camera.updateMatrixWorld === 'function') camera.updateMatrixWorld(true);
            if (camera && !_reportedStandaloneAppCam) {
                _reportedStandaloneAppCam = true;
                const ce = camera.matrixWorld && camera.matrixWorld.elements;
                if (ce) {
                    _appCamPosScratch[0] = ce[12]; _appCamPosScratch[1] = ce[13]; _appCamPosScratch[2] = ce[14];
                    _appCamFwdScratch[0] = -ce[8]; _appCamFwdScratch[1] = -ce[9]; _appCamFwdScratch[2] = -ce[10];
                } else if (camera.position) {
                    _appCamPosScratch[0] = camera.position.x; _appCamPosScratch[1] = camera.position.y; _appCamPosScratch[2] = camera.position.z;
                    _appCamFwdScratch[0] = 0; _appCamFwdScratch[1] = 0; _appCamFwdScratch[2] = -1;
                }
                __luciaReportAppCamera(_appCamPosScratch, _appCamFwdScratch, Number(camera.fov) || 45,
                                       Number(camera.near) || 0.11, Number(camera.far) || 1900);
            }
            if (mirrorEnabled) _syncSceneMirrorGraph(scene, camera);
        } finally {
            _inSyncMirror = false;
        }
    };

    function deriveMirrorName(node, siblingIndex) {
        if (node.name && String(node.name).length > 0) return String(node.name);
        if (node.isPerspectiveCamera) return 'Main Camera';
        if (node.isOrthographicCamera) return 'Ortho Camera';
        if (node.isCamera) return 'Camera';
        if (node.isDirectionalLight) return `DirectionalLight #${siblingIndex}`;
        if (node.isPointLight) return `PointLight #${siblingIndex}`;
        if (node.isSpotLight) return `SpotLight #${siblingIndex}`;
        if (node.isAmbientLight) return `AmbientLight #${siblingIndex}`;
        if (node.isPoints) {
            const hasPlume = node.material && node.material.defines && node.material.defines.PLUME;
            return hasPlume ? 'Points (Plume)' : `Points #${siblingIndex}`;
        }
        if (node.isInstancedMesh) return `InstancedMesh #${siblingIndex}`;
        if (node.isMesh) return `Mesh #${siblingIndex}`;
        if (node.isGroup) return `Group #${siblingIndex}`;
        return `${node.type || 'Object3D'} #${siblingIndex}`;
    }

    function quatMulIntoOffset(ax, ay, az, aw, bx, by, bz, bw, off) {
        off.qx = aw * bx + ax * bw + ay * bz - az * by;
        off.qy = aw * by - ax * bz + ay * bw + az * bx;
        off.qz = aw * bz + ax * by - ay * bx + az * bw;
        off.qw = aw * bw - ax * bx - ay * by - az * bz;
        const len = Math.hypot(off.qx, off.qy, off.qz, off.qw) || 1;
        off.qx /= len; off.qy /= len; off.qz /= len; off.qw /= len;
    }

    function quatMulSet(ax, ay, az, aw, qDst) {
        const bx = qDst.x, by = qDst.y, bz = qDst.z, bw = qDst.w;
        qDst.set(
            aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz
        );
    }

    function ensureProgramSamplers(progId) {
        let list = _progSamplers.get(progId);
        if (!list) {
            const raw = __luciaGlGetProgramSamplers(progId);
            list = raw ? raw.split(',') : [];
            _progSamplers.set(progId, list);
        }
        return list;
    }

    function ensureTexId(tex) {
        if (!tex || typeof tex !== 'object') return 0;
        if (tex.__luciaGlTexId) return tex.__luciaGlTexId;
        const id = __luciaGlCreateTexture();
        tex.__luciaGlTexId = id;
        tex.__luciaGlVer = -1;
        tex.__luciaGlCfg = '';
        return id;
    }

    function syncTexture(tex) {
        if (!tex || typeof tex !== 'object') return 0;
        const id = ensureTexId(tex);
        const wrapS = tex.wrapS ?? 1001;
        const wrapT = tex.wrapT ?? 1001;
        const minF = tex.minFilter ?? 1006;
        const magF = tex.magFilter ?? 1006;
        const genMips = Boolean(tex.generateMipmaps);
        const aniso = Number(tex.anisotropy) > 1 ? Math.min(16, Number(tex.anisotropy)) : 1;
        const cfgKey = `${wrapS}:${wrapT}:${minF}:${magF}:${genMips}:${aniso}`;
        if (tex.__luciaGlCfg !== cfgKey) {
            __luciaGlConfigureTexture(id, wrapS, wrapT, minF, magF, genMips, aniso);
            tex.__luciaGlCfg = cfgKey;
        }
        if (tex.isRenderTargetTexture || tex.isDepthTexture) return id;

        const ver = tex.version | 0;
        if (tex.__luciaGlVer === ver) return id;

        const img = tex.image;
        if (!img) return id;
        const w = img.width | 0;
        const h = img.height | 0;
        if (w <= 0 || h <= 0) return id;

        if (tex.isDataTexture && img.data) {
            let src = img.data;
            const threeType = tex.type ?? 1009;
            // _ge_tex2D samples row 0 at uv.y = 1.0 (top); Three.js DataTexture defaults flipY=false (row 0 = bottom).
            const flipY = !Boolean(tex.flipY);
            if (threeType === 1015 && src instanceof Float32Array) {
                __luciaGlUploadTexture(id, w, h, 1015, src, flipY);
            } else if (threeType === 1016 && src instanceof Uint16Array) {
                __luciaGlUploadTexture(id, w, h, 1016, src, flipY);
            } else {
                const bytes = (src instanceof Uint8Array) ? src : new Uint8Array(src.buffer, src.byteOffset, src.byteLength);
                __luciaGlUploadTexture(id, w, h, 1009, bytes, flipY);
            }
            tex.__luciaGlVer = ver;
        } else if (img.__luciaRgba) {
            // stbi decodes images top-down (row 0 = top), so default flipY=true uploads unflipped for _ge_tex2D.
            __luciaGlUploadTexture(id, w, h, 1009, img.__luciaRgba, tex.flipY === false);
            tex.__luciaGlVer = ver;
        }
        return id;
    }

    function ensureRenderTarget(rt) {
        if (!rt) return 0;
        const w = Math.max(1, rt.width | 0);
        const h = Math.max(1, rt.height | 0);
        if (!rt.__luciaGlRtId) {
            const texList = Array.isArray(rt.textures) && rt.textures.length > 0
                ? rt.textures.slice(0, 4)
                : (rt.texture ? [rt.texture] : []);
            const cIds = [];
            let primaryTex = rt.texture || null;
            for (let i = 0; i < texList.length; ++i) {
                const t = texList[i];
                if (!t) continue;
                if (!primaryTex) primaryTex = t;
                const cid = ensureTexId(t);
                if (cid) {
                    syncTexture(t);
                    cIds.push(cid);
                }
            }
            const dTex = rt.depthTexture;
            const dId = dTex ? ensureTexId(dTex) : 0;
            const opts = primaryTex || {};
            const samples = rt.samples || 1;
            const hasDepth = rt.depthBuffer !== false;
            const genMips = Boolean(primaryTex && primaryTex.generateMipmaps);
            const fmt = (opts.type === 1015) ? 1015 : ((opts.type === 1016) ? 1016 : 1009);
            if (dTex) syncTexture(dTex);
            rt.__luciaGlRtId = __luciaGlCreateRenderTarget(w, h, fmt, hasDepth, cIds, dId, samples, genMips);
            rt.__luciaGlW = w;
            rt.__luciaGlH = h;
            return rt.__luciaGlRtId;
        }
        if (rt.__luciaGlW !== w || rt.__luciaGlH !== h) {
            __luciaGlResizeRenderTarget(rt.__luciaGlRtId, w, h);
            rt.__luciaGlW = w;
            rt.__luciaGlH = h;
        }
        return rt.__luciaGlRtId;
    }

    function ensureGeometry(obj, drawHasMatrices = false) {
        const geom = obj.geometry;
        if (!geom) return { id: 0, count: 0, firstVertex: 0, indexed: false };
        if (!geom.__luciaGlGeomId) {
            geom.__luciaGlGeomId = __luciaGlCreateGeometry();
            geom.__luciaGlAttrVers = Object.create(null);
            geom.__luciaGlInterleavedMeta = Object.create(null);
            geom.__luciaGlIdxVer = -1;
            geom.__luciaGlInstVer = -1;
        }
        const gid = geom.__luciaGlGeomId;
        const attrs = geom.attributes || {};
        for (const name of Object.keys(attrs)) {
            const attr = attrs[name];
            if (!attr) continue;
            if (attr.isInterleavedBufferAttribute && attr.data && attr.data.array) {
                const ib = attr.data;
                const f32 = (ib.array instanceof Float32Array) ? ib.array : new Float32Array(ib.array);
                if (!ib.__luciaGlBufId) {
                    ib.__luciaGlBufId = __luciaGlCreateSharedBuf();
                    ib.__luciaGlVer = -1;
                    ib.__luciaGlByteLen = 0;
                }
                const ver = ib.version | 0;
                if (ib.__luciaGlVer !== ver) {
                    const totalBytes = f32.byteLength;
                    const ranges = ib.updateRanges;
                    if (ib.__luciaGlByteLen !== totalBytes || !ranges || ranges.length === 0) {
                        __luciaGlUploadSharedBuf(ib.__luciaGlBufId, totalBytes, 0, f32, totalBytes);
                        ib.__luciaGlByteLen = totalBytes;
                        if (ranges && ranges.length > 0) {
                            if (typeof ib.clearUpdateRanges === 'function') ib.clearUpdateRanges();
                            else ranges.length = 0;
                        }
                    } else {
                        for (let rIdx = 0; rIdx < ranges.length; ++rIdx) {
                            const r = ranges[rIdx];
                            const start = Math.max(0, r.start | 0);
                            const cnt = r.count < 0 ? (f32.length - start) : Math.min(r.count | 0, f32.length - start);
                            if (cnt > 0) {
                                __luciaGlUploadSharedBuf(ib.__luciaGlBufId, totalBytes, start * 4, f32, cnt * 4);
                            }
                        }
                        if (typeof ib.clearUpdateRanges === 'function') ib.clearUpdateRanges();
                        else ranges.length = 0;
                    }
                    ib.__luciaGlVer = ver;
                }
                const itemSize = Math.max(1, attr.itemSize | 0);
                const strideBytes = Math.max(4, (ib.stride | 0) * 4);
                const offsetBytes = Math.max(0, (attr.offset | 0) * 4);
                const count = attr.count | 0;
                const inst = Boolean(attr.isInstancedBufferAttribute);
                const metaKey = `${ib.__luciaGlBufId}:${itemSize}:${strideBytes}:${offsetBytes}:${count}:${inst ? 1 : 0}`;
                if (geom.__luciaGlInterleavedMeta[name] !== metaKey) {
                    __luciaGlSetGeometryInterleavedAttr(gid, name, ib.__luciaGlBufId, itemSize, strideBytes, offsetBytes, count, inst);
                    geom.__luciaGlInterleavedMeta[name] = metaKey;
                }
                continue;
            }
            if (!attr.array) continue;
            const ver = attr.version | 0;
            if (geom.__luciaGlAttrVers[name] === ver) continue;
            const f32 = (attr.array instanceof Float32Array) ? attr.array : new Float32Array(attr.array);
            const itemSize = Math.max(1, attr.itemSize | 0);
            const count = attr.count | 0;
            __luciaGlSetGeometryAttr(gid, name, f32, itemSize, count, Boolean(attr.isInstancedBufferAttribute));
            geom.__luciaGlAttrVers[name] = ver;
        }
        if (!drawHasMatrices && obj.isInstancedMesh && obj.instanceMatrix && obj.instanceMatrix.array) {
            const im = obj.instanceMatrix;
            const ver = im.version | 0;
            if (geom.__luciaGlInstVer !== ver) {
                const f32 = (im.array instanceof Float32Array) ? im.array : new Float32Array(im.array);
                __luciaGlSetGeometryAttr(gid, 'instanceMatrix', f32, 16, obj.count | 0, true);
                geom.__luciaGlInstVer = ver;
            }
        }
        const idx = geom.index;
        let indexed = false;
        let count = 0;
        if (idx && idx.array) {
            indexed = true;
            const ver = idx.version | 0;
            if (geom.__luciaGlIdxVer !== ver) {
                const is32 = idx.array instanceof Uint32Array;
                const typed = (is32 || idx.array instanceof Uint16Array) ? idx.array : new Uint16Array(idx.array);
                __luciaGlSetGeometryIndex(gid, typed, is32, idx.count | 0);
                geom.__luciaGlIdxVer = ver;
            }
            count = idx.count | 0;
        } else if (attrs.position) {
            count = attrs.position.count | 0;
        }
        let firstVertex = 0;
        if (geom.drawRange) {
            const start = Math.max(0, geom.drawRange.start | 0);
            if (start > 0) {
                firstVertex = start;
                count = Math.max(0, count - start);
            }
            if (Number.isFinite(geom.drawRange.count) && geom.drawRange.count >= 0) {
                count = Math.min(count, geom.drawRange.count | 0);
            }
        }
        return { id: gid, count, firstVertex, indexed };
    }

    function buildBuiltinMaterialSpec(mat, isPoints, instanceAttributes) {
        const useLit = Boolean(
            mat.isMeshStandardMaterial || mat.isMeshPhysicalMaterial || mat.isMeshLambertMaterial ||
            mat.isMeshPhongMaterial
        );
        const hasMap = Boolean(mat.map && mat.map.isTexture);
        const defs = [];
        if (hasMap) defs.push(['HAS_MAP', '1']);
        if (useLit) defs.push(['USE_LIT', '1']);
        const vs = isPoints
            ? `
                uniform float _ge_ptSize;
                void main() {
                    gl_PointSize = _ge_ptSize;
                    gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
                }
              `
            : instanceAttributes ? `
                varying vec2 _ge_vUv;
                varying vec3 _ge_vNormal;
                void main() {
                    mat4 mv = modelViewMatrix * instanceMatrix;
                    _ge_vUv = ${hasMap && instanceAttributes.uv ? 'uv' : 'vec2(0.0)'};
                    ${useLit && instanceAttributes.normal ? `
                    mat3 basis = mat3(mv);
                    mat3 n = abs(determinant(basis)) > 1e-12 ? transpose(inverse(basis)) : mat3(1.0);
                    _ge_vNormal = normalize(n * normal);` : '_ge_vNormal = vec3(0.0);'}
                    gl_Position = projectionMatrix * mv * vec4(position, 1.0);
                }
              `
            : `
                varying vec2 _ge_vUv;
                varying vec3 _ge_vNormal;
                void main() {
                    _ge_vUv = uv;
                    _ge_vNormal = normalize(normalMatrix * normal);
                    gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
                }
              `;
        const fs = isPoints
            ? `
                uniform vec3 _ge_matColor;
                uniform float _ge_matOpacity;
                void main() {
                    gl_FragColor = vec4(_ge_matColor, _ge_matOpacity);
                }
              `
            : `
                uniform vec3 _ge_matColor;
                uniform vec3 _ge_matEmissive;
                uniform float _ge_matOpacity;
                #ifdef HAS_MAP
                uniform sampler2D _ge_matMap;
                #endif
                varying vec2 _ge_vUv;
                varying vec3 _ge_vNormal;
                void main() {
                    vec3 col = _ge_matColor;
                    #ifdef HAS_MAP
                    col *= texture2D(_ge_matMap, _ge_vUv).rgb;
                    #endif
                    #ifdef USE_LIT
                    float ndl = max(dot(normalize(_ge_vNormal), normalize(vec3(0.45, 0.85, 0.55))), 0.0);
                    col = col * (0.28 + 0.72 * ndl) + _ge_matEmissive;
                    #endif
                    gl_FragColor = vec4(col, _ge_matOpacity);
                }
              `;
        return { vs, fs, defs };
    }

    function buildBuiltinUniforms(mat, isPoints) {
        const c = (mat.color && mat.color.isColor) ? mat.color : { r: 1, g: 1, b: 1 };
        const em = (mat.emissive && mat.emissive.isColor) ? mat.emissive : { r: 0, g: 0, b: 0 };
        const op = (typeof mat.opacity === 'number') ? mat.opacity : 1.0;
        const u = {
            _ge_matColor: { value: [c.r, c.g, c.b] },
            _ge_matEmissive: { value: [em.r, em.g, em.b] },
            _ge_matOpacity: { value: op },
        };
        if (isPoints) {
            u._ge_ptSize = { value: (typeof mat.size === 'number' && mat.size > 0) ? mat.size : 2.0 };
        }
        if (mat.map && mat.map.isTexture) {
            u._ge_matMap = { value: mat.map };
        }
        return u;
    }

    function ensureProgram(mat, isPoints, instanceAttributes = null, allowFallback = false) {
        if (!mat) return 0;
        const ptFlag = isPoints ? 1 : 0;
        const isDepth = Boolean(mat.isMeshDepthMaterial);
        const isCustom = Boolean(mat.isShaderMaterial);
        let vs = '';
        let fs = '';
        let defs = [];
        if (isCustom) {
            vs = String(mat.vertexShader || '');
            fs = String(mat.fragmentShader || '');
            defs = mat.defines ? Object.entries(mat.defines).map(([k, v]) => [String(k), String(v)]) : [];
        } else if (!isDepth) {
            const spec = buildBuiltinMaterialSpec(mat, isPoints, instanceAttributes);
            vs = spec.vs;
            fs = spec.fs;
            defs = spec.defs;
        }
        // A material can be shared by ordinary and instanced draws in one pass.
        if (instanceAttributes) {
            const key = JSON.stringify(defs) + '|' + Boolean(instanceAttributes.normal) + '|' + Boolean(instanceAttributes.uv);
            const programs = mat.__luciaGlInstancePrograms ??= new Map();
            const cached = programs.get(key);
            if (!mat.needsUpdate && (cached || (allowFallback && cached === 0))) return cached;
            let id;
            try {
                id = __luciaGlCompileProgram(vs, fs, defs, false, false);
            } catch (error) {
                if (!allowFallback) throw error;
                console.warn('Automatic batching shader unavailable. Drawing meshes separately.', error);
                programs.set(key, 0);
                return 0;
            }
            if (id > 0) {
                programs.set(key, id);
                mat.needsUpdate = false;
                ensureProgramSamplers(id);
            }
            return id;
        }
        if (!mat.needsUpdate && mat.__luciaGlProgId && defs.length === 0 && mat.__luciaGlPts === ptFlag) {
            return mat.__luciaGlProgId;
        }
        const defKey = (defs.length ? JSON.stringify(defs) : '') + '|' + ptFlag + '|' + (isCustom ? 'S' : (isDepth ? 'D' : 'B'));
        if (mat.__luciaGlProgId && mat.__luciaGlDefKey === defKey && !mat.needsUpdate) {
            if (!defs.length) mat.__luciaGlPts = ptFlag;
            return mat.__luciaGlProgId;
        }
        const id = __luciaGlCompileProgram(vs, fs, defs, Boolean(isPoints), isDepth);
        if (id > 0) {
            mat.__luciaGlProgId = id;
            mat.__luciaGlDefKey = defKey;
            mat.__luciaGlPts = defs.length ? -1 : ptFlag;
            mat.needsUpdate = false;
            ensureProgramSamplers(id);
        }
        return id;
    }

)JS";

const char* kWebGLShimRenderer = R"JS(
    function makeDraw(node, mat, batchMatrices = null) {
        let matrices = batchMatrices;
        if (node.isInstancedMesh && !mat.isShaderMaterial && !mat.isMeshDepthMaterial) {
            const count = node.count | 0;
            const source = node.instanceMatrix?.array;
            if (!(source instanceof Float32Array) || count <= 0 || count * 16 > source.length) return null;
            matrices = source.subarray(0, count * 16);
        }
        const isPts = Boolean(node.isPoints);
        const progId = ensureProgram(mat, isPts, matrices ? node.geometry.attributes : null, Boolean(batchMatrices));
        const gInfo = ensureGeometry(node, Boolean(matrices));
        if (progId <= 0 || gInfo.id <= 0 || gInfo.count <= 0) return null;
        const modelMat = node.matrixWorld ? node.matrixWorld.elements : _identityMat4;
        const instCount = matrices ? matrices.length / 16 : node.isInstancedMesh
            ? (node.count | 0)
            : (node.geometry.isInstancedBufferGeometry ? Math.max(1, node.geometry.instanceCount | 0) : 1);

        const matUniforms = (mat.isShaderMaterial || mat.isMeshDepthMaterial)
            ? (mat.uniforms || null)
            : buildBuiltinUniforms(mat, isPts);
        if (matUniforms) {
            const samplers = ensureProgramSamplers(progId);
            for (let s = 0; s < samplers.length; ++s) {
                const entry = matUniforms[samplers[s]];
                if (entry && entry.value && entry.value.isTexture) {
                    syncTexture(entry.value);
                }
            }
        }

        const item = {
            programId: progId,
            geometryId: gInfo.id,
            drawCount: gInfo.count,
            firstVertex: gInfo.firstVertex,
            instanceCount: instCount,
            indexed: gInfo.indexed,
            isPoints: isPts,
            renderOrder: node.renderOrder || 0,
            side: mat.side ?? 0,
            depthTest: mat.depthTest !== false,
            depthWrite: mat.depthWrite !== false,
            blending: mat.blending === 2 ? 2 : (mat.transparent ? 1 : 0),
            modelMatrix: batchMatrices ? _identityMat4 : modelMat,
            uniforms: matUniforms,
        };
        if (matrices) item.instanceMatrices = matrices;
        return item;
    }

    function canBatchMesh(node) {
        const mat = node.material;
        const geom = node.geometry;
        if (!node.isMesh || node.isInstancedMesh || node.isSkinnedMesh || node.isBatchedMesh ||
            node.morphTargetInfluences?.length || node.userData?.threeRTBatch === false ||
            !node.matrixWorld?.elements || geom.isInstancedBufferGeometry || !geom.attributes?.position ||
            (geom.index && geom.drawRange?.start > 0) || Array.isArray(mat)) return false;
        if (!(mat.isMeshBasicMaterial || mat.isMeshStandardMaterial || mat.isMeshLambertMaterial || mat.isMeshPhongMaterial) ||
            mat.isShaderMaterial || mat.isMeshDepthMaterial || mat.transparent || mat.transmission > 0 ||
            mat.alphaTest || mat.alphaHash || mat.wireframe || mat.stencilWrite || mat.polygonOffset ||
            mat.depthWrite === false || mat.depthTest === false || mat.colorWrite === false ||
            mat.depthFunc !== 3 || (mat.blending !== 1 && mat.blending !== 0)) return false;
        for (const name in geom.attributes) {
            const attr = geom.attributes[name];
            if (!attr || attr.isInstancedBufferAttribute || attr.data?.isInstancedInterleavedBuffer) return false;
        }
        return !hasCustomMaterialHook(mat, 'onBeforeCompile') && !hasCustomMaterialHook(mat, 'onBeforeRender') &&
            !hasCustomMaterialHook(node, 'onBeforeRender') && !hasCustomMaterialHook(node, 'onAfterRender');
    }

    function batchOpaque(nodes, minimum, stats) {
        minimum = Number.isFinite(minimum) ? Math.max(2, Math.floor(minimum)) : 4;
        // Only reorder ordinary depth-writing meshes inside a single render order.
        const byGeometry = new Map();
        const groups = new Array(nodes.length);
        for (let i = 0; i < nodes.length; ++i) {
            const node = nodes[i];
            if (!canBatchMesh(node)) {
                byGeometry.clear();
                continue;
            }
            if (i && node.renderOrder !== nodes[i - 1].renderOrder) byGeometry.clear();
            let byMaterial = byGeometry.get(node.geometry);
            if (!byMaterial) byGeometry.set(node.geometry, byMaterial = new Map());
            let group = byMaterial.get(node.material);
            if (!group) byMaterial.set(node.material, group = []);
            group.push(node);
            groups[i] = group;
        }

        const draws = [];
        for (let i = 0; i < nodes.length; ++i) {
            const node = nodes[i];
            const group = groups[i];
            if (group && group.length >= minimum) {
                if (group[0] !== node) continue;
                const matrices = new Float32Array(group.length * 16);
                for (let j = 0; j < group.length; ++j) matrices.set(group[j].matrixWorld.elements, j * 16);
                const draw = makeDraw(node, node.material, matrices);
                if (draw) {
                    draws.push(draw);
                    stats.batched += group.length;
                    ++stats.batches;
                    continue;
                }
                // Failed variant compilation must leave all original draws available.
                group.length = 0;
            }
            const draw = makeDraw(node, Array.isArray(node.material) ? node.material[0] : node.material);
            if (draw) draws.push(draw);
        }
        return draws;
    }

    class NativeWebGLRendererShim {
        constructor(params = {}) {
            this.domElement = params.canvas || global.document.createElement('canvas');
            this.autoClear = true;
            this._animationFrame = null;
            this.shadowMap = { enabled: false, autoUpdate: true, needsUpdate: false };
            this.extensions = { has: () => true };
            this.capabilities = {
                isWebGL2: true,
                maxTextures: 16,
                maxVertexTextures: 16,
                maxTextureSize: 8192,
                getMaxAnisotropy: () => 16,
            };
            this._width = __luciaViewport.width;
            this._height = __luciaViewport.height;
            this._dpr = 1.0;
            this._clearR = 0; this._clearG = 0; this._clearB = 0; this._clearA = 1;
            this._renderTarget = null;
            this._viewport = null;
            this._scissor = null;
            this._scissorTest = false;
            this._pathTracingEnabled = false;
            this._perfPasses = 0;
            this._perfUpdateMs = 0;
            this._perfMirrorMs = 0;
            this._perfVisitMs = 0;
            this._perfSubmitMs = 0;
            this._perfDraws = 0;
            this.batching = {
                enabled: true,
                options: { min: 4 },
                stats: { draws: 0, objects: 0, batched: 0, batches: 0, culled: 0 },
                dispose() { this.enabled = false; },
            };
            if (params && params.pathTracing) {
                this.setPathTracing(params.pathTracing);
            }
        }
        setPathTracing(opts) {
            const cfg = (typeof opts === 'boolean') ? { enabled: opts } : (opts || {});
            this._pathTracingEnabled = Boolean(cfg.enabled !== undefined ? cfg.enabled : true);
            return __luciaGlSetPathTracing(cfg);
        }
        getPathTracingStats() {
            return __luciaGlGetPathTracingStats();
        }
        setSize(w, h, updateStyle = true) {
            this._width = Math.max(1, Number(w) || 1);
            this._height = Math.max(1, Number(h) || 1);
            if (updateStyle !== false && this.domElement) {
                this.domElement.width = this._width;
                this.domElement.height = this._height;
            }
            if (!this._renderTarget) {
                __luciaGlSetSize(Math.round(this._width * this._dpr), Math.round(this._height * this._dpr));
            }
        }
        getPixelRatio() { return this._dpr; }
        setPixelRatio(r) {
            this._dpr = Number(r) > 0 ? Number(r) : 1;
            __luciaGlSetSize(Math.round(this._width * this._dpr), Math.round(this._height * this._dpr));
        }
        getClearAlpha() { return this._clearA; }
        setClearAlpha(a) { this._clearA = Number(a) ?? 1; }
        setClearColor(c, a) {
            if (c && typeof c === 'object' && c.isColor) {
                this._clearR = c.r; this._clearG = c.g; this._clearB = c.b;
            }
            if (a !== undefined) this._clearA = Number(a);
        }
        setViewport(x, y, w, h) { this._viewport = { x, y, w, h }; }
        setScissor(x, y, w, h) { this._scissor = [x | 0, y | 0, w | 0, h | 0]; }
        setScissorTest(enable) { this._scissorTest = Boolean(enable); }
        setRenderTarget(rt) { this._renderTarget = rt || null; }
        getRenderTarget() { return this._renderTarget; }
        setAnimationLoop(callback) {
            if (this._animationFrame !== null)
                global.cancelAnimationFrame(this._animationFrame);
            this._animationFrame = null;
            if (typeof callback !== 'function') return;
            const frame = time => {
                this._animationFrame = global.requestAnimationFrame(frame);
                callback(time);
            };
            this._animationFrame = global.requestAnimationFrame(frame);
        }
        dispose() { this.setAnimationLoop(null); }

        render(objectOrScene, camera) {
            const batchStats = this.batching.enabled ? this.batching.stats : null;
            if (batchStats) batchStats.draws = batchStats.objects = batchStats.batched = batchStats.batches = batchStats.culled = 0;
            if (!objectOrScene || !camera) return;

            const rtId = this._renderTarget ? ensureRenderTarget(this._renderTarget) : 0;
            const rtW = this._renderTarget ? Math.max(1, this._renderTarget.width | 0) : Math.round(this._width * this._dpr);
            const rtH = this._renderTarget ? Math.max(1, this._renderTarget.height | 0) : Math.round(this._height * this._dpr);

            const isMainScenePass = Boolean(
                objectOrScene.isScene && (camera.isPerspectiveCamera || camera.isOrthographicCamera)
            );
            const savedTransforms = [];
            const savedVis = [];

            const mirrorEnabled = typeof __luciaMirrorEnabled === 'function' && __luciaMirrorEnabled();
            if (isMainScenePass) {
                const rtMatchesOutput = (rtId === 0) ||
                    (rtW === Math.max(1, Math.round(this._width * this._dpr)) &&
                     rtH === Math.max(1, Math.round(this._height * this._dpr)));
                const childCount = (objectOrScene.children && objectOrScene.children.length) | 0;
                if (rtMatchesOutput && (!this._primaryScene || this._primaryScene === objectOrScene || childCount >= (this._primarySceneMinChildren || 0))) {
                    this._primaryScene = objectOrScene;
                    this._primarySceneMinChildren = Math.max(this._primarySceneMinChildren || 0, childCount);
                }
                const syncMirrorHere = mirrorEnabled && (this._primaryScene === objectOrScene);

                if (syncMirrorHere) {
                    if (!this._reportedInitialCam) {
                        this._reportedInitialCam = true;
                        camera.updateMatrixWorld(true);
                        const ce = camera.matrixWorld && camera.matrixWorld.elements;
                        if (ce) {
                            _appCamPosScratch[0] = ce[12]; _appCamPosScratch[1] = ce[13]; _appCamPosScratch[2] = ce[14];
                            _appCamFwdScratch[0] = -ce[8]; _appCamFwdScratch[1] = -ce[9]; _appCamFwdScratch[2] = -ce[10];
                        } else if (camera.position) {
                            _appCamPosScratch[0] = camera.position.x; _appCamPosScratch[1] = camera.position.y; _appCamPosScratch[2] = camera.position.z;
                            _appCamFwdScratch[0] = 0; _appCamFwdScratch[1] = 0; _appCamFwdScratch[2] = -1;
                        }
                        __luciaReportAppCamera(_appCamPosScratch, _appCamFwdScratch, Number(camera.fov) || 45,
                                               Number(camera.near) || 0.11, Number(camera.far) || 1900);
                    }

                    const rawEdits = __luciaPullMirrorEdits();
                    if (rawEdits) {
                        const edits = JSON.parse(rawEdits);
                        for (let i = 0; i < edits.length; ++i) {
                            const ed = edits[i];
                            if (ed.reset) {
                                _deletedMirrorIds.clear();
                                _nodeOffsets.clear();
                                _nodeVisOverrides.clear();
                                continue;
                            }
                            if (ed.deleted) {
                                _deletedMirrorIds.add(ed.id);
                                _nodeOffsets.delete(ed.id);
                                _nodeVisOverrides.delete(ed.id);
                                continue;
                            }
                            if (ed.hasVis) {
                                _nodeVisOverrides.set(ed.id, Boolean(ed.vis));
                            }
                            if (ed.hasTf) {
                                let off = _nodeOffsets.get(ed.id);
                                if (!off) {
                                    off = { px: 0, py: 0, pz: 0, qx: 0, qy: 0, qz: 0, qw: 1, sx: 1, sy: 1, sz: 1 };
                                    _nodeOffsets.set(ed.id, off);
                                }
                                off.px += ed.dp[0]; off.py += ed.dp[1]; off.pz += ed.dp[2];
                                quatMulIntoOffset(ed.dq[0], ed.dq[1], ed.dq[2], ed.dq[3], off.qx, off.qy, off.qz, off.qw, off);
                                off.sx *= ed.sm[0]; off.sy *= ed.sm[1]; off.sz *= ed.sm[2];
                            }
                        }
                    }

                    for (const [id, off] of _nodeOffsets) {
                        const n = _mirrorIdToNode.get(id);
                        if (!n || (typeof n.userData?.luciaEntityId === 'string' && n.userData.luciaEntityId.length) ||
                            !n.position || !n.quaternion || !n.scale) continue;
                        savedTransforms.push({
                            n,
                            px: n.position.x, py: n.position.y, pz: n.position.z,
                            qx: n.quaternion.x, qy: n.quaternion.y, qz: n.quaternion.z, qw: n.quaternion.w,
                            sx: n.scale.x, sy: n.scale.y, sz: n.scale.z,
                        });
                        n.position.x += off.px; n.position.y += off.py; n.position.z += off.pz;
                        quatMulSet(off.qx, off.qy, off.qz, off.qw, n.quaternion);
                        n.scale.x *= off.sx; n.scale.y *= off.sy; n.scale.z *= off.sz;
                    }
                    for (const [id, vis] of _nodeVisOverrides) {
                        const n = _mirrorIdToNode.get(id);
                        if (!n) continue;
                        savedVis.push({ n, vis: n.visible });
                        n.visible = vis;
                    }
                }
            }

            const _tMat0 = global.performance.now();
            if (objectOrScene.matrixWorldAutoUpdate !== false || savedTransforms.length > 0) {
                objectOrScene.updateMatrixWorld(savedTransforms.length > 0);
            }
            if (camera.matrixWorldAutoUpdate !== false || savedTransforms.length > 0) {
                camera.updateMatrixWorld(true);
            }
            if (camera.matrixWorldInverse && camera.matrixWorld) {
                camera.matrixWorldInverse.copy(camera.matrixWorld).invert();
            }
            const _tMir0 = global.performance.now();

            if (mirrorEnabled && isMainScenePass && this._primaryScene === objectOrScene) {
                _replayPrimaryScene = () => {
                    const previousTarget = this.getRenderTarget();
                    this.setRenderTarget(null);
                    try {
                        this.render(objectOrScene, camera);
                    } finally {
                        this.setRenderTarget(previousTarget);
                    }
                };
                _syncSceneMirrorGraph(objectOrScene, camera);
            }
            const _tMir1 = global.performance.now();

            if (__luciaUsesNativePresentation()) {
                restoreSceneMirrorEdits(savedTransforms, savedVis);
                return;
            }

            let viewMat = camera.matrixWorldInverse ? camera.matrixWorldInverse.elements : _identityMat4;
            let projMat = camera.projectionMatrix ? camera.projectionMatrix.elements : _identityMat4;
            let camPos = _camPosScratch;
            const camMe = camera.matrixWorld && camera.matrixWorld.elements;
            if (camMe) {
                _camPosScratch[0] = camMe[12]; _camPosScratch[1] = camMe[13]; _camPosScratch[2] = camMe[14]; _camPosScratch[3] = 1;
            } else if (camera.position) {
                _camPosScratch[0] = camera.position.x; _camPosScratch[1] = camera.position.y; _camPosScratch[2] = camera.position.z; _camPosScratch[3] = 1;
            } else {
                _camPosScratch[0] = 0; _camPosScratch[1] = 0; _camPosScratch[2] = 0; _camPosScratch[3] = 1;
            }

            if (isMainScenePass && __luciaFillEditCamera(_editViewScratch, _editProjScratch, _editCamPosScratch)) {
                viewMat = _editViewScratch;
                projMat = _editProjScratch;
                camPos = _editCamPosScratch;
            }

            if (rtId === 0) {
                const ptStats = __luciaGlGetPathTracingStats();
                if (ptStats && ptStats.supported && (this._pathTracingEnabled || ptStats.enabled)) {
                    if (!ptStats.enabled && this._pathTracingEnabled) {
                        __luciaGlSetPathTracing({ enabled: true });
                    }
                    const ptInstances = [];
                    const ptLights = [];
                    const ptAmbient = [0.06, 0.07, 0.09];
                    let ptSkyAtmosphere = null;
                    const mulMat4 = (a, b) => {
                        const o = new Float32Array(16);
                        for (let c = 0; c < 4; ++c) {
                            const b0 = b[c * 4 + 0], b1 = b[c * 4 + 1], b2 = b[c * 4 + 2], b3 = b[c * 4 + 3];
                            o[c * 4 + 0] = a[0] * b0 + a[4] * b1 + a[8] * b2 + a[12] * b3;
                            o[c * 4 + 1] = a[1] * b0 + a[5] * b1 + a[9] * b2 + a[13] * b3;
                            o[c * 4 + 2] = a[2] * b0 + a[6] * b1 + a[10] * b2 + a[14] * b3;
                            o[c * 4 + 3] = a[3] * b0 + a[7] * b1 + a[11] * b2 + a[15] * b3;
                        }
                        return o;
                    };
                    const extractUvMat = (tex) => {
                        if (!tex) return [1, 0, 0, 0, 1, 0];
                        if (tex.matrixAutoUpdate !== false && typeof tex.updateMatrix === 'function') tex.updateMatrix();
                        const e = tex.matrix && tex.matrix.elements;
                        if (!e) return [1, 0, 0, 0, 1, 0];
                        return [e[0], e[3], e[6], e[1], e[4], e[7]];
                    };
                    const visitPt = (node) => {
                        if (!node || node.visible === false) return;
                        if (node.__luciaMirrorId && _deletedMirrorIds.has(node.__luciaMirrorId)) return;
                        if (node.isThreeRTSkyAtmosphere && Array.isArray(node.sunDirection)) {
                            ptSkyAtmosphere = node;
                        }
                        if (node.isMesh && node.geometry && node.material && !node.isPoints) {
                            const mat = Array.isArray(node.material) ? node.material[0] : node.material;
                            if (mat && mat.visible !== false) {
                                const gInfo = ensureGeometry(node);
                                if (gInfo.id > 0) {
                                    const col = mat.color && mat.color.isColor ? mat.color : { r: 1, g: 1, b: 1 };
                                    const em = mat.emissive && mat.emissive.isColor ? mat.emissive : { r: 0, g: 0, b: 0 };
                                    const emI = typeof mat.emissiveIntensity === 'number' ? mat.emissiveIntensity : 1.0;
                                    const op = typeof mat.opacity === 'number' ? mat.opacity : 1.0;
                                    const rough = typeof mat.roughness === 'number' ? mat.roughness : (mat.isMeshBasicMaterial ? 0.9 : 0.5);
                                    const metal = typeof mat.metalness === 'number' ? mat.metalness : 0.0;
                                    const trans = typeof mat.transmission === 'number' ? mat.transmission : 0.0;
                                    const ior = typeof mat.ior === 'number' ? mat.ior : 1.5;
                                    const alphaCutoff = typeof mat.alphaTest === 'number' ? mat.alphaTest : 0.0;
                                    const doubleSided = mat.side === 2;
                                    const mapTex = mat.map || null;
                                    const albedoTexId = mapTex ? syncTexture(mapTex) : 0;
                                    const normalTex = mat.normalMap || null;
                                    const normalTexId = normalTex ? syncTexture(normalTex) : 0;
                                    const roughTex = mat.roughnessMap || null;
                                    const roughnessTexId = roughTex ? syncTexture(roughTex) : 0;
                                    const metalTex = mat.metalnessMap || null;
                                    const metalnessTexId = metalTex ? syncTexture(metalTex) : 0;
                                    const emissiveTex = mat.emissiveMap || null;
                                    const emissiveTexId = emissiveTex ? syncTexture(emissiveTex) : 0;
                                    const normalScale = (mat.normalScale && typeof mat.normalScale.x === 'number')
                                        ? mat.normalScale.x
                                        : (typeof mat.normalScale === 'number' ? mat.normalScale : 1.0);
                                    const clearcoat = typeof mat.clearcoat === 'number' ? mat.clearcoat : 0.0;
                                    const clearcoatRoughness = typeof mat.clearcoatRoughness === 'number' ? mat.clearcoatRoughness : 0.08;
                                    const ac = mat.attenuationColor && mat.attenuationColor.isColor ? mat.attenuationColor : { r: 1, g: 1, b: 1 };
                                    const attenuationColor = [ac.r, ac.g, ac.b];
                                    const attenuationDistance = typeof mat.attenuationDistance === 'number' && Number.isFinite(mat.attenuationDistance)
                                        ? mat.attenuationDistance
                                        : 0.0;
                                    const uvMatrix = extractUvMat(mapTex || normalTex || roughTex || metalTex || emissiveTex);
                                    const baseMat = node.matrixWorld ? node.matrixWorld.elements : _identityMat4;
                                    if (node.isInstancedMesh && node.instanceMatrix && node.instanceMatrix.array && (node.count | 0) > 0) {
                                        const imArr = node.instanceMatrix.array;
                                        const icArr = (node.instanceColor && node.instanceColor.array) || null;
                                        const nInst = node.count | 0;
                                        for (let k = 0; k < nInst; ++k) {
                                            const mOff = k * 16;
                                            const instMat = imArr.subarray ? imArr.subarray(mOff, mOff + 16) : imArr.slice(mOff, mOff + 16);
                                            const cr = icArr ? icArr[k * 3 + 0] : 1.0;
                                            const cg = icArr ? icArr[k * 3 + 1] : 1.0;
                                            const cb = icArr ? icArr[k * 3 + 2] : 1.0;
                                            ptInstances.push({
                                                geometryId: gInfo.id,
                                                modelMatrix: mulMat4(baseMat, instMat),
                                                albedo: [col.r * cr, col.g * cg, col.b * cb, op],
                                                emissive: [em.r * emI, em.g * emI, em.b * emI, 1.0],
                                                roughness: rough,
                                                metalness: metal,
                                                albedoTexId,
                                                normalTexId,
                                                roughnessTexId,
                                                metalnessTexId,
                                                emissiveTexId,
                                                normalScale,
                                                clearcoat,
                                                clearcoatRoughness,
                                                attenuationColor,
                                                attenuationDistance,
                                                uvMatrix,
                                                transmission: trans,
                                                ior,
                                                alphaCutoff,
                                                doubleSided,
                                            });
                                        }
                                    } else {
                                        ptInstances.push({
                                            geometryId: gInfo.id,
                                            modelMatrix: baseMat,
                                            albedo: [col.r, col.g, col.b, op],
                                            emissive: [em.r * emI, em.g * emI, em.b * emI, 1.0],
                                            roughness: rough,
                                            metalness: metal,
                                            albedoTexId,
                                            normalTexId,
                                            roughnessTexId,
                                            metalnessTexId,
                                            emissiveTexId,
                                            normalScale,
                                            clearcoat,
                                            clearcoatRoughness,
                                            attenuationColor,
                                            attenuationDistance,
                                            uvMatrix,
                                            transmission: trans,
                                            ior,
                                            alphaCutoff,
                                            doubleSided,
                                        });
                                    }
                                }
                            }
                        } else if (node.isDirectionalLight) {
                            const me = node.matrixWorld ? node.matrixWorld.elements : _identityMat4;
                            const tx = (node.target && node.target.matrixWorld) ? node.target.matrixWorld.elements[12] : 0;
                            const ty = (node.target && node.target.matrixWorld) ? node.target.matrixWorld.elements[13] : 0;
                            const tz = (node.target && node.target.matrixWorld) ? node.target.matrixWorld.elements[14] : 0;
                            let dx = me[12] - tx, dy = me[13] - ty, dz = me[14] - tz;
                            const len = Math.hypot(dx, dy, dz) || 1;
                            const col = node.color || { r: 1, g: 1, b: 1 };
                            ptLights.push({
                                type: 0,
                                posOrDir: [dx / len, dy / len, dz / len, 0],
                                color: [col.r, col.g, col.b, typeof node.intensity === 'number' ? node.intensity : 1.0],
                            });
                        } else if (node.isPointLight) {
                            const me = node.matrixWorld ? node.matrixWorld.elements : _identityMat4;
                            const col = node.color || { r: 1, g: 1, b: 1 };
                            ptLights.push({
                                type: 1,
                                posOrDir: [me[12], me[13], me[14], Number(node.distance) || 0],
                                color: [col.r, col.g, col.b, typeof node.intensity === 'number' ? node.intensity : 1.0],
                            });
                        } else if (node.isSpotLight) {
                            const me = node.matrixWorld ? node.matrixWorld.elements : _identityMat4;
                            const tx = (node.target && node.target.matrixWorld) ? node.target.matrixWorld.elements[12] : 0;
                            const ty = (node.target && node.target.matrixWorld) ? node.target.matrixWorld.elements[13] : 0;
                            const tz = (node.target && node.target.matrixWorld) ? node.target.matrixWorld.elements[14] : 0;
                            let fx = tx - me[12], fy = ty - me[13], fz = tz - me[14];
                            const len = Math.hypot(fx, fy, fz) || 1;
                            const outerAngle = typeof node.angle === 'number' ? node.angle : Math.PI / 3;
                            const penumbra = typeof node.penumbra === 'number' ? node.penumbra : 0.1;
                            const innerAngle = outerAngle * Math.max(0, 1 - penumbra);
                            const col = node.color || { r: 1, g: 1, b: 1 };
                            ptLights.push({
                                type: 2,
                                posOrDir: [me[12], me[13], me[14], Number(node.distance) || 0],
                                color: [col.r, col.g, col.b, typeof node.intensity === 'number' ? node.intensity : 1.0],
                                dirAndCone: [fx / len, fy / len, fz / len, Math.cos(outerAngle)],
                                extra: [0, 1, 0, Math.cos(innerAngle)],
                            });
                        } else if (node.isRectAreaLight) {
                            const me = node.matrixWorld ? node.matrixWorld.elements : _identityMat4;
                            const col = node.color || { r: 1, g: 1, b: 1 };
                            const nrmX = -me[8], nrmY = -me[9], nrmZ = -me[10];
                            const nLen = Math.hypot(nrmX, nrmY, nrmZ) || 1;
                            const upX = me[4], upY = me[5], upZ = me[6];
                            const uLen = Math.hypot(upX, upY, upZ) || 1;
                            ptLights.push({
                                type: 3,
                                posOrDir: [me[12], me[13], me[14], 0],
                                color: [col.r, col.g, col.b, typeof node.intensity === 'number' ? node.intensity : 1.0],
                                dirAndCone: [nrmX / nLen, nrmY / nLen, nrmZ / nLen, Math.max(0.05, Number(node.width) || 1)],
                                extra: [upX / uLen, upY / uLen, upZ / uLen, Math.max(0.05, Number(node.height) || 1)],
                            });
                        } else if (node.isAmbientLight || node.isHemisphereLight) {
                            const col = node.color || { r: 1, g: 1, b: 1 };
                            const intensity = typeof node.intensity === 'number' ? node.intensity : 1.0;
                            ptAmbient[0] += col.r * intensity;
                            ptAmbient[1] += col.g * intensity;
                            ptAmbient[2] += col.b * intensity;
                        }
                        if (node.children) {
                            for (let i = 0; i < node.children.length; ++i) visitPt(node.children[i]);
                        }
                    };
                    visitPt(objectOrScene);
                    if (ptSkyAtmosphere) {
                        __luciaGlSetPathTracing({
                            skyMode: 2,
                            skyIntensity: typeof ptSkyAtmosphere.skyLightIntensity === 'number' ? ptSkyAtmosphere.skyLightIntensity : 1.0,
                            sunDir: ptSkyAtmosphere.sunDirection,
                        });
                    }

                    const bg = objectOrScene.background;
                    const hasBg = Boolean(bg && bg.isColor);
                    const envCandidate = objectOrScene.environment || (bg && bg.isTexture ? bg : null);
                    const envUnwrapped = (envCandidate && envCandidate.userData && envCandidate.userData.__luciaEquirectSource)
                        ? envCandidate.userData.__luciaEquirectSource
                        : envCandidate;
                    const envMapTexId = (envUnwrapped && envUnwrapped.isTexture) ? syncTexture(envUnwrapped) : 0;
                    const envMapIntensity = typeof objectOrScene.environmentIntensity === 'number'
                        ? objectOrScene.environmentIntensity
                        : 1.0;
                    __luciaGlSubmitPathTraceFrame({
                        width: rtW,
                        height: rtH,
                        viewMatrix: viewMat,
                        projectionMatrix: projMat,
                        cameraPosition: camPos,
                        backgroundRgb: hasBg ? [bg.r, bg.g, bg.b] : [0, 0, 0],
                        hasBackground: hasBg,
                        envMapTexId,
                        envMapIntensity,
                        ambientRgb: ptAmbient,
                        instances: ptInstances,
                        lights: ptLights,
                    });

                    restoreSceneMirrorEdits(savedTransforms, savedVis);
                    return;
                }
            }

            const _tVis0 = global.performance.now();
            const cullEnabled = isMainScenePass && Boolean(projMat && viewMat);
            if (cullEnabled) _extractFrustumPlanes(projMat, viewMat, _frustumPlanes);
            // Without a depth attachment even opaque draws depend on submission order.
            const canBatch = batchStats && this._renderTarget?.depthBuffer !== false;
            let _culled = 0;
            let opaque = [];
            const transparent = [];
            const visit = (node) => {
                if (!node || node.visible === false) return;
                if (node.__luciaMirrorId && _deletedMirrorIds.has(node.__luciaMirrorId)) return;
                if ((node.isMesh || node.isPoints) && node.geometry && node.material) {
                    if (cullEnabled && !_sphereInFrustum(_frustumPlanes, node)) {
                        ++_culled;
                    } else {
                        const mat = Array.isArray(node.material) ? node.material[0] : node.material;
                        if (mat && mat.visible !== false && (mat.isShaderMaterial || mat.isMeshDepthMaterial || mat.isMaterial)) {
                            if (canBatch && !mat.transparent) {
                                opaque.push(node);
                            } else {
                                const draw = makeDraw(node, mat);
                                if (draw) (mat.transparent ? transparent : opaque).push(draw);
                            }
                        }
                    }
                }
                if (node.children) {
                    const ch = node.children;
                    for (let i = 0; i < ch.length; ++i) visit(ch[i]);
                }
            };
            visit(objectOrScene);

            if (opaque.length > 1) opaque.sort((a, b) => a.renderOrder - b.renderOrder);
            if (canBatch) opaque = batchOpaque(opaque, this.batching.options.min, batchStats);
            if (transparent.length > 1) transparent.sort((a, b) => a.renderOrder - b.renderOrder);
            for (let i = 0; i < transparent.length; ++i) opaque.push(transparent[i]);
            if (batchStats) {
                batchStats.draws = opaque.length;
                batchStats.objects = opaque.length + batchStats.batched - batchStats.batches;
                batchStats.culled = _culled;
            }

            _clearRgbaScratch[0] = this._clearR;
            _clearRgbaScratch[1] = this._clearG;
            _clearRgbaScratch[2] = this._clearB;
            _clearRgbaScratch[3] = this._clearA;

            const _tSub0 = global.performance.now();
            __luciaGlSubmitPass({
                rtId,
                width: rtW,
                height: rtH,
                clearColor: this.autoClear,
                clearDepth: this.autoClear,
                clearRgba: _clearRgbaScratch,
                viewMatrix: viewMat,
                projectionMatrix: projMat,
                cameraPosition: camPos,
                scissor: (this._scissorTest && this._scissor) ? this._scissor : null,
                draws: opaque,
            });
            const _tSub1 = global.performance.now();
            this._perfPasses = (this._perfPasses || 0) + 1;
            const _um = _tMir0 - _tMat0;
            const _mm = _tMir1 - _tMir0;
            const _vm = _tSub0 - _tVis0;
            const _sm = _tSub1 - _tSub0;
            this._perfUpdateMs = this._perfPasses === 1 ? _um : this._perfUpdateMs * 0.85 + _um * 0.15;
            this._perfMirrorMs = this._perfPasses === 1 ? _mm : this._perfMirrorMs * 0.85 + _mm * 0.15;
            this._perfVisitMs = this._perfPasses === 1 ? _vm : this._perfVisitMs * 0.85 + _vm * 0.15;
            this._perfSubmitMs = this._perfPasses === 1 ? _sm : this._perfSubmitMs * 0.85 + _sm * 0.15;
            this._perfDraws = opaque.length;
            if (this._perfPasses === 30 || (this._perfPasses % 120) === 0) {
                console.info('[ThreeJsRenderPerf] pass=' + this._perfPasses + ' draws=' + this._perfDraws +
                    ' culled=' + _culled +
                    ' updateMatrixMs=' + this._perfUpdateMs.toFixed(2) +
                    ' mirrorMs=' + this._perfMirrorMs.toFixed(2) +
                    ' visitMs=' + this._perfVisitMs.toFixed(2) +
                    ' submitMs=' + this._perfSubmitMs.toFixed(2));
            }

            restoreSceneMirrorEdits(savedTransforms, savedVis);
        }
    }

    global.__LuciaNativeWebGLRenderer = NativeWebGLRendererShim;
})(globalThis);
)JS";

} // namespace

NativeWebGLBridge::~NativeWebGLBridge()
{
    Shutdown();
}

NativeWebGLBridge* NativeWebGLBridge::FromContext(JSContext* ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue holder = JS_GetPropertyStr(ctx, global, "__luciaWebGLBridgePtr");
    NativeWebGLBridge* ptr = nullptr;
    if (JS_IsNumber(holder))
    {
        int64_t raw = 0;
        JS_ToInt64(ctx, &raw, holder);
        ptr = reinterpret_cast<NativeWebGLBridge*>(static_cast<uintptr_t>(raw));
    }
    JS_FreeValue(ctx, holder);
    JS_FreeValue(ctx, global);
    return ptr;
}

bool NativeWebGLBridge::Install(QuickJsRuntime& runtime, NativeWebGLRenderer& renderer,
                                ThreeJsSceneMirror* sceneMirror, std::string& outError)
{
    Shutdown();
    m_Runtime = &runtime;
    m_Context = runtime.Context();
    m_Renderer = &renderer;
    m_SceneMirror = sceneMirror;
    m_EditCamera = {};
    m_InitialAppCamera = {};

    JSValue global = JS_GetGlobalObject(m_Context);
    JS_SetPropertyStr(m_Context, global, "__luciaWebGLBridgePtr",
                      JS_NewInt64(m_Context, static_cast<int64_t>(reinterpret_cast<uintptr_t>(this))));
    JS_SetPropertyStr(m_Context, global, "__luciaGlSetSize",
                      JS_NewCFunction(m_Context, JsSetSize, "__luciaGlSetSize", 2));
    JS_SetPropertyStr(m_Context, global, "__luciaGlCreateTexture",
                      JS_NewCFunction(m_Context, JsCreateTexture, "__luciaGlCreateTexture", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaGlConfigureTexture",
                      JS_NewCFunction(m_Context, JsConfigureTexture, "__luciaGlConfigureTexture", 7));
    JS_SetPropertyStr(m_Context, global, "__luciaGlUploadTexture",
                      JS_NewCFunction(m_Context, JsUploadTexture, "__luciaGlUploadTexture", 6));
    JS_SetPropertyStr(m_Context, global, "__luciaGlCreateRenderTarget",
                      JS_NewCFunction(m_Context, JsCreateRenderTarget, "__luciaGlCreateRenderTarget", 8));
    JS_SetPropertyStr(m_Context, global, "__luciaGlResizeRenderTarget",
                      JS_NewCFunction(m_Context, JsResizeRenderTarget, "__luciaGlResizeRenderTarget", 3));
    JS_SetPropertyStr(m_Context, global, "__luciaGlCreateGeometry",
                      JS_NewCFunction(m_Context, JsCreateGeometry, "__luciaGlCreateGeometry", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaGlCreateSharedBuf",
                      JS_NewCFunction(m_Context, JsCreateSharedBuf, "__luciaGlCreateSharedBuf", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaGlUploadSharedBuf",
                      JS_NewCFunction(m_Context, JsUploadSharedBuf, "__luciaGlUploadSharedBuf", 5));
    JS_SetPropertyStr(m_Context, global, "__luciaGlSetGeometryAttr",
                      JS_NewCFunction(m_Context, JsSetGeometryAttr, "__luciaGlSetGeometryAttr", 6));
    JS_SetPropertyStr(m_Context, global, "__luciaGlSetGeometryInterleavedAttr",
                      JS_NewCFunction(m_Context, JsSetGeometryInterleavedAttr, "__luciaGlSetGeometryInterleavedAttr", 8));
    JS_SetPropertyStr(m_Context, global, "__luciaGlSetGeometryIndex",
                      JS_NewCFunction(m_Context, JsSetGeometryIndex, "__luciaGlSetGeometryIndex", 4));
    JS_SetPropertyStr(m_Context, global, "__luciaGlCompileProgram",
                      JS_NewCFunction(m_Context, JsCompileProgram, "__luciaGlCompileProgram", 5));
    JS_SetPropertyStr(m_Context, global, "__luciaGlGetProgramSamplers",
                      JS_NewCFunction(m_Context, JsGetProgramSamplers, "__luciaGlGetProgramSamplers", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaGlSubmitPass",
                      JS_NewCFunction(m_Context, JsSubmitPass, "__luciaGlSubmitPass", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaRegisterMirrorGeometry",
                      JS_NewCFunction(m_Context, JsRegisterMirrorGeometry, "__luciaRegisterMirrorGeometry", 5));
    JS_SetPropertyStr(m_Context, global, "__luciaPullMirrorEdits",
                      JS_NewCFunction(m_Context, JsPullMirrorEdits, "__luciaPullMirrorEdits", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaMirrorGeometryGeneration",
                      JS_NewCFunction(m_Context, JsMirrorGeometryGeneration, "__luciaMirrorGeometryGeneration", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaMirrorEnabled",
                      JS_NewCFunction(m_Context, JsMirrorEnabled, "__luciaMirrorEnabled", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaUsesNativePresentation",
                      JS_NewCFunction(m_Context, JsUsesNativePresentation, "__luciaUsesNativePresentation", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaReadAuthoredPose",
                      JS_NewCFunction(m_Context, JsReadAuthoredPose, "__luciaReadAuthoredPose", 2));
    JS_SetPropertyStr(m_Context, global, "__luciaMirrorRowWidth", JS_NewInt32(m_Context, kMirrorRowWidth));
    JS_SetPropertyStr(m_Context, global, "__luciaSyncSceneMirror",
                      JS_NewCFunction(m_Context, JsSyncSceneMirror, "__luciaSyncSceneMirror", 4));
    JS_SetPropertyStr(m_Context, global, "__luciaReportAppCamera",
                      JS_NewCFunction(m_Context, JsReportAppCamera, "__luciaReportAppCamera", 5));
    JS_SetPropertyStr(m_Context, global, "__luciaFillEditCamera",
                      JS_NewCFunction(m_Context, JsFillEditCamera, "__luciaFillEditCamera", 3));
    JS_SetPropertyStr(m_Context, global, "__luciaGlSetPathTracing",
                      JS_NewCFunction(m_Context, JsSetPathTracing, "__luciaGlSetPathTracing", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaGlGetPathTracingStats",
                      JS_NewCFunction(m_Context, JsGetPathTracingStats, "__luciaGlGetPathTracingStats", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaGlSubmitPathTraceFrame",
                      JS_NewCFunction(m_Context, JsSubmitPathTraceFrame, "__luciaGlSubmitPathTraceFrame", 1));
    JS_FreeValue(m_Context, global);

    m_AtomRtId = JS_NewAtom(m_Context, "rtId");
    m_AtomWidth = JS_NewAtom(m_Context, "width");
    m_AtomHeight = JS_NewAtom(m_Context, "height");
    m_AtomClearColor = JS_NewAtom(m_Context, "clearColor");
    m_AtomClearDepth = JS_NewAtom(m_Context, "clearDepth");
    m_AtomClearRgba = JS_NewAtom(m_Context, "clearRgba");
    m_AtomDraws = JS_NewAtom(m_Context, "draws");
    m_AtomProgramId = JS_NewAtom(m_Context, "programId");
    m_AtomGeometryId = JS_NewAtom(m_Context, "geometryId");
    m_AtomDrawCount = JS_NewAtom(m_Context, "drawCount");
    m_AtomFirstVertex = JS_NewAtom(m_Context, "firstVertex");
    m_AtomInstanceCount = JS_NewAtom(m_Context, "instanceCount");
    m_AtomInstanceMatrices = JS_NewAtom(m_Context, "instanceMatrices");
    m_AtomIndexed = JS_NewAtom(m_Context, "indexed");
    m_AtomIsPoints = JS_NewAtom(m_Context, "isPoints");
    m_AtomSide = JS_NewAtom(m_Context, "side");
    m_AtomDepthTest = JS_NewAtom(m_Context, "depthTest");
    m_AtomDepthWrite = JS_NewAtom(m_Context, "depthWrite");
    m_AtomBlending = JS_NewAtom(m_Context, "blending");
    m_AtomModelMatrix = JS_NewAtom(m_Context, "modelMatrix");
    m_AtomModelViewMatrix = JS_NewAtom(m_Context, "modelViewMatrix");
    m_AtomProjectionMatrix = JS_NewAtom(m_Context, "projectionMatrix");
    m_AtomViewMatrix = JS_NewAtom(m_Context, "viewMatrix");
    m_AtomNormalMatrix = JS_NewAtom(m_Context, "normalMatrix");
    m_AtomCameraPosition = JS_NewAtom(m_Context, "cameraPosition");
    m_AtomUniforms = JS_NewAtom(m_Context, "uniforms");
    m_AtomValue = JS_NewAtom(m_Context, "value");
    m_AtomX = JS_NewAtom(m_Context, "x");
    m_AtomY = JS_NewAtom(m_Context, "y");
    m_AtomZ = JS_NewAtom(m_Context, "z");
    m_AtomW = JS_NewAtom(m_Context, "w");
    m_AtomR = JS_NewAtom(m_Context, "r");
    m_AtomG = JS_NewAtom(m_Context, "g");
    m_AtomB = JS_NewAtom(m_Context, "b");
    m_AtomElements = JS_NewAtom(m_Context, "elements");
    m_AtomIsVector2 = JS_NewAtom(m_Context, "isVector2");
    m_AtomIsVector3 = JS_NewAtom(m_Context, "isVector3");
    m_AtomIsVector4 = JS_NewAtom(m_Context, "isVector4");
    m_AtomIsQuaternion = JS_NewAtom(m_Context, "isQuaternion");
    m_AtomIsColor = JS_NewAtom(m_Context, "isColor");
    m_AtomIsMatrix3 = JS_NewAtom(m_Context, "isMatrix3");
    m_AtomIsMatrix4 = JS_NewAtom(m_Context, "isMatrix4");
    m_AtomLuciaGlTexId = JS_NewAtom(m_Context, "__luciaGlTexId");
    m_AtomTexId = JS_NewAtom(m_Context, "texId");
    m_AtomFloats = JS_NewAtom(m_Context, "floats");
    m_AtomIsBool = JS_NewAtom(m_Context, "isBool");
    m_AtomLength = JS_NewAtom(m_Context, "length");
    m_AtomsInitialized = true;

    static const std::string script = std::string(kWebGLShimPrelude) + kWebGLShimRenderer;
    return runtime.EvaluateScript(script, "<webgl-renderer-shim>", outError);
}

void NativeWebGLBridge::SetEditCameraOverride(const EditCameraOverride& cameraOverride)
{
    m_EditCamera = cameraOverride;
}

void NativeWebGLBridge::ClearEditCameraOverride()
{
    m_EditCamera.Enabled = false;
}

void NativeWebGLBridge::Shutdown()
{
    if (m_Context)
    {
        for (auto& [progId, meta] : m_ProgramMetaCache)
        {
            for (const auto& u : meta.Uniforms)
                JS_FreeAtom(m_Context, u.Atom);
            for (JSAtom a : meta.SamplerAtoms)
                JS_FreeAtom(m_Context, a);
        }
    }
    m_ProgramMetaCache.clear();

    if (m_Context && m_AtomsInitialized)
    {
        JSAtom atoms[] = {
            m_AtomRtId,            m_AtomWidth,         m_AtomHeight,       m_AtomClearColor,
            m_AtomClearDepth,      m_AtomClearRgba,     m_AtomDraws,        m_AtomProgramId,
            m_AtomGeometryId,      m_AtomDrawCount,     m_AtomFirstVertex,  m_AtomInstanceCount,
            m_AtomIndexed,         m_AtomIsPoints,      m_AtomSide,         m_AtomDepthTest,
            m_AtomDepthWrite,      m_AtomBlending,      m_AtomModelMatrix,  m_AtomModelViewMatrix,
            m_AtomProjectionMatrix,m_AtomViewMatrix,    m_AtomNormalMatrix, m_AtomCameraPosition,
            m_AtomUniforms,        m_AtomValue,         m_AtomX,            m_AtomY,
            m_AtomZ,               m_AtomW,             m_AtomR,            m_AtomG,
            m_AtomB,               m_AtomElements,      m_AtomIsVector2,    m_AtomIsVector3,
            m_AtomIsVector4,       m_AtomIsQuaternion,  m_AtomIsColor,      m_AtomIsMatrix3,
            m_AtomIsMatrix4,       m_AtomLuciaGlTexId,  m_AtomTexId,        m_AtomFloats,
            m_AtomIsBool,          m_AtomLength,        m_AtomInstanceMatrices,
        };
        for (JSAtom a : atoms)
            JS_FreeAtom(m_Context, a);
        m_AtomsInitialized = false;
    }
    m_Runtime = nullptr;
    m_Context = nullptr;
    m_Renderer = nullptr;
    m_SceneMirror = nullptr;
    m_EditCamera = {};
    m_InitialAppCamera = {};
}

JSValue NativeWebGLBridge::JsSetSize(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    if (NativeWebGLBridge* self = FromContext(ctx); self && self->m_Renderer && argc >= 2)
    {
        int32_t w = 1, h = 1;
        JS_ToInt32(ctx, &w, argv[0]);
        JS_ToInt32(ctx, &h, argv[1]);
        self->m_Renderer->SetOutputSize(static_cast<uint32_t>(std::max(1, w)), static_cast<uint32_t>(std::max(1, h)));
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsCreateTexture(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    NativeWebGLBridge* self = FromContext(ctx);
    return JS_NewUint32(ctx, (self && self->m_Renderer) ? self->m_Renderer->CreateTexture() : 0u);
}

JSValue NativeWebGLBridge::JsConfigureTexture(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (self && self->m_Renderer && argc >= 5)
    {
        uint32_t id = 0, ws = 1001, wt = 1001, minf = 1006, magf = 1006;
        JS_ToUint32(ctx, &id, argv[0]);
        JS_ToUint32(ctx, &ws, argv[1]);
        JS_ToUint32(ctx, &wt, argv[2]);
        JS_ToUint32(ctx, &minf, argv[3]);
        JS_ToUint32(ctx, &magf, argv[4]);
        const bool mips = (argc >= 6) ? (JS_ToBool(ctx, argv[5]) != 0) : false;
        double aniso = 1.0;
        if (argc >= 7)
            JS_ToFloat64(ctx, &aniso, argv[6]);
        self->m_Renderer->ConfigureTexture(id, ws, wt, minf, magf, mips, static_cast<float>(aniso));
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsUploadTexture(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 5)
        return JS_UNDEFINED;
    uint32_t id = 0, w = 1, h = 1;
    int32_t threeType = 1009;
    JS_ToUint32(ctx, &id, argv[0]);
    JS_ToUint32(ctx, &w, argv[1]);
    JS_ToUint32(ctx, &h, argv[2]);
    JS_ToInt32(ctx, &threeType, argv[3]);

    const bool flipY = (argc >= 6) ? (JS_ToBool(ctx, argv[5]) != 0) : false;

    const uint8_t* ptr = nullptr;
    size_t byteLen = 0;
    JSValue ownedBuf = JS_UNDEFINED;
    if (ExtractRawBytes(ctx, argv[4], ptr, byteLen, ownedBuf))
    {
        self->m_Renderer->QueueTextureUpload(id, w, h, MapThreeTextureType(threeType), ptr, byteLen, flipY);
        JS_FreeValue(ctx, ownedBuf);
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsCreateRenderTarget(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 8)
        return JS_NewUint32(ctx, 0u);
    uint32_t w = 1, h = 1, dTexId = 0, samples = 1;
    int32_t threeType = 1009;
    JS_ToUint32(ctx, &w, argv[0]);
    JS_ToUint32(ctx, &h, argv[1]);
    JS_ToInt32(ctx, &threeType, argv[2]);
    const bool hasDepth = JS_ToBool(ctx, argv[3]) != 0;
    uint32_t cIds[NativeWebGLRenderer::kMaxColorTargets]{};
    uint32_t cCount = 0;
    if (JS_IsArrayCtx(ctx, argv[4]))
    {
        JSValue lenVal = JS_GetPropertyStr(ctx, argv[4], "length");
        uint32_t len = 0;
        JS_ToUint32(ctx, &len, lenVal);
        JS_FreeValue(ctx, lenVal);
        const uint32_t count = std::min(len, NativeWebGLRenderer::kMaxColorTargets);
        for (uint32_t i = 0; i < count; ++i)
        {
            JSValue elem = JS_GetPropertyUint32(ctx, argv[4], i);
            uint32_t tid = 0;
            JS_ToUint32(ctx, &tid, elem);
            JS_FreeValue(ctx, elem);
            if (tid != 0)
                cIds[cCount++] = tid;
        }
    }
    else
    {
        uint32_t singleId = 0;
        JS_ToUint32(ctx, &singleId, argv[4]);
        if (singleId != 0)
            cIds[cCount++] = singleId;
    }
    JS_ToUint32(ctx, &dTexId, argv[5]);
    JS_ToUint32(ctx, &samples, argv[6]);
    const bool genMips = JS_ToBool(ctx, argv[7]) != 0;

    if (cCount == 0 && dTexId == 0)
        cIds[cCount++] = self->m_Renderer->CreateTexture();
    const uint32_t rtId = self->m_Renderer->CreateRenderTarget(w, h, MapThreeTextureType(threeType), hasDepth,
                                                                 cIds, cCount, dTexId, samples, genMips);
    return JS_NewUint32(ctx, rtId);
}

JSValue NativeWebGLBridge::JsResizeRenderTarget(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    if (NativeWebGLBridge* self = FromContext(ctx); self && self->m_Renderer && argc >= 3)
    {
        uint32_t id = 0, w = 1, h = 1;
        JS_ToUint32(ctx, &id, argv[0]);
        JS_ToUint32(ctx, &w, argv[1]);
        JS_ToUint32(ctx, &h, argv[2]);
        self->m_Renderer->ResizeRenderTarget(id, w, h);
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsCreateGeometry(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    NativeWebGLBridge* self = FromContext(ctx);
    return JS_NewUint32(ctx, (self && self->m_Renderer) ? self->m_Renderer->CreateGeometry() : 0u);
}

JSValue NativeWebGLBridge::JsCreateSharedBuf(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    NativeWebGLBridge* self = FromContext(ctx);
    return JS_NewUint32(ctx, (self && self->m_Renderer) ? self->m_Renderer->CreateSharedVertexBuffer() : 0u);
}

JSValue NativeWebGLBridge::JsUploadSharedBuf(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 5)
        return JS_UNDEFINED;
    uint32_t bufId = 0;
    int64_t totalBytes = 0;
    int64_t byteOffset = 0;
    int64_t byteCount = 0;
    JS_ToUint32(ctx, &bufId, argv[0]);
    JS_ToInt64(ctx, &totalBytes, argv[1]);
    JS_ToInt64(ctx, &byteOffset, argv[2]);
    JS_ToInt64(ctx, &byteCount, argv[4]);

    if (totalBytes <= 0 || byteOffset < 0 || byteCount <= 0)
        return JS_UNDEFINED;

    const uint8_t* ptr = nullptr;
    size_t rawLen = 0;
    JSValue ownedBuf = JS_UNDEFINED;
    if (ExtractRawBytes(ctx, argv[3], ptr, rawLen, ownedBuf))
    {
        const size_t off = static_cast<size_t>(byteOffset);
        const size_t cnt = static_cast<size_t>(byteCount);
        if (off <= rawLen && cnt <= rawLen - off)
        {
            self->m_Renderer->UploadSharedVertexBufferRange(
                bufId, static_cast<size_t>(totalBytes), off, ptr + off, cnt);
        }
        JS_FreeValue(ctx, ownedBuf);
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsSetGeometryAttr(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 6)
        return JS_UNDEFINED;
    uint32_t gid = 0, itemSize = 3, count = 0;
    JS_ToUint32(ctx, &gid, argv[0]);
    const char* nameStr = JS_ToCString(ctx, argv[1]);
    JS_ToUint32(ctx, &itemSize, argv[3]);
    JS_ToUint32(ctx, &count, argv[4]);
    const bool instanced = JS_ToBool(ctx, argv[5]) != 0;

    const uint8_t* ptr = nullptr;
    size_t byteLen = 0;
    JSValue ownedBuf = JS_UNDEFINED;
    if (nameStr && ExtractRawBytes(ctx, argv[2], ptr, byteLen, ownedBuf))
    {
        self->m_Renderer->SetGeometryAttribute(gid, nameStr, reinterpret_cast<const float*>(ptr), itemSize, count,
                                               instanced);
        JS_FreeValue(ctx, ownedBuf);
    }
    if (nameStr)
        JS_FreeCString(ctx, nameStr);
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsSetGeometryInterleavedAttr(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 8)
        return JS_UNDEFINED;
    uint32_t gid = 0, sharedBufId = 0, itemSize = 3, strideBytes = 0, offsetBytes = 0, count = 0;
    JS_ToUint32(ctx, &gid, argv[0]);
    const char* nameStr = JS_ToCString(ctx, argv[1]);
    JS_ToUint32(ctx, &sharedBufId, argv[2]);
    JS_ToUint32(ctx, &itemSize, argv[3]);
    JS_ToUint32(ctx, &strideBytes, argv[4]);
    JS_ToUint32(ctx, &offsetBytes, argv[5]);
    JS_ToUint32(ctx, &count, argv[6]);
    const bool instanced = JS_ToBool(ctx, argv[7]) != 0;

    if (nameStr)
    {
        self->m_Renderer->SetGeometryInterleavedAttribute(gid, nameStr, sharedBufId, itemSize, strideBytes,
                                                          offsetBytes, count, instanced);
        JS_FreeCString(ctx, nameStr);
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsSetGeometryIndex(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 4)
        return JS_UNDEFINED;
    uint32_t gid = 0, count = 0;
    JS_ToUint32(ctx, &gid, argv[0]);
    const bool is32 = JS_ToBool(ctx, argv[2]) != 0;
    JS_ToUint32(ctx, &count, argv[3]);

    const uint8_t* ptr = nullptr;
    size_t byteLen = 0;
    JSValue ownedBuf = JS_UNDEFINED;
    if (ExtractRawBytes(ctx, argv[1], ptr, byteLen, ownedBuf))
    {
        self->m_Renderer->SetGeometryIndex(gid, ptr, byteLen, is32, count);
        JS_FreeValue(ctx, ownedBuf);
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsCompileProgram(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 5)
        return JS_NewUint32(ctx, 0u);

    const char* vsPtr = JS_ToCString(ctx, argv[0]);
    const char* fsPtr = JS_ToCString(ctx, argv[1]);
    const std::string vs = vsPtr ? vsPtr : "";
    const std::string fs = fsPtr ? fsPtr : "";
    if (vsPtr)
        JS_FreeCString(ctx, vsPtr);
    if (fsPtr)
        JS_FreeCString(ctx, fsPtr);

    std::vector<std::pair<std::string, std::string>> defines;
    if (JS_IsArrayCtx(ctx, argv[2]))
    {
        JSValue lenVal = JS_GetPropertyStr(ctx, argv[2], "length");
        uint32_t len = 0;
        JS_ToUint32(ctx, &len, lenVal);
        JS_FreeValue(ctx, lenVal);
        for (uint32_t i = 0; i < len; ++i)
        {
            JSValue pair = JS_GetPropertyUint32(ctx, argv[2], i);
            JSValue k = JS_GetPropertyUint32(ctx, pair, 0);
            JSValue v = JS_GetPropertyUint32(ctx, pair, 1);
            const char* ks = JS_ToCString(ctx, k);
            const char* vs2 = JS_ToCString(ctx, v);
            if (ks)
                defines.emplace_back(ks, vs2 ? vs2 : "");
            if (ks)
                JS_FreeCString(ctx, ks);
            if (vs2)
                JS_FreeCString(ctx, vs2);
            JS_FreeValue(ctx, k);
            JS_FreeValue(ctx, v);
            JS_FreeValue(ctx, pair);
        }
    }

    const bool isPoints = JS_ToBool(ctx, argv[3]) != 0;
    const bool isDepth = JS_ToBool(ctx, argv[4]) != 0;

    std::string err;
    const uint32_t progId = self->m_Renderer->GetOrCompileProgram(vs, fs, defines, isPoints, isDepth, err);
    if (progId == 0 && !err.empty())
        return JS_ThrowInternalError(ctx, "Three.js Shader compile failed: %s", err.c_str());
    return JS_NewUint32(ctx, progId);
}

JSValue NativeWebGLBridge::JsGetProgramSamplers(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 1)
        return JS_NewString(ctx, "");
    uint32_t progId = 0;
    JS_ToUint32(ctx, &progId, argv[0]);
    const auto& samplers = self->m_Renderer->ProgramSamplerBindings(progId);
    std::string joined;
    for (size_t i = 0; i < samplers.size(); ++i)
    {
        if (i > 0)
            joined.push_back(',');
        joined += samplers[i].Name;
    }
    return JS_NewString(ctx, joined.c_str());
}

const NativeWebGLBridge::CachedProgramBridgeMeta& NativeWebGLBridge::GetOrCreateProgramMeta(uint32_t progId)
{
    if (const auto it = m_ProgramMetaCache.find(progId); it != m_ProgramMetaCache.end())
        return it->second;

    CachedProgramBridgeMeta meta;
    meta.UserUboSize = m_Renderer->ProgramUserUboSize(progId);
    const auto& uniforms = m_Renderer->ProgramUserUniforms(progId);
    meta.Uniforms.reserve(uniforms.size());
    for (const auto& u : uniforms)
        meta.Uniforms.push_back({JS_NewAtom(m_Context, u.Name.c_str()), u.Layout});
    const auto& samplers = m_Renderer->ProgramSamplerBindings(progId);
    meta.SamplerAtoms.reserve(samplers.size());
    for (const auto& s : samplers)
        meta.SamplerAtoms.push_back(JS_NewAtom(m_Context, s.Name.c_str()));

    auto [insIt, ok] = m_ProgramMetaCache.emplace(progId, std::move(meta));
    return insIt->second;
}

#ifdef GE_THREEJS_USE_JSC
namespace
{
inline int32_t JscGetInt(JSGlobalContextRef jsc, JSObjectRef obj, JSStringRef atom, int32_t fallback = 0)
{
    JSValueRef v = JSObjectGetProperty(jsc, obj, atom, nullptr);
    if (!v || JSValueIsUndefined(jsc, v) || JSValueIsNull(jsc, v))
        return fallback;
    return static_cast<int32_t>(JSValueToNumber(jsc, v, nullptr));
}

inline bool JscGetBool(JSGlobalContextRef jsc, JSObjectRef obj, JSStringRef atom, bool fallback = false)
{
    JSValueRef v = JSObjectGetProperty(jsc, obj, atom, nullptr);
    if (!v || JSValueIsUndefined(jsc, v))
        return fallback;
    return JSValueToBoolean(jsc, v);
}

inline float JscGetFloat(JSGlobalContextRef jsc, JSObjectRef obj, JSStringRef atom, float fallback = 0.0f)
{
    JSValueRef v = JSObjectGetProperty(jsc, obj, atom, nullptr);
    if (!v || JSValueIsUndefined(jsc, v) || JSValueIsNull(jsc, v))
        return fallback;
    return static_cast<float>(JSValueToNumber(jsc, v, nullptr));
}

inline uint32_t JscReadFloatArray(JSGlobalContextRef jsc, JSValueRef val, JSStringRef lengthAtom, float* dst,
                                  uint32_t maxN)
{
    if (!val || !JSValueIsObject(jsc, val))
        return 0u;
    JSObjectRef obj = JSValueToObject(jsc, val, nullptr);
    if (!obj)
        return 0u;
    JSValueRef exc = nullptr;
    const JSTypedArrayType t = JSValueGetTypedArrayType(jsc, val, &exc);
    if (!exc && t == kJSTypedArrayTypeFloat32Array)
    {
        const size_t byteOff = JSObjectGetTypedArrayByteOffset(jsc, obj, &exc);
        const size_t byteLen = JSObjectGetTypedArrayByteLength(jsc, obj, &exc);
        void* ptr = JSObjectGetTypedArrayBytesPtr(jsc, obj, &exc);
        if (!exc && ptr && byteLen >= 4u)
        {
            const uint32_t n = std::min<uint32_t>(maxN, static_cast<uint32_t>(byteLen / sizeof(float)));
            std::memcpy(dst, static_cast<const uint8_t*>(ptr) + byteOff, n * sizeof(float));
            return n;
        }
        return 0u;
    }
    JSValueRef lv = JSObjectGetProperty(jsc, obj, lengthAtom, nullptr);
    if (!lv || !JSValueIsNumber(jsc, lv))
        return 0u;
    const uint32_t len = std::min<uint32_t>(maxN, static_cast<uint32_t>(std::max(0.0, JSValueToNumber(jsc, lv, nullptr))));
    for (uint32_t i = 0; i < len; ++i)
    {
        JSValueRef ev = JSObjectGetPropertyAtIndex(jsc, obj, i, nullptr);
        dst[i] = ev ? static_cast<float>(JSValueToNumber(jsc, ev, nullptr)) : 0.0f;
    }
    return len;
}

struct UniformCacheKey
{
    uint32_t ProgramId = 0;
    JSObjectRef UniformsObj = nullptr;
    bool operator==(const UniformCacheKey& o) const { return ProgramId == o.ProgramId && UniformsObj == o.UniformsObj; }
};

struct UniformCacheKeyHash
{
    size_t operator()(const UniformCacheKey& k) const noexcept
    {
        return std::hash<uint64_t>{}((static_cast<uint64_t>(k.ProgramId) << 32) ^
                                     (reinterpret_cast<uintptr_t>(k.UniformsObj) >> 3));
    }
};

struct CachedUniformPayload
{
    std::vector<uint8_t> UserUniformBytes;
    std::vector<uint32_t> BoundSamplerTexIds;
};
} // namespace
#endif

JSValue NativeWebGLBridge::JsSubmitPass(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    const auto tCpp0 = std::chrono::steady_clock::now();
    uint64_t uniformIters = 0;
    uint32_t cacheHits = 0;
    uint32_t drawCountLog = 0;
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 1 || !JS_IsObject(argv[0]))
        return JS_UNDEFINED;

#ifdef GE_THREEJS_USE_JSC
    JSGlobalContextRef jsc = JscGetNativeContext(ctx);
    JSObjectRef passObjRef = JSValueToObject(jsc, argv[0].ref, nullptr);
    if (!passObjRef)
        return JS_UNDEFINED;

    WebGLRecordedPass pass;
    pass.RenderTargetId = static_cast<uint32_t>(JscGetInt(jsc, passObjRef, self->m_AtomRtId, 0));
    pass.ViewportWidth = static_cast<uint32_t>(JscGetInt(jsc, passObjRef, self->m_AtomWidth, 1));
    pass.ViewportHeight = static_cast<uint32_t>(JscGetInt(jsc, passObjRef, self->m_AtomHeight, 1));
    pass.ClearColor = JscGetBool(jsc, passObjRef, self->m_AtomClearColor, true);
    pass.ClearDepth = JscGetBool(jsc, passObjRef, self->m_AtomClearDepth, true);

    JscReadFloatArray(jsc, JSObjectGetProperty(jsc, passObjRef, self->m_AtomClearRgba, nullptr), self->m_AtomLength,
                      pass.ClearRgba, 4);

    float passViewMat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float passProjMat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float passCamPos[4] = {0, 0, 0, 1};
    const bool hasPassView =
        (JscReadFloatArray(jsc, JSObjectGetProperty(jsc, passObjRef, self->m_AtomViewMatrix, nullptr),
                           self->m_AtomLength, passViewMat, 16) == 16u);
    if (hasPassView)
    {
        JscReadFloatArray(jsc, JSObjectGetProperty(jsc, passObjRef, self->m_AtomProjectionMatrix, nullptr),
                          self->m_AtomLength, passProjMat, 16);
        JscReadFloatArray(jsc, JSObjectGetProperty(jsc, passObjRef, self->m_AtomCameraPosition, nullptr),
                          self->m_AtomLength, passCamPos, 4);
    }

    JSValueRef drawsVal = JSObjectGetProperty(jsc, passObjRef, self->m_AtomDraws, nullptr);
    if (drawsVal && JSValueIsArray(jsc, drawsVal))
    {
        JSObjectRef drawsArr = JSValueToObject(jsc, drawsVal, nullptr);
        const uint32_t len = static_cast<uint32_t>(std::max(0, JscGetInt(jsc, drawsArr, self->m_AtomLength, 0)));
        pass.Draws.reserve(len);
        drawCountLog = len;

        std::unordered_map<UniformCacheKey, CachedUniformPayload, UniformCacheKeyHash> uniformCache;
        uniformCache.reserve(std::min<uint32_t>(len, 128u));

        for (uint32_t i = 0; i < len; ++i)
        {
            JSValueRef dVal = JSObjectGetPropertyAtIndex(jsc, drawsArr, i, nullptr);
            if (!dVal || !JSValueIsObject(jsc, dVal))
                continue;
            JSObjectRef dObj = JSValueToObject(jsc, dVal, nullptr);

            WebGLRecordedDraw draw{};
            draw.ProgramId = static_cast<uint32_t>(JscGetInt(jsc, dObj, self->m_AtomProgramId, 0));
            draw.GeometryId = static_cast<uint32_t>(JscGetInt(jsc, dObj, self->m_AtomGeometryId, 0));
            draw.DrawCount = static_cast<uint32_t>(JscGetInt(jsc, dObj, self->m_AtomDrawCount, 0));
            draw.FirstVertex = static_cast<uint32_t>(std::max(0, JscGetInt(jsc, dObj, self->m_AtomFirstVertex, 0)));
            draw.InstanceCount = static_cast<uint32_t>(JscGetInt(jsc, dObj, self->m_AtomInstanceCount, 1));
            if (!ReadInstanceMatrices(ctx, JSValue{dObj}, self->m_AtomInstanceMatrices, draw))
                continue;
            draw.Indexed = JscGetBool(jsc, dObj, self->m_AtomIndexed, false);
            draw.IsPoints = JscGetBool(jsc, dObj, self->m_AtomIsPoints, false);
            draw.Side = static_cast<WebGLCullSide>(std::clamp(JscGetInt(jsc, dObj, self->m_AtomSide, 0), 0, 2));
            draw.DepthTest = JscGetBool(jsc, dObj, self->m_AtomDepthTest, true);
            draw.DepthWrite = JscGetBool(jsc, dObj, self->m_AtomDepthWrite, true);
            draw.Blending = static_cast<WebGLBlendMode>(std::clamp(JscGetInt(jsc, dObj, self->m_AtomBlending, 0), 0, 2));

            JscReadFloatArray(jsc, JSObjectGetProperty(jsc, dObj, self->m_AtomModelMatrix, nullptr),
                              self->m_AtomLength, draw.Builtins.ModelMatrix, 16);
            if (hasPassView)
            {
                std::memcpy(draw.Builtins.ViewMatrix, passViewMat, sizeof(passViewMat));
                std::memcpy(draw.Builtins.ProjectionMatrix, passProjMat, sizeof(passProjMat));
                std::memcpy(draw.Builtins.CameraPosition, passCamPos, sizeof(passCamPos));
                MultiplyMat4ColMajor(draw.Builtins.ViewMatrix, draw.Builtins.ModelMatrix,
                                     draw.Builtins.ModelViewMatrix);
                InvertNormalMat4ColMajor(draw.Builtins.ModelViewMatrix, draw.Builtins.NormalMatrix);
            }
            else
            {
                JscReadFloatArray(jsc, JSObjectGetProperty(jsc, dObj, self->m_AtomModelViewMatrix, nullptr),
                                  self->m_AtomLength, draw.Builtins.ModelViewMatrix, 16);
                JscReadFloatArray(jsc, JSObjectGetProperty(jsc, dObj, self->m_AtomProjectionMatrix, nullptr),
                                  self->m_AtomLength, draw.Builtins.ProjectionMatrix, 16);
                JscReadFloatArray(jsc, JSObjectGetProperty(jsc, dObj, self->m_AtomViewMatrix, nullptr),
                                  self->m_AtomLength, draw.Builtins.ViewMatrix, 16);
                JscReadFloatArray(jsc, JSObjectGetProperty(jsc, dObj, self->m_AtomNormalMatrix, nullptr),
                                  self->m_AtomLength, draw.Builtins.NormalMatrix, 16);
                JscReadFloatArray(jsc, JSObjectGetProperty(jsc, dObj, self->m_AtomCameraPosition, nullptr),
                                  self->m_AtomLength, draw.Builtins.CameraPosition, 4);
            }

            const CachedProgramBridgeMeta& meta = self->GetOrCreateProgramMeta(draw.ProgramId);
            JSValueRef uniformsVal = JSObjectGetProperty(jsc, dObj, self->m_AtomUniforms, nullptr);
            if (uniformsVal && JSValueIsObject(jsc, uniformsVal))
            {
                JSObjectRef uniformsObj = JSValueToObject(jsc, uniformsVal, nullptr);
                const UniformCacheKey cacheKey{draw.ProgramId, uniformsObj};
                if (const auto hit = uniformCache.find(cacheKey); hit != uniformCache.end())
                {
                    ++cacheHits;
                    draw.UserUniformBytes = hit->second.UserUniformBytes;
                    draw.BoundSamplerTexIds = hit->second.BoundSamplerTexIds;
                }
                else
                {
                    draw.UserUniformBytes.assign(meta.UserUboSize, 0u);
                    draw.BoundSamplerTexIds.assign(meta.SamplerAtoms.size(), 0u);
                    float tmpFloats[16]{};
                    for (const CachedUniformAtom& u : meta.Uniforms)
                    {
                        ++uniformIters;
                        JSValueRef entry = JSObjectGetProperty(jsc, uniformsObj, u.Atom, nullptr);
                        if (!entry || JSValueIsUndefined(jsc, entry) || JSValueIsNull(jsc, entry))
                            continue;

                        JSValueRef uVal = entry;
                        if (JSValueIsObject(jsc, entry))
                        {
                            JSValueRef vProp = JSObjectGetProperty(jsc, JSValueToObject(jsc, entry, nullptr),
                                                                   self->m_AtomValue, nullptr);
                            if (vProp && !JSValueIsUndefined(jsc, vProp))
                                uVal = vProp;
                        }

                        if (JSValueIsNumber(jsc, uVal))
                        {
                            const float f = static_cast<float>(JSValueToNumber(jsc, uVal, nullptr));
                            NativeWebGLRenderer::WriteUniformLayout(
                                draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, &f, 1u, false);
                        }
                        else if (JSValueIsBoolean(jsc, uVal))
                        {
                            const float f = JSValueToBoolean(jsc, uVal) ? 1.0f : 0.0f;
                            NativeWebGLRenderer::WriteUniformLayout(
                                draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, &f, 1u, true);
                        }
                        else if (JSValueIsObject(jsc, uVal))
                        {
                            JSObjectRef uObj = JSValueToObject(jsc, uVal, nullptr);
                            if (JscGetBool(jsc, uObj, self->m_AtomIsMatrix4, false) ||
                                JscGetBool(jsc, uObj, self->m_AtomIsMatrix3, false))
                            {
                                const uint32_t written = JscReadFloatArray(
                                    jsc, JSObjectGetProperty(jsc, uObj, self->m_AtomElements, nullptr),
                                    self->m_AtomLength, tmpFloats, 16);
                                if (written > 0)
                                    NativeWebGLRenderer::WriteUniformLayout(
                                        draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats,
                                        written, false);
                            }
                            else if (JscGetBool(jsc, uObj, self->m_AtomIsColor, false))
                            {
                                tmpFloats[0] = JscGetFloat(jsc, uObj, self->m_AtomR);
                                tmpFloats[1] = JscGetFloat(jsc, uObj, self->m_AtomG);
                                tmpFloats[2] = JscGetFloat(jsc, uObj, self->m_AtomB);
                                NativeWebGLRenderer::WriteUniformLayout(
                                    draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 3u,
                                    false);
                            }
                            else if (JscGetBool(jsc, uObj, self->m_AtomIsVector4, false) ||
                                     JscGetBool(jsc, uObj, self->m_AtomIsQuaternion, false))
                            {
                                tmpFloats[0] = JscGetFloat(jsc, uObj, self->m_AtomX);
                                tmpFloats[1] = JscGetFloat(jsc, uObj, self->m_AtomY);
                                tmpFloats[2] = JscGetFloat(jsc, uObj, self->m_AtomZ);
                                tmpFloats[3] = JscGetFloat(jsc, uObj, self->m_AtomW);
                                NativeWebGLRenderer::WriteUniformLayout(
                                    draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 4u,
                                    false);
                            }
                            else if (JscGetBool(jsc, uObj, self->m_AtomIsVector3, false))
                            {
                                tmpFloats[0] = JscGetFloat(jsc, uObj, self->m_AtomX);
                                tmpFloats[1] = JscGetFloat(jsc, uObj, self->m_AtomY);
                                tmpFloats[2] = JscGetFloat(jsc, uObj, self->m_AtomZ);
                                NativeWebGLRenderer::WriteUniformLayout(
                                    draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 3u,
                                    false);
                            }
                            else if (JscGetBool(jsc, uObj, self->m_AtomIsVector2, false))
                            {
                                tmpFloats[0] = JscGetFloat(jsc, uObj, self->m_AtomX);
                                tmpFloats[1] = JscGetFloat(jsc, uObj, self->m_AtomY);
                                NativeWebGLRenderer::WriteUniformLayout(
                                    draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 2u,
                                    false);
                            }
                            else
                            {
                                const uint32_t written =
                                    JscReadFloatArray(jsc, uVal, self->m_AtomLength, tmpFloats, 16);
                                if (written > 0)
                                {
                                    NativeWebGLRenderer::WriteUniformLayout(
                                        draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats,
                                        written, false);
                                }
                                else
                                {
                                    JSValueRef fArr = JSObjectGetProperty(jsc, uObj, self->m_AtomFloats, nullptr);
                                    if (fArr && !JSValueIsUndefined(jsc, fArr))
                                    {
                                        const bool isBool = JscGetBool(jsc, uObj, self->m_AtomIsBool, false);
                                        const uint32_t w2 =
                                            JscReadFloatArray(jsc, fArr, self->m_AtomLength, tmpFloats, 16);
                                        if (w2 > 0)
                                            NativeWebGLRenderer::WriteUniformLayout(
                                                draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout,
                                                tmpFloats, w2, isBool);
                                    }
                                }
                            }
                        }
                    }

                    for (size_t sIdx = 0; sIdx < meta.SamplerAtoms.size(); ++sIdx)
                    {
                        JSValueRef entry = JSObjectGetProperty(jsc, uniformsObj, meta.SamplerAtoms[sIdx], nullptr);
                        if (!entry || !JSValueIsObject(jsc, entry))
                            continue;
                        JSValueRef texVal = JSObjectGetProperty(jsc, JSValueToObject(jsc, entry, nullptr),
                                                                self->m_AtomValue, nullptr);
                        if (!texVal || JSValueIsUndefined(jsc, texVal))
                            texVal = entry;
                        if (texVal && JSValueIsObject(jsc, texVal))
                        {
                            JSObjectRef texObj = JSValueToObject(jsc, texVal, nullptr);
                            int32_t tid = JscGetInt(jsc, texObj, self->m_AtomLuciaGlTexId, 0);
                            if (tid == 0)
                                tid = JscGetInt(jsc, texObj, self->m_AtomTexId, 0);
                            if (tid > 0)
                                draw.BoundSamplerTexIds[sIdx] = static_cast<uint32_t>(tid);
                        }
                    }

                    uniformCache.emplace(cacheKey,
                                         CachedUniformPayload{draw.UserUniformBytes, draw.BoundSamplerTexIds});
                }
            }
            else
            {
                draw.UserUniformBytes.assign(meta.UserUboSize, 0u);
                draw.BoundSamplerTexIds.assign(meta.SamplerAtoms.size(), 0u);
            }
            pass.Draws.push_back(std::move(draw));
        }
    }
#else
    JSValueConst passObj = argv[0];
    WebGLRecordedPass pass;
    pass.RenderTargetId = static_cast<uint32_t>(GetIntAtom(ctx, passObj, self->m_AtomRtId, 0));
    pass.ViewportWidth = static_cast<uint32_t>(GetIntAtom(ctx, passObj, self->m_AtomWidth, 1));
    pass.ViewportHeight = static_cast<uint32_t>(GetIntAtom(ctx, passObj, self->m_AtomHeight, 1));
    pass.ClearColor = GetBoolAtom(ctx, passObj, self->m_AtomClearColor, true);
    pass.ClearDepth = GetBoolAtom(ctx, passObj, self->m_AtomClearDepth, true);

    auto readFloatArray = [&](JSValueConst arr, float* dst, uint32_t maxN) {
        return ReadFloatArrayFast(ctx, arr, self->m_AtomLength, dst, maxN);
    };

    JSValue cc = JS_GetProperty(ctx, passObj, self->m_AtomClearRgba);
    readFloatArray(cc, pass.ClearRgba, 4);
    JS_FreeValue(ctx, cc);

    float passViewMat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float passProjMat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float passCamPos[4] = {0, 0, 0, 1};
    JSValue passViewVal = JS_GetProperty(ctx, passObj, self->m_AtomViewMatrix);
    const bool hasPassView = (readFloatArray(passViewVal, passViewMat, 16) == 16u);
    JS_FreeValue(ctx, passViewVal);
    if (hasPassView)
    {
        JSValue passProjVal = JS_GetProperty(ctx, passObj, self->m_AtomProjectionMatrix);
        readFloatArray(passProjVal, passProjMat, 16);
        JS_FreeValue(ctx, passProjVal);
        JSValue passCamVal = JS_GetProperty(ctx, passObj, self->m_AtomCameraPosition);
        readFloatArray(passCamVal, passCamPos, 4);
        JS_FreeValue(ctx, passCamVal);
    }

    JSValue drawsArr = JS_GetProperty(ctx, passObj, self->m_AtomDraws);
    if (JS_IsArrayCtx(ctx, drawsArr))
    {
        JSValue lv = JS_GetProperty(ctx, drawsArr, self->m_AtomLength);
        uint32_t len = 0;
        JS_ToUint32(ctx, &len, lv);
        JS_FreeValue(ctx, lv);
        pass.Draws.reserve(len);
        drawCountLog = len;

        for (uint32_t i = 0; i < len; ++i)
        {
            JSValue dObj = JS_GetPropertyUint32(ctx, drawsArr, i);
            WebGLRecordedDraw draw{};
            draw.ProgramId = static_cast<uint32_t>(GetIntAtom(ctx, dObj, self->m_AtomProgramId, 0));
            draw.GeometryId = static_cast<uint32_t>(GetIntAtom(ctx, dObj, self->m_AtomGeometryId, 0));
            draw.DrawCount = static_cast<uint32_t>(GetIntAtom(ctx, dObj, self->m_AtomDrawCount, 0));
            draw.FirstVertex = static_cast<uint32_t>(std::max(0, GetIntAtom(ctx, dObj, self->m_AtomFirstVertex, 0)));
            draw.InstanceCount = static_cast<uint32_t>(GetIntAtom(ctx, dObj, self->m_AtomInstanceCount, 1));
            if (!ReadInstanceMatrices(ctx, dObj, self->m_AtomInstanceMatrices, draw))
            {
                JS_FreeValue(ctx, dObj);
                continue;
            }
            draw.Indexed = GetBoolAtom(ctx, dObj, self->m_AtomIndexed, false);
            draw.IsPoints = GetBoolAtom(ctx, dObj, self->m_AtomIsPoints, false);
            draw.Side = static_cast<WebGLCullSide>(std::clamp(GetIntAtom(ctx, dObj, self->m_AtomSide, 0), 0, 2));
            draw.DepthTest = GetBoolAtom(ctx, dObj, self->m_AtomDepthTest, true);
            draw.DepthWrite = GetBoolAtom(ctx, dObj, self->m_AtomDepthWrite, true);
            draw.Blending = static_cast<WebGLBlendMode>(std::clamp(GetIntAtom(ctx, dObj, self->m_AtomBlending, 0), 0, 2));

            auto readMat = [&](JSAtom propAtom, float* dst, uint32_t n) {
                JSValue mv = JS_GetProperty(ctx, dObj, propAtom);
                readFloatArray(mv, dst, n);
                JS_FreeValue(ctx, mv);
            };
            readMat(self->m_AtomModelMatrix, draw.Builtins.ModelMatrix, 16);
            if (hasPassView)
            {
                std::memcpy(draw.Builtins.ViewMatrix, passViewMat, sizeof(passViewMat));
                std::memcpy(draw.Builtins.ProjectionMatrix, passProjMat, sizeof(passProjMat));
                std::memcpy(draw.Builtins.CameraPosition, passCamPos, sizeof(passCamPos));
                MultiplyMat4ColMajor(draw.Builtins.ViewMatrix, draw.Builtins.ModelMatrix,
                                     draw.Builtins.ModelViewMatrix);
                InvertNormalMat4ColMajor(draw.Builtins.ModelViewMatrix, draw.Builtins.NormalMatrix);
            }
            else
            {
                readMat(self->m_AtomModelViewMatrix, draw.Builtins.ModelViewMatrix, 16);
                readMat(self->m_AtomProjectionMatrix, draw.Builtins.ProjectionMatrix, 16);
                readMat(self->m_AtomViewMatrix, draw.Builtins.ViewMatrix, 16);
                readMat(self->m_AtomNormalMatrix, draw.Builtins.NormalMatrix, 16);
                readMat(self->m_AtomCameraPosition, draw.Builtins.CameraPosition, 4);
            }

            const CachedProgramBridgeMeta& meta = self->GetOrCreateProgramMeta(draw.ProgramId);
            draw.UserUniformBytes.assign(meta.UserUboSize, 0u);
            draw.BoundSamplerTexIds.assign(meta.SamplerAtoms.size(), 0u);

            JSValue uniformsObj = JS_GetProperty(ctx, dObj, self->m_AtomUniforms);
            if (JS_IsObject(uniformsObj))
            {
                float tmpFloats[16]{};
                for (const CachedUniformAtom& u : meta.Uniforms)
                {
                    ++uniformIters;
                    JSValue entry = JS_GetProperty(ctx, uniformsObj, u.Atom);
                    if (JS_IsUndefined(entry) || JS_IsNull(entry))
                    {
                        JS_FreeValue(ctx, entry);
                        continue;
                    }

                    JSValue uVal = JS_UNDEFINED;
                    if (JS_IsObject(entry))
                    {
                        JSValue vProp = JS_GetProperty(ctx, entry, self->m_AtomValue);
                        if (!JS_IsUndefined(vProp))
                        {
                            uVal = vProp;
                        }
                        else
                        {
                            JS_FreeValue(ctx, vProp);
                            uVal = JS_DupValue(ctx, entry);
                        }
                    }
                    else
                    {
                        uVal = JS_DupValue(ctx, entry);
                    }
                    JS_FreeValue(ctx, entry);

                    if (JS_IsNumber(uVal))
                    {
                        double d = 0.0;
                        JS_ToFloat64(ctx, &d, uVal);
                        const float f = static_cast<float>(d);
                        NativeWebGLRenderer::WriteUniformLayout(
                            draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, &f, 1u, false);
                    }
                    else if (JS_IsBool(uVal))
                    {
                        const float f = JS_ToBool(ctx, uVal) ? 1.0f : 0.0f;
                        NativeWebGLRenderer::WriteUniformLayout(
                            draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, &f, 1u, true);
                    }
                    else if (JS_IsObject(uVal))
                    {
                        if (GetBoolAtom(ctx, uVal, self->m_AtomIsMatrix4, false) ||
                            GetBoolAtom(ctx, uVal, self->m_AtomIsMatrix3, false))
                        {
                            JSValue elems = JS_GetProperty(ctx, uVal, self->m_AtomElements);
                            const uint32_t written = readFloatArray(elems, tmpFloats, 16);
                            if (written > 0)
                                NativeWebGLRenderer::WriteUniformLayout(
                                    draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats,
                                    written, false);
                            JS_FreeValue(ctx, elems);
                        }
                        else if (GetBoolAtom(ctx, uVal, self->m_AtomIsColor, false))
                        {
                            tmpFloats[0] = GetFloatAtom(ctx, uVal, self->m_AtomR);
                            tmpFloats[1] = GetFloatAtom(ctx, uVal, self->m_AtomG);
                            tmpFloats[2] = GetFloatAtom(ctx, uVal, self->m_AtomB);
                            NativeWebGLRenderer::WriteUniformLayout(
                                draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 3u,
                                false);
                        }
                        else if (GetBoolAtom(ctx, uVal, self->m_AtomIsVector4, false) ||
                                 GetBoolAtom(ctx, uVal, self->m_AtomIsQuaternion, false))
                        {
                            tmpFloats[0] = GetFloatAtom(ctx, uVal, self->m_AtomX);
                            tmpFloats[1] = GetFloatAtom(ctx, uVal, self->m_AtomY);
                            tmpFloats[2] = GetFloatAtom(ctx, uVal, self->m_AtomZ);
                            tmpFloats[3] = GetFloatAtom(ctx, uVal, self->m_AtomW);
                            NativeWebGLRenderer::WriteUniformLayout(
                                draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 4u,
                                false);
                        }
                        else if (GetBoolAtom(ctx, uVal, self->m_AtomIsVector3, false))
                        {
                            tmpFloats[0] = GetFloatAtom(ctx, uVal, self->m_AtomX);
                            tmpFloats[1] = GetFloatAtom(ctx, uVal, self->m_AtomY);
                            tmpFloats[2] = GetFloatAtom(ctx, uVal, self->m_AtomZ);
                            NativeWebGLRenderer::WriteUniformLayout(
                                draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 3u,
                                false);
                        }
                        else if (GetBoolAtom(ctx, uVal, self->m_AtomIsVector2, false))
                        {
                            tmpFloats[0] = GetFloatAtom(ctx, uVal, self->m_AtomX);
                            tmpFloats[1] = GetFloatAtom(ctx, uVal, self->m_AtomY);
                            NativeWebGLRenderer::WriteUniformLayout(
                                draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats, 2u,
                                false);
                        }
                        else
                        {
                            const uint32_t written = readFloatArray(uVal, tmpFloats, 16);
                            if (written > 0)
                            {
                                NativeWebGLRenderer::WriteUniformLayout(
                                    draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout, tmpFloats,
                                    written, false);
                            }
                            else
                            {
                                JSValue fArr = JS_GetProperty(ctx, uVal, self->m_AtomFloats);
                                if (!JS_IsUndefined(fArr))
                                {
                                    const bool isBool = GetBoolAtom(ctx, uVal, self->m_AtomIsBool, false);
                                    const uint32_t w2 = readFloatArray(fArr, tmpFloats, 16);
                                    if (w2 > 0)
                                        NativeWebGLRenderer::WriteUniformLayout(
                                            draw.UserUniformBytes.data(), draw.UserUniformBytes.size(), u.Layout,
                                            tmpFloats, w2, isBool);
                                }
                                JS_FreeValue(ctx, fArr);
                            }
                        }
                    }
                    JS_FreeValue(ctx, uVal);
                }

                for (size_t sIdx = 0; sIdx < meta.SamplerAtoms.size(); ++sIdx)
                {
                    JSValue entry = JS_GetProperty(ctx, uniformsObj, meta.SamplerAtoms[sIdx]);
                    if (!JS_IsObject(entry))
                    {
                        JS_FreeValue(ctx, entry);
                        continue;
                    }
                    JSValue texObj = JS_GetProperty(ctx, entry, self->m_AtomValue);
                    if (JS_IsUndefined(texObj))
                    {
                        JS_FreeValue(ctx, texObj);
                        texObj = JS_DupValue(ctx, entry);
                    }
                    JS_FreeValue(ctx, entry);
                    if (JS_IsObject(texObj))
                    {
                        int32_t tid = GetIntAtom(ctx, texObj, self->m_AtomLuciaGlTexId, 0);
                        if (tid == 0)
                            tid = GetIntAtom(ctx, texObj, self->m_AtomTexId, 0);
                        if (tid > 0)
                            draw.BoundSamplerTexIds[sIdx] = static_cast<uint32_t>(tid);
                    }
                    JS_FreeValue(ctx, texObj);
                }
            }
            JS_FreeValue(ctx, uniformsObj);
            JS_FreeValue(ctx, dObj);
            pass.Draws.push_back(std::move(draw));
        }
    }
    JS_FreeValue(ctx, drawsArr);
#endif

    self->m_Renderer->EnqueuePass(std::move(pass));
    static uint64_t s_CppPasses = 0;
    static double s_EmaCppMs = 0.0;
    const double cppMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tCpp0).count();
    s_EmaCppMs = (s_CppPasses == 0) ? cppMs : (s_EmaCppMs * 0.85 + cppMs * 0.15);
    ++s_CppPasses;
    if (s_CppPasses == 30 || (s_CppPasses % 120u) == 0u)
    {
        Logger::Log::Info("[ThreeJsSubmitPerf] passes={} draws={} uniforms={} cacheHits={} submitCppMs={:.2f}",
                          s_CppPasses, drawCountLog, uniformIters, cacheHits, s_EmaCppMs);
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsPullMirrorEdits(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/,
                                             JSValueConst* /*argv*/)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_SceneMirror)
        return JS_UNDEFINED;

    std::vector<UserNodeOverride> overrides;
    bool resetJsOverrides = false;
    self->m_SceneMirror->PullUserEdits(overrides, resetJsOverrides);
    if (overrides.empty() && !resetJsOverrides)
        return JS_UNDEFINED;

    nlohmann::json arr = nlohmann::json::array();
    if (resetJsOverrides)
        arr.push_back(nlohmann::json{{"reset", true}});
    for (const UserNodeOverride& ov : overrides)
    {
        nlohmann::json item;
        item["id"] = ov.MirrorId;
        if (ov.Deleted)
            item["deleted"] = true;
        if (ov.HasVisibilityOverride)
        {
            item["hasVis"] = true;
            item["vis"] = ov.Visible;
        }
        if (ov.HasTransformDelta)
        {
            item["hasTf"] = true;
            item["dp"] = {ov.DeltaPos[0], ov.DeltaPos[1], ov.DeltaPos[2]};
            item["dq"] = {ov.DeltaQuat[0], ov.DeltaQuat[1], ov.DeltaQuat[2], ov.DeltaQuat[3]};
            item["sm"] = {ov.ScaleMult[0], ov.ScaleMult[1], ov.ScaleMult[2]};
        }
        arr.push_back(std::move(item));
    }
    const std::string dumped = arr.dump();
    return JS_NewString(ctx, dumped.c_str());
}

JSValue NativeWebGLBridge::JsMirrorGeometryGeneration(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_SceneMirror)
        return JS_UNDEFINED;
    self->m_SceneMirror->RefreshRenderer();
    return JS_NewFloat64(ctx, static_cast<double>(self->m_SceneMirror->GeometryGeneration()));
}

JSValue NativeWebGLBridge::JsMirrorEnabled(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    const NativeWebGLBridge* self = FromContext(ctx);
    return JS_NewBool(ctx, self && self->m_SceneMirror != nullptr);
}

JSValue NativeWebGLBridge::JsUsesNativePresentation(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    const NativeWebGLBridge* self = FromContext(ctx);
    return JS_NewBool(ctx, self && self->m_SceneMirror && self->m_SceneMirror->UsesNativePresentation());
}

JSValue NativeWebGLBridge::JsReadAuthoredPose(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_SceneMirror || argc < 1 || !JS_IsStringCtx(ctx, argv[0]))
        return JS_NULL;
    size_t length = 0;
    const char* text = JS_ToCStringLen(ctx, &length, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    const auto pose = self->m_SceneMirror->ReadAuthoredPose(std::string_view(text, length), argc < 2 || JS_ToBool(ctx, argv[1]));
    JS_FreeCString(ctx, text);
    if (!pose)
        return JS_NULL;
    JSValue result = JS_NewArray(ctx);
    for (uint32_t i = 0; i < pose->size(); ++i)
        JS_SetPropertyUint32(ctx, result, i, JS_NewFloat64(ctx, (*pose)[i]));
    return result;
}

JSValue NativeWebGLBridge::JsSyncSceneMirror(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_SceneMirror || argc < 2 || !JS_IsArrayCtx(ctx, argv[1]))
        return JS_UNDEFINED;

    JSValueConst names = argv[1];
    JSValue length = JS_GetProperty(ctx, names, self->m_AtomLength);
    uint32_t count = 0;
    JS_ToUint32(ctx, &count, length);
    JS_FreeValue(ctx, length);

    constexpr size_t rowBytes = sizeof(double) * kMirrorRowWidth;
    size_t byteLength = 0;
    const uint8_t* bytes = JS_GetArrayBuffer(ctx, &byteLength, argv[0]);
    if (count > 0 && (!bytes || count > byteLength / rowBytes))
        return JS_UNDEFINED;

    const auto readOrder = [](double value) -> int32_t {
        return value >= INT32_MIN && value <= INT32_MAX ? static_cast<int32_t>(value) : 0;
    };
    const auto readId = [&readOrder](double value) -> uint32_t {
        return static_cast<uint32_t>(std::max(0, readOrder(value)));
    };

    // JavaScriptCore exposes a temporary pointer. Finish reading the buffer
    // before calling back into the runtime to convert the names.
    std::vector<MirrorNodeDesc> descs(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        std::array<double, kMirrorRowWidth> row;
        std::memcpy(row.data(), bytes + static_cast<size_t>(i) * rowBytes, rowBytes);
        const double* field = row.data();
        MirrorNodeDesc& desc = descs[i];
        desc.MirrorId = readId(*field++);
        desc.ParentMirrorId = readId(*field++);
        desc.SiblingOrder = readOrder(*field++);
        desc.OutlineGeoId = readId(*field++);
        desc.Visible = *field++ != 0;
        desc.PoseBound = *field++ != 0;
        const double drawable = *field++;
        desc.IsDrawable = drawable != 0;
        desc.IsInstancedMesh = drawable == 2;
        desc.InstanceArrayIndex = i;
        for (float& value : desc.LocalMatrix)
            value = static_cast<float>(*field++);
        for (float& value : desc.WorldMatrix)
            value = static_cast<float>(*field++);

        desc.HasBounds = *field++ != 0;
        if (desc.HasBounds)
        {
            for (float& value : desc.BoundsMin)
                value = static_cast<float>(*field++);
            for (float& value : desc.BoundsMax)
                value = static_cast<float>(*field++);
        }
        else
        {
            field += 6;
        }

        desc.IsCamera = *field++ != 0;
        if (desc.IsCamera)
        {
            desc.CameraPerspective = *field++ != 0;
            desc.CameraFovY = static_cast<float>(*field++);
            desc.CameraNear = static_cast<float>(*field++);
            desc.CameraFar = static_cast<float>(*field++);
            desc.CameraOrthoSize = static_cast<float>(*field++);
        }
        else
        {
            field += 5;
        }

        desc.HasMaterial = *field++ != 0;
        if (desc.HasMaterial)
        {
            desc.SupportsSharedScene = *field++ != 0;
            desc.MeshCastsShadows = *field++ != 0;
            desc.MeshReceivesShadows = *field++ != 0;
            for (float& value : desc.BaseColor)
                value = static_cast<float>(*field++);
            desc.Roughness = static_cast<float>(*field++);
            desc.Metallic = static_cast<float>(*field++);
            for (float& value : desc.Emissive)
                value = static_cast<float>(*field++);
            desc.EmissiveIntensity = static_cast<float>(*field++);
            desc.DoubleSided = *field++ != 0;
        }
        else
        {
            field += 14;
        }

        const double lightKind = *field++;
        if (lightKind >= 1 && lightKind <= 4)
        {
            desc.LightKind = static_cast<uint8_t>(lightKind);
            for (float& value : desc.LightColor)
                value = static_cast<float>(*field++);
            desc.LightIntensity = static_cast<float>(*field++);
            desc.LightRange = static_cast<float>(*field++);
            desc.LightInnerAngle = static_cast<float>(*field++);
            desc.LightOuterAngle = static_cast<float>(*field++);
            desc.LightCastShadow = *field++ != 0;
        }
    }

    for (uint32_t i = 0; i < count; ++i)
    {
        if (descs[i].MirrorId == 0)
            continue;
        JSValue name = JS_GetPropertyUint32(ctx, names, i);
        if (const char* text = JS_ToCString(ctx, name))
        {
            descs[i].Name = text;
            JS_FreeCString(ctx, text);
        }
        JS_FreeValue(ctx, name);
    }
    struct InstanceViews
    {
        JSValue Matrices = JS_UNDEFINED;
        JSValue Colors = JS_UNDEFINED;
    };
    std::vector<InstanceViews> instanceViews;
    if (argc >= 3 && self->m_SceneMirror->IsSharedSceneActive() && JS_IsArrayCtx(ctx, argv[2]))
    {
        const bool hasColors = argc >= 4 && JS_IsArrayCtx(ctx, argv[3]);
        for (MirrorNodeDesc& desc : descs)
        {
            if (desc.MirrorId == 0 || !desc.IsInstancedMesh || !desc.SupportsSharedScene || !desc.HasBounds)
                continue;
            const uint32_t row = desc.InstanceArrayIndex;
            InstanceViews views;
            views.Matrices = JS_GetPropertyUint32(ctx, argv[2], row);
            if (hasColors)
                views.Colors = JS_GetPropertyUint32(ctx, argv[3], row);
            desc.InstanceArrayIndex = static_cast<uint32_t>(instanceViews.size());
            instanceViews.push_back(views);
        }
    }

    // Reading array properties can run a getter. Collect them before the ECS sync holds node references.
    std::erase_if(descs, [](const MirrorNodeDesc& desc) { return desc.MirrorId == 0; });
    self->m_SceneMirror->SyncFromScene(descs, [ctx, &instanceViews](uint32_t row,
                                                               ThreeJsSceneMirror::InstanceBatch& instances,
                                                               const Mathematics::BoundingBox& bounds) {
        const InstanceViews views = row < instanceViews.size() ? instanceViews[row] : InstanceViews{};
        ReadFloat32View(ctx, views.Matrices, [&instances, &bounds](std::span<const uint8_t> bytes) {
            instances.Update(bytes, bounds);
        });
        ReadFloat32View(ctx, views.Colors, [&instances](std::span<const uint8_t> bytes) {
            instances.UpdateColors(bytes);
        });
    });
    for (const InstanceViews& views : instanceViews)
    {
        JS_FreeValue(ctx, views.Matrices);
        JS_FreeValue(ctx, views.Colors);
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsRegisterMirrorGeometry(JSContext* ctx, JSValueConst /*thisVal*/, int argc,
                                                    JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_SceneMirror || argc < 2)
        return JS_UNDEFINED;

    uint32_t geoId = 0;
    JS_ToUint32(ctx, &geoId, argv[0]);
    if (geoId == 0)
        return JS_UNDEFINED;

    size_t posOff = 0, posByteLen = 0, posElemSize = 0;
    JSValue posAb = JS_GetTypedArrayBuffer(ctx, argv[1], &posOff, &posByteLen, &posElemSize);
    if (JS_IsException(posAb))
    {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_UNDEFINED;
    }
    size_t posAbLen = 0;
    const uint8_t* posBase = JS_GetArrayBuffer(ctx, &posAbLen, posAb);
    if (!posBase || posElemSize != 4 || posOff + posByteLen > posAbLen || posByteLen < 36)
    {
        JS_FreeValue(ctx, posAb);
        return JS_UNDEFINED;
    }
    const uint32_t vertexCount = static_cast<uint32_t>(posByteLen / 12u);
    const float* positions = reinterpret_cast<const float*>(posBase + posOff);

    std::vector<uint32_t> widenedIndices;
    const uint32_t* indicesPtr = nullptr;
    uint32_t indexCount = 0;
    JSValue idxAb = JS_UNDEFINED;
    if (argc >= 3 && !JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2]))
    {
        size_t idxOff = 0, idxByteLen = 0, idxElemSize = 0;
        idxAb = JS_GetTypedArrayBuffer(ctx, argv[2], &idxOff, &idxByteLen, &idxElemSize);
        if (JS_IsException(idxAb))
        {
            JS_FreeValue(ctx, JS_GetException(ctx));
            idxAb = JS_UNDEFINED;
        }
        else
        {
            size_t idxAbLen = 0;
            const uint8_t* idxBase = JS_GetArrayBuffer(ctx, &idxAbLen, idxAb);
            if (idxBase && idxOff + idxByteLen <= idxAbLen)
            {
                if (idxElemSize == 4)
                {
                    indexCount = static_cast<uint32_t>(idxByteLen / 4u);
                    indicesPtr = reinterpret_cast<const uint32_t*>(idxBase + idxOff);
                }
                else if (idxElemSize == 2)
                {
                    indexCount = static_cast<uint32_t>(idxByteLen / 2u);
                    widenedIndices.resize(indexCount);
                    const auto* src16 = reinterpret_cast<const uint16_t*>(idxBase + idxOff);
                    for (uint32_t i = 0; i < indexCount; ++i)
                        widenedIndices[i] = static_cast<uint32_t>(src16[i]);
                    indicesPtr = widenedIndices.data();
                }
            }
        }
    }

    const float* normalsPtr = nullptr;
    JSValue normAb = JS_UNDEFINED;
    if (argc >= 4 && !JS_IsNull(argv[3]) && !JS_IsUndefined(argv[3]))
    {
        size_t nOff = 0, nByteLen = 0, nElemSize = 0;
        normAb = JS_GetTypedArrayBuffer(ctx, argv[3], &nOff, &nByteLen, &nElemSize);
        if (JS_IsException(normAb))
        {
            JS_FreeValue(ctx, JS_GetException(ctx));
            normAb = JS_UNDEFINED;
        }
        else
        {
            size_t nAbLen = 0;
            const uint8_t* nBase = JS_GetArrayBuffer(ctx, &nAbLen, normAb);
            if (nBase && nElemSize == 4 && nOff + nByteLen <= nAbLen && nByteLen >= static_cast<size_t>(vertexCount) * 12u)
                normalsPtr = reinterpret_cast<const float*>(nBase + nOff);
        }
    }

    const float* uvsPtr = nullptr;
    JSValue uvAb = JS_UNDEFINED;
    if (argc >= 5 && !JS_IsNull(argv[4]) && !JS_IsUndefined(argv[4]))
    {
        size_t uOff = 0, uByteLen = 0, uElemSize = 0;
        uvAb = JS_GetTypedArrayBuffer(ctx, argv[4], &uOff, &uByteLen, &uElemSize);
        if (JS_IsException(uvAb))
        {
            JS_FreeValue(ctx, JS_GetException(ctx));
            uvAb = JS_UNDEFINED;
        }
        else
        {
            size_t uAbLen = 0;
            const uint8_t* uBase = JS_GetArrayBuffer(ctx, &uAbLen, uvAb);
            if (uBase && uElemSize == 4 && uOff + uByteLen <= uAbLen && uByteLen >= static_cast<size_t>(vertexCount) * 8u)
                uvsPtr = reinterpret_cast<const float*>(uBase + uOff);
        }
    }

    self->m_SceneMirror->RegisterOutlineGeometry(geoId, positions, vertexCount, indicesPtr, indexCount, normalsPtr,
                                                 uvsPtr);
    if (!JS_IsUndefined(uvAb))
        JS_FreeValue(ctx, uvAb);
    if (!JS_IsUndefined(normAb))
        JS_FreeValue(ctx, normAb);
    if (!JS_IsUndefined(idxAb))
        JS_FreeValue(ctx, idxAb);
    JS_FreeValue(ctx, posAb);
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsReportAppCamera(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || argc < 3)
        return JS_UNDEFINED;
    float pos[3]{}, fwd[3]{};
    if (ReadFloatArrayFast(ctx, argv[0], self->m_AtomLength, pos, 3) == 3u &&
        ReadFloatArrayFast(ctx, argv[1], self->m_AtomLength, fwd, 3) == 3u)
    {
        std::memcpy(self->m_InitialAppCamera.Position, pos, sizeof(pos));
        std::memcpy(self->m_InitialAppCamera.Forward, fwd, sizeof(fwd));
        double fov = 45.0;
        JS_ToFloat64(ctx, &fov, argv[2]);
        self->m_InitialAppCamera.FovYDeg = static_cast<float>(fov);
        if (argc >= 5)
        {
            double nearClip = 0.11, farClip = 1900.0;
            JS_ToFloat64(ctx, &nearClip, argv[3]);
            JS_ToFloat64(ctx, &farClip, argv[4]);
            if (nearClip > 0.0)
                self->m_InitialAppCamera.NearClip = static_cast<float>(nearClip);
            if (farClip > nearClip)
                self->m_InitialAppCamera.FarClip = static_cast<float>(farClip);
        }
        self->m_InitialAppCamera.Valid = true;
    }
    return JS_UNDEFINED;
}

JSValue NativeWebGLBridge::JsFillEditCamera(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_EditCamera.Enabled || argc < 3)
        return JS_NewBool(ctx, false);

    auto writeFloats = [&](JSValueConst dstVal, const float* src, uint32_t count) {
        size_t byteOffset = 0, byteLen = 0, elemSize = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, dstVal, &byteOffset, &byteLen, &elemSize);
        if (JS_IsException(ab))
        {
            JS_FreeValue(ctx, JS_GetException(ctx));
            return false;
        }
        size_t abLen = 0;
        uint8_t* base = JS_GetArrayBuffer(ctx, &abLen, ab);
        const size_t need = static_cast<size_t>(count) * sizeof(float);
        bool ok = false;
        if (base && byteOffset + need <= abLen && byteLen >= need)
        {
            std::memcpy(base + byteOffset, src, need);
            ok = true;
        }
        JS_FreeValue(ctx, ab);
        return ok;
    };

    const bool ok = writeFloats(argv[0], self->m_EditCamera.ViewMatrix, 16) &&
                    writeFloats(argv[1], self->m_EditCamera.ProjectionMatrix, 16) &&
                    writeFloats(argv[2], self->m_EditCamera.CameraPosition, 4);
    return JS_NewBool(ctx, ok);
}

JSValue NativeWebGLBridge::JsSetPathTracing(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer)
        return JS_FALSE;

    WebGLPathTracingSettings s = self->m_Renderer->PathTracingSettings();
    if (argc >= 1 && JS_IsBool(argv[0]))
    {
        s.Enabled = JS_ToBool(ctx, argv[0]) > 0;
    }
    else if (argc >= 1 && JS_IsObject(argv[0]))
    {
        JSValueConst obj = argv[0];
        auto getBool = [&](const char* k, bool cur) {
            JSValue v = JS_GetPropertyStr(ctx, obj, k);
            const bool res = (!JS_IsUndefined(v) && !JS_IsNull(v)) ? (JS_ToBool(ctx, v) > 0) : cur;
            JS_FreeValue(ctx, v);
            return res;
        };
        auto getU32 = [&](const char* k, uint32_t cur) {
            JSValue v = JS_GetPropertyStr(ctx, obj, k);
            uint32_t res = cur;
            if (JS_IsNumber(v))
                JS_ToUint32(ctx, &res, v);
            JS_FreeValue(ctx, v);
            return res;
        };
        auto getF32 = [&](const char* k, float cur) {
            JSValue v = JS_GetPropertyStr(ctx, obj, k);
            float res = cur;
            if (JS_IsNumber(v))
            {
                double d = cur;
                JS_ToFloat64(ctx, &d, v);
                res = static_cast<float>(d);
            }
            JS_FreeValue(ctx, v);
            return res;
        };
        s.Enabled = getBool("enabled", s.Enabled);
        s.MaxBounces = std::clamp(getU32("maxBounces", s.MaxBounces), 1u, 12u);
        s.SamplesPerPixel = std::clamp(getU32("samplesPerPixel", s.SamplesPerPixel), 1u, 16u);
        s.Accumulate = getBool("accumulate", s.Accumulate);
        s.Exposure = std::max(0.05f, getF32("exposure", s.Exposure));
        s.SkyIntensity = std::max(0.05f, getF32("skyIntensity", s.SkyIntensity));
        s.Denoise = getBool("denoise", s.Denoise);
        s.DenoiseStrength = std::clamp(getF32("denoiseStrength", s.DenoiseStrength), 0.0f, 2.0f);
        s.DenoiseIterations = std::clamp(getU32("denoiseIterations", s.DenoiseIterations), 1u, 5u);
        s.RadianceClamp = std::clamp(getF32("radianceClamp", s.RadianceClamp), 1.0f, 256.0f);
        s.SkyMode = std::min(getU32("skyMode", s.SkyMode), 2u);
        s.Aperture = std::clamp(getF32("aperture", s.Aperture), 0.0f, 2.0f);
        s.FocusDistance = std::clamp(getF32("focusDistance", s.FocusDistance), 0.05f, 10000.0f);
        s.DiagnosticMode = std::min(getU32("diagnosticMode", s.DiagnosticMode), 3u);
        {
            JSValue diagVal = JS_GetPropertyStr(ctx, obj, "diagnostics");
            if (JS_IsStringCtx(ctx, diagVal))
            {
                const char* diagStr = JS_ToCString(ctx, diagVal);
                if (diagStr)
                {
                    if (std::strcmp(diagStr, "off") == 0 || std::strcmp(diagStr, "none") == 0)
                        s.DiagnosticMode = 0u;
                    else if (std::strcmp(diagStr, "coverage") == 0)
                        s.DiagnosticMode = 1u;
                    else if (std::strcmp(diagStr, "normals") == 0)
                        s.DiagnosticMode = 2u;
                    else if (std::strcmp(diagStr, "albedo") == 0)
                        s.DiagnosticMode = 3u;
                    JS_FreeCString(ctx, diagStr);
                }
            }
            else if (JS_IsNumber(diagVal))
            {
                uint32_t diagNum = s.DiagnosticMode;
                JS_ToUint32(ctx, &diagNum, diagVal);
                s.DiagnosticMode = std::min(diagNum, 3u);
            }
            JS_FreeValue(ctx, diagVal);
        }
        JSValue sunArr = JS_GetPropertyStr(ctx, obj, "sunDir");
        if (!JS_IsUndefined(sunArr) && !JS_IsNull(sunArr))
            ReadFloatArrayFast(ctx, sunArr, self->m_AtomLength, s.SunDir, 3u);
        JS_FreeValue(ctx, sunArr);
    }

    self->m_Renderer->SetPathTracingSettings(s);
    return JS_NewBool(ctx, self->m_Renderer->IsPathTracingSupported());
}

JSValue NativeWebGLBridge::JsGetPathTracingStats(JSContext* ctx, JSValueConst /*thisVal*/, int, JSValueConst*)
{
    NativeWebGLBridge* self = FromContext(ctx);
    JSValue out = JS_NewObject(ctx);
    const bool supported = self && self->m_Renderer && self->m_Renderer->IsPathTracingSupported();
    const WebGLPathTracingSettings s =
        (self && self->m_Renderer) ? self->m_Renderer->PathTracingSettings() : WebGLPathTracingSettings{};
    const uint32_t samples =
        (self && self->m_Renderer) ? self->m_Renderer->PathTracingAccumulatedSamples() : 0u;
    JS_SetPropertyStr(ctx, out, "supported", JS_NewBool(ctx, supported));
    JS_SetPropertyStr(ctx, out, "hardwareRayQuery", JS_NewBool(ctx, supported));
    JS_SetPropertyStr(ctx, out, "enabled", JS_NewBool(ctx, s.Enabled));
    JS_SetPropertyStr(ctx, out, "accumulate", JS_NewBool(ctx, s.Accumulate));
    JS_SetPropertyStr(ctx, out, "samples", JS_NewUint32(ctx, samples));
    JS_SetPropertyStr(ctx, out, "maxBounces", JS_NewUint32(ctx, s.MaxBounces));
    JS_SetPropertyStr(ctx, out, "samplesPerPixel", JS_NewUint32(ctx, s.SamplesPerPixel));
    JS_SetPropertyStr(ctx, out, "denoise", JS_NewBool(ctx, s.Denoise));
    JS_SetPropertyStr(ctx, out, "denoiseStrength", JS_NewFloat64(ctx, s.DenoiseStrength));
    JS_SetPropertyStr(ctx, out, "denoiseIterations", JS_NewUint32(ctx, s.DenoiseIterations));
    JS_SetPropertyStr(ctx, out, "radianceClamp", JS_NewFloat64(ctx, s.RadianceClamp));
    JS_SetPropertyStr(ctx, out, "skyMode", JS_NewUint32(ctx, s.SkyMode));
    const NativePathTracerStats ptStats =
        (self && self->m_Renderer) ? self->m_Renderer->GetPathTracingStats() : NativePathTracerStats{};
    const char* diagName = "off";
    switch (s.DiagnosticMode)
    {
    case 1u: diagName = "coverage"; break;
    case 2u: diagName = "normals"; break;
    case 3u: diagName = "albedo"; break;
    default: break;
    }
    JS_SetPropertyStr(ctx, out, "aperture", JS_NewFloat64(ctx, s.Aperture));
    JS_SetPropertyStr(ctx, out, "focusDistance", JS_NewFloat64(ctx, s.FocusDistance));
    JS_SetPropertyStr(ctx, out, "diagnosticMode", JS_NewUint32(ctx, s.DiagnosticMode));
    JS_SetPropertyStr(ctx, out, "diagnostics", JS_NewString(ctx, diagName));
    JS_SetPropertyStr(ctx, out, "geometryCount", JS_NewUint32(ctx, ptStats.GeometryCount));
    JS_SetPropertyStr(ctx, out, "compactedBlasCount",
                      JS_NewInt64(ctx, static_cast<int64_t>(ptStats.CompactedBlasCount)));
    JS_SetPropertyStr(ctx, out, "inPlaceRefitCount",
                      JS_NewInt64(ctx, static_cast<int64_t>(ptStats.InPlaceRefitCount)));
    JS_SetPropertyStr(ctx, out, "incrementalVertexUploadCount",
                      JS_NewInt64(ctx, static_cast<int64_t>(ptStats.IncrementalVertexUploadCount)));
    JS_SetPropertyStr(ctx, out, "activeReconstruction", JS_NewString(ctx, s.Denoise ? "builtin" : "off"));
    return out;
}

JSValue NativeWebGLBridge::JsSubmitPathTraceFrame(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    NativeWebGLBridge* self = FromContext(ctx);
    if (!self || !self->m_Renderer || argc < 1 || !JS_IsObject(argv[0]))
        return JS_UNDEFINED;

    JSValueConst obj = argv[0];
    PathTraceFrameDesc frame{};
    frame.Width = static_cast<uint32_t>(std::max<int32_t>(1, GetIntAtom(ctx, obj, self->m_AtomWidth, 1)));
    frame.Height = static_cast<uint32_t>(std::max<int32_t>(1, GetIntAtom(ctx, obj, self->m_AtomHeight, 1)));

    auto readArr = [&](JSAtom atom, float* dst, uint32_t maxN) {
        JSValue v = JS_GetProperty(ctx, obj, atom);
        ReadFloatArrayFast(ctx, v, self->m_AtomLength, dst, maxN);
        JS_FreeValue(ctx, v);
    };
    auto readArrStr = [&](JSValueConst parent, const char* key, float* dst, uint32_t maxN) {
        JSValue v = JS_GetPropertyStr(ctx, parent, key);
        ReadFloatArrayFast(ctx, v, self->m_AtomLength, dst, maxN);
        JS_FreeValue(ctx, v);
    };

    readArr(self->m_AtomViewMatrix, frame.ViewMatrix, 16u);
    readArr(self->m_AtomProjectionMatrix, frame.ProjectionMatrix, 16u);
    readArr(self->m_AtomCameraPosition, frame.CameraPosition, 4u);
    readArrStr(obj, "backgroundRgb", frame.BackgroundRgb, 3u);
    readArrStr(obj, "ambientRgb", frame.AmbientRgb, 3u);
    {
        JSValue hb = JS_GetPropertyStr(ctx, obj, "hasBackground");
        frame.HasBackground = (!JS_IsUndefined(hb) && !JS_IsNull(hb) && JS_ToBool(ctx, hb) > 0);
        JS_FreeValue(ctx, hb);
        JSValue emt = JS_GetPropertyStr(ctx, obj, "envMapTexId");
        if (JS_IsNumber(emt)) JS_ToUint32(ctx, &frame.EnvMapTexId, emt);
        JS_FreeValue(ctx, emt);
        JSValue emi = JS_GetPropertyStr(ctx, obj, "envMapIntensity");
        if (JS_IsNumber(emi)) { double d = 1.0; JS_ToFloat64(ctx, &d, emi); frame.EnvMapIntensity = static_cast<float>(d); }
        JS_FreeValue(ctx, emi);
    }

    // Invert upper-3x3 of column-major ModelMatrix and transpose to compute NormalMatrix cleanly in C++
    auto computeNormalMat = [](const float m[16], float n[16]) {
        const float a00 = m[0], a01 = m[4], a02 = m[8];
        const float a10 = m[1], a11 = m[5], a12 = m[9];
        const float a20 = m[2], a21 = m[6], a22 = m[10];
        const float c00 = a11 * a22 - a12 * a21;
        const float c01 = -(a10 * a22 - a12 * a20);
        const float c02 = a10 * a21 - a11 * a20;
        const float c10 = -(a01 * a22 - a02 * a21);
        const float c11 = a00 * a22 - a02 * a20;
        const float c12 = -(a00 * a21 - a01 * a20);
        const float c20 = a01 * a12 - a02 * a11;
        const float c21 = -(a00 * a12 - a02 * a10);
        const float c22 = a00 * a11 - a01 * a10;
        const float det = a00 * c00 + a01 * c01 + a02 * c02;
        const float inv = (std::fabs(det) > 1e-10f) ? (1.0f / det) : 1.0f;
        for (int i = 0; i < 16; ++i) n[i] = (i % 5 == 0) ? 1.0f : 0.0f;
        // NormalMatrix = transpose(inverse(M3)) = cof(M3) / det -> col j holds (c0j, c1j, c2j).
        n[0] = c00 * inv; n[1] = c10 * inv; n[2] = c20 * inv;
        n[4] = c01 * inv; n[5] = c11 * inv; n[6] = c21 * inv;
        n[8] = c02 * inv; n[9] = c12 * inv; n[10] = c22 * inv;
    };

    JSValue instArr = JS_GetPropertyStr(ctx, obj, "instances");
    if (!JS_IsUndefined(instArr) && !JS_IsNull(instArr))
    {
        JSValue lv = JS_GetProperty(ctx, instArr, self->m_AtomLength);
        uint32_t count = 0;
        if (JS_IsNumber(lv))
            JS_ToUint32(ctx, &count, lv);
        JS_FreeValue(ctx, lv);
        frame.Instances.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            JSValue item = JS_GetPropertyUint32(ctx, instArr, i);
            if (JS_IsObject(item))
            {
                PathTraceInstance inst{};
                inst.GeometryId = static_cast<uint32_t>(std::max<int32_t>(0, GetIntAtom(ctx, item, self->m_AtomGeometryId, 0)));
                readArrStr(item, "modelMatrix", inst.ModelMatrix, 16u);
                computeNormalMat(inst.ModelMatrix, inst.NormalMatrix);
                readArrStr(item, "albedo", inst.Albedo, 4u);
                readArrStr(item, "emissive", inst.Emissive, 4u);
                JSValue rv = JS_GetPropertyStr(ctx, item, "roughness");
                if (JS_IsNumber(rv)) { double d = 0.5; JS_ToFloat64(ctx, &d, rv); inst.Roughness = static_cast<float>(d); }
                JS_FreeValue(ctx, rv);
                JSValue mv = JS_GetPropertyStr(ctx, item, "metalness");
                if (JS_IsNumber(mv)) { double d = 0.0; JS_ToFloat64(ctx, &d, mv); inst.Metalness = static_cast<float>(d); }
                JS_FreeValue(ctx, mv);
                JSValue tv = JS_GetPropertyStr(ctx, item, "albedoTexId");
                if (JS_IsNumber(tv)) JS_ToUint32(ctx, &inst.AlbedoTexId, tv);
                JS_FreeValue(ctx, tv);
                JSValue ntv = JS_GetPropertyStr(ctx, item, "normalTexId");
                if (JS_IsNumber(ntv)) JS_ToUint32(ctx, &inst.NormalTexId, ntv);
                JS_FreeValue(ctx, ntv);
                JSValue rtv = JS_GetPropertyStr(ctx, item, "roughnessTexId");
                if (JS_IsNumber(rtv)) JS_ToUint32(ctx, &inst.RoughnessTexId, rtv);
                JS_FreeValue(ctx, rtv);
                JSValue mtv = JS_GetPropertyStr(ctx, item, "metalnessTexId");
                if (JS_IsNumber(mtv)) JS_ToUint32(ctx, &inst.MetalnessTexId, mtv);
                JS_FreeValue(ctx, mtv);
                JSValue etv = JS_GetPropertyStr(ctx, item, "emissiveTexId");
                if (JS_IsNumber(etv)) JS_ToUint32(ctx, &inst.EmissiveTexId, etv);
                JS_FreeValue(ctx, etv);
                JSValue nsv = JS_GetPropertyStr(ctx, item, "normalScale");
                if (JS_IsNumber(nsv)) { double d = 1.0; JS_ToFloat64(ctx, &d, nsv); inst.NormalScale = static_cast<float>(d); }
                JS_FreeValue(ctx, nsv);
                JSValue ccv = JS_GetPropertyStr(ctx, item, "clearcoat");
                if (JS_IsNumber(ccv)) { double d = 0.0; JS_ToFloat64(ctx, &d, ccv); inst.Clearcoat = static_cast<float>(d); }
                JS_FreeValue(ctx, ccv);
                JSValue ccrv = JS_GetPropertyStr(ctx, item, "clearcoatRoughness");
                if (JS_IsNumber(ccrv)) { double d = 0.08; JS_ToFloat64(ctx, &d, ccrv); inst.ClearcoatRoughness = static_cast<float>(d); }
                JS_FreeValue(ctx, ccrv);
                readArrStr(item, "attenuationColor", inst.AttenuationColor, 3u);
                JSValue adv = JS_GetPropertyStr(ctx, item, "attenuationDistance");
                if (JS_IsNumber(adv)) { double d = 0.0; JS_ToFloat64(ctx, &d, adv); inst.AttenuationDistance = static_cast<float>(d); }
                JS_FreeValue(ctx, adv);
                readArrStr(item, "uvMatrix", inst.UvMatrix, 6u);
                JSValue trv = JS_GetPropertyStr(ctx, item, "transmission");
                if (JS_IsNumber(trv)) { double d = 0.0; JS_ToFloat64(ctx, &d, trv); inst.Transmission = static_cast<float>(d); }
                JS_FreeValue(ctx, trv);
                JSValue iorv = JS_GetPropertyStr(ctx, item, "ior");
                if (JS_IsNumber(iorv)) { double d = 1.5; JS_ToFloat64(ctx, &d, iorv); inst.Ior = static_cast<float>(d); }
                JS_FreeValue(ctx, iorv);
                JSValue acv = JS_GetPropertyStr(ctx, item, "alphaCutoff");
                if (JS_IsNumber(acv)) { double d = 0.0; JS_ToFloat64(ctx, &d, acv); inst.AlphaCutoff = static_cast<float>(d); }
                JS_FreeValue(ctx, acv);
                JSValue dsv = JS_GetPropertyStr(ctx, item, "doubleSided");
                if (!JS_IsUndefined(dsv) && !JS_IsNull(dsv)) inst.DoubleSided = JS_ToBool(ctx, dsv) > 0;
                JS_FreeValue(ctx, dsv);
                frame.Instances.push_back(inst);
            }
            JS_FreeValue(ctx, item);
        }
    }
    JS_FreeValue(ctx, instArr);

    JSValue lightsArr = JS_GetPropertyStr(ctx, obj, "lights");
    if (!JS_IsUndefined(lightsArr) && !JS_IsNull(lightsArr))
    {
        JSValue lv = JS_GetProperty(ctx, lightsArr, self->m_AtomLength);
        uint32_t count = 0;
        if (JS_IsNumber(lv))
            JS_ToUint32(ctx, &count, lv);
        JS_FreeValue(ctx, lv);
        frame.Lights.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            JSValue item = JS_GetPropertyUint32(ctx, lightsArr, i);
            if (JS_IsObject(item))
            {
                PathTraceLight l{};
                JSValue tv = JS_GetPropertyStr(ctx, item, "type");
                if (JS_IsNumber(tv)) JS_ToUint32(ctx, &l.Type, tv);
                JS_FreeValue(ctx, tv);
                readArrStr(item, "posOrDir", l.PositionOrDir, 4u);
                readArrStr(item, "color", l.ColorAndIntensity, 4u);
                readArrStr(item, "dirAndCone", l.DirAndCone, 4u);
                readArrStr(item, "extra", l.Extra, 4u);
                frame.Lights.push_back(l);
            }
            JS_FreeValue(ctx, item);
        }
    }
    JS_FreeValue(ctx, lightsArr);

    self->m_Renderer->EnqueuePathTraceFrame(std::move(frame));
    return JS_UNDEFINED;
}

} // namespace GameEngine::ThreeJsRuntime
