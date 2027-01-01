#include "ProcThreeTreeRuntime.h"
#include "Stylized/Vegetation.h"

#include "Assets/ModelAsset.h"
#include "Core/ApplicationPaths.h"
#if GE_PROCTHREETREE_HAS_JS_RUNTIME
#include "Core/BrowserShims.h"
#include "Core/JsEngineApi.h"
#include "Core/QuickJsRuntime.h"
#endif
#include "Engine/Rendering/ModelMaterialBridge.h"
#include "Logger/Logger.h"
#include "ProcThreeTreeBranchWelder.h"
#include "ProcThreeTreeMatsynth.h"
#include "ProcThreeTreeNativeBackend.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

namespace GameEngine::ProcThreeTree
{
namespace
{

void ApplyMatsynthOverrideIfRequested(std::string_view recipeJson,
                                      const GenerationOptions& options,
                                      GeneratedAsset& outAsset)
{
    if (!options.GenerateMaps || !IsMatsynthAvailable())
        return;
    const auto parsed = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
    if (!parsed.is_object())
        return;
    const auto it = parsed.find("matsynthMaterial");
    if (it == parsed.end() || !it->is_string())
        return;
    const std::string presetName = it->get<std::string>();
    if (presetName.empty())
        return;

    uint32_t size = 512u;
    if (const auto sIt = parsed.find("matsynthSize"); sIt != parsed.end() && sIt->is_number())
        size = ClampMatsynthSize(static_cast<uint32_t>(std::max(1, sIt->get<int>())));

    uint64_t seed = 1u;
    if (const auto sdIt = parsed.find("matsynthSeed"); sdIt != parsed.end() && sdIt->is_number())
        seed = static_cast<uint64_t>(std::max<int64_t>(0, sdIt->get<int64_t>()));
    else if (const auto rSeed = parsed.find("seed"); rSeed != parsed.end() && rSeed->is_number())
        seed = static_cast<uint64_t>(std::max<int64_t>(0, rSeed->get<int64_t>()));

    MatsynthMaterialResult mat{};
    std::string matErr;
    if (GenerateMatsynthMaterial(presetName, size, seed, mat, matErr) && mat.Maps.HasData())
    {
        outAsset.BarkMaps = std::move(mat.Maps);
        if (outAsset.MatParams.BarkDepth <= 0.0f)
            outAsset.MatParams.BarkDepth = 0.015f;
    }
    else if (!matErr.empty())
    {
        Logger::Log::Warning("ProcThreeTree: matsynthMaterial '{}' failed: {}", presetName, matErr);
    }
}

} // namespace
#if GE_PROCTHREETREE_HAS_JS_RUNTIME
namespace
{

bool IsJsArray([[maybe_unused]] JSContext* ctx, JSValueConst v)
{
#ifdef GE_THREEJS_USE_JSC
    return JS_IsArrayCtx(ctx, v);
#else
    return JS_IsArray(v) != 0;
#endif
}

bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& outBytes, std::string& outError)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        outError = "Failed to open file: " + path.string();
        return false;
    }
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    outBytes.resize(size > 0 ? static_cast<size_t>(size) : 0u);
    if (size > 0 && !file.read(reinterpret_cast<char*>(outBytes.data()), size))
    {
        outError = "Failed to read file: " + path.string();
        return false;
    }
    return true;
}

bool ReadTextFile(const std::filesystem::path& path, std::string& outText, std::string& outError)
{
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(path, bytes, outError))
        return false;
    outText.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

std::string JsValueToStdString(JSContext* ctx, JSValueConst val)
{
    size_t len = 0;
    const char* str = JS_ToCStringLen(ctx, &len, val);
    if (!str)
        return {};
    std::string out(str, len);
    JS_FreeCString(ctx, str);
    return out;
}

double JsPropDouble(JSContext* ctx, JSValueConst obj, const char* name, double fallback = 0.0)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    double out = fallback;
    if (JS_IsNumber(v))
        JS_ToFloat64(ctx, &out, v);
    JS_FreeValue(ctx, v);
    return out;
}

uint32_t JsPropUint32(JSContext* ctx, JSValueConst obj, const char* name, uint32_t fallback = 0u)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    uint32_t out = fallback;
    if (JS_IsNumber(v))
        JS_ToUint32(ctx, &out, v);
    JS_FreeValue(ctx, v);
    return out;
}

bool JsPropBool(JSContext* ctx, JSValueConst obj, const char* name, bool fallback = false)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    bool out = fallback;
    if (!JS_IsUndefined(v) && !JS_IsNull(v))
        out = JS_ToBool(ctx, v) != 0;
    JS_FreeValue(ctx, v);
    return out;
}

std::string JsPropString(JSContext* ctx, JSValueConst obj, const char* name)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, name);
    std::string out;
    if (!JS_IsUndefined(v) && !JS_IsNull(v))
        out = JsValueToStdString(ctx, v);
    JS_FreeValue(ctx, v);
    return out;
}

bool ReadTypedArrayBytes(JSContext* ctx, JSValueConst val, std::vector<uint8_t>& out)
{
    if (!JS_IsObject(val))
        return false;
    size_t byteOffset = 0;
    size_t byteLen = 0;
    size_t elemSize = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &byteOffset, &byteLen, &elemSize);
    if (JS_IsException(ab) || JS_IsUndefined(ab))
    {
        JS_FreeValue(ctx, ab);
        return false;
    }
    size_t rawSize = 0;
    const uint8_t* ptr = JS_GetArrayBuffer(ctx, &rawSize, ab);
    if (!ptr || byteOffset + byteLen > rawSize)
    {
        JS_FreeValue(ctx, ab);
        return false;
    }
    out.resize(byteLen);
    if (byteLen > 0)
        std::memcpy(out.data(), ptr + byteOffset, byteLen);
    JS_FreeValue(ctx, ab);
    return true;
}

bool ReadFloat32Array(JSContext* ctx, JSValueConst val, std::vector<float>& out)
{
    std::vector<uint8_t> raw;
    if (!ReadTypedArrayBytes(ctx, val, raw) || (raw.size() % sizeof(float)) != 0)
        return false;
    out.resize(raw.size() / sizeof(float));
    if (!raw.empty())
        std::memcpy(out.data(), raw.data(), raw.size());
    return true;
}

bool ReadUint32Array(JSContext* ctx, JSValueConst val, std::vector<uint32_t>& out)
{
    std::vector<uint8_t> raw;
    if (!ReadTypedArrayBytes(ctx, val, raw) || (raw.size() % sizeof(uint32_t)) != 0)
        return false;
    out.resize(raw.size() / sizeof(uint32_t));
    if (!raw.empty())
        std::memcpy(out.data(), raw.data(), raw.size());
    return true;
}

std::string JsValueToJson(JSContext* ctx, JSValueConst val)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue jsonObj = JS_GetPropertyStr(ctx, global, "JSON");
    JSValue stringifyFn = JS_GetPropertyStr(ctx, jsonObj, "stringify");
    JSValueConst args[1] = {val};
    JSValue strVal = JS_Call(ctx, stringifyFn, jsonObj, 1, args);
    std::string out;
    if (!JS_IsException(strVal) && !JS_IsUndefined(strVal))
        out = JsValueToStdString(ctx, strVal);
    JS_FreeValue(ctx, strVal);
    JS_FreeValue(ctx, stringifyFn);
    JS_FreeValue(ctx, jsonObj);
    JS_FreeValue(ctx, global);
    return out;
}

JSValue GetBridgeObject(JSContext* ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue bridge = JS_GetPropertyStr(ctx, global, "__procThreeTreeBridge");
    JS_FreeValue(ctx, global);
    return bridge;
}

bool CallBridge(ThreeJsRuntime::QuickJsRuntime& runtime, const char* method,
                int argc, JSValueConst* argv, JSValue& outResult, std::string& outError)
{
    JSContext* ctx = runtime.Context();
    JSValue bridge = GetBridgeObject(ctx);
    if (!JS_IsObject(bridge))
    {
        JS_FreeValue(ctx, bridge);
        outError = "ProcThreeTree bridge is not registered on globalThis";
        return false;
    }
    JSValue fn = JS_GetPropertyStr(ctx, bridge, method);
    if (!JS_IsFunction(ctx, fn))
    {
        JS_FreeValue(ctx, fn);
        JS_FreeValue(ctx, bridge);
        outError = std::string("ProcThreeTree bridge method missing: ") + method;
        return false;
    }
    outResult = JS_Call(ctx, fn, bridge, argc, argv);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, bridge);
    if (JS_IsException(outResult))
    {
        outError = runtime.ConsumeException();
        outResult = JS_UNDEFINED;
        return false;
    }
    return true;
}

void UpdateMeshBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
    {
        std::fill_n(mesh.MinBounds, 3, 0.0f);
        std::fill_n(mesh.MaxBounds, 3, 0.0f);
        return;
    }
    std::fill_n(mesh.MinBounds, 3, std::numeric_limits<float>::max());
    std::fill_n(mesh.MaxBounds, 3, std::numeric_limits<float>::lowest());
    for (const Vertex& v : mesh.Vertices)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            mesh.MinBounds[axis] = std::min(mesh.MinBounds[axis], v.Position[axis]);
            mesh.MaxBounds[axis] = std::max(mesh.MaxBounds[axis], v.Position[axis]);
        }
    }
}

/// Converts a Three.js RH geometry object extracted by the bridge into a Lucia LH Mesh.
/// Mirrors Z (position + normal) and swaps triangle winding (i1 <-> i2) to preserve front faces.
Mesh ConvertJsGeometryToMesh(JSContext* ctx, JSValueConst geoObj, const char* meshName, bool isFoliage,
                             std::vector<float>* outExtraParams = nullptr)
{
    Mesh mesh{};
    mesh.Name = meshName;
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    if (!JS_IsObject(geoObj))
        return mesh;

    const uint32_t vertexCount = JsPropUint32(ctx, geoObj, "vertexCount", 0u);
    if (vertexCount == 0u)
        return mesh;

    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<float> uvs;
    std::vector<float> uv1;
    std::vector<float> colors;
    std::vector<float> extraParams;
    std::vector<uint32_t> indices;

    JSValue posVal = JS_GetPropertyStr(ctx, geoObj, "positions");
    ReadFloat32Array(ctx, posVal, positions);
    JS_FreeValue(ctx, posVal);

    JSValue normVal = JS_GetPropertyStr(ctx, geoObj, "normals");
    ReadFloat32Array(ctx, normVal, normals);
    JS_FreeValue(ctx, normVal);

    JSValue uvVal = JS_GetPropertyStr(ctx, geoObj, "uvs");
    ReadFloat32Array(ctx, uvVal, uvs);
    JS_FreeValue(ctx, uvVal);

    JSValue uv1Val = JS_GetPropertyStr(ctx, geoObj, "uv1");
    ReadFloat32Array(ctx, uv1Val, uv1);
    JS_FreeValue(ctx, uv1Val);

    JSValue colVal = JS_GetPropertyStr(ctx, geoObj, "colors");
    ReadFloat32Array(ctx, colVal, colors);
    JS_FreeValue(ctx, colVal);

    JSValue extraVal = JS_GetPropertyStr(ctx, geoObj, "extraParams");
    ReadFloat32Array(ctx, extraVal, extraParams);
    JS_FreeValue(ctx, extraVal);

    JSValue idxVal = JS_GetPropertyStr(ctx, geoObj, "indices");
    ReadUint32Array(ctx, idxVal, indices);
    JS_FreeValue(ctx, idxVal);

    if (positions.size() < static_cast<size_t>(vertexCount) * 3u)
        return mesh;

    mesh.Vertices.resize(vertexCount);
    const bool hasNormals = normals.size() >= static_cast<size_t>(vertexCount) * 3u;
    const bool hasUvs = uvs.size() >= static_cast<size_t>(vertexCount) * 2u;
    for (uint32_t i = 0; i < vertexCount; ++i)
    {
        Vertex& v = mesh.Vertices[i];
        v.Position[0] = positions[i * 3u];
        v.Position[1] = positions[i * 3u + 1u];
        v.Position[2] = -positions[i * 3u + 2u];
        if (hasNormals)
        {
            v.Normal[0] = normals[i * 3u];
            v.Normal[1] = normals[i * 3u + 1u];
            v.Normal[2] = -normals[i * 3u + 2u];
        }
        else
        {
            v.Normal[1] = 1.0f;
        }
        if (hasUvs)
        {
            // Three.js DataTexture uses flipY = false, matching Vulkan row 0 -> v = 0.
            v.TexCoords[0] = uvs[i * 2u];
            v.TexCoords[1] = uvs[i * 2u + 1u];
        }
    }

    if (uv1.size() >= static_cast<size_t>(vertexCount) * 2u)
    {
        mesh.TexCoords1.assign(uv1.begin(), uv1.begin() + static_cast<ptrdiff_t>(vertexCount) * 2);
    }

    // Pack Color0: preserve explicit vertex colors (flowers/fruit/rocks/nature);
    // otherwise carry bark junction/youngSkin/rootPin or foliage _wind.zw.
    const bool hasVertexColor = colors.size() >= static_cast<size_t>(vertexCount) * 4u;
    const bool hasExtra = extraParams.size() >= static_cast<size_t>(vertexCount) * 4u;
    if (hasVertexColor)
    {
        mesh.Color0.assign(colors.begin(), colors.begin() + static_cast<ptrdiff_t>(vertexCount) * 4);
    }
    else if (hasExtra)
    {
        mesh.Color0.resize(static_cast<size_t>(vertexCount) * 4u);
        for (uint32_t i = 0; i < vertexCount; ++i)
        {
            mesh.Color0[i * 4u] = extraParams[i * 4u];
            mesh.Color0[i * 4u + 1u] = extraParams[i * 4u + 1u];
            mesh.Color0[i * 4u + 2u] = isFoliage ? extraParams[i * 4u + 2u] : extraParams[i * 4u + 2u];
            mesh.Color0[i * 4u + 3u] = isFoliage ? 1.0f : 1.0f;
        }
    }

    // Flip winding (i0, i2, i1) for RH -> LH mirror.
    mesh.Indices.resize(indices.size());
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        mesh.Indices[i] = indices[i];
        mesh.Indices[i + 1] = indices[i + 2];
        mesh.Indices[i + 2] = indices[i + 1];
    }

    if (mesh.Vertices.size() >= 3 && mesh.Indices.size() >= 3)
    {
        GenerateMeshTangents(mesh);
    }
    UpdateMeshBounds(mesh);
    if (outExtraParams)
        *outExtraParams = std::move(extraParams);
    return mesh;
}

/// Partitions triangles whose vertices all carry joint.z < 0 into a compacted CutWood submesh
/// with cut-wood atlas UVs (from TexCoords1) and cleared Color0 so bark POM stays disabled.
void SplitCutWoodFromWood(Mesh& ioWood, const std::vector<float>& extraParams, Mesh& outCutWood)
{
    outCutWood = {};
    outCutWood.Name = "ProcThreeTreeCutWood";
    outCutWood.PrimitiveTopology = MeshPrimitiveTopology::Triangles;

    const size_t vertCount = ioWood.Vertices.size();
    if (vertCount == 0 || ioWood.Indices.size() < 3 || extraParams.size() < vertCount * 4u)
        return;

    auto isCutVert = [&](uint32_t idx) -> bool {
        return idx < vertCount && extraParams[static_cast<size_t>(idx) * 4u] < 0.0f;
    };

    bool anyCut = false;
    for (size_t i = 0; i + 2 < ioWood.Indices.size(); i += 3)
    {
        if (isCutVert(ioWood.Indices[i]) && isCutVert(ioWood.Indices[i + 1]) && isCutVert(ioWood.Indices[i + 2]))
        {
            anyCut = true;
            break;
        }
    }
    if (!anyCut)
        return;

    const bool hasUv1 = ioWood.TexCoords1.size() >= vertCount * 2u;
    const bool hasColor0 = ioWood.Color0.size() >= vertCount * 4u;

    Mesh keptWood{};
    keptWood.Name = ioWood.Name;
    keptWood.PrimitiveTopology = ioWood.PrimitiveTopology;

    std::vector<uint32_t> woodRemap(vertCount, UINT32_MAX);
    std::vector<uint32_t> cutRemap(vertCount, UINT32_MAX);

    auto appendVert = [&](Mesh& dst, std::vector<uint32_t>& remap, uint32_t srcIdx, bool useCutAtlasUv,
                          bool preserveExtra) -> uint32_t {
        if (remap[srcIdx] != UINT32_MAX)
            return remap[srcIdx];
        const uint32_t newIdx = static_cast<uint32_t>(dst.Vertices.size());
        remap[srcIdx] = newIdx;
        Vertex v = ioWood.Vertices[srcIdx];
        if (useCutAtlasUv && hasUv1)
        {
            v.TexCoords[0] = ioWood.TexCoords1[static_cast<size_t>(srcIdx) * 2u];
            v.TexCoords[1] = ioWood.TexCoords1[static_cast<size_t>(srcIdx) * 2u + 1u];
        }
        dst.Vertices.push_back(v);
        if (preserveExtra)
        {
            if (hasUv1)
            {
                dst.TexCoords1.push_back(ioWood.TexCoords1[static_cast<size_t>(srcIdx) * 2u]);
                dst.TexCoords1.push_back(ioWood.TexCoords1[static_cast<size_t>(srcIdx) * 2u + 1u]);
            }
            if (hasColor0)
            {
                for (size_t c = 0; c < 4; ++c)
                    dst.Color0.push_back(ioWood.Color0[static_cast<size_t>(srcIdx) * 4u + c]);
            }
        }
        return newIdx;
    };

    for (size_t i = 0; i + 2 < ioWood.Indices.size(); i += 3)
    {
        const uint32_t i0 = ioWood.Indices[i];
        const uint32_t i1 = ioWood.Indices[i + 1];
        const uint32_t i2 = ioWood.Indices[i + 2];
        if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount)
            continue;
        if (isCutVert(i0) && isCutVert(i1) && isCutVert(i2))
        {
            outCutWood.Indices.push_back(appendVert(outCutWood, cutRemap, i0, true, false));
            outCutWood.Indices.push_back(appendVert(outCutWood, cutRemap, i1, true, false));
            outCutWood.Indices.push_back(appendVert(outCutWood, cutRemap, i2, true, false));
        }
        else
        {
            keptWood.Indices.push_back(appendVert(keptWood, woodRemap, i0, false, true));
            keptWood.Indices.push_back(appendVert(keptWood, woodRemap, i1, false, true));
            keptWood.Indices.push_back(appendVert(keptWood, woodRemap, i2, false, true));
        }
    }

    if (outCutWood.Vertices.size() >= 3 && outCutWood.Indices.size() >= 3)
    {
        GenerateMeshTangents(outCutWood);
        UpdateMeshBounds(outCutWood);
    }
    if (keptWood.Vertices.size() >= 3 && keptWood.Indices.size() >= 3)
    {
        GenerateMeshTangents(keptWood);
        UpdateMeshBounds(keptWood);
    }
    ioWood = std::move(keptWood);
}

Mesh BuildCombinedMesh(const Mesh& wood, const Mesh& foliage, const Mesh& cutWood = {})
{
    Mesh combined{};
    combined.Name = "ProcThreeTreeCombined";
    combined.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    combined.Vertices.reserve(wood.Vertices.size() + foliage.Vertices.size() + cutWood.Vertices.size());
    combined.Indices.reserve(wood.Indices.size() + foliage.Indices.size() + cutWood.Indices.size());

    auto append = [&](const Mesh& part) {
        if (part.Vertices.empty() || part.Indices.empty())
            return;
        const uint32_t base = static_cast<uint32_t>(combined.Vertices.size());
        combined.Vertices.insert(combined.Vertices.end(), part.Vertices.begin(), part.Vertices.end());
        for (uint32_t idx : part.Indices)
            combined.Indices.push_back(idx + base);
    };

    append(wood);
    append(cutWood);
    append(foliage);

    UpdateMeshBounds(combined);
    return combined;
}

GeneratedTexture ReadJsTexture(JSContext* ctx, JSValueConst texObj)
{
    GeneratedTexture tex{};
    if (!JS_IsObject(texObj))
        return tex;
    tex.Name = JsPropString(ctx, texObj, "name");
    tex.Width = JsPropUint32(ctx, texObj, "width", 0u);
    tex.Height = JsPropUint32(ctx, texObj, "height", 0u);
    tex.Srgb = JsPropBool(ctx, texObj, "srgb", false);
    tex.Repeat = JsPropBool(ctx, texObj, "repeat", false);

    JSValue mipsVal = JS_GetPropertyStr(ctx, texObj, "mips");
    if (IsJsArray(ctx, mipsVal))
    {
        const uint32_t count = JsPropUint32(ctx, mipsVal, "length", 0u);
        tex.Mips.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            JSValue mipObj = JS_GetPropertyUint32(ctx, mipsVal, i);
            GeneratedMip mip{};
            mip.Width = JsPropUint32(ctx, mipObj, "width", 0u);
            mip.Height = JsPropUint32(ctx, mipObj, "height", 0u);
            JSValue dataVal = JS_GetPropertyStr(ctx, mipObj, "data");
            ReadTypedArrayBytes(ctx, dataVal, mip.Data);
            JS_FreeValue(ctx, dataVal);
            JS_FreeValue(ctx, mipObj);
            if (mip.Width > 0 && mip.Height > 0 && !mip.Data.empty())
                tex.Mips.push_back(std::move(mip));
        }
    }
    JS_FreeValue(ctx, mipsVal);
    return tex;
}

GeneratedTextureSet ReadJsTextureSet(JSContext* ctx, JSValueConst mapsObj)
{
    GeneratedTextureSet set{};
    if (!JS_IsObject(mapsObj))
        return set;
    JSValue a = JS_GetPropertyStr(ctx, mapsObj, "albedo");
    JSValue n = JS_GetPropertyStr(ctx, mapsObj, "normal");
    JSValue o = JS_GetPropertyStr(ctx, mapsObj, "orm");
    set.Albedo = ReadJsTexture(ctx, a);
    set.Normal = ReadJsTexture(ctx, n);
    set.Orm = ReadJsTexture(ctx, o);
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, n);
    JS_FreeValue(ctx, o);
    return set;
}

Mathematics::BoundingBox ComputeLhBounds(const Mesh& wood, const Mesh& foliage, const Mesh& cutWood = {})
{
    Mathematics::Vector3 minB(std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max());
    Mathematics::Vector3 maxB(std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest());
    bool any = false;
    auto expand = [&](const Mesh& m) {
        if (m.Vertices.empty())
            return;
        any = true;
        minB.x = std::min(minB.x, m.MinBounds[0]);
        minB.y = std::min(minB.y, m.MinBounds[1]);
        minB.z = std::min(minB.z, m.MinBounds[2]);
        maxB.x = std::max(maxB.x, m.MaxBounds[0]);
        maxB.y = std::max(maxB.y, m.MaxBounds[1]);
        maxB.z = std::max(maxB.z, m.MaxBounds[2]);
    };
    expand(wood);
    expand(cutWood);
    expand(foliage);
    if (!any)
        return Mathematics::BoundingBox{Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                        Mathematics::Vector3(0.5f, 0.5f, 0.5f)};
    Mathematics::BoundingBox box{};
    box.center = (minB + maxB) * 0.5f;
    box.halfExtents = (maxB - minB) * 0.5f;
    return box;
}

std::vector<std::string> ReadStringArray(const nlohmann::json& arr)
{
    std::vector<std::string> out;
    if (!arr.is_array())
        return out;
    out.reserve(arr.size());
    for (const auto& item : arr)
    {
        if (item.is_string())
            out.push_back(item.get<std::string>());
    }
    return out;
}

CatalogEntry ParseCatalogEntry(const nlohmann::json& j)
{
    CatalogEntry e{};
    e.Id = j.value("id", 0);
    e.Name = j.value("name", "");
    e.Alias = j.value("alias", "");
    e.BotanicalName = j.value("botanicalName", "");
    e.Kind = j.value("kind", "tree");
    e.Type = j.value("type", "");
    e.IsTree = j.value("isTree", false);
    e.IsCard = j.value("isCard", false);
    if (j.contains("regions")) e.Regions = ReadStringArray(j["regions"]);
    if (j.contains("habitats")) e.Habitats = ReadStringArray(j["habitats"]);
    if (j.contains("traits")) e.Traits = ReadStringArray(j["traits"]);
    if (j.contains("tags")) e.Tags = ReadStringArray(j["tags"]);
    if (j.contains("variants")) e.Variants = ReadStringArray(j["variants"]);
    return e;
}

} // namespace
#endif // GE_PROCTHREETREE_HAS_JS_RUNTIME

namespace
{

void UpdateCombinedBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
    {
        std::fill_n(mesh.MinBounds, 3, 0.0f);
        std::fill_n(mesh.MaxBounds, 3, 0.0f);
        return;
    }
    std::fill_n(mesh.MinBounds, 3, std::numeric_limits<float>::max());
    std::fill_n(mesh.MaxBounds, 3, std::numeric_limits<float>::lowest());
    for (const Vertex& v : mesh.Vertices)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            mesh.MinBounds[axis] = std::min(mesh.MinBounds[axis], v.Position[axis]);
            mesh.MaxBounds[axis] = std::max(mesh.MaxBounds[axis], v.Position[axis]);
        }
    }
}

Mesh CombineTwoMeshes(const Mesh& a, const Mesh& b)
{
    Mesh combined{};
    combined.Name = "ProcThreeTreeCombined";
    combined.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    combined.Vertices.reserve(a.Vertices.size() + b.Vertices.size());
    combined.Indices.reserve(a.Indices.size() + b.Indices.size());
    auto append = [&](const Mesh& part) {
        if (part.Vertices.empty() || part.Indices.empty())
            return;
        const uint32_t base = static_cast<uint32_t>(combined.Vertices.size());
        combined.Vertices.insert(combined.Vertices.end(), part.Vertices.begin(), part.Vertices.end());
        for (uint32_t idx : part.Indices)
            combined.Indices.push_back(idx + base);
    };
    append(a);
    append(b);
    UpdateCombinedBounds(combined);
    return combined;
}

GeneratedTexture MakeSolidTexture1x1(const char* name, bool srgb, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    GeneratedTexture tex{};
    tex.Name = name;
    tex.Width = 1u;
    tex.Height = 1u;
    tex.Srgb = srgb;
    tex.Repeat = true;
    GeneratedMip mip{};
    mip.Width = 1u;
    mip.Height = 1u;
    mip.Data = {r, g, b, a};
    tex.Mips.push_back(std::move(mip));
    return tex;
}

GeneratedTextureSet MakeDefaultGrassBladeTextureSet()
{
    GeneratedTextureSet set{};
    set.Albedo = MakeSolidTexture1x1("ProcThreeTree_GrassBladeAlbedo", true, 255, 255, 255, 255);
    set.Normal = MakeSolidTexture1x1("ProcThreeTree_GrassBladeNormal", false, 128, 128, 255, 255);
    set.Orm = MakeSolidTexture1x1("ProcThreeTree_GrassBladeORM", false, 255, 196, 0, 128);
    return set;
}

bool TryBuildSpecialInspectorDescriptor(std::string_view recipeJson,
                                        InspectorDescriptor& outDescriptor)
{
    const auto j = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
    if (!j.is_object())
        return false;
    const std::string asset = j.value("asset", "");
    if (asset != "grassTile" && asset != "hangingPlant")
        return false;

    outDescriptor = {};
    outDescriptor.Kind = asset;
    outDescriptor.Seed = j.value("seed", 42);
    outDescriptor.RecipeJson = j.dump();

    InspectorTab tab{};
    tab.Id = "shape";
    tab.Label = "Shape";
    InspectorSection sec{};
    sec.Open = true;

    auto addSlider = [&](const char* key, const char* label, double val, double lo, double hi, double step,
                         const char* unit) {
        InspectorField f{};
        f.Type = (step >= 1.0) ? "int" : "slider";
        f.Key = key;
        f.Label = label;
        f.Unit = unit;
        f.NumberValue = val;
        f.Min = lo;
        f.Max = hi;
        f.Step = step;
        f.Scale = 1.0;
        sec.Fields.push_back(std::move(f));
    };

    if (asset == "grassTile")
    {
        outDescriptor.Species = j.value("preset", "meadow");
        sec.Id = "grassTile";
        sec.Title = "Grass Tile";
        InspectorField preset{};
        preset.Type = "choice";
        preset.Key = "preset";
        preset.Label = "Preset";
        preset.StringValue = outDescriptor.Species;
        for (const char* p : {"meadow", "lawn", "wild", "dry", "shade", "wet"})
            preset.Options.push_back({p, p});
        sec.Fields.push_back(std::move(preset));
        addSlider("size", "Tile Size", j.value("size", 4.0), 1.0, 16.0, 0.25, "m");
        addSlider("density", "Density", j.value("density", 24.0), 2.0, 64.0, 1.0, "");
        addSlider("seed", "Seed", j.value("seed", 42.0), 0.0, 999999.0, 1.0, "");
    }
    else
    {
        outDescriptor.Species = j.value("species", "English Ivy");
        sec.Id = "hangingPlant";
        sec.Title = "Hanging Plant";
        addSlider("width", "Wall Width", j.value("width", 4.0), 0.5, 16.0, 0.25, "m");
        addSlider("height", "Wall Height", j.value("height", 3.0), 0.5, 15.0, 0.25, "m");
        addSlider("climb", "Climb Height", j.value("climb", 0.0), 0.0, 15.0, 0.5, "m");
        addSlider("spread", "Climb Spread", j.value("spread", 1.2), 0.3, 6.0, 0.1, "m");
        addSlider("amount", "Amount", j.value("amount", 1.0), 0.2, 4.0, 0.1, "");
        addSlider("radius", "Spread Radius", j.value("radius", 1.2), 0.2, 6.0, 0.1, "m");
        addSlider("seed", "Seed", j.value("seed", 42.0), 0.0, 999999.0, 1.0, "");
    }

    tab.Sections.push_back(std::move(sec));
    outDescriptor.Tabs.push_back(std::move(tab));
    return true;
}

bool TryBuildGrassTileAsset(ProcThreeTreeRuntime& runtime, std::string_view recipeJson,
                            const GenerationOptions& options, GeneratedAsset& outAsset,
                            std::string& outError)
{
    GrassTileAsset grass{};
    if (!runtime.GenerateGrassTile(recipeJson, grass, outError))
        return false;
    const auto j = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
    outAsset = {};
    outAsset.Species = j.is_object() ? j.value("preset", "meadow") : "meadow";
    outAsset.Kind = "grassTile";
    outAsset.RecipeJson = std::string(recipeJson);
    outAsset.Wood = std::move(grass.Ground);
    outAsset.Foliage = std::move(grass.Foliage);
    outAsset.Combined = CombineTwoMeshes(outAsset.Wood, outAsset.Foliage);
    outAsset.Bounds = grass.Bounds;
    outAsset.BarkMaps = std::move(grass.GroundMaps);
    outAsset.LeafMaps = MakeDefaultGrassBladeTextureSet();
    outAsset.MatParams.BarkDepth = 0.0f;
    outAsset.MatParams.BothFaces = true;
    outAsset.MatParams.AlphaCutoff = 0.01f;
    outAsset.MatParams.HasVertexColorsFoliage = !outAsset.Foliage.Color0.empty();
    outAsset.MatParams.HasVertexColorsWood = !outAsset.Wood.Color0.empty();
    outAsset.MatParams.Height = std::max(0.25f, outAsset.Bounds.halfExtents.y * 2.0f);
    outAsset.Stats.Leaves = grass.Blades;
    outAsset.Stats.WoodVertices = static_cast<uint32_t>(outAsset.Wood.Vertices.size());
    outAsset.Stats.WoodTriangles = static_cast<uint32_t>(outAsset.Wood.Indices.size() / 3u);
    outAsset.Stats.FoliageVertices = static_cast<uint32_t>(outAsset.Foliage.Vertices.size());
    outAsset.Stats.FoliageTriangles = static_cast<uint32_t>(outAsset.Foliage.Indices.size() / 3u);
    outAsset.Stats.TotalTriangles = grass.Triangles;
    outAsset.Backend = "grass-tile";
    if (options.GenerateLODs)
        ApplyGeneratedLods(outAsset, options);
    return true;
}

bool TryBuildHangingPlantAsset(ProcThreeTreeRuntime& runtime, std::string_view recipeJson,
                               const GenerationOptions& options, GeneratedAsset& outAsset,
                               std::string& outError)
{
    HangingPlantAsset hang{};
    if (!runtime.GenerateHangingPlant(recipeJson, hang, outError))
        return false;
    const auto j = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
    outAsset = {};
    outAsset.Species = j.is_object() ? j.value("species", "English Ivy") : "English Ivy";
    outAsset.Kind = "hangingPlant";
    outAsset.RecipeJson = std::string(recipeJson);
    outAsset.Foliage = std::move(hang.Foliage);
    outAsset.Combined = CombineTwoMeshes(outAsset.Wood, outAsset.Foliage);
    outAsset.Bounds = hang.Bounds;
    outAsset.LeafMaps = std::move(hang.LeafMaps);
    outAsset.MatParams.BarkDepth = 0.0f;
    outAsset.MatParams.BothFaces = true;
    outAsset.MatParams.AlphaCutoff = 0.40f;
    outAsset.MatParams.HasVertexColorsFoliage = !outAsset.Foliage.Color0.empty();
    outAsset.MatParams.Height = std::max(0.5f, outAsset.Bounds.halfExtents.y * 2.0f);
    outAsset.Stats.Leaves = hang.Leaves;
    outAsset.Stats.FoliageVertices = static_cast<uint32_t>(outAsset.Foliage.Vertices.size());
    outAsset.Stats.FoliageTriangles = static_cast<uint32_t>(outAsset.Foliage.Indices.size() / 3u);
    outAsset.Stats.TotalTriangles = hang.Triangles;
    outAsset.Backend = "hanging-plant";
    if (options.GenerateLODs)
        ApplyGeneratedLods(outAsset, options);
    return true;
}

} // namespace

ProcThreeTreeRuntime& ProcThreeTreeRuntime::Get()
{
    static ProcThreeTreeRuntime instance;
    return instance;
}

ProcThreeTreeRuntime::ProcThreeTreeRuntime() = default;

ProcThreeTreeRuntime::~ProcThreeTreeRuntime()
{
    Shutdown();
}

void ProcThreeTreeRuntime::SetRuntimeAssetsDir(const std::filesystem::path& dir)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_AssetsDirOverride = dir;
}

bool ProcThreeTreeRuntime::IsInitialized() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Initialized;
}

void ProcThreeTreeRuntime::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
#if GE_PROCTHREETREE_HAS_JS_RUNTIME
    if (m_Shims)
    {
        m_Shims->Shutdown();
        m_Shims.reset();
    }
    if (m_Runtime)
    {
        m_Runtime->Shutdown();
        m_Runtime.reset();
    }
#endif
    m_Initialized = false;
    m_SpeciesCatalogIds.Clear();
    m_SpeciesCatalogIdsLoaded = false;
    m_DescribeModelLoaded = false;
}

#if GE_PROCTHREETREE_HAS_JS_RUNTIME
std::filesystem::path ProcThreeTreeRuntime::ResolveRuntimeAssetsDirLocked() const
{
    std::error_code ec;
    if (!m_AssetsDirOverride.empty() && std::filesystem::exists(m_AssetsDirOverride / "procthreetree.bundle.js", ec))
        return m_AssetsDirOverride;

    const std::filesystem::path exeDir = ApplicationPaths::GetExecutableDirectory();
    const std::filesystem::path staged =
        ApplicationPaths::InstallContentRootFor(exeDir) / "Packages" / "procthreetree" / "Assets" / "Runtime";
    if (std::filesystem::exists(staged / "procthreetree.bundle.js", ec))
        return staged;

#ifdef GE_PROCTHREETREE_SOURCE_ROOT
    const std::filesystem::path dev =
        std::filesystem::path(GE_PROCTHREETREE_SOURCE_ROOT) / "Packages" / "procthreetree" / "Assets" / "Runtime";
    if (std::filesystem::exists(dev / "procthreetree.bundle.js", ec))
        return dev;
#endif

    return staged;
}

bool ProcThreeTreeRuntime::EnsureInitialized(std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return EnsureInitializedLocked(outError);
}

bool ProcThreeTreeRuntime::EnsureInitializedLocked(std::string& outError)
{
    if (m_Initialized)
        return true;

    const std::filesystem::path assetsDir = ResolveRuntimeAssetsDirLocked();
    const std::filesystem::path bundlePath = assetsDir / "procthreetree.bundle.js";
    std::string bundleSource;
    if (!ReadTextFile(bundlePath, bundleSource, outError))
        return false;

    auto runtime = std::make_unique<ThreeJsRuntime::QuickJsRuntime>();
    ThreeJsRuntime::ModuleLoaderConfig loaderCfg{};
    loaderCfg.ProjectRoot = assetsDir;
    if (!runtime->Initialize(loaderCfg, outError))
        return false;

    auto shims = std::make_unique<ThreeJsRuntime::BrowserShims>();
    ThreeJsRuntime::VirtualViewportConfig vp{};
    vp.Width = 64;
    vp.Height = 64;
    vp.EnableHardwareAudio = false;
    if (!shims->Install(*runtime, vp, assetsDir, outError))
        return false;

    if (!runtime->EvaluateScript(bundleSource, "procthreetree.bundle.js", outError))
        return false;

    m_ResolvedAssetsDir = assetsDir;
    m_Runtime = std::move(runtime);
    m_Shims = std::move(shims);
    m_Initialized = true;
    m_DescribeModelLoaded = false;
    return true;
}

bool ProcThreeTreeRuntime::LoadDescribeModelBytesLocked(std::vector<uint8_t>& outBytes, std::string& outError)
{
    if (m_DescribeModelLoaded)
        return true;
    return ReadFileBytes(m_ResolvedAssetsDir / "english.bin", outBytes, outError);
}

std::string ProcThreeTreeRuntime::GetVersion(std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return {};
    JSValue res = JS_UNDEFINED;
    if (!CallBridge(*m_Runtime, "getVersion", 0, nullptr, res, outError))
        return {};
    std::string version = JsValueToStdString(m_Runtime->Context(), res);
    JS_FreeValue(m_Runtime->Context(), res);
    return version;
}

bool ProcThreeTreeRuntime::GetCatalogMeta(CatalogMeta& outMeta, std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSValue res = JS_UNDEFINED;
    if (!CallBridge(*m_Runtime, "getCatalogMeta", 0, nullptr, res, outError))
        return false;
    const std::string jsonStr = JsValueToJson(m_Runtime->Context(), res);
    JS_FreeValue(m_Runtime->Context(), res);
    if (jsonStr.empty())
    {
        outError = "getCatalogMeta returned empty JSON";
        return false;
    }
    const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
    if (!j.is_object())
    {
        outError = "Failed to parse catalog metadata JSON";
        return false;
    }
    outMeta = {};
    outMeta.Total = j.value("total", 0u);
    if (j.contains("kinds")) outMeta.Kinds = ReadStringArray(j["kinds"]);
    if (j.contains("hangingPlants")) outMeta.HangingPlants = ReadStringArray(j["hangingPlants"]);
    if (j.contains("grassPresets")) outMeta.GrassPresets = ReadStringArray(j["grassPresets"]);
    if (j.contains("shaderPresets")) outMeta.ShaderPresets = ReadStringArray(j["shaderPresets"]);
    if (j.contains("collections") && j["collections"].is_array())
    {
        for (const auto& c : j["collections"])
        {
            CatalogCollectionInfo info{};
            info.Id = c.value("id", "");
            info.Label = c.value("label", "");
            info.Group = c.value("group", "");
            info.Count = c.value("count", 0u);
            outMeta.Collections.push_back(std::move(info));
        }
    }
    return true;
}

bool ProcThreeTreeRuntime::FilterCatalog(const CatalogFilterQuery& query, CatalogFilterResult& outResult,
                                         std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;

    nlohmann::json q;
    q["search"] = query.Search;
    q["kind"] = query.Kind;
    q["variant"] = query.Variant;
    q["category"] = query.Category;
    q["sort"] = query.Sort;
    q["tags"] = query.Tags;
    q["favourites"] = query.Favourites;
    q["onlyFavourites"] = query.OnlyFavourites;
    q["offset"] = query.Offset;
    q["limit"] = query.Limit;
    const std::string qStr = q.dump();

    JSContext* ctx = m_Runtime->Context();
    JSValue arg = JS_NewStringLen(ctx, qStr.data(), qStr.size());
    JSValueConst argv[1] = {arg};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "filterCatalog", 1, argv, res, outError);
    JS_FreeValue(ctx, arg);
    if (!ok)
        return false;
    const std::string jsonStr = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
    if (!j.is_object())
    {
        outError = "Failed to parse filterCatalog JSON";
        return false;
    }
    outResult = {};
    outResult.Total = j.value("total", 0u);
    if (j.contains("items") && j["items"].is_array())
    {
        outResult.Items.reserve(j["items"].size());
        for (const auto& item : j["items"])
            outResult.Items.push_back(ParseCatalogEntry(item));
    }
    return true;
}

bool ProcThreeTreeRuntime::GetRecipeDefaults(std::string_view species, std::string_view overridesJson,
                                             std::string& outRecipeJson, std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, species.data(), species.size());
    JSValue arg1 = JS_NewStringLen(ctx, overridesJson.data(), overridesJson.size());
    JSValueConst argv[2] = {arg0, arg1};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "getRecipeDefaults", 2, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    JS_FreeValue(ctx, arg1);
    if (!ok)
        return false;
    outRecipeJson = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    return !outRecipeJson.empty();
}

bool ProcThreeTreeRuntime::ResolveRecipe(std::string_view recipeJson, std::string& outResolvedJson,
                                         std::string& outError)
{
    if (IsVegetationRecipe(recipeJson))
        return ResolveVegetation(recipeJson, outResolvedJson, outError);
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, recipeJson.data(), recipeJson.size());
    JSValueConst argv[1] = {arg0};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "resolveRecipe", 1, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    if (!ok)
        return false;
    outResolvedJson = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    return !outResolvedJson.empty();
}

bool ProcThreeTreeRuntime::GetInspectorDescriptor(std::string_view recipeJson,
                                                  InspectorDescriptor& outDescriptor,
                                                  std::string& outError)
{
    if (IsVegetationRecipe(recipeJson))
        return DescribeVegetation(recipeJson, outDescriptor, outError);
    if (TryBuildSpecialInspectorDescriptor(recipeJson, outDescriptor))
    {
        outError.clear();
        return true;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, recipeJson.data(), recipeJson.size());
    JSValueConst argv[1] = {arg0};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "getInspectorDescriptor", 1, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    if (!ok)
        return false;
    const std::string jsonStr = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
    if (!j.is_object())
    {
        outError = "Failed to parse inspector descriptor JSON";
        return false;
    }

    outDescriptor = {};
    outDescriptor.Species = j.value("species", "English Oak");
    outDescriptor.CatalogId = FindCatalogIdBySpeciesLocked(outDescriptor.Species);
    outDescriptor.BotanicalName = j.value("botanicalName", "");
    outDescriptor.Kind = j.value("kind", "tree");
    outDescriptor.Seed = j.value("seed", 334);
    outDescriptor.IsCard = j.value("isCard", false);
    outDescriptor.IsRock = j.value("isRock", false);
    outDescriptor.IsNature = j.value("isNature", false);
    outDescriptor.IsRigid = j.value("isRigid", false);
    outDescriptor.HasPhenology = j.value("hasPhenology", false);
    outDescriptor.HasCutWood = j.value("hasCutWood", false);
    outDescriptor.HasShaderGraph = j.value("hasShaderGraph", false);
    if (j.contains("recipe"))
        outDescriptor.RecipeJson = j["recipe"].dump();

    if (j.contains("tabs") && j["tabs"].is_array())
    {
        for (const auto& t : j["tabs"])
        {
            InspectorTab tab{};
            tab.Id = t.value("id", "");
            tab.Label = t.value("label", "");
            if (t.contains("sections") && t["sections"].is_array())
            {
                for (const auto& s : t["sections"])
                {
                    InspectorSection sec{};
                    sec.Id = s.value("id", "");
                    sec.Title = s.value("title", "");
                    sec.Open = s.value("open", true);
                    if (s.contains("fields") && s["fields"].is_array())
                    {
                        for (const auto& f : s["fields"])
                        {
                            InspectorField field{};
                            field.Type = f.value("type", "");
                            field.Key = f.value("key", "");
                            field.Label = f.value("label", "");
                            field.Unit = f.value("unit", "");
                            field.Min = f.value("min", 0.0);
                            field.Max = f.value("max", 1.0);
                            field.Step = f.value("step", 0.01);
                            field.Scale = f.value("scale", 1.0);
                            if (f.contains("value"))
                            {
                                const auto& val = f["value"];
                                if (val.is_boolean()) field.BoolValue = val.get<bool>();
                                else if (val.is_number()) field.NumberValue = val.get<double>();
                                else if (val.is_string()) field.StringValue = val.get<std::string>();
                            }
                            if (f.contains("options") && f["options"].is_array())
                            {
                                for (const auto& opt : f["options"])
                                {
                                    field.Options.push_back(
                                        {opt.value("value", ""), opt.value("label", "")});
                                }
                            }
                            sec.Fields.push_back(std::move(field));
                        }
                    }
                    tab.Sections.push_back(std::move(sec));
                }
            }
            outDescriptor.Tabs.push_back(std::move(tab));
        }
    }
    return true;
}

bool ProcThreeTreeRuntime::GenerateAsset(std::string_view recipeJson, const GenerationOptions& options,
                                         GeneratedAsset& outAsset, std::string& outError)
{
    {
        const auto parsed = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
        if (parsed.is_object())
        {
            const auto assetKind = parsed.find("asset");
            if (assetKind != parsed.end() && *assetKind == "grassTile")
                return TryBuildGrassTileAsset(*this, recipeJson, options, outAsset, outError);
            if (assetKind != parsed.end() && *assetKind == "hangingPlant")
                return TryBuildHangingPlantAsset(*this, recipeJson, options, outAsset, outError);
        }
    }
    std::string fallbackReason;
    std::string nativeError;
    if (TryGenerateAssetNative(recipeJson, options, outAsset, fallbackReason, nativeError))
    {
        ApplyMatsynthOverrideIfRequested(recipeJson, options, outAsset);
        return true;
    }

    if (IsVegetationRecipe(recipeJson))
    {
        outError = nativeError;
        return false;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;

    nlohmann::json optsJson;
    optsJson["generateLODs"] = options.GenerateLODs;
    optsJson["lodProfile"] = options.LodProfile;
    optsJson["generateColliders"] = options.GenerateColliders;
    optsJson["colliderMode"] = options.ColliderMode;
    optsJson["generateMaps"] = options.GenerateMaps;
    const std::string optsStr = optsJson.dump();

    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, recipeJson.data(), recipeJson.size());
    JSValue arg1 = JS_NewStringLen(ctx, optsStr.data(), optsStr.size());
    JSValueConst argv[2] = {arg0, arg1};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "generateAsset", 2, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    JS_FreeValue(ctx, arg1);
    if (!ok)
        return false;

    outAsset = {};
    outAsset.Species = JsPropString(ctx, res, "species");
    outAsset.Kind = JsPropString(ctx, res, "kind");
    JSValue recipeVal = JS_GetPropertyStr(ctx, res, "recipe");
    outAsset.RecipeJson = JsValueToJson(ctx, recipeVal);
    JS_FreeValue(ctx, recipeVal);

    JSValue woodVal = JS_GetPropertyStr(ctx, res, "wood");
    std::vector<float> woodExtraParams;
    outAsset.Wood = ConvertJsGeometryToMesh(ctx, woodVal, "ProcThreeTreeWood", false, &woodExtraParams);
    JS_FreeValue(ctx, woodVal);

    JSValue foliageVal = JS_GetPropertyStr(ctx, res, "foliage");
    outAsset.Foliage = ConvertJsGeometryToMesh(ctx, foliageVal, "ProcThreeTreeFoliage", true);
    JS_FreeValue(ctx, foliageVal);

    // Attach upstream LOD chains onto Wood and Foliage meshes.
    JSValue lodsVal = JS_GetPropertyStr(ctx, res, "lods");
    if (IsJsArray(ctx, lodsVal))
    {
        const uint32_t lodCount = JsPropUint32(ctx, lodsVal, "length", 0u);
        for (uint32_t i = 0; i < lodCount; ++i)
        {
            JSValue lodObj = JS_GetPropertyUint32(ctx, lodsVal, i);
            JSValue lwVal = JS_GetPropertyStr(ctx, lodObj, "wood");
            JSValue lfVal = JS_GetPropertyStr(ctx, lodObj, "foliage");
            Mesh lw = ConvertJsGeometryToMesh(ctx, lwVal, "ProcThreeTreeWoodLOD", false);
            Mesh lf = ConvertJsGeometryToMesh(ctx, lfVal, "ProcThreeTreeFoliageLOD", true);
            JS_FreeValue(ctx, lwVal);
            JS_FreeValue(ctx, lfVal);
            JS_FreeValue(ctx, lodObj);

            if (!lw.Vertices.empty() && !lw.Indices.empty())
            {
                outAsset.Wood.ExtraLODs.push_back(std::move(lw.Indices));
                outAsset.Wood.ExtraLODVertices.push_back(std::move(lw.Vertices));
                outAsset.Wood.ExtraLODColor0.push_back(std::move(lw.Color0));
                outAsset.Wood.AuthoredLODs = true;
            }
            if (!lf.Vertices.empty() && !lf.Indices.empty())
            {
                outAsset.Foliage.ExtraLODs.push_back(std::move(lf.Indices));
                outAsset.Foliage.ExtraLODVertices.push_back(std::move(lf.Vertices));
                outAsset.Foliage.ExtraLODColor0.push_back(std::move(lf.Color0));
                outAsset.Foliage.AuthoredLODs = true;
            }
        }
    }
    JS_FreeValue(ctx, lodsVal);

    outAsset.Bounds = ComputeLhBounds(outAsset.Wood, outAsset.Foliage);

    JSValue barkVal = JS_GetPropertyStr(ctx, res, "barkMaps");
    outAsset.BarkMaps = ReadJsTextureSet(ctx, barkVal);
    JS_FreeValue(ctx, barkVal);

    JSValue leafVal = JS_GetPropertyStr(ctx, res, "leafMaps");
    outAsset.LeafMaps = ReadJsTextureSet(ctx, leafVal);
    JS_FreeValue(ctx, leafVal);

    JSValue cutVal = JS_GetPropertyStr(ctx, res, "cutMaps");
    outAsset.CutMaps = ReadJsTextureSet(ctx, cutVal);
    JS_FreeValue(ctx, cutVal);

    if (outAsset.CutMaps.HasData())
    {
        SplitCutWoodFromWood(outAsset.Wood, woodExtraParams, outAsset.CutWood);
    }

    outAsset.Combined = BuildCombinedMesh(outAsset.Wood, outAsset.Foliage, outAsset.CutWood);
    outAsset.Bounds = ComputeLhBounds(outAsset.Wood, outAsset.Foliage, outAsset.CutWood);

    JSValue colVal = JS_GetPropertyStr(ctx, res, "colliders");
    if (IsJsArray(ctx, colVal))
    {
        const uint32_t colCount = JsPropUint32(ctx, colVal, "length", 0u);
        for (uint32_t i = 0; i < colCount; ++i)
        {
            JSValue c = JS_GetPropertyUint32(ctx, colVal, i);
            CapsuleCollider cap{};
            cap.Part = JsPropString(ctx, c, "part");
            cap.Radius = static_cast<float>(JsPropDouble(ctx, c, "radius", 0.1));
            JSValue sVal = JS_GetPropertyStr(ctx, c, "start");
            JSValue eVal = JS_GetPropertyStr(ctx, c, "end");
            const std::string sJson = JsValueToJson(ctx, sVal);
            const std::string eJson = JsValueToJson(ctx, eVal);
            JS_FreeValue(ctx, sVal);
            JS_FreeValue(ctx, eVal);
            JS_FreeValue(ctx, c);
            const auto sj = nlohmann::json::parse(sJson, nullptr, false);
            const auto ej = nlohmann::json::parse(eJson, nullptr, false);
            if (sj.is_array() && sj.size() == 3)
                cap.Start = Mathematics::Vector3(sj[0].get<float>(), sj[1].get<float>(), -sj[2].get<float>());
            if (ej.is_array() && ej.size() == 3)
                cap.End = Mathematics::Vector3(ej[0].get<float>(), ej[1].get<float>(), -ej[2].get<float>());
            outAsset.Colliders.push_back(std::move(cap));
        }
    }
    JS_FreeValue(ctx, colVal);

    JSValue mpVal = JS_GetPropertyStr(ctx, res, "materialParams");
    if (JS_IsObject(mpVal))
    {
        outAsset.MatParams.LeafTransmission = static_cast<float>(JsPropDouble(ctx, mpVal, "leafTransmission", 1.0));
        outAsset.MatParams.UndersideMix = static_cast<float>(JsPropDouble(ctx, mpVal, "undersideMix", 0.0));
        outAsset.MatParams.BarkDepth = static_cast<float>(JsPropDouble(ctx, mpVal, "barkDepth", 0.011));
        outAsset.MatParams.AlphaCutoff = static_cast<float>(JsPropDouble(ctx, mpVal, "alphaCutoff", 0.43));
        outAsset.MatParams.LeafOpacity = static_cast<float>(JsPropDouble(ctx, mpVal, "leafOpacity", 1.0));
        outAsset.MatParams.BothFaces = JsPropBool(ctx, mpVal, "bothFaces", false);
        outAsset.MatParams.IsRock = JsPropBool(ctx, mpVal, "isRock", false);
        outAsset.MatParams.IsNature = JsPropBool(ctx, mpVal, "isNature", false);
        outAsset.MatParams.IsRigid = JsPropBool(ctx, mpVal, "isRigid", false);
        outAsset.MatParams.IsCard = JsPropBool(ctx, mpVal, "isCard", false);
        outAsset.MatParams.IsMineral = JsPropBool(ctx, mpVal, "isMineral", false);
        outAsset.MatParams.DisableLeafFlutter = JsPropBool(ctx, mpVal, "disableLeafFlutter", false);
        outAsset.MatParams.MineralClarity = static_cast<float>(JsPropDouble(ctx, mpVal, "mineralClarity", 0.0));
        outAsset.MatParams.MineralPages = static_cast<float>(JsPropDouble(ctx, mpVal, "mineralPages", 0.0));
        outAsset.MatParams.MineralFacets = static_cast<float>(JsPropDouble(ctx, mpVal, "mineralFacets", 0.0));
        outAsset.MatParams.HasVertexColorsWood = JsPropBool(ctx, mpVal, "hasVertexColorsWood", false);
        outAsset.MatParams.HasVertexColorsFoliage = JsPropBool(ctx, mpVal, "hasVertexColorsFoliage", false);
        outAsset.MatParams.HasCutWood = JsPropBool(ctx, mpVal, "hasCutWood", false);
        outAsset.MatParams.Height = static_cast<float>(JsPropDouble(ctx, mpVal, "height", 10.0));
        outAsset.MatParams.Unlit = JsPropBool(ctx, mpVal, "unlit", false);
        outAsset.MatParams.PetalUvMode = static_cast<float>(JsPropDouble(ctx, mpVal, "petalUvMode", 0.0));
        JSValue ucVal = JS_GetPropertyStr(ctx, mpVal, "underColour");
        const auto uc = nlohmann::json::parse(JsValueToJson(ctx, ucVal), nullptr, false);
        JS_FreeValue(ctx, ucVal);
        if (uc.is_array() && uc.size() == 3)
            outAsset.MatParams.UnderColour = {uc[0].get<float>(), uc[1].get<float>(), uc[2].get<float>()};
    }
    JS_FreeValue(ctx, mpVal);

    if (!outAsset.MatParams.IsRock && !outAsset.MatParams.IsNature && !outAsset.MatParams.IsCard)
    {
        bool weldEnabled = true;
        float weldRadius = 1.0f;
        const auto parsedWeld = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
        if (parsedWeld.is_object())
        {
            if (auto it = parsedWeld.find("branchCollarWeld"); it != parsedWeld.end() && it->is_boolean())
                weldEnabled = it->get<bool>();
            if (auto it = parsedWeld.find("branchCollarWeldRadius"); it != parsedWeld.end() && it->is_number())
                weldRadius = std::clamp(it->get<float>(), 0.3f, 2.5f);
        }
        if (weldEnabled)
        {
            BranchCollarWeldOptions weldOpts{};
            weldOpts.PreserveVertexColors = outAsset.MatParams.HasVertexColorsWood;
            weldOpts.RadiusScale = weldRadius;
            const BranchCollarWeldStats weldStats = WeldBranchCollars(outAsset.Wood, weldOpts);
            if (weldStats.WeldedBranches > 0u)
            {
                outAsset.Combined = BuildCombinedMesh(outAsset.Wood, outAsset.Foliage, outAsset.CutWood);
                outAsset.Bounds = ComputeLhBounds(outAsset.Wood, outAsset.Foliage, outAsset.CutWood);
            }
        }
    }

    JSValue stVal = JS_GetPropertyStr(ctx, res, "stats");
    if (JS_IsObject(stVal))
    {
        outAsset.Stats.Leaves = JsPropUint32(ctx, stVal, "leaves", 0u);
        outAsset.Stats.WoodVertices = static_cast<uint32_t>(outAsset.Wood.Vertices.size());
        outAsset.Stats.WoodTriangles = static_cast<uint32_t>(outAsset.Wood.Indices.size() / 3u);
        outAsset.Stats.FoliageVertices = JsPropUint32(ctx, stVal, "foliageVertices", 0u);
        outAsset.Stats.FoliageTriangles = JsPropUint32(ctx, stVal, "foliageTriangles", 0u);
        outAsset.Stats.TotalTriangles =
            outAsset.Stats.WoodTriangles +
            static_cast<uint32_t>(outAsset.CutWood.Indices.size() / 3u) +
            outAsset.Stats.FoliageTriangles;
        outAsset.Stats.LodCount = JsPropUint32(ctx, stVal, "lodCount", 0u);
    }
    JS_FreeValue(ctx, stVal);

    JS_FreeValue(ctx, res);
    outAsset.Backend = "js-studio";
    if (options.GenerateMaps)
    {
        const bool barkPbr = FinishTextureSetWithPbr(outAsset.BarkMaps, false, outAsset.MatParams.IsRock, false);
        const bool leafPbr = FinishTextureSetWithPbr(outAsset.LeafMaps, true, false, false);
        const bool cutPbr = outAsset.CutMaps.HasData()
                                ? FinishTextureSetWithPbr(outAsset.CutMaps, false, false, false)
                                : false;
        outAsset.PbrFinished = barkPbr || leafPbr || cutPbr;
    }
    ApplyMatsynthOverrideIfRequested(recipeJson, options, outAsset);
    return true;
}

bool ProcThreeTreeRuntime::DescribeTree(std::string_view promptText, DescribeResult& outResult,
                                        std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;

    std::vector<uint8_t> modelBytes;
    if (!m_DescribeModelLoaded && !LoadDescribeModelBytesLocked(modelBytes, outError))
        return false;

    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, promptText.data(), promptText.size());
    JSValue arg1 = m_DescribeModelLoaded
                       ? JS_UNDEFINED
                       : JS_NewUint8ArrayCopy(ctx, modelBytes.data(), modelBytes.size());
    JSValueConst argv[2] = {arg0, arg1};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "describeTree", m_DescribeModelLoaded ? 1 : 2, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    JS_FreeValue(ctx, arg1);
    if (!ok)
        return false;
    m_DescribeModelLoaded = true;

    const std::string jsonStr = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
    if (!j.is_object())
    {
        outError = "Failed to parse describeTree response";
        return false;
    }
    outResult = {};
    outResult.Species = j.value("species", "English Oak");
    if (j.contains("recipe"))
        outResult.RecipeJson = j["recipe"].dump();
    if (j.contains("interpretation"))
        outResult.Interpretation = ReadStringArray(j["interpretation"]);
    return true;
}

bool ProcThreeTreeRuntime::GenerateHangingPlant(std::string_view configJson, HangingPlantAsset& outAsset,
                                                std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, configJson.data(), configJson.size());
    JSValueConst argv[1] = {arg0};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "generateHangingPlant", 1, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    if (!ok)
        return false;
    if (JS_IsNull(res) || JS_IsUndefined(res))
    {
        JS_FreeValue(ctx, res);
        outError = "Hanging plant produced no geometry for the given configuration";
        return false;
    }
    outAsset = {};
    JSValue fVal = JS_GetPropertyStr(ctx, res, "foliage");
    outAsset.Foliage = ConvertJsGeometryToMesh(ctx, fVal, "ProcThreeTreeHanging", true);
    JS_FreeValue(ctx, fVal);
    JSValue mVal = JS_GetPropertyStr(ctx, res, "leafMaps");
    outAsset.LeafMaps = ReadJsTextureSet(ctx, mVal);
    JS_FreeValue(ctx, mVal);
    if (outAsset.LeafMaps.HasData())
        FinishTextureSetWithPbr(outAsset.LeafMaps, true, false, false);
    outAsset.Bounds = ComputeLhBounds(Mesh{}, outAsset.Foliage);
    JSValue stVal = JS_GetPropertyStr(ctx, res, "stats");
    if (JS_IsObject(stVal))
    {
        outAsset.Leaves = JsPropUint32(ctx, stVal, "leaves", 0u);
        outAsset.Flowers = JsPropUint32(ctx, stVal, "flowers", 0u);
        outAsset.Triangles = JsPropUint32(ctx, stVal, "triangles", 0u);
    }
    JS_FreeValue(ctx, stVal);
    JS_FreeValue(ctx, res);
    return true;
}

bool ProcThreeTreeRuntime::GenerateGrassTile(std::string_view configJson, GrassTileAsset& outAsset,
                                             std::string& outError)
{
    std::string fallbackReason;
    if (TryGenerateGrassTileNative(configJson, outAsset, fallbackReason))
        return true;

    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, configJson.data(), configJson.size());
    JSValueConst argv[1] = {arg0};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "generateGrassTile", 1, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    if (!ok)
        return false;
    outAsset = {};
    JSValue gVal = JS_GetPropertyStr(ctx, res, "ground");
    outAsset.Ground = ConvertJsGeometryToMesh(ctx, gVal, "ProcThreeTreeGrassGround", false);
    JS_FreeValue(ctx, gVal);
    JSValue fVal = JS_GetPropertyStr(ctx, res, "foliage");
    outAsset.Foliage = ConvertJsGeometryToMesh(ctx, fVal, "ProcThreeTreeGrassBlades", true);
    JS_FreeValue(ctx, fVal);
    JSValue mVal = JS_GetPropertyStr(ctx, res, "groundMaps");
    outAsset.GroundMaps = ReadJsTextureSet(ctx, mVal);
    JS_FreeValue(ctx, mVal);
    if (outAsset.GroundMaps.HasData())
        FinishTextureSetWithPbr(outAsset.GroundMaps, false, false, true);
    outAsset.Bounds = ComputeLhBounds(outAsset.Ground, outAsset.Foliage);
    JSValue stVal = JS_GetPropertyStr(ctx, res, "stats");
    if (JS_IsObject(stVal))
    {
        outAsset.Blades = JsPropUint32(ctx, stVal, "blades", 0u);
        outAsset.Triangles = JsPropUint32(ctx, stVal, "triangles", 0u);
    }
    JS_FreeValue(ctx, stVal);
    JS_FreeValue(ctx, res);
    return true;
}

bool ProcThreeTreeRuntime::PlanForest(std::string_view configJson, ForestPlanResult& outPlan,
                                      std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, configJson.data(), configJson.size());
    JSValueConst argv[1] = {arg0};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "planForest", 1, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    if (!ok)
        return false;
    const std::string jsonStr = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
    if (!j.is_object())
    {
        outError = "Failed to parse planForest JSON";
        return false;
    }
    outPlan = {};
    outPlan.Seed = j.value("seed", 734);
    if (j.contains("placements") && j["placements"].is_array())
    {
        for (const auto& p : j["placements"])
        {
            ForestPlacement fp{};
            fp.Species = p.value("species", "English Oak");
            fp.Seed = p.value("seed", 0);
            fp.Variant = p.value("variant", "");
            if (p.contains("position") && p["position"].is_array() && p["position"].size() == 3)
            {
                fp.Position = Mathematics::Vector3(p["position"][0].get<float>(),
                                                   p["position"][1].get<float>(),
                                                   -p["position"][2].get<float>());
            }
            fp.RotationY = -p.value("rotationY", 0.0f);
            fp.Scale = p.value("scale", 1.0f);
            if (p.contains("recipe"))
                fp.RecipeJson = p["recipe"].dump();
            outPlan.Placements.push_back(std::move(fp));
        }
    }
    return true;
}

bool ProcThreeTreeRuntime::GetShaderPresets(std::vector<ShaderPresetInfo>& outPresets, std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue res = JS_UNDEFINED;
    if (!CallBridge(*m_Runtime, "getShaderPresets", 0, nullptr, res, outError))
        return false;
    const std::string jsonStr = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
    if (!j.is_array())
    {
        outError = "Failed to parse getShaderPresets JSON";
        return false;
    }
    outPresets.clear();
    for (const auto& item : j)
    {
        ShaderPresetInfo info{};
        info.Id = item.value("id", "");
        info.Name = item.value("name", "");
        if (item.contains("graph"))
            info.GraphJson = item["graph"].dump(2);
        outPresets.push_back(std::move(info));
    }
    return true;
}

bool ProcThreeTreeRuntime::CompileShaderGraph(std::string_view graphJson, std::string& outCompiledJson,
                                              std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, graphJson.data(), graphJson.size());
    JSValueConst argv[1] = {arg0};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "compileShaderGraph", 1, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    if (!ok)
        return false;
    outCompiledJson = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    return !outCompiledJson.empty();
}

bool ProcThreeTreeRuntime::CompareStudy(std::string_view recipeJson, std::string& outComparisonJson,
                                        std::string& outError)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, recipeJson.data(), recipeJson.size());
    JSValueConst argv[1] = {arg0};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "compareStudy", 1, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    if (!ok)
        return false;
    outComparisonJson = JsValueToJson(ctx, res);
    JS_FreeValue(ctx, res);
    return !outComparisonJson.empty();
}

bool ProcThreeTreeRuntime::ExportAsset(std::string_view recipeJson, std::string_view format,
                                       std::string_view optionsJson, ExportResult& outResult,
                                       std::string& outError)
{
    if (IsVegetationRecipe(recipeJson))
        return ExportNativeAsset(recipeJson, format, optionsJson, outResult, outError);
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!EnsureInitializedLocked(outError))
        return false;
    JSContext* ctx = m_Runtime->Context();
    JSValue arg0 = JS_NewStringLen(ctx, recipeJson.data(), recipeJson.size());
    JSValue arg1 = JS_NewStringLen(ctx, format.data(), format.size());
    JSValue arg2 = JS_NewStringLen(ctx, optionsJson.data(), optionsJson.size());
    JSValueConst argv[3] = {arg0, arg1, arg2};
    JSValue res = JS_UNDEFINED;
    const bool ok = CallBridge(*m_Runtime, "exportAsset", 3, argv, res, outError);
    JS_FreeValue(ctx, arg0);
    JS_FreeValue(ctx, arg1);
    JS_FreeValue(ctx, arg2);
    if (!ok)
        return false;

    outResult = {};
    outResult.Format = JsPropString(ctx, res, "format");
    outResult.Text = JsPropString(ctx, res, "text");
    outResult.Mtl = JsPropString(ctx, res, "mtl");
    JSValue barkVal = JS_GetPropertyStr(ctx, res, "barkMaps");
    outResult.BarkMaps = ReadJsTextureSet(ctx, barkVal);
    JS_FreeValue(ctx, barkVal);
    JSValue leafVal = JS_GetPropertyStr(ctx, res, "leafMaps");
    outResult.LeafMaps = ReadJsTextureSet(ctx, leafVal);
    JS_FreeValue(ctx, leafVal);
    JS_FreeValue(ctx, res);
    return true;
}

int32_t ProcThreeTreeRuntime::FindCatalogIdBySpecies(std::string_view species)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return FindCatalogIdBySpeciesLocked(species);
}

int32_t ProcThreeTreeRuntime::FindCatalogIdBySpeciesLocked(std::string_view species)
{
    if (species.empty())
        return -1;
    if (!m_SpeciesCatalogIdsLoaded)
    {
        std::string err;
        if (!EnsureInitializedLocked(err))
            return -1;
        JSContext* ctx = m_Runtime->Context();
        const std::string queryJson = R"({"limit":0})";
        JSValue arg = JS_NewStringLen(ctx, queryJson.data(), queryJson.size());
        JSValueConst argv[1] = {arg};
        JSValue res = JS_UNDEFINED;
        const bool ok = CallBridge(*m_Runtime, "filterCatalog", 1, argv, res, err);
        JS_FreeValue(ctx, arg);
        if (!ok)
            return -1;
        const std::string jsonStr = JsValueToJson(ctx, res);
        JS_FreeValue(ctx, res);
        const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
        if (!j.is_object() || !j.contains("items") || !j["items"].is_array())
            return -1;
        m_SpeciesCatalogIds.Clear();
        for (const auto& item : j["items"])
        {
            const std::string name = item.value("name", "");
            const int32_t id = item.value("id", -1);
            if (!name.empty() && id >= 0)
                m_SpeciesCatalogIds.InsertOrAssign(name, id);
        }
        m_SpeciesCatalogIdsLoaded = true;
    }
    const int32_t* found = m_SpeciesCatalogIds.Find(std::string(species));
    return found ? *found : -1;
}
#else // !GE_PROCTHREETREE_HAS_JS_RUNTIME

bool ProcThreeTreeRuntime::EnsureInitialized(std::string& /*outError*/)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    EnsureNativeBackendConfigured();
    m_Initialized = true;
    return true;
}

std::string ProcThreeTreeRuntime::GetVersion(std::string& outError)
{
    EnsureNativeBackendConfigured();
    outError.clear();
    return "2.19.0-native";
}

bool ProcThreeTreeRuntime::GetCatalogMeta(CatalogMeta& outMeta, std::string& outError)
{
    outError.clear();
    return GetNativeCatalogMeta(outMeta);
}

bool ProcThreeTreeRuntime::FilterCatalog(const CatalogFilterQuery& query, CatalogFilterResult& outResult,
                                         std::string& outError)
{
    outError.clear();
    return FilterNativeCatalog(query, outResult);
}

bool ProcThreeTreeRuntime::GetRecipeDefaults(std::string_view species, std::string_view overridesJson,
                                             std::string& outRecipeJson, std::string& outError)
{
    return GetNativeRecipeDefaults(species, overridesJson, outRecipeJson, outError);
}

bool ProcThreeTreeRuntime::ResolveRecipe(std::string_view recipeJson, std::string& outResolvedJson,
                                         std::string& outError)
{
    if (IsVegetationRecipe(recipeJson))
        return ResolveVegetation(recipeJson, outResolvedJson, outError);
    return ResolveNativeRecipe(recipeJson, outResolvedJson, outError);
}

bool ProcThreeTreeRuntime::GetInspectorDescriptor(std::string_view recipeJson,
                                                  InspectorDescriptor& outDescriptor,
                                                  std::string& outError)
{
    if (IsVegetationRecipe(recipeJson))
        return DescribeVegetation(recipeJson, outDescriptor, outError);
    if (TryBuildSpecialInspectorDescriptor(recipeJson, outDescriptor))
    {
        outError.clear();
        return true;
    }
    if (!GetNativeInspectorDescriptor(recipeJson, outDescriptor, outError))
        return false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    outDescriptor.CatalogId = FindCatalogIdBySpeciesLocked(outDescriptor.Species);
    return true;
}

bool ProcThreeTreeRuntime::GenerateAsset(std::string_view recipeJson, const GenerationOptions& options,
                                         GeneratedAsset& outAsset, std::string& outError)
{
    {
        const auto parsed = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
        if (parsed.contains("asset") && parsed["asset"] == "grassTile")
            return TryBuildGrassTileAsset(*this, recipeJson, options, outAsset, outError);
    }
    std::string fallbackReason;
    if (TryGenerateAssetNative(recipeJson, options, outAsset, fallbackReason, outError))
    {
        ApplyMatsynthOverrideIfRequested(recipeJson, options, outAsset);
        return true;
    }
    if (outError.empty())
        outError = fallbackReason.empty() ? "Requires desktop JS studio runtime" : fallbackReason;
    return false;
}

bool ProcThreeTreeRuntime::DescribeTree(std::string_view /*promptText*/, DescribeResult& /*outResult*/,
                                        std::string& outError)
{
    outError = "Requires desktop JS studio runtime";
    return false;
}

bool ProcThreeTreeRuntime::GenerateHangingPlant(std::string_view /*configJson*/, HangingPlantAsset& /*outAsset*/,
                                                std::string& outError)
{
    outError = "Requires desktop JS studio runtime";
    return false;
}

bool ProcThreeTreeRuntime::GenerateGrassTile(std::string_view configJson, GrassTileAsset& outAsset,
                                             std::string& outError)
{
    std::string fallbackReason;
    if (TryGenerateGrassTileNative(configJson, outAsset, fallbackReason))
        return true;
    outError = fallbackReason.empty() ? "Requires desktop JS studio runtime" : fallbackReason;
    return false;
}

bool ProcThreeTreeRuntime::PlanForest(std::string_view configJson, ForestPlanResult& outPlan,
                                      std::string& outError)
{
    return PlanNativeForest(configJson, outPlan, outError);
}

bool ProcThreeTreeRuntime::GetShaderPresets(std::vector<ShaderPresetInfo>& outPresets, std::string& outError)
{
    outPresets.clear();
    outError = "Requires desktop JS studio runtime";
    return false;
}

bool ProcThreeTreeRuntime::CompileShaderGraph(std::string_view /*graphJson*/, std::string& /*outCompiledJson*/,
                                              std::string& outError)
{
    outError = "Requires desktop JS studio runtime";
    return false;
}

bool ProcThreeTreeRuntime::CompareStudy(std::string_view /*recipeJson*/, std::string& /*outComparisonJson*/,
                                        std::string& outError)
{
    outError = "Requires desktop JS studio runtime";
    return false;
}

bool ProcThreeTreeRuntime::ExportAsset(std::string_view recipeJson, std::string_view format,
                                       std::string_view optionsJson, ExportResult& outResult,
                                       std::string& outError)
{
    return ExportNativeAsset(recipeJson, format, optionsJson, outResult, outError);
}

int32_t ProcThreeTreeRuntime::FindCatalogIdBySpecies(std::string_view species)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return FindCatalogIdBySpeciesLocked(species);
}

int32_t ProcThreeTreeRuntime::FindCatalogIdBySpeciesLocked(std::string_view species)
{
    if (species.empty())
        return -1;
    if (!m_SpeciesCatalogIdsLoaded)
    {
        CatalogFilterResult all{};
        if (!FilterNativeCatalog(CatalogFilterQuery{}, all))
            return -1;
        m_SpeciesCatalogIds.Clear();
        for (const CatalogEntry& entry : all.Items)
        {
            if (!entry.Name.empty() && entry.Id >= 0)
                m_SpeciesCatalogIds.InsertOrAssign(entry.Name, entry.Id);
        }
        m_SpeciesCatalogIdsLoaded = true;
    }
    const int32_t* found = m_SpeciesCatalogIds.Find(std::string(species));
    return found ? *found : -1;
}

#endif // GE_PROCTHREETREE_HAS_JS_RUNTIME

} // namespace GameEngine::ProcThreeTree
