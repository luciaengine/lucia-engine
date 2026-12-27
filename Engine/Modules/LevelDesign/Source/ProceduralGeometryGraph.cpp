#include "LevelDesign/ProceduralGeometryGraph.h"

#include "LevelDesign/MeshOps.h"
#include "LevelDesign/SdfModel.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector2.h"
#include "Noise/ValueNoise2D.h"
#include "Types/FlatMap.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>

namespace GameEngine::LevelDesign
{

namespace
{

using nlohmann::json;

constexpr float32 kPi = 3.14159265358979323846f;
constexpr float32 kDegToRad = kPi / 180.0f;

uint32 HashU32(uint32 x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

uint32 CombineSeed(uint32 a, uint32 b)
{
    return HashU32(a ^ (b + 0x9E3779B9u + (a << 6) + (a >> 2)));
}

float32 HashFloat01(uint32 seed, uint32 salt)
{
    return static_cast<float32>(HashU32(CombineSeed(seed, salt)) & 0x00FFFFFFu) / 16777215.0f;
}

float32 HashSigned(uint32 seed, uint32 salt)
{
    return HashFloat01(seed, salt) * 2.0f - 1.0f;
}

Mathematics::Quaternion QuaternionFromEulerDegrees(const Mathematics::Vector3& deg)
{
    const auto qy = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, deg.y * kDegToRad);
    const auto qx = Mathematics::Quaternion::FromAxisAngle({1.0f, 0.0f, 0.0f}, deg.x * kDegToRad);
    const auto qz = Mathematics::Quaternion::FromAxisAngle({0.0f, 0.0f, 1.0f}, deg.z * kDegToRad);
    return (qy * qx * qz).Normalized();
}

bool ReadFloat(const json& value, float32& result)
{
    if (value.is_string())
        return ParseStrictDecimalFloat(value.get_ref<const std::string&>(), result);
    if (!value.is_number() || !RoundsToFiniteFloat(value.get<double>()))
        return false;
    result = value.get<float32>();
    return true;
}

float32 ParamFloat(const json& params, const char* key, float32 fallback)
{
    const auto it = params.find(key);
    float32 value;
    return it != params.end() && ReadFloat(*it, value) ? value : fallback;
}

uint32 ParamUint(const json& params, const char* key, uint32 fallback)
{
    const auto it = params.find(key);
    if (it == params.end())
        return fallback;
    // A double represents every possible 32-bit seed exactly.
    double value;
    if (it->is_number())
        value = it->get<double>();
    else if (!it->is_string() || !ParseStrictDecimal(it->get_ref<const std::string&>(), value))
        return fallback;
    uint32 whole;
    return Math::TryFloorToInteger(value, whole) && whole == value ? whole : fallback;
}

// Bound the whole grid so long, narrow planes can use more subdivisions on one axis.
constexpr uint32 kPrimitiveCellBudget = 1024u * 1024u;

struct PrimitiveGrid
{
    uint32 Columns;
    uint32 Rows;
};

PrimitiveGrid BoundedGrid(PrimitiveGrid requested, PrimitiveGrid fallback)
{
    const uint64 cells = static_cast<uint64>(requested.Columns) * requested.Rows;
    return cells <= kPrimitiveCellBudget ? requested : fallback;
}

uint32 PrimitiveSubdivisions(const json& params, const char* key, uint32 minimum, uint32 fallback)
{
    // Allow room for up to eight vertices per segment or stair.
    const uint32 count = ParamUint(params, key, fallback);
    return count > kPrimitiveCellBudget / 8u ? fallback : std::max(minimum, count);
}

uint32 SurfaceSampleCount(float32 extent, float32 spacing)
{
    uint32 count;
    return Math::TryFloorToInteger((extent * 2.0f) / spacing, count) ? std::max(1u, count) : 0u;
}

bool ParamBool(const json& params, const char* key, bool fallback)
{
    if (!params.is_object())
        return fallback;
    const auto it = params.find(key);
    if (it == params.end())
        return fallback;
    if (it->is_boolean())
        return it->get<bool>();
    if (it->is_number())
        return it->get<double>() != 0.0;
    if (it->is_string())
    {
        const std::string s = it->get<std::string>();
        return s == "true" || s == "1";
    }
    return fallback;
}

std::string ParamString(const json& params, const char* key, std::string fallback = {})
{
    if (!params.is_object())
        return fallback;
    const auto it = params.find(key);
    if (it == params.end() || !it->is_string())
        return fallback;
    return it->get<std::string>();
}

Mathematics::Vector3 ParamVec3(const json& params, const char* prefix, Mathematics::Vector3 fallback)
{
    if (!params.is_object())
        return fallback;
    const auto it = params.find(prefix);
    if (it != params.end() && it->is_array() && it->size() >= 3)
    {
        ReadFloat((*it)[0], fallback.x);
        ReadFloat((*it)[1], fallback.y);
        ReadFloat((*it)[2], fallback.z);
        return fallback;
    }
    const std::string p(prefix);
    return {
        ParamFloat(params, (p + "X").c_str(), fallback.x),
        ParamFloat(params, (p + "Y").c_str(), fallback.y),
        ParamFloat(params, (p + "Z").c_str(), fallback.z),
    };
}

PolyMesh TransformPolyMesh(const PolyMesh& src,
                           const Mathematics::Vector3& translation,
                           const Mathematics::Quaternion& rotation,
                           const Mathematics::Vector3& scale)
{
    PolyMesh out = src;
    for (Mathematics::Vector3& p : out.Positions)
    {
        const Mathematics::Vector3 scaled{p.x * scale.x, p.y * scale.y, p.z * scale.z};
        const Mathematics::Vector3 rotated = rotation.Rotate(scaled);
        p = {rotated.x + translation.x, rotated.y + translation.y, rotated.z + translation.z};
    }
    const float32 det = scale.x * scale.y * scale.z;
    if (det < 0.0f)
        out = FlipNormals(out);
    return out;
}

PolyMesh MergePolyMeshes(const PolyMesh& a, const PolyMesh& b)
{
    if (a.Empty())
        return b;
    if (b.Empty())
        return a;

    PolyMesh out = a;
    const uint32 basePos = static_cast<uint32>(out.Positions.size());
    const uint32 baseCorner = static_cast<uint32>(out.Corners.size());
    const uint32 baseMat = static_cast<uint32>(out.Materials.size());

    out.Positions.insert(out.Positions.end(), b.Positions.begin(), b.Positions.end());
    for (uint32 idx : b.Corners)
        out.Corners.push_back(basePos + idx);
    out.Materials.insert(out.Materials.end(), b.Materials.begin(), b.Materials.end());

    for (PolyFace face : b.Faces)
    {
        face.FirstCorner += baseCorner;
        if (!b.Materials.empty())
            face.MaterialSlot += baseMat;
        out.Faces.push_back(face);
    }

    if (!out.CornerUvs.empty() || !b.CornerUvs.empty())
    {
        out.CornerUvs.resize(baseCorner, {0.0f, 0.0f});
        if (b.CornerUvs.size() == b.Corners.size())
            out.CornerUvs.insert(out.CornerUvs.end(), b.CornerUvs.begin(), b.CornerUvs.end());
        else
            out.CornerUvs.resize(out.Corners.size(), {0.0f, 0.0f});
    }
    return out;
}

std::vector<uint32> AllFaceIndices(const PolyMesh& mesh)
{
    std::vector<uint32> indices(mesh.Faces.size());
    std::iota(indices.begin(), indices.end(), 0u);
    return indices;
}

std::vector<uint32> SelectFaceIndices(const PolyMesh& mesh, const json& params)
{
    const auto it = params.find("faces");
    if (it != params.end() && it->is_array() && !it->empty())
    {
        std::vector<uint32> out;
        for (const auto& entry : *it)
        {
            if (entry.is_number_unsigned() || entry.is_number_integer())
            {
                const int64 v = entry.get<int64>();
                if (v >= 0 && static_cast<size_t>(v) < mesh.Faces.size())
                    out.push_back(static_cast<uint32>(v));
            }
        }
        if (!out.empty())
            return out;
    }
    return AllFaceIndices(mesh);
}

struct NodeRecord
{
    std::string Id;
    std::string TypeId;
    json Parameters;
};

struct LinkRecord
{
    std::string SourceNodeId;
    std::string SourcePinId;
    std::string TargetNodeId;
    std::string TargetPinId;
};

struct NodeOutput
{
    PolyMesh Mesh;
    SdfField Sdf;
    std::vector<ProceduralPoint> Points;
    std::vector<ProceduralInstance> Instances;
    std::string MaterialPath;
};

struct EvaluatorState
{
    FlatMap<std::string, NodeRecord> Nodes;
    std::vector<LinkRecord> Links;
    FlatMap<std::string, std::unique_ptr<NodeOutput>> Cache;
    std::unordered_set<std::string> Visiting;
    const ProceduralEvalContext* Context = nullptr;
    std::vector<std::string> Diagnostics;

    std::vector<const LinkRecord*> IncomingLinks(const std::string& targetNodeId,
                                                 std::string_view targetPinId = {}) const
    {
        std::vector<const LinkRecord*> out;
        for (const LinkRecord& link : Links)
        {
            if (link.TargetNodeId != targetNodeId)
                continue;
            if (!targetPinId.empty() && link.TargetPinId != targetPinId)
                continue;
            out.push_back(&link);
        }
        return out;
    }

    const NodeOutput* EvaluateNode(const std::string& nodeId);
};

float32 SampleGround(const ProceduralEvalContext& ctx, float32 x, float32 z)
{
    if (ctx.SampleSurface)
    {
        const ProceduralSurfaceSample s = ctx.SampleSurface(x, z);
        if (s.Valid)
            return s.Height;
    }
    if (ctx.SampleSurfaceHeight)
        return ctx.SampleSurfaceHeight(x, z);
    return ctx.BoundsOrigin.y;
}

ProceduralSurfaceSample SampleSurfaceFull(const ProceduralEvalContext& ctx, float32 x, float32 z)
{
    if (ctx.SampleSurface)
        return ctx.SampleSurface(x, z);

    ProceduralSurfaceSample sample{};
    if (!ctx.SampleSurfaceHeight)
    {
        sample.Height = ctx.BoundsOrigin.y;
        return sample;
    }

    constexpr float32 kStep = 0.5f;
    const float32 hC = ctx.SampleSurfaceHeight(x, z);
    const float32 hPx = ctx.SampleSurfaceHeight(x + kStep, z);
    const float32 hNx = ctx.SampleSurfaceHeight(x - kStep, z);
    const float32 hPz = ctx.SampleSurfaceHeight(x, z + kStep);
    const float32 hNz = ctx.SampleSurfaceHeight(x, z - kStep);

    const float32 dhdx = (hPx - hNx) / (2.0f * kStep);
    const float32 dhdz = (hPz - hNz) / (2.0f * kStep);
    const float32 invLen = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);

    sample.Height = hC;
    sample.Normal = {-dhdx * invLen, invLen, -dhdz * invLen};
    sample.SlopeDegrees = std::atan(std::hypot(dhdx, dhdz)) * (180.0f / kPi);
    sample.Curvature = (hC - 0.25f * (hPx + hNx + hPz + hNz)) / kStep;
    sample.Valid = true;
    return sample;
}

Mathematics::Quaternion RotationFromUpAligned(const Mathematics::Quaternion& baseRot,
                                              const Mathematics::Vector3& targetNormal,
                                              float32 alignStrength)
{
    const float32 strength = Math::Clamp01(alignStrength);
    if (strength <= 1.0e-4f)
        return baseRot;

    const float32 nLen = targetNormal.Length();
    if (nLen <= 1.0e-5f)
        return baseRot;
    const Mathematics::Vector3 up{0.0f, 1.0f, 0.0f};
    const Mathematics::Vector3 n = targetNormal * (1.0f / nLen);
    const float32 dot = std::clamp(up.x * n.x + up.y * n.y + up.z * n.z, -1.0f, 1.0f);
    if (dot >= 0.9999f)
        return baseRot;

    Mathematics::Vector3 axis{up.y * n.z - up.z * n.y,
                              up.z * n.x - up.x * n.z,
                              up.x * n.y - up.y * n.x};
    float32 axisLen = axis.Length();
    if (axisLen <= 1.0e-5f)
        axis = {1.0f, 0.0f, 0.0f};
    else
        axis = axis * (1.0f / axisLen);

    const float32 angle = std::acos(dot) * strength;
    return (Mathematics::Quaternion::FromAxisAngle(axis, angle) * baseRot).Normalized();
}

void ApplySurfaceToPoint(ProceduralPoint& pt, const ProceduralSurfaceSample& sample,
                         float32 heightOffset, float32 alignStrength)
{
    pt.Position.y = sample.Height + heightOffset;
    pt.Normal = sample.Normal;
    pt.SlopeDegrees = sample.SlopeDegrees;
    pt.Curvature = sample.Curvature;
    pt.TerrainLayerWeights = sample.SplatWeights;
    pt.DominantTerrainLayer = sample.DominantMaterialSlot;
    if (alignStrength > 1.0e-4f)
        pt.Rotation = RotationFromUpAligned(pt.Rotation, sample.Normal, alignStrength);
}

std::vector<std::string> SplitLowerTokens(std::string_view csv)
{
    std::vector<std::string> tokens;
    size_t start = 0;
    while (start <= csv.size())
    {
        const size_t comma = csv.find(',', start);
        const std::string_view part = (comma == std::string_view::npos)
            ? csv.substr(start)
            : csv.substr(start, comma - start);
        const std::string trimmed = ToLowerAscii(TrimWhitespace(std::string(part)));
        if (!trimmed.empty())
            tokens.push_back(trimmed);
        if (comma == std::string_view::npos)
            break;
        start = comma + 1;
    }
    return tokens;
}

bool MatchesAnyToken(std::string_view value, const std::vector<std::string>& tokens)
{
    if (tokens.empty())
        return true;
    const std::string lower = ToLowerAscii(value);
    for (const std::string& tok : tokens)
    {
        if (lower.find(tok) != std::string::npos)
            return true;
    }
    return false;
}

bool MatchesFootprintFilters(const ProceduralSceneFootprint& fp,
                             const std::vector<std::string>& nameTokens,
                             const std::vector<std::string>& categoryTokens,
                             const std::vector<std::string>& tagTokens)
{
    return MatchesAnyToken(fp.Name, nameTokens) &&
           MatchesAnyToken(fp.Category, categoryTokens) &&
           MatchesAnyToken(fp.Tag, tagTokens);
}

std::vector<std::string> ParamStringList(const json& params, const char* arrayKey, const char* fallbackKey = nullptr)
{
    std::vector<std::string> out;
    if (!params.is_object())
        return out;
    if (const auto it = params.find(arrayKey); it != params.end())
    {
        if (it->is_array())
        {
            for (const auto& entry : *it)
            {
                if (entry.is_string())
                {
                    const std::string trimmed(TrimWhitespace(entry.get<std::string>()));
                    if (!trimmed.empty())
                        out.push_back(trimmed);
                }
            }
        }
        else if (it->is_string())
        {
            for (const auto part : Split(it->get_ref<const std::string&>(), ','))
            {
                const auto trimmed = TrimWhitespaceView(part);
                if (!trimmed.empty())
                    out.emplace_back(trimmed);
            }
        }
    }
    if (out.empty() && fallbackKey != nullptr)
    {
        const std::string single = ParamString(params, fallbackKey);
        if (!single.empty())
            out.push_back(single);
    }
    return out;
}

std::vector<float32> ParamFloatList(const json& params, const char* key)
{
    std::vector<float32> out;
    if (!params.is_object())
        return out;
    const auto it = params.find(key);
    if (it == params.end())
        return out;
    float32 value;
    if (it->is_array())
    {
        for (const auto& entry : *it)
        {
            if (ReadFloat(entry, value))
                out.push_back(value);
        }
    }
    else if (it->is_string())
    {
        for (const auto part : Split(it->get_ref<const std::string&>(), ','))
        {
            if (ParseStrictDecimalFloat(part, value))
                out.push_back(value);
        }
    }
    return out;
}

uint64 CellKey2D(int32 cx, int32 cz)
{
    return (static_cast<uint64>(static_cast<uint32>(cx)) << 32u) |
           static_cast<uint64>(static_cast<uint32>(cz));
}

const NodeOutput* EvaluatorState::EvaluateNode(const std::string& nodeId)
{
    if (auto* cached = Cache.Find(nodeId))
        return cached->get();

    const NodeRecord* node = Nodes.Find(nodeId);
    if (!node)
    {
        Diagnostics.push_back("Missing node '" + nodeId + "'");
        return nullptr;
    }

    if (!Visiting.insert(nodeId).second)
    {
        Diagnostics.push_back("Cycle detected at node '" + nodeId + "'");
        return nullptr;
    }

    NodeOutput out{};
    const json& p = node->Parameters;
    const std::string& t = node->TypeId;
    const ProceduralEvalContext& ctx = *Context;
    const uint32 nodeSeed = CombineSeed(ctx.Seed, ParamUint(p, "seed", 0u));

    auto evalFirstInput = [&](std::string_view pin) -> const NodeOutput* {
        const auto links = IncomingLinks(nodeId, pin);
        if (links.empty())
            return nullptr;
        return EvaluateNode(links.front()->SourceNodeId);
    };

    auto evalInputOrAny = [&](std::string_view preferredPin) -> const NodeOutput* {
        if (const NodeOutput* hit = evalFirstInput(preferredPin))
            return hit;
        const auto all = IncomingLinks(nodeId);
        if (!all.empty())
            return EvaluateNode(all.front()->SourceNodeId);
        return nullptr;
    };

    // ---- Geometry Script primitives ----
    if (t == "PrimitiveBox")
    {
        out.Mesh = MakeBox(ParamVec3(p, "size", {1.0f, 1.0f, 1.0f}));
    }
    else if (t == "PrimitivePlane")
    {
        constexpr PrimitiveGrid kDefault{1u, 1u};
        const auto grid = BoundedGrid({std::max(1u, ParamUint(p, "segsX", kDefault.Columns)),
                                       std::max(1u, ParamUint(p, "segsZ", kDefault.Rows))}, kDefault);
        out.Mesh = MakePlane(ParamFloat(p, "width", 2.0f), ParamFloat(p, "depth", 2.0f),
                             grid.Columns, grid.Rows);
    }
    else if (t == "PrimitiveCylinder")
    {
        out.Mesh = MakeCylinder(ParamFloat(p, "radius", 0.5f), ParamFloat(p, "height", 2.0f),
                                PrimitiveSubdivisions(p, "segments", 3u, 16u));
    }
    else if (t == "PrimitiveCone")
    {
        out.Mesh = MakeCone(ParamFloat(p, "radius", 0.5f), ParamFloat(p, "height", 2.0f),
                            PrimitiveSubdivisions(p, "segments", 3u, 16u));
    }
    else if (t == "PrimitiveSphere")
    {
        constexpr PrimitiveGrid kDefault{10u, 16u};
        const auto grid = BoundedGrid({std::max(3u, ParamUint(p, "rings", kDefault.Columns)),
                                       std::max(4u, ParamUint(p, "sectors", kDefault.Rows))}, kDefault);
        out.Mesh = MakeSphere(ParamFloat(p, "radius", 0.5f),
                              grid.Columns, grid.Rows);
    }
    else if (t == "PrimitiveTorus")
    {
        constexpr PrimitiveGrid kDefault{16u, 10u};
        const auto grid = BoundedGrid({std::max(4u, ParamUint(p, "majorSegs", kDefault.Columns)),
                                       std::max(3u, ParamUint(p, "minorSegs", kDefault.Rows))}, kDefault);
        out.Mesh = MakeTorus(ParamFloat(p, "majorRadius", 0.75f), ParamFloat(p, "minorRadius", 0.25f),
                             grid.Columns, grid.Rows);
    }
    else if (t == "PrimitivePipe")
    {
        out.Mesh = MakePipe(ParamFloat(p, "outerRadius", 0.6f), ParamFloat(p, "innerRadius", 0.4f),
                            ParamFloat(p, "height", 2.0f), PrimitiveSubdivisions(p, "segments", 3u, 16u));
    }
    else if (t == "PrimitiveArch")
    {
        out.Mesh = MakeArch(ParamFloat(p, "width", 2.0f), ParamFloat(p, "height", 2.5f),
                            ParamFloat(p, "depth", 0.5f), ParamFloat(p, "thickness", 0.35f),
                            PrimitiveSubdivisions(p, "segments", 3u, 8u));
    }
    else if (t == "PrimitiveStairs")
    {
        out.Mesh = MakeStairs(ParamFloat(p, "width", 1.5f), ParamFloat(p, "height", 2.0f),
                              ParamFloat(p, "depth", 3.0f), PrimitiveSubdivisions(p, "steps", 1u, 8u));
    }
    else if (t == "PrimitiveCurvedStairs")
    {
        out.Mesh = MakeCurvedStairs(ParamFloat(p, "innerRadius", 1.0f), ParamFloat(p, "outerRadius", 2.2f),
                                    ParamFloat(p, "height", 2.4f), ParamFloat(p, "angleDeg", 90.0f),
                                    PrimitiveSubdivisions(p, "steps", 1u, 10u));
    }
    // ---- Geometry Script mesh edit operations ----
    else if (t == "TransformMesh")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            const auto pos = ParamVec3(p, "translation", {0.0f, 0.0f, 0.0f});
            const auto rot = QuaternionFromEulerDegrees(ParamVec3(p, "rotation", {0.0f, 0.0f, 0.0f}));
            const auto scl = ParamVec3(p, "scale", {1.0f, 1.0f, 1.0f});
            out.Mesh = TransformPolyMesh(in->Mesh, pos, rot, scl);
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "MergeMesh")
    {
        for (const LinkRecord* link : IncomingLinks(nodeId))
        {
            if (const NodeOutput* in = EvaluateNode(link->SourceNodeId))
            {
                out.Mesh = MergePolyMeshes(out.Mesh, in->Mesh);
                if (out.MaterialPath.empty())
                    out.MaterialPath = in->MaterialPath;
            }
        }
    }
    else if (t == "ExtrudeFaces")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            const auto faces = SelectFaceIndices(in->Mesh, p);
            out.Mesh = ExtrudeFaces(in->Mesh, faces, ParamFloat(p, "distance", 0.5f));
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "InsetFaces")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            const auto faces = SelectFaceIndices(in->Mesh, p);
            out.Mesh = InsetFaces(in->Mesh, faces, ParamFloat(p, "amount", 0.1f));
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "BevelEdges")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            out.Mesh = BevelEdges(in->Mesh, ParamFloat(p, "width", 0.05f),
                                  std::max(1u, ParamUint(p, "segments", 1u)),
                                  ParamFloat(p, "curve", 1.0f));
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "SubdivideFaces")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            const auto faces = SelectFaceIndices(in->Mesh, p);
            out.Mesh = SubdivideFaces(in->Mesh, faces);
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "WeldVertices")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            out.Mesh = WeldVertices(in->Mesh, ParamFloat(p, "epsilon", 1.0e-4f));
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "FlipNormals")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            out.Mesh = FlipNormals(in->Mesh);
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "AutoSmooth")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            out.Mesh = AutoSmooth(in->Mesh, ParamFloat(p, "maxAngleDeg", 40.0f));
            out.MaterialPath = in->MaterialPath;
        }
    }
    else if (t == "SetFaceMaterial")
    {
        if (const NodeOutput* in = evalInputOrAny("mesh"))
        {
            const auto faces = SelectFaceIndices(in->Mesh, p);
            out.Mesh = SetFaceMaterial(in->Mesh, faces, ParamUint(p, "materialSlot", 0u));
            out.MaterialPath = ParamString(p, "materialPath", in->MaterialPath);
            if (!out.MaterialPath.empty() && out.Mesh.Materials.empty())
                out.Mesh.Materials.push_back(out.MaterialPath);
        }
    }
    // ---- SDF / CSG Boolean nodes ----
    else if (t == "SdfSphere")
    {
        out.Sdf = SdfField::Sphere(ParamVec3(p, "center", {0.0f, 0.0f, 0.0f}),
                                   std::max(0.01f, ParamFloat(p, "radius", 0.5f)));
    }
    else if (t == "SdfBox")
    {
        out.Sdf = SdfField::Box(ParamVec3(p, "center", {0.0f, 0.0f, 0.0f}),
                                ParamVec3(p, "halfExtents", {0.5f, 0.5f, 0.5f}));
    }
    else if (t == "SdfCapsule")
    {
        out.Sdf = SdfField::Capsule(ParamVec3(p, "start", {0.0f, -0.5f, 0.0f}),
                                    ParamVec3(p, "end", {0.0f, 0.5f, 0.0f}),
                                    std::max(0.01f, ParamFloat(p, "radius", 0.25f)));
    }
    else if (t == "SdfTorus")
    {
        out.Sdf = SdfField::Torus(ParamVec3(p, "center", {0.0f, 0.0f, 0.0f}),
                                  std::max(0.05f, ParamFloat(p, "majorRadius", 0.75f)),
                                  std::max(0.01f, ParamFloat(p, "tubeRadius", 0.25f)));
    }
    else if (t == "SdfUnion" || t == "SdfIntersection" || t == "SdfDifference")
    {
        const NodeOutput* a = evalFirstInput("a");
        const NodeOutput* b = evalFirstInput("b");
        if ((!a || !b))
        {
            const auto all = IncomingLinks(nodeId);
            if (!a && all.size() >= 1) a = EvaluateNode(all[0]->SourceNodeId);
            if (!b && all.size() >= 2) b = EvaluateNode(all[1]->SourceNodeId);
        }
        if (a && a->Sdf.IsValid() && b && b->Sdf.IsValid())
        {
            if (t == "SdfUnion")
                out.Sdf = a->Sdf.Union(b->Sdf);
            else if (t == "SdfIntersection")
                out.Sdf = a->Sdf.Intersection(b->Sdf);
            else
                out.Sdf = a->Sdf.Difference(b->Sdf);
        }
    }
    else if (t == "SdfTransform")
    {
        if (const NodeOutput* in = evalInputOrAny("sdf"); in && in->Sdf.IsValid())
        {
            SdfField f = in->Sdf;
            const float32 uniformScale = ParamFloat(p, "scale", 1.0f);
            if (std::fabs(uniformScale - 1.0f) > 1.0e-5f && uniformScale > 0.0f)
                f = f.Scaled(uniformScale);
            const auto rotDeg = ParamVec3(p, "rotation", {0.0f, 0.0f, 0.0f});
            if (std::fabs(rotDeg.x) > 1e-4f || std::fabs(rotDeg.y) > 1e-4f || std::fabs(rotDeg.z) > 1e-4f)
                f = f.Rotated(QuaternionFromEulerDegrees(rotDeg));
            const auto offset = ParamVec3(p, "translation", {0.0f, 0.0f, 0.0f});
            if (std::fabs(offset.x) > 1e-5f || std::fabs(offset.y) > 1e-5f || std::fabs(offset.z) > 1e-5f)
                f = f.Translated(offset);
            out.Sdf = std::move(f);
        }
    }
    else if (t == "SdfToMesh")
    {
        if (const NodeOutput* in = evalInputOrAny("sdf"); in && in->Sdf.IsValid())
        {
            SdfMeshOptions opts{};
            opts.CellsAlongLongestAxis = std::clamp(ParamUint(p, "resolution", 32u), 8u, 192u);
            opts.MaximumTriangles = std::clamp(ParamUint(p, "maxTriangles", 250'000u), 100u, 1'000'000u);
            const SdfMeshResult extracted = ExtractSdfMesh(in->Sdf, opts);
            if (extracted.Status == SdfMeshStatus::Success)
                out.Mesh = extracted.Mesh;
            else
                Diagnostics.push_back("SdfToMesh '" + nodeId + "' failed to extract mesh");
        }
    }
    // ---- PCG & Construction Script point generators ----
    else if (t == "GridPoints")
    {
        const uint32 cols = std::max(1u, ParamUint(p, "columns", 3u));
        const uint32 rows = std::max(1u, ParamUint(p, "rows", 3u));
        const uint32 layers = std::max(1u, ParamUint(p, "layers", 1u));
        const float32 stepX = ParamFloat(p, "stepX", 2.0f);
        const float32 stepY = ParamFloat(p, "stepY", 2.0f);
        const float32 stepZ = ParamFloat(p, "stepZ", 2.0f);
        const auto origin = ParamVec3(p, "origin", ctx.BoundsOrigin);
        const bool centered = ParamBool(p, "centered", true);
        const float32 ox = centered ? -0.5f * static_cast<float32>(cols - 1u) * stepX : 0.0f;
        const float32 oz = centered ? -0.5f * static_cast<float32>(rows - 1u) * stepZ : 0.0f;

        uint32 idx = 0u;
        for (uint32 y = 0u; y < layers && out.Points.size() < ctx.MaxPointsPerNode; ++y)
        {
            for (uint32 r = 0u; r < rows && out.Points.size() < ctx.MaxPointsPerNode; ++r)
            {
                for (uint32 c = 0u; c < cols && out.Points.size() < ctx.MaxPointsPerNode; ++c)
                {
                    ProceduralPoint pt{};
                    pt.Position = {
                        origin.x + ox + static_cast<float32>(c) * stepX,
                        origin.y + static_cast<float32>(y) * stepY,
                        origin.z + oz + static_cast<float32>(r) * stepZ,
                    };
                    pt.Seed = CombineSeed(nodeSeed, idx++);
                    out.Points.push_back(pt);
                }
            }
        }
    }
    else if (t == "LinearPoints")
    {
        const uint32 count = std::min(ctx.MaxPointsPerNode, std::max(1u, ParamUint(p, "count", 5u)));
        const auto start = ParamVec3(p, "start", {0.0f, 0.0f, 0.0f});
        const auto step = ParamVec3(p, "step", {2.0f, 0.0f, 0.0f});
        for (uint32 i = 0u; i < count; ++i)
        {
            ProceduralPoint pt{};
            pt.Position = {
                start.x + step.x * static_cast<float32>(i),
                start.y + step.y * static_cast<float32>(i),
                start.z + step.z * static_cast<float32>(i),
            };
            pt.Seed = CombineSeed(nodeSeed, i);
            out.Points.push_back(pt);
        }
    }
    else if (t == "RadialPoints")
    {
        const uint32 count = std::min(ctx.MaxPointsPerNode, std::max(1u, ParamUint(p, "count", 8u)));
        const float32 radius = ParamFloat(p, "radius", 3.0f);
        const auto center = ParamVec3(p, "center", ctx.BoundsOrigin);
        const bool faceOutward = ParamBool(p, "faceOutward", true);
        for (uint32 i = 0u; i < count; ++i)
        {
            const float32 angle = (2.0f * kPi * static_cast<float32>(i)) / static_cast<float32>(count);
            ProceduralPoint pt{};
            pt.Position = {center.x + std::cos(angle) * radius, center.y, center.z + std::sin(angle) * radius};
            if (faceOutward)
                pt.Rotation = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, -angle);
            pt.Seed = CombineSeed(nodeSeed, i);
            out.Points.push_back(pt);
        }
    }
    else if (t == "SurfaceSampler")
    {
        const float32 pointsPerSqM = std::max(0.0001f, ParamFloat(p, "pointsPerSquareMeter", 0.1f));
        const float32 looseness = Math::Clamp01(ParamFloat(p, "looseness", 1.0f));
        const auto extent = ParamVec3(p, "boundsExtent", ctx.BoundsExtent);
        const auto origin = ParamVec3(p, "origin", ctx.BoundsOrigin);
        const float32 spacing = std::max(0.1f, 1.0f / std::sqrt(pointsPerSqM));
        const uint32 nx = SurfaceSampleCount(extent.x, spacing);
        const uint32 nz = SurfaceSampleCount(extent.z, spacing);

        uint32 idx = 0u;
        for (uint32 iz = 0u; nx > 0u && iz < nz && idx < ctx.MaxPointsPerNode; ++iz)
        {
            for (uint32 ix = 0u; ix < nx && idx < ctx.MaxPointsPerNode; ++ix)
            {
                const uint32 ptSeed = CombineSeed(nodeSeed, idx++);
                const float32 jx = HashSigned(ptSeed, 1u) * 0.45f * spacing * looseness;
                const float32 jz = HashSigned(ptSeed, 2u) * 0.45f * spacing * looseness;
                const float32 x = origin.x - extent.x + (static_cast<float32>(ix) + 0.5f) * spacing + jx;
                const float32 z = origin.z - extent.z + (static_cast<float32>(iz) + 0.5f) * spacing + jz;
                const float32 y = SampleGround(ctx, x, z);

                ProceduralPoint pt{};
                pt.Position = {x, y, z};
                pt.Density = Noise::ValueNoise2D(x * 0.1f, z * 0.1f, nodeSeed);
                pt.Seed = ptSeed;
                out.Points.push_back(pt);
            }
        }
    }
    else if (t == "SplineSampler")
    {
        const float32 spacing = std::max(0.05f, ParamFloat(p, "spacing", 2.0f));
        const auto& pts = ctx.Spline.Points;
        if (pts.size() >= 2)
        {
            const size_t segCount = ctx.Spline.Closed ? pts.size() : (pts.size() - 1);
            float32 carry = 0.0f;
            uint32 idx = 0u;
            for (size_t s = 0; s < segCount && out.Points.size() < ctx.MaxPointsPerNode; ++s)
            {
                const auto& a = pts[s];
                const auto& b = pts[(s + 1) % pts.size()];
                const Mathematics::Vector3 delta{b.x - a.x, b.y - a.y, b.z - a.z};
                const float32 segLen = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
                if (segLen < 1.0e-5f)
                    continue;
                const float32 yaw = std::atan2(delta.x, delta.z);
                const auto rot = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, yaw);
                float32 dist = carry;
                while (dist <= segLen && out.Points.size() < ctx.MaxPointsPerNode)
                {
                    const float32 u = dist / segLen;
                    ProceduralPoint pt{};
                    pt.Position = {a.x + delta.x * u, a.y + delta.y * u, a.z + delta.z * u};
                    pt.Rotation = rot;
                    pt.Seed = CombineSeed(nodeSeed, idx++);
                    out.Points.push_back(pt);
                    dist += spacing;
                }
                carry = dist - segLen;
            }
        }
    }
    // ---- Terrain & Canopy Samplers ----
    else if (t == "TerrainSampler")
    {
        const float32 pointsPerSqM = std::max(0.0001f, ParamFloat(p, "pointsPerSquareMeter", 0.1f));
        const float32 looseness = Math::Clamp01(ParamFloat(p, "looseness", 1.0f));
        const auto extent = ParamVec3(p, "boundsExtent", ctx.BoundsExtent);
        const auto origin = ParamVec3(p, "origin", ctx.BoundsOrigin);
        const float32 noiseScale = std::max(0.001f, ParamFloat(p, "noiseScale", 0.1f));
        const float32 alignToNormal = Math::Clamp01(ParamFloat(p, "alignToNormal", 0.0f));
        const float32 heightOffset = ParamFloat(p, "heightOffset", 0.0f);
        const float32 spacing = std::max(0.1f, 1.0f / std::sqrt(pointsPerSqM));
        const uint32 nx = SurfaceSampleCount(extent.x, spacing);
        const uint32 nz = SurfaceSampleCount(extent.z, spacing);

        uint32 idx = 0u;
        for (uint32 iz = 0u; nx > 0u && iz < nz && idx < ctx.MaxPointsPerNode; ++iz)
        {
            for (uint32 ix = 0u; ix < nx && idx < ctx.MaxPointsPerNode; ++ix)
            {
                const uint32 ptSeed = CombineSeed(nodeSeed, idx++);
                const float32 jx = HashSigned(ptSeed, 1u) * 0.45f * spacing * looseness;
                const float32 jz = HashSigned(ptSeed, 2u) * 0.45f * spacing * looseness;
                const float32 x = origin.x - extent.x + (static_cast<float32>(ix) + 0.5f) * spacing + jx;
                const float32 z = origin.z - extent.z + (static_cast<float32>(iz) + 0.5f) * spacing + jz;
                const ProceduralSurfaceSample surf = SampleSurfaceFull(ctx, x, z);
                if (!surf.Valid)
                    continue;

                ProceduralPoint pt{};
                pt.Position = {x, surf.Height + heightOffset, z};
                pt.Density = Noise::ValueNoise2D(x * noiseScale, z * noiseScale, nodeSeed);
                pt.Seed = ptSeed;
                ApplySurfaceToPoint(pt, surf, heightOffset, alignToNormal);
                out.Points.push_back(std::move(pt));
            }
        }
    }
    else if (t == "CanopySampler")
    {
        const auto nameTokens = SplitLowerTokens(ParamString(p, "nameFilter"));
        const auto categoryTokens = SplitLowerTokens(ParamString(p, "categoryFilter"));
        const auto tagTokens = SplitLowerTokens(ParamString(p, "tagFilter"));
        const uint32 pointsPerCanopy = std::max(1u, ParamUint(p, "pointsPerCanopy", 12u));
        const float32 innerFrac = Math::Clamp01(ParamFloat(p, "innerRadiusFraction", 0.18f));
        const float32 outerFrac = std::max(innerFrac + 0.01f, ParamFloat(p, "outerRadiusFraction", 1.0f));
        const float32 canopyScale = std::max(0.1f, ParamFloat(p, "canopyRadiusScale", 1.0f));
        const float32 fallbackRadius = std::max(0.25f, ParamFloat(p, "canopyRadius", 3.0f));
        const float32 alignToNormal = Math::Clamp01(ParamFloat(p, "alignToNormal", 0.0f));
        const float32 heightOffset = ParamFloat(p, "heightOffset", 0.0f);
        const std::string assignTag = ParamString(p, "outputTag", "under_canopy");

        std::vector<ProceduralSceneFootprint> canopies;
        if (const NodeOutput* in = evalInputOrAny("points"); in && !in->Points.empty())
        {
            canopies.reserve(in->Points.size());
            for (const ProceduralPoint& src : in->Points)
            {
                ProceduralSceneFootprint fp{};
                fp.Position = src.Position;
                fp.CanopyRadius = std::max(0.25f, std::max(src.HalfExtents.x, src.HalfExtents.z) * src.Scale.x);
                if (fp.CanopyRadius <= 0.51f)
                    fp.CanopyRadius = fallbackRadius;
                fp.Tag = src.Tag;
                canopies.push_back(std::move(fp));
            }
        }
        else
        {
            for (const ProceduralSceneFootprint& fp : ctx.SceneFootprints)
            {
                if (MatchesFootprintFilters(fp, nameTokens, categoryTokens, tagTokens))
                    canopies.push_back(fp);
            }
        }

        uint32 attempts = 0u;
        uint32 canopyIdx = 0u;
        for (const ProceduralSceneFootprint& fp : canopies)
        {
            if (attempts >= ctx.MaxPointsPerNode)
                break;
            ++canopyIdx;
            const float32 baseR = (fp.CanopyRadius > 0.05f ? fp.CanopyRadius : fallbackRadius) * canopyScale;
            const float32 rMin = innerFrac * baseR;
            const float32 rMax = outerFrac * baseR;
            const float32 rMin2 = rMin * rMin;
            const float32 rMax2 = rMax * rMax;

            for (uint32 i = 0u; i < pointsPerCanopy && attempts < ctx.MaxPointsPerNode; ++i, ++attempts)
            {
                const uint32 ptSeed = CombineSeed(CombineSeed(nodeSeed, canopyIdx * 977u), i);
                const float32 angle = HashFloat01(ptSeed, 1u) * 2.0f * kPi;
                const float32 u = HashFloat01(ptSeed, 2u);
                const float32 dist = std::sqrt(Math::Lerp(rMin2, rMax2, u));
                const float32 x = fp.Position.x + std::cos(angle) * dist;
                const float32 z = fp.Position.z + std::sin(angle) * dist;
                const ProceduralSurfaceSample surf = SampleSurfaceFull(ctx, x, z);
                if (!surf.Valid)
                    continue;

                ProceduralPoint pt{};
                pt.Position = {x, surf.Height + heightOffset, z};
                pt.Rotation = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, HashFloat01(ptSeed, 3u) * 2.0f * kPi);
                pt.Density = Noise::ValueNoise2D(x * 0.2f, z * 0.2f, nodeSeed);
                pt.ClusterId = canopyIdx;
                pt.Tag = assignTag;
                pt.Seed = ptSeed;
                ApplySurfaceToPoint(pt, surf, heightOffset, alignToNormal);
                out.Points.push_back(std::move(pt));
            }
        }
    }
    // ---- PCG point filters, attributes, clustering & transforms ----
    else if (t == "TransformPoints")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const auto offsetMin = ParamVec3(p, "offsetMin", {0.0f, 0.0f, 0.0f});
            const auto offsetMax = ParamVec3(p, "offsetMax", offsetMin);
            const auto rotMin = ParamVec3(p, "rotationMin", {0.0f, 0.0f, 0.0f});
            const auto rotMax = ParamVec3(p, "rotationMax", rotMin);
            const auto scaleMin = ParamVec3(p, "scaleMin", {1.0f, 1.0f, 1.0f});
            const auto scaleMax = ParamVec3(p, "scaleMax", scaleMin);
            const bool uniformScale = ParamBool(p, "uniformScale", true);

            out.Points.reserve(in->Points.size());
            for (const ProceduralPoint& src : in->Points)
            {
                ProceduralPoint pt = src;
                const uint32 s = CombineSeed(src.Seed, nodeSeed);
                pt.Position.x += Math::Lerp(offsetMin.x, offsetMax.x, HashFloat01(s, 11u));
                pt.Position.y += Math::Lerp(offsetMin.y, offsetMax.y, HashFloat01(s, 12u));
                pt.Position.z += Math::Lerp(offsetMin.z, offsetMax.z, HashFloat01(s, 13u));

                const Mathematics::Vector3 rotDeg{
                    Math::Lerp(rotMin.x, rotMax.x, HashFloat01(s, 21u)),
                    Math::Lerp(rotMin.y, rotMax.y, HashFloat01(s, 22u)),
                    Math::Lerp(rotMin.z, rotMax.z, HashFloat01(s, 23u)),
                };
                pt.Rotation = (pt.Rotation * QuaternionFromEulerDegrees(rotDeg)).Normalized();

                if (uniformScale)
                {
                    const float32 u = HashFloat01(s, 31u);
                    const float32 sv = Math::Lerp(scaleMin.x, scaleMax.x, u);
                    pt.Scale = {pt.Scale.x * sv, pt.Scale.y * sv, pt.Scale.z * sv};
                }
                else
                {
                    pt.Scale = {
                        pt.Scale.x * Math::Lerp(scaleMin.x, scaleMax.x, HashFloat01(s, 31u)),
                        pt.Scale.y * Math::Lerp(scaleMin.y, scaleMax.y, HashFloat01(s, 32u)),
                        pt.Scale.z * Math::Lerp(scaleMin.z, scaleMax.z, HashFloat01(s, 33u)),
                    };
                }
                pt.Seed = s;
                out.Points.push_back(pt);
            }
        }
    }
    else if (t == "DensityFilter")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const float32 lo = ParamFloat(p, "lowerBound", 0.5f);
            const float32 hi = ParamFloat(p, "upperBound", 1.0f);
            const bool invert = ParamBool(p, "invert", false);
            for (const ProceduralPoint& pt : in->Points)
            {
                const bool inside = pt.Density >= lo && pt.Density <= hi;
                if (inside != invert)
                    out.Points.push_back(pt);
            }
        }
    }
    else if (t == "RandomFilter")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const float32 keepProb = Math::Clamp01(ParamFloat(p, "keepProbability", 0.25f));
            const uint32 maxPoints = ParamUint(p, "maxPoints", 0u);
            const bool invert = ParamBool(p, "invert", false);
            for (const ProceduralPoint& pt : in->Points)
            {
                const float32 roll = HashFloat01(CombineSeed(pt.Seed, nodeSeed), 73u);
                const bool keep = roll <= keepProb;
                if (keep != invert)
                    out.Points.push_back(pt);
            }
            if (maxPoints > 0u && out.Points.size() > maxPoints)
            {
                std::sort(out.Points.begin(), out.Points.end(),
                          [nodeSeed](const ProceduralPoint& a, const ProceduralPoint& b)
                          { return HashU32(CombineSeed(a.Seed, nodeSeed)) < HashU32(CombineSeed(b.Seed, nodeSeed)); });
                out.Points.resize(maxPoints);
            }
        }
    }
    else if (t == "TerrainRuleFilter")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const float32 minHeight = ParamFloat(p, "minHeight", -10000.0f);
            const float32 maxHeight = ParamFloat(p, "maxHeight", 10000.0f);
            const float32 minSlope = ParamFloat(p, "minSlopeDeg", 0.0f);
            const float32 maxSlope = ParamFloat(p, "maxSlopeDeg", 90.0f);
            const float32 minCurv = ParamFloat(p, "minCurvature", -100.0f);
            const float32 maxCurv = ParamFloat(p, "maxCurvature", 100.0f);
            const int32 matSlot = static_cast<int32>(std::lround(ParamFloat(p, "materialSlot", -1.0f)));
            const float32 minMatWeight = Math::Clamp01(ParamFloat(p, "minMaterialWeight", 0.0f));
            const bool invert = ParamBool(p, "invert", false);

            for (const ProceduralPoint& pt : in->Points)
            {
                bool pass = pt.Position.y >= minHeight && pt.Position.y <= maxHeight &&
                            pt.SlopeDegrees >= minSlope && pt.SlopeDegrees <= maxSlope &&
                            pt.Curvature >= minCurv && pt.Curvature <= maxCurv;
                if (pass && matSlot >= 0 && matSlot < 4)
                    pass = pt.TerrainLayerWeights[static_cast<size_t>(matSlot)] >= minMatWeight;
                if (pass != invert)
                    out.Points.push_back(pt);
            }
        }
    }
    else if (t == "SpatialExclusionFilter")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const auto nameTokens = SplitLowerTokens(ParamString(p, "nameFilter"));
            const auto categoryTokens = SplitLowerTokens(ParamString(p, "categoryFilter"));
            const auto tagTokens = SplitLowerTokens(ParamString(p, "tagFilter"));
            const float32 clearance = std::max(0.0f, ParamFloat(p, "clearance", 0.5f));
            const bool invert = ParamBool(p, "invert", false);

            std::vector<const ProceduralSceneFootprint*> blockers;
            for (const ProceduralSceneFootprint& fp : ctx.SceneFootprints)
            {
                if (MatchesFootprintFilters(fp, nameTokens, categoryTokens, tagTokens))
                    blockers.push_back(&fp);
            }

            for (const ProceduralPoint& pt : in->Points)
            {
                bool blocked = false;
                for (const ProceduralSceneFootprint* fp : blockers)
                {
                    const float32 r = std::max(0.05f, fp->Radius) + clearance;
                    const float32 dx = pt.Position.x - fp->Position.x;
                    const float32 dz = pt.Position.z - fp->Position.z;
                    if (dx * dx + dz * dz <= r * r)
                    {
                        blocked = true;
                        break;
                    }
                }
                if ((!blocked) != invert)
                    out.Points.push_back(pt);
            }
        }
    }
    else if (t == "AssignMeshAttribute")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const std::vector<std::string> meshes = ParamStringList(p, "meshes", "meshPath");
            const std::vector<std::string> materials = ParamStringList(p, "materials", "materialPath");
            const std::vector<float32> weights = ParamFloatList(p, "weights");

            std::vector<float32> cdf;
            float32 totalWeight = 0.0f;
            if (!meshes.empty())
            {
                cdf.reserve(meshes.size());
                for (size_t i = 0; i < meshes.size(); ++i)
                {
                    const float32 w = (i < weights.size() && weights[i] > 0.0f) ? weights[i] : 1.0f;
                    totalWeight += w;
                    cdf.push_back(totalWeight);
                }
            }

            out.Points.reserve(in->Points.size());
            for (const ProceduralPoint& src : in->Points)
            {
                ProceduralPoint pt = src;
                if (!meshes.empty() && totalWeight > 0.0f)
                {
                    const float32 r = HashFloat01(CombineSeed(pt.Seed, nodeSeed), 91u) * totalWeight;
                    size_t pick = meshes.size() - 1u;
                    for (size_t i = 0; i < cdf.size(); ++i)
                    {
                        if (r <= cdf[i])
                        {
                            pick = i;
                            break;
                        }
                    }
                    pt.MeshPath = meshes[pick];
                    pt.SpeciesIndex = static_cast<int32>(pick);
                    if (!materials.empty())
                        pt.MaterialPath = materials[std::min(pick, materials.size() - 1u)];
                }
                else if (!materials.empty())
                {
                    pt.MaterialPath = materials.front();
                }
                out.Points.push_back(std::move(pt));
            }
        }
    }
    else if (t == "DuplicatePoints")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const uint32 minCount = ParamUint(p, "minCount", 3u);
            const uint32 maxCount = std::max(minCount, ParamUint(p, "maxCount", 7u));
            const float32 minRadius = std::max(0.0f, ParamFloat(p, "minRadius", 0.15f));
            const float32 maxRadius = std::max(minRadius, ParamFloat(p, "maxRadius", 0.85f));
            const float32 scaleMin = std::max(0.05f, ParamFloat(p, "scaleMin", 0.7f));
            const float32 scaleMax = std::max(scaleMin, ParamFloat(p, "scaleMax", 1.25f));
            const float32 yawJitterDeg = ParamFloat(p, "yawJitterDeg", 360.0f);
            const float32 tiltJitterDeg = ParamFloat(p, "tiltJitterDeg", 8.0f);
            const float32 heightOffset = ParamFloat(p, "heightOffset", 0.0f);
            const float32 alignToNormal = Math::Clamp01(ParamFloat(p, "alignToNormal", 0.0f));
            const bool keepOriginal = ParamBool(p, "keepOriginal", true);
            const bool snapToSurface = ParamBool(p, "snapToSurface", true);
            const bool uniformArea = ParamBool(p, "uniformArea", true);

            uint32 parentIndex = 0u;
            for (const ProceduralPoint& parent : in->Points)
            {
                if (out.Points.size() >= ctx.MaxPointsPerNode)
                    break;
                ++parentIndex;
                const uint32 clusterId = parent.ClusterId != 0u ? parent.ClusterId : parentIndex;
                if (keepOriginal)
                {
                    ProceduralPoint orig = parent;
                    orig.ClusterId = clusterId;
                    out.Points.push_back(std::move(orig));
                }

                const uint64 span = static_cast<uint64>(maxCount) - minCount + 1u;
                const uint32 count = minCount + static_cast<uint32>(HashU32(CombineSeed(parent.Seed, nodeSeed)) % span);
                const float32 rMin2 = minRadius * minRadius;
                const float32 rMax2 = maxRadius * maxRadius;
                for (uint32 i = 0u; i < count && out.Points.size() < ctx.MaxPointsPerNode; ++i)
                {
                    const uint32 dupSeed = CombineSeed(CombineSeed(parent.Seed, nodeSeed), i + 1u);
                    const float32 angle = HashFloat01(dupSeed, 1u) * 2.0f * kPi;
                    const float32 ru = HashFloat01(dupSeed, 2u);
                    const float32 dist = uniformArea
                        ? std::sqrt(Math::Lerp(rMin2, rMax2, ru))
                        : Math::Lerp(minRadius, maxRadius, ru);

                    // Inherit MeshPath, MaterialPath, SpeciesIndex, Tag, and ClusterId from parent.
                    ProceduralPoint dup = parent;
                    dup.ClusterId = clusterId;
                    dup.Seed = dupSeed;
                    dup.Position.x = parent.Position.x + std::cos(angle) * dist;
                    dup.Position.z = parent.Position.z + std::sin(angle) * dist;
                    const float32 sv = Math::Lerp(scaleMin, scaleMax, HashFloat01(dupSeed, 3u));
                    dup.Scale = {parent.Scale.x * sv, parent.Scale.y * sv, parent.Scale.z * sv};

                    const Mathematics::Vector3 jitterDeg{
                        HashSigned(dupSeed, 4u) * tiltJitterDeg,
                        HashFloat01(dupSeed, 5u) * yawJitterDeg,
                        HashSigned(dupSeed, 6u) * tiltJitterDeg,
                    };
                    dup.Rotation = (parent.Rotation * QuaternionFromEulerDegrees(jitterDeg)).Normalized();

                    if (snapToSurface)
                    {
                        const ProceduralSurfaceSample surf = SampleSurfaceFull(ctx, dup.Position.x, dup.Position.z);
                        if (surf.Valid)
                            ApplySurfaceToPoint(dup, surf, heightOffset, alignToNormal);
                    }
                    out.Points.push_back(std::move(dup));
                }
            }
        }
    }
    else if (t == "RepelPoints")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const float32 minDist = std::max(0.01f, ParamFloat(p, "minDistance", 0.25f));
            const uint32 iterations = std::clamp(ParamUint(p, "iterations", 8u), 1u, 64u);
            const float32 strength = Math::Clamp01(ParamFloat(p, "strength", 0.55f));
            const float32 maxDisp = std::max(0.01f, ParamFloat(p, "maxDisplacement", 2.0f));
            const bool sameClusterOnly = ParamBool(p, "sameClusterOnly", false);
            const bool useBounds = ParamBool(p, "useBounds", false);
            const bool snapToSurface = ParamBool(p, "snapToSurface", true);
            const float32 alignToNormal = Math::Clamp01(ParamFloat(p, "alignToNormal", 0.0f));
            const float32 heightOffset = ParamFloat(p, "heightOffset", 0.0f);
            const bool pruneRemaining = ParamBool(p, "pruneRemainingOverlaps", false);

            std::vector<ProceduralPoint> pts = in->Points;
            std::vector<Mathematics::Vector2> originXZ(pts.size());
            std::vector<Mathematics::Vector2> deltaXZ(pts.size());
            for (size_t i = 0; i < pts.size(); ++i)
                originXZ[i] = {pts[i].Position.x, pts[i].Position.z};

            const float32 cellSize = minDist;
            const float32 invCell = 1.0f / cellSize;
            std::unordered_map<uint64, std::vector<size_t>> grid;
            grid.reserve(pts.size() * 2u + 1u);

            for (uint32 iter = 0u; iter < iterations && pts.size() > 1u; ++iter)
            {
                grid.clear();
                for (size_t i = 0; i < pts.size(); ++i)
                {
                    const int32 cx = static_cast<int32>(std::floor(pts[i].Position.x * invCell));
                    const int32 cz = static_cast<int32>(std::floor(pts[i].Position.z * invCell));
                    grid[CellKey2D(cx, cz)].push_back(i);
                    deltaXZ[i] = {0.0f, 0.0f};
                }

                for (size_t i = 0; i < pts.size(); ++i)
                {
                    const int32 cx = static_cast<int32>(std::floor(pts[i].Position.x * invCell));
                    const int32 cz = static_cast<int32>(std::floor(pts[i].Position.z * invCell));
                    for (int32 dz = -1; dz <= 1; ++dz)
                    {
                        for (int32 dx = -1; dx <= 1; ++dx)
                        {
                            const auto it = grid.find(CellKey2D(cx + dx, cz + dz));
                            if (it == grid.end())
                                continue;
                            for (size_t j : it->second)
                            {
                                if (j <= i)
                                    continue;
                                if (sameClusterOnly && pts[i].ClusterId != pts[j].ClusterId)
                                    continue;

                                float32 req = minDist;
                                if (useBounds)
                                {
                                    req = std::max(minDist,
                                        pts[i].HalfExtents.x * pts[i].Scale.x +
                                        pts[j].HalfExtents.x * pts[j].Scale.x);
                                }

                                float32 vx = pts[j].Position.x - pts[i].Position.x;
                                float32 vz = pts[j].Position.z - pts[i].Position.z;
                                float32 d2 = vx * vx + vz * vz;
                                if (d2 >= req * req)
                                    continue;

                                float32 dist = std::sqrt(d2);
                                if (dist < 1.0e-4f)
                                {
                                    const float32 a = HashFloat01(CombineSeed(pts[i].Seed, pts[j].Seed), iter + 1u) * 2.0f * kPi;
                                    vx = std::cos(a);
                                    vz = std::sin(a);
                                    dist = 0.0f;
                                }
                                else
                                {
                                    vx /= dist;
                                    vz /= dist;
                                }
                                const float32 push = 0.5f * (req - dist) * strength;
                                deltaXZ[i].x -= vx * push;
                                deltaXZ[i].y -= vz * push;
                                deltaXZ[j].x += vx * push;
                                deltaXZ[j].y += vz * push;
                            }
                        }
                    }
                }

                for (size_t i = 0; i < pts.size(); ++i)
                {
                    pts[i].Position.x += deltaXZ[i].x;
                    pts[i].Position.z += deltaXZ[i].y;
                    const float32 ox = pts[i].Position.x - originXZ[i].x;
                    const float32 oz = pts[i].Position.z - originXZ[i].y;
                    const float32 od = std::hypot(ox, oz);
                    if (od > maxDisp)
                    {
                        const float32 s = maxDisp / od;
                        pts[i].Position.x = originXZ[i].x + ox * s;
                        pts[i].Position.z = originXZ[i].y + oz * s;
                    }
                }
            }

            if (pruneRemaining && pts.size() > 1u)
            {
                const float32 pruneDist2 = (minDist * 0.95f) * (minDist * 0.95f);
                grid.clear();
                std::vector<ProceduralPoint> kept;
                kept.reserve(pts.size());
                for (const ProceduralPoint& cand : pts)
                {
                    const int32 cx = static_cast<int32>(std::floor(cand.Position.x * invCell));
                    const int32 cz = static_cast<int32>(std::floor(cand.Position.z * invCell));
                    bool overlap = false;
                    for (int32 dz = -1; dz <= 1 && !overlap; ++dz)
                    {
                        for (int32 dx = -1; dx <= 1 && !overlap; ++dx)
                        {
                            const auto it = grid.find(CellKey2D(cx + dx, cz + dz));
                            if (it == grid.end())
                                continue;
                            for (size_t idx : it->second)
                            {
                                if (sameClusterOnly && kept[idx].ClusterId != cand.ClusterId)
                                    continue;
                                const float32 ex = kept[idx].Position.x - cand.Position.x;
                                const float32 ez = kept[idx].Position.z - cand.Position.z;
                                if (ex * ex + ez * ez < pruneDist2)
                                {
                                    overlap = true;
                                    break;
                                }
                            }
                        }
                    }
                    if (!overlap)
                    {
                        const size_t newIdx = kept.size();
                        kept.push_back(cand);
                        grid[CellKey2D(cx, cz)].push_back(newIdx);
                    }
                }
                pts = std::move(kept);
            }

            if (snapToSurface)
            {
                for (ProceduralPoint& pt : pts)
                {
                    const ProceduralSurfaceSample surf = SampleSurfaceFull(ctx, pt.Position.x, pt.Position.z);
                    if (surf.Valid)
                        ApplySurfaceToPoint(pt, surf, heightOffset, alignToNormal);
                }
            }

            out.Points = std::move(pts);
        }
    }
    else if (t == "AlignToSurface")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const float32 heightOffset = ParamFloat(p, "heightOffset", 0.0f);
            const float32 alignStrength = Math::Clamp01(ParamFloat(p, "alignStrength", 1.0f));
            out.Points.reserve(in->Points.size());
            for (const ProceduralPoint& src : in->Points)
            {
                ProceduralPoint pt = src;
                const ProceduralSurfaceSample surf = SampleSurfaceFull(ctx, pt.Position.x, pt.Position.z);
                if (surf.Valid)
                    ApplySurfaceToPoint(pt, surf, heightOffset, alignStrength);
                out.Points.push_back(std::move(pt));
            }
        }
    }
    else if (t == "BoundsFilter")
    {
        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            const auto minB = ParamVec3(p, "min", {-1000.0f, -1000.0f, -1000.0f});
            const auto maxB = ParamVec3(p, "max", {1000.0f, 1000.0f, 1000.0f});
            const bool invert = ParamBool(p, "invert", false);
            for (const ProceduralPoint& pt : in->Points)
            {
                const bool inside = pt.Position.x >= minB.x && pt.Position.x <= maxB.x &&
                                    pt.Position.y >= minB.y && pt.Position.y <= maxB.y &&
                                    pt.Position.z >= minB.z && pt.Position.z <= maxB.z;
                if (inside != invert)
                    out.Points.push_back(pt);
            }
        }
    }
    else if (t == "DifferencePoints")
    {
        const NodeOutput* source = evalFirstInput("source");
        const NodeOutput* diff = evalFirstInput("difference");
        if (source)
        {
            const float32 radius = std::max(0.01f, ParamFloat(p, "radius", 1.0f));
            const float32 r2 = radius * radius;
            for (const ProceduralPoint& pt : source->Points)
            {
                bool excluded = false;
                if (diff)
                {
                    for (const ProceduralPoint& ex : diff->Points)
                    {
                        const float32 dx = pt.Position.x - ex.Position.x;
                        const float32 dy = pt.Position.y - ex.Position.y;
                        const float32 dz = pt.Position.z - ex.Position.z;
                        if (dx * dx + dy * dy + dz * dz <= r2)
                        {
                            excluded = true;
                            break;
                        }
                    }
                }
                if (!excluded)
                    out.Points.push_back(pt);
            }
        }
    }
    else if (t == "MergePoints")
    {
        for (const LinkRecord* link : IncomingLinks(nodeId))
        {
            if (const NodeOutput* in = EvaluateNode(link->SourceNodeId))
            {
                for (const ProceduralPoint& pt : in->Points)
                {
                    if (out.Points.size() >= ctx.MaxPointsPerNode)
                        break;
                    out.Points.push_back(pt);
                }
            }
        }
    }
    else if (t == "CopyPoints")
    {
        const NodeOutput* source = evalFirstInput("source");
        const NodeOutput* target = evalFirstInput("target");
        if (source && target)
        {
            for (const ProceduralPoint& tgt : target->Points)
            {
                for (const ProceduralPoint& src : source->Points)
                {
                    if (out.Points.size() >= ctx.MaxPointsPerNode)
                        break;
                    const auto scaled = Mathematics::Vector3{
                        src.Position.x * tgt.Scale.x,
                        src.Position.y * tgt.Scale.y,
                        src.Position.z * tgt.Scale.z,
                    };
                    const auto rotated = tgt.Rotation.Rotate(scaled);
                    ProceduralPoint pt = src;
                    pt.Position = {tgt.Position.x + rotated.x, tgt.Position.y + rotated.y, tgt.Position.z + rotated.z};
                    pt.Rotation = (tgt.Rotation * src.Rotation).Normalized();
                    pt.Scale = {src.Scale.x * tgt.Scale.x, src.Scale.y * tgt.Scale.y, src.Scale.z * tgt.Scale.z};
                    pt.Seed = CombineSeed(tgt.Seed, src.Seed);
                    out.Points.push_back(pt);
                }
            }
        }
    }
    // ---- Spawners & Output ----
    else if (t == "MeshInstanceSpawner")
    {
        const std::vector<std::string> meshes = ParamStringList(p, "meshes", "meshPath");
        const std::vector<std::string> materials = ParamStringList(p, "materials", "materialPath");
        const std::string defaultMaterial = materials.empty() ? std::string() : materials.front();

        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            out.Instances.reserve(in->Points.size());
            for (const ProceduralPoint& pt : in->Points)
            {
                std::string chosenMesh = pt.MeshPath;
                std::string chosenMat = pt.MaterialPath;
                if (chosenMesh.empty() && !meshes.empty())
                {
                    const size_t pick = static_cast<size_t>(HashU32(pt.Seed)) % meshes.size();
                    chosenMesh = meshes[pick];
                    if (chosenMat.empty() && !materials.empty())
                        chosenMat = materials[std::min(pick, materials.size() - 1u)];
                }
                if (chosenMesh.empty())
                    continue;
                if (chosenMat.empty())
                    chosenMat = defaultMaterial;

                ProceduralInstance inst{};
                inst.MeshPath = std::move(chosenMesh);
                inst.MaterialPath = std::move(chosenMat);
                inst.SourceNodeId = nodeId;
                inst.Position = pt.Position;
                inst.Rotation = pt.Rotation;
                inst.Scale = pt.Scale;
                inst.Seed = pt.Seed;
                out.Instances.push_back(std::move(inst));
            }
        }
    }
    else if (t == "GeometryOutput")
    {
        for (const LinkRecord* link : IncomingLinks(nodeId))
        {
            if (const NodeOutput* in = EvaluateNode(link->SourceNodeId))
            {
                if (!in->Mesh.Empty())
                    out.Mesh = MergePolyMeshes(out.Mesh, in->Mesh);
                if (out.MaterialPath.empty() && !in->MaterialPath.empty())
                    out.MaterialPath = in->MaterialPath;
                out.Instances.insert(out.Instances.end(), in->Instances.begin(), in->Instances.end());
            }
        }
    }
    else
    {
        Diagnostics.push_back("Unknown procedural geometry node type '" + t + "' on '" + nodeId + "'");
    }

    Visiting.erase(nodeId);
    auto owned = std::make_unique<NodeOutput>(std::move(out));
    const NodeOutput* ptr = owned.get();
    Cache.InsertOrAssign(nodeId, std::move(owned));
    return ptr;
}

} // namespace

ProceduralEvalResult EvaluateProceduralGeometryGraphJson(std::string_view graphJson,
                                                         const ProceduralEvalContext& context)
{
    ProceduralEvalResult result{};
    json root;
    try
    {
        root = json::parse(graphJson.begin(), graphJson.end());
    }
    catch (const std::exception& e)
    {
        result.Diagnostics.push_back(std::string("Invalid procedural graph JSON: ") + e.what());
        return result;
    }

    if (!root.is_object())
    {
        result.Diagnostics.push_back("Procedural graph root must be a JSON object");
        return result;
    }

    const std::string kind = root.value("kind", std::string());
    if (!kind.empty() && kind != "procedural_geometry")
    {
        result.Diagnostics.push_back("Unsupported graph kind '" + kind + "' (expected 'procedural_geometry')");
        return result;
    }

    EvaluatorState state{};
    state.Context = &context;

    std::vector<std::string> outputNodeIds;
    std::vector<std::string> spawnerNodeIds;
    std::vector<std::string> allNodeIds;

    if (const auto nodesIt = root.find("nodes"); nodesIt != root.end() && nodesIt->is_array())
    {
        for (const auto& n : *nodesIt)
        {
            if (!n.is_object())
                continue;
            NodeRecord rec{};
            rec.Id = n.value("id", std::string());
            rec.TypeId = n.value("typeId", std::string());
            if (const auto pit = n.find("parameters"); pit != n.end() && pit->is_object())
                rec.Parameters = *pit;
            else
                rec.Parameters = json::object();

            if (rec.Id.empty())
                continue;
            if (rec.TypeId == "GeometryOutput")
                outputNodeIds.push_back(rec.Id);
            else if (rec.TypeId == "MeshInstanceSpawner")
                spawnerNodeIds.push_back(rec.Id);
            allNodeIds.push_back(rec.Id);
            const std::string key = rec.Id;
            state.Nodes.InsertOrAssign(key, std::move(rec));
        }
    }

    if (const auto linksIt = root.find("links"); linksIt != root.end() && linksIt->is_array())
    {
        for (const auto& l : *linksIt)
        {
            if (!l.is_object())
                continue;
            LinkRecord rec{};
            rec.SourceNodeId = l.value("sourceNodeId", std::string());
            rec.SourcePinId = l.value("sourcePinId", l.value("sourcePortId", std::string()));
            rec.TargetNodeId = l.value("targetNodeId", std::string());
            rec.TargetPinId = l.value("targetPinId", l.value("targetPortId", std::string()));
            if (!rec.SourceNodeId.empty() && !rec.TargetNodeId.empty())
                state.Links.push_back(std::move(rec));
        }
    }

    const std::vector<std::string>& roots = !outputNodeIds.empty()
        ? outputNodeIds
        : (!spawnerNodeIds.empty() ? spawnerNodeIds : allNodeIds);

    for (const std::string& id : roots)
    {
        const NodeOutput* evaluated = state.EvaluateNode(id);
        if (!evaluated)
            continue;
        if (!evaluated->Mesh.Empty())
        {
            ProceduralMeshPart part{};
            part.Name = id;
            part.MaterialPath = evaluated->MaterialPath;
            part.SourceNodeId = id;
            part.Mesh = evaluated->Mesh;
            result.Meshes.push_back(std::move(part));
        }
        result.Instances.insert(result.Instances.end(),
                                evaluated->Instances.begin(),
                                evaluated->Instances.end());
    }

    result.Diagnostics = std::move(state.Diagnostics);
    result.Success = result.Diagnostics.empty();
    return result;
}

} // namespace GameEngine::LevelDesign
