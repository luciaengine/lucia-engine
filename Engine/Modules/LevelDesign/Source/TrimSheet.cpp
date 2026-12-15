// Trim-sheet UV mapping adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "LevelDesign/TrimSheet.h"

#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <deque>

namespace GameEngine::LevelDesign
{
namespace
{

const TrimStrip* FindStrip(const TrimSheetDesc& sheet, std::string_view name)
{
    for (const TrimStrip& s : sheet.Strips)
    {
        if (s.Name == name)
            return &s;
    }
    return nullptr;
}

void MapFaceToTrimStrip(PolyMesh& out, uint32 faceIdx, const TrimStrip& strip,
                        float32 aspect, float32 uStartOffset)
{
    PolyFace& f = out.Faces[faceIdx];
    if (f.CornerCount < 3u || f.FirstCorner + f.CornerCount > out.Corners.size())
        return;

    const Mathematics::Vector3 fn = out.ComputeFaceNormal(faceIdx);
    // Find longest edge to define U axis along the strip run.
    float32 bestLenSq = -1.0f;
    Mathematics::Vector3 uAxis(1.0f, 0.0f, 0.0f);
    for (uint32 c = 0u; c < f.CornerCount; ++c)
    {
        const Mathematics::Vector3& p0 = out.Positions[out.Corners[f.FirstCorner + c]];
        const Mathematics::Vector3& p1 =
            out.Positions[out.Corners[f.FirstCorner + ((c + 1u) % f.CornerCount)]];
        const Mathematics::Vector3 e = p1 - p0;
        const float32 lsq = e.LengthSquared();
        if (lsq > bestLenSq)
        {
            bestLenSq = lsq;
            uAxis = e.NormalizeOr(uAxis);
        }
    }
    const Mathematics::Vector3 vAxis = Mathematics::Vector3::Cross(fn, uAxis).NormalizeOrZero();

    float32 minU = 1.0e9f, minV = 1.0e9f, maxV = -1.0e9f;
    for (uint32 c = 0u; c < f.CornerCount; ++c)
    {
        const Mathematics::Vector3& p = out.Positions[out.Corners[f.FirstCorner + c]];
        minU = std::min(minU, Mathematics::Vector3::Dot(p, uAxis));
        const float32 v = Mathematics::Vector3::Dot(p, vAxis);
        minV = std::min(minV, v);
        maxV = std::max(maxV, v);
    }

    const float32 faceHeight = std::max(1.0e-4f, maxV - minV);
    const float32 stripHeight = std::max(1.0e-4f, strip.V1 - strip.V0);
    // Tile U at square texels relative to strip height and sheet aspect ratio.
    const float32 uScale = stripHeight / (faceHeight * std::max(0.05f, aspect));

    for (uint32 c = 0u; c < f.CornerCount; ++c)
    {
        const uint32 ci = f.FirstCorner + c;
        const Mathematics::Vector3& p = out.Positions[out.Corners[ci]];
        const float32 u = (Mathematics::Vector3::Dot(p, uAxis) - minU) * uScale + uStartOffset;
        const float32 t = (Mathematics::Vector3::Dot(p, vAxis) - minV) / faceHeight;
        const float32 v = strip.V0 + t * (strip.V1 - strip.V0);
        out.CornerUvs[ci] = Mathematics::Vector2(u, v);
    }
    f.Uv.Mode = UvMode::Manual;
}

} // namespace

bool ParseTrimSheetJson(std::string_view jsonText, TrimSheetDesc& outSheet,
                        std::string& outError)
{
    nlohmann::json root = nlohmann::json::parse(jsonText, nullptr, false);
    if (root.is_discarded() || !root.is_object())
    {
        outError = "Invalid trim sheet JSON";
        return false;
    }
    TrimSheetDesc sheet;
    sheet.Material = root.value("material", std::string{});
    sheet.Aspect = root.value("aspect", 1.0f);
    if (!root.contains("strips") || !root["strips"].is_array())
    {
        outError = "Trim sheet missing 'strips' array";
        return false;
    }
    for (const auto& js : root["strips"])
    {
        if (!js.is_object() || !js.contains("name"))
        {
            outError = "Trim strip missing 'name'";
            return false;
        }
        TrimStrip s;
        s.Name = js["name"].get<std::string>();
        s.V0 = js.value("v0", 0.0f);
        s.V1 = js.value("v1", 1.0f);
        sheet.Strips.push_back(std::move(s));
    }
    outSheet = std::move(sheet);
    return true;
}

PolyMesh ApplyTrimStrip(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                        const TrimSheetDesc& sheet, std::string_view stripName,
                        bool propagateSharedEdges)
{
    const TrimStrip* strip = FindStrip(sheet, stripName);
    if (strip == nullptr || mesh.Empty())
        return mesh;

    PolyMesh out = mesh;
    if (out.CornerUvs.size() != out.Corners.size())
        out.CornerUvs.assign(out.Corners.size(), Mathematics::Vector2(0.0f, 0.0f));

    FlatMap<uint64, std::vector<uint32>> edgeFaces;
    for (uint32 fi = 0u; fi < static_cast<uint32>(out.Faces.size()); ++fi)
    {
        const PolyFace& f = out.Faces[fi];
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 a = out.Corners[f.FirstCorner + c];
            const uint32 b = out.Corners[f.FirstCorner + ((c + 1u) % f.CornerCount)];
            const uint64 key = (static_cast<uint64>(std::min(a, b)) << 32u) |
                               static_cast<uint64>(std::max(a, b));
            edgeFaces.GetOrInsert(key).push_back(fi);
        }
    }

    FlatSet<uint32> visited;
    std::deque<uint32> queue;
    for (uint32 fi : faceIndices)
    {
        if (fi < out.Faces.size() && !visited.Contains(fi))
        {
            visited.Insert(fi);
            queue.push_back(fi);
        }
    }

    float32 uCursor = 0.0f;
    while (!queue.empty())
    {
        const uint32 fi = queue.front();
        queue.pop_front();
        MapFaceToTrimStrip(out, fi, *strip, sheet.Aspect, uCursor);

        if (!propagateSharedEdges)
            continue;
        const PolyFace& f = out.Faces[fi];
        const Mathematics::Vector3 fn = out.ComputeFaceNormal(fi);
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 a = out.Corners[f.FirstCorner + c];
            const uint32 b = out.Corners[f.FirstCorner + ((c + 1u) % f.CornerCount)];
            const uint64 key = (static_cast<uint64>(std::min(a, b)) << 32u) |
                               static_cast<uint64>(std::max(a, b));
            if (const auto* adj = edgeFaces.Find(key))
            {
                for (uint32 nb : *adj)
                {
                    if (!visited.Contains(nb) &&
                        Mathematics::Vector3::Dot(fn, out.ComputeFaceNormal(nb)) > 0.5f)
                    {
                        visited.Insert(nb);
                        queue.push_back(nb);
                    }
                }
            }
        }
        uCursor += 0.25f;
    }

    return out;
}

} // namespace GameEngine::LevelDesign
