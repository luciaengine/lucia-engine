#include "LevelDesign/ProceduralGeometryGraph.h"

#include "LevelDesign/MeshOps.h"
#include "LevelDesign/SdfModel.h"
#include "Noise/ValueNoise2D.h"
#include "Types/FlatMap.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_set>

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

float32 ParamFloat(const json& params, const char* key, float32 fallback)
{
    if (!params.is_object())
        return fallback;
    const auto it = params.find(key);
    if (it == params.end())
        return fallback;
    if (it->is_number())
        return it->get<float32>();
    if (it->is_string())
    {
        try { return std::stof(it->get<std::string>()); } catch (...) { return fallback; }
    }
    return fallback;
}

uint32 ParamUint(const json& params, const char* key, uint32 fallback)
{
    const float32 f = ParamFloat(params, key, static_cast<float32>(fallback));
    if (!std::isfinite(f) || f < 0.0f)
        return fallback;
    return static_cast<uint32>(f);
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
        return {
            (*it)[0].is_number() ? (*it)[0].get<float32>() : fallback.x,
            (*it)[1].is_number() ? (*it)[1].get<float32>() : fallback.y,
            (*it)[2].is_number() ? (*it)[2].get<float32>() : fallback.z,
        };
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
    if (ctx.SampleSurfaceHeight)
        return ctx.SampleSurfaceHeight(x, z);
    return ctx.BoundsOrigin.y;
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
        out.Mesh = MakePlane(ParamFloat(p, "width", 2.0f), ParamFloat(p, "depth", 2.0f),
                             std::max(1u, ParamUint(p, "segsX", 1u)),
                             std::max(1u, ParamUint(p, "segsZ", 1u)));
    }
    else if (t == "PrimitiveCylinder")
    {
        out.Mesh = MakeCylinder(ParamFloat(p, "radius", 0.5f), ParamFloat(p, "height", 2.0f),
                                std::max(3u, ParamUint(p, "segments", 16u)));
    }
    else if (t == "PrimitiveCone")
    {
        out.Mesh = MakeCone(ParamFloat(p, "radius", 0.5f), ParamFloat(p, "height", 2.0f),
                            std::max(3u, ParamUint(p, "segments", 16u)));
    }
    else if (t == "PrimitiveSphere")
    {
        out.Mesh = MakeSphere(ParamFloat(p, "radius", 0.5f),
                              std::max(3u, ParamUint(p, "rings", 10u)),
                              std::max(4u, ParamUint(p, "sectors", 16u)));
    }
    else if (t == "PrimitiveTorus")
    {
        out.Mesh = MakeTorus(ParamFloat(p, "majorRadius", 0.75f), ParamFloat(p, "minorRadius", 0.25f),
                             std::max(4u, ParamUint(p, "majorSegs", 16u)),
                             std::max(3u, ParamUint(p, "minorSegs", 10u)));
    }
    else if (t == "PrimitivePipe")
    {
        out.Mesh = MakePipe(ParamFloat(p, "outerRadius", 0.6f), ParamFloat(p, "innerRadius", 0.4f),
                            ParamFloat(p, "height", 2.0f), std::max(3u, ParamUint(p, "segments", 16u)));
    }
    else if (t == "PrimitiveArch")
    {
        out.Mesh = MakeArch(ParamFloat(p, "width", 2.0f), ParamFloat(p, "height", 2.5f),
                            ParamFloat(p, "depth", 0.5f), ParamFloat(p, "thickness", 0.35f),
                            std::max(3u, ParamUint(p, "segments", 8u)));
    }
    else if (t == "PrimitiveStairs")
    {
        out.Mesh = MakeStairs(ParamFloat(p, "width", 1.5f), ParamFloat(p, "height", 2.0f),
                              ParamFloat(p, "depth", 3.0f), std::max(1u, ParamUint(p, "steps", 8u)));
    }
    else if (t == "PrimitiveCurvedStairs")
    {
        out.Mesh = MakeCurvedStairs(ParamFloat(p, "innerRadius", 1.0f), ParamFloat(p, "outerRadius", 2.2f),
                                    ParamFloat(p, "height", 2.4f), ParamFloat(p, "angleDeg", 90.0f),
                                    std::max(1u, ParamUint(p, "steps", 10u)));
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
        const uint32 count = std::clamp(ParamUint(p, "count", 5u), 1u, ctx.MaxPointsPerNode);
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
        const uint32 count = std::clamp(ParamUint(p, "count", 8u), 1u, ctx.MaxPointsPerNode);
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
        const float32 looseness = std::clamp(ParamFloat(p, "looseness", 1.0f), 0.0f, 1.0f);
        const auto extent = ParamVec3(p, "boundsExtent", ctx.BoundsExtent);
        const auto origin = ParamVec3(p, "origin", ctx.BoundsOrigin);
        const float32 spacing = std::max(0.1f, 1.0f / std::sqrt(pointsPerSqM));
        const uint32 nx = std::max(1u, static_cast<uint32>(std::floor((extent.x * 2.0f) / spacing)));
        const uint32 nz = std::max(1u, static_cast<uint32>(std::floor((extent.z * 2.0f) / spacing)));

        uint32 idx = 0u;
        for (uint32 iz = 0u; iz < nz && out.Points.size() < ctx.MaxPointsPerNode; ++iz)
        {
            for (uint32 ix = 0u; ix < nx && out.Points.size() < ctx.MaxPointsPerNode; ++ix)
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
    // ---- PCG point filters & transforms ----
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
                auto lerpF = [](float32 a, float32 b, float32 u) { return a + (b - a) * u; };
                pt.Position.x += lerpF(offsetMin.x, offsetMax.x, HashFloat01(s, 11u));
                pt.Position.y += lerpF(offsetMin.y, offsetMax.y, HashFloat01(s, 12u));
                pt.Position.z += lerpF(offsetMin.z, offsetMax.z, HashFloat01(s, 13u));

                const Mathematics::Vector3 rotDeg{
                    lerpF(rotMin.x, rotMax.x, HashFloat01(s, 21u)),
                    lerpF(rotMin.y, rotMax.y, HashFloat01(s, 22u)),
                    lerpF(rotMin.z, rotMax.z, HashFloat01(s, 23u)),
                };
                pt.Rotation = (pt.Rotation * QuaternionFromEulerDegrees(rotDeg)).Normalized();

                if (uniformScale)
                {
                    const float32 u = HashFloat01(s, 31u);
                    const float32 sv = lerpF(scaleMin.x, scaleMax.x, u);
                    pt.Scale = {pt.Scale.x * sv, pt.Scale.y * sv, pt.Scale.z * sv};
                }
                else
                {
                    pt.Scale = {
                        pt.Scale.x * lerpF(scaleMin.x, scaleMax.x, HashFloat01(s, 31u)),
                        pt.Scale.y * lerpF(scaleMin.y, scaleMax.y, HashFloat01(s, 32u)),
                        pt.Scale.z * lerpF(scaleMin.z, scaleMax.z, HashFloat01(s, 33u)),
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
        std::vector<std::string> meshes;
        if (const auto it = p.find("meshes"); it != p.end() && it->is_array())
        {
            for (const auto& entry : *it)
            {
                if (entry.is_string() && !entry.get<std::string>().empty())
                    meshes.push_back(entry.get<std::string>());
            }
        }
        const std::string singleMesh = ParamString(p, "meshPath");
        if (meshes.empty() && !singleMesh.empty())
            meshes.push_back(singleMesh);
        const std::string materialPath = ParamString(p, "materialPath");

        if (const NodeOutput* in = evalInputOrAny("points"))
        {
            if (!meshes.empty())
            {
                out.Instances.reserve(in->Points.size());
                for (const ProceduralPoint& pt : in->Points)
                {
                    const size_t pick = static_cast<size_t>(HashU32(pt.Seed)) % meshes.size();
                    ProceduralInstance inst{};
                    inst.MeshPath = meshes[pick];
                    inst.MaterialPath = materialPath;
                    inst.SourceNodeId = nodeId;
                    inst.Position = pt.Position;
                    inst.Rotation = pt.Rotation;
                    inst.Scale = pt.Scale;
                    inst.Seed = pt.Seed;
                    out.Instances.push_back(std::move(inst));
                }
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
