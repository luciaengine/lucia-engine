// PolyMesh representation and binary FXLM serialization adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#include "LevelDesign/PolyMesh.h"

#include "Mathematics/Triangulation.h"
#include "Types/Base64.h"
#include "Types/FlatMap.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>

namespace GameEngine::LevelDesign
{
namespace
{

void WriteString(LittleEndianWriter& w, std::string_view s, std::vector<uint8>& out)
{
    w.Write<uint32>(static_cast<uint32>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

bool ReadString(LittleEndianReader& r, std::string& out)
{
    uint32 len = 0;
    if (!r.Read(len))
        return false;
    const uint8* ptr = nullptr;
    if (!r.Take(len, ptr))
        return false;
    out.assign(reinterpret_cast<const char*>(ptr), len);
    return true;
}

bool Base64Decode(std::string_view text, std::vector<uint8>& outBytes)
{
    static constexpr int8 kLut[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-2,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    };

    outBytes.clear();
    uint32 val = 0;
    int valBits = -8;
    for (unsigned char c : text)
    {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t')
            continue;
        const int8 d = kLut[c];
        if (d == -2)
            break;
        if (d < 0)
            return false;
        val = (val << 6) + static_cast<uint32>(d);
        valBits += 6;
        if (valBits >= 0)
        {
            outBytes.push_back(static_cast<uint8>((val >> valBits) & 0xFFu));
            valBits -= 8;
        }
    }
    return true;
}

Mathematics::Vector2 ComputeBoxProjectedUv(const Mathematics::Vector3& pos,
                                           const Mathematics::Vector3& normal,
                                           const FaceUv& uv)
{
    const float32 ax = std::fabs(normal.x);
    const float32 ay = std::fabs(normal.y);
    const float32 az = std::fabs(normal.z);
    float32 u = 0.0f;
    float32 v = 0.0f;
    if (ay >= ax && ay >= az)
    {
        u = pos.x;
        v = pos.z;
    }
    else if (ax >= ay && ax >= az)
    {
        u = pos.z;
        v = pos.y;
    }
    else
    {
        u = pos.x;
        v = pos.y;
    }

    const float32 rad = uv.RotationDeg * std::numbers::pi_v<float32> / 180.0f;
    const float32 cr = std::cos(rad);
    const float32 sr = std::sin(rad);
    const float32 ru = u * cr - v * sr;
    const float32 rv = u * sr + v * cr;
    return Mathematics::Vector2{ru * uv.Scale.x + uv.Offset.x, rv * uv.Scale.y + uv.Offset.y};
}

void BuildTangentBasis(const Mathematics::Vector3& normal, Mathematics::Vector3& outRight,
                       Mathematics::Vector3& outUp)
{
    const Mathematics::Vector3 ref =
        std::fabs(normal.y) < 0.9f ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
                                   : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outRight = Mathematics::Vector3::Cross(ref, normal)
                   .NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    outUp = Mathematics::Vector3::Cross(normal, outRight)
                .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

} // namespace

Mathematics::AABB PolyMesh::ComputeBounds() const
{
    Mathematics::AABB bounds = Mathematics::AABB::Empty();
    for (const Mathematics::Vector3& p : Positions)
        bounds.Expand(p);
    return bounds;
}

Mathematics::Vector3 PolyMesh::ComputeFaceNormal(uint32 faceIndex) const
{
    if (faceIndex >= Faces.size())
        return Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    const PolyFace& f = Faces[faceIndex];
    if (f.CornerCount < 3u || static_cast<size_t>(f.FirstCorner) + f.CornerCount > Corners.size())
        return Mathematics::Vector3(0.0f, 1.0f, 0.0f);

    Mathematics::Vector3 n(0.0f, 0.0f, 0.0f);
    for (uint32 i = 0; i < f.CornerCount; ++i)
    {
        const uint32 i0 = Corners[f.FirstCorner + i];
        const uint32 i1 = Corners[f.FirstCorner + ((i + 1u) % f.CornerCount)];
        if (i0 >= Positions.size() || i1 >= Positions.size())
            continue;
        const Mathematics::Vector3& a = Positions[i0];
        const Mathematics::Vector3& b = Positions[i1];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

std::vector<uint8> PolyMesh::SerializeBinary() const
{
    std::vector<uint8> out;
    LittleEndianWriter w(out);
    w.Write<uint32>(kPolyMeshMagic);
    w.Write<uint32>(kPolyMeshVersion);

    w.Write<uint32>(static_cast<uint32>(Positions.size()));
    for (const auto& p : Positions)
    {
        w.WriteFloat32(p.x);
        w.WriteFloat32(p.y);
        w.WriteFloat32(p.z);
    }

    w.Write<uint32>(static_cast<uint32>(Corners.size()));
    for (uint32 c : Corners)
        w.Write<uint32>(c);

    w.Write<uint32>(static_cast<uint32>(Faces.size()));
    for (const PolyFace& f : Faces)
    {
        w.Write<uint32>(f.FirstCorner);
        w.Write<uint32>(f.CornerCount);
        w.Write<uint32>(f.MaterialSlot);
        w.Write<uint32>(f.SmoothingGroup);
        out.push_back(static_cast<uint8>(f.Uv.Mode));
        w.WriteFloat32(f.Uv.Offset.x);
        w.WriteFloat32(f.Uv.Offset.y);
        w.WriteFloat32(f.Uv.Scale.x);
        w.WriteFloat32(f.Uv.Scale.y);
        w.WriteFloat32(f.Uv.RotationDeg);
    }

    w.Write<uint32>(static_cast<uint32>(Materials.size()));
    for (const std::string& mat : Materials)
        WriteString(w, mat, out);

    w.Write<uint32>(static_cast<uint32>(CornerUvs.size()));
    for (const auto& uv : CornerUvs)
    {
        w.WriteFloat32(uv.x);
        w.WriteFloat32(uv.y);
    }

    w.Write<uint32>(static_cast<uint32>(CornerUv1.size()));
    for (const auto& uv : CornerUv1)
    {
        w.WriteFloat32(uv.x);
        w.WriteFloat32(uv.y);
    }

    w.Write<uint32>(static_cast<uint32>(VertexColors.size()));
    for (uint32 c : VertexColors)
        w.Write<uint32>(c);

    for (const std::string& lm : LayerMaterials)
        WriteString(w, lm, out);
    w.WriteFloat32(LayerBlend);
    return out;
}

bool PolyMesh::DeserializeBinary(std::span<const uint8> bytes)
{
    LittleEndianReader r(bytes);
    uint32 magic = 0;
    uint32 version = 0;
    if (!r.Read(magic) || magic != kPolyMeshMagic || !r.Read(version) || version != kPolyMeshVersion)
        return false;

    auto canRead = [&](uint32 count, size_t minBytesPerElem) -> bool {
        const size_t remaining = (r.Offset() <= bytes.size()) ? (bytes.size() - r.Offset()) : 0u;
        return static_cast<size_t>(count) <= remaining / minBytesPerElem;
    };

    PolyMesh parsed;
    uint32 posCount = 0;
    if (!r.Read(posCount) || !canRead(posCount, 12u))
        return false;
    parsed.Positions.resize(posCount);
    for (auto& p : parsed.Positions)
    {
        if (!r.ReadFloat32(p.x) || !r.ReadFloat32(p.y) || !r.ReadFloat32(p.z))
            return false;
    }

    uint32 cornerCount = 0;
    if (!r.Read(cornerCount) || !canRead(cornerCount, 4u))
        return false;
    parsed.Corners.resize(cornerCount);
    for (uint32& c : parsed.Corners)
    {
        if (!r.Read(c))
            return false;
    }

    uint32 faceCount = 0;
    if (!r.Read(faceCount) || !canRead(faceCount, 37u))
        return false;
    parsed.Faces.resize(faceCount);
    for (PolyFace& f : parsed.Faces)
    {
        const uint8* modeByte = nullptr;
        if (!r.Read(f.FirstCorner) || !r.Read(f.CornerCount) || !r.Read(f.MaterialSlot) ||
            !r.Read(f.SmoothingGroup) || !r.Take(1u, modeByte) ||
            !r.ReadFloat32(f.Uv.Offset.x) || !r.ReadFloat32(f.Uv.Offset.y) ||
            !r.ReadFloat32(f.Uv.Scale.x) || !r.ReadFloat32(f.Uv.Scale.y) ||
            !r.ReadFloat32(f.Uv.RotationDeg))
        {
            return false;
        }
        f.Uv.Mode = static_cast<UvMode>(*modeByte);
    }

    uint32 matCount = 0;
    if (!r.Read(matCount) || !canRead(matCount, 4u))
        return false;
    parsed.Materials.resize(matCount);
    for (std::string& m : parsed.Materials)
    {
        if (!ReadString(r, m))
            return false;
    }

    uint32 uv0Count = 0;
    if (!r.Read(uv0Count) || !canRead(uv0Count, 8u))
        return false;
    parsed.CornerUvs.resize(uv0Count);
    for (auto& uv : parsed.CornerUvs)
    {
        if (!r.ReadFloat32(uv.x) || !r.ReadFloat32(uv.y))
            return false;
    }

    uint32 uv1Count = 0;
    if (!r.Read(uv1Count) || !canRead(uv1Count, 8u))
        return false;
    parsed.CornerUv1.resize(uv1Count);
    for (auto& uv : parsed.CornerUv1)
    {
        if (!r.ReadFloat32(uv.x) || !r.ReadFloat32(uv.y))
            return false;
    }

    uint32 colorCount = 0;
    if (!r.Read(colorCount) || !canRead(colorCount, 4u))
        return false;
    parsed.VertexColors.resize(colorCount);
    for (uint32& c : parsed.VertexColors)
    {
        if (!r.Read(c))
            return false;
    }

    for (std::string& lm : parsed.LayerMaterials)
    {
        if (!ReadString(r, lm))
            return false;
    }
    if (!r.ReadFloat32(parsed.LayerBlend) || !r.AtEnd())
        return false;

    *this = std::move(parsed);
    return true;
}

std::string PolyMesh::SerializeBase64() const
{
    const std::vector<uint8> bin = SerializeBinary();
    return Base64Encode(bin.data(), bin.size());
}

bool PolyMesh::DeserializeBase64(std::string_view base64Text)
{
    std::vector<uint8> bin;
    if (!Base64Decode(base64Text, bin))
        return false;
    return DeserializeBinary(bin);
}

BuiltLevelMesh BuildLevelMesh(const PolyMesh& mesh)
{
    BuiltLevelMesh built;
    built.Bounds = mesh.ComputeBounds();
    if (mesh.Empty())
        return built;

    const bool hasManualUv = mesh.CornerUvs.size() == mesh.Corners.size();
    const bool hasUv1 = mesh.CornerUv1.size() == mesh.Corners.size();
    const bool hasColors = mesh.VertexColors.size() == mesh.Positions.size();

    // Compute per-face normals and accumulate smoothing-group vertex normals.
    std::vector<Mathematics::Vector3> faceNormals(mesh.Faces.size());
    FlatMap<uint64, Mathematics::Vector3> smoothNormals;
    for (uint32 fi = 0; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const Mathematics::Vector3 fn = mesh.ComputeFaceNormal(fi);
        faceNormals[fi] = fn;
        const PolyFace& f = mesh.Faces[fi];
        if (f.SmoothingGroup == 0u || static_cast<size_t>(f.FirstCorner) + f.CornerCount > mesh.Corners.size())
            continue;
        for (uint32 c = 0; c < f.CornerCount; ++c)
        {
            const uint32 vi = mesh.Corners[f.FirstCorner + c];
            const uint64 key = (static_cast<uint64>(vi) << 32u) | static_cast<uint64>(f.SmoothingGroup);
            Mathematics::Vector3& acc = smoothNormals.GetOrInsert(key);
            acc = acc + fn;
        }
    }

    for (uint32 fi = 0; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const PolyFace& f = mesh.Faces[fi];
        if (f.CornerCount < 3u || static_cast<size_t>(f.FirstCorner) + f.CornerCount > mesh.Corners.size())
            continue;

        const Mathematics::Vector3 fn = faceNormals[fi];
        const uint32 baseVert = static_cast<uint32>(built.Vertices.size());

        for (uint32 c = 0; c < f.CornerCount; ++c)
        {
            const uint32 cornerIdx = f.FirstCorner + c;
            const uint32 vi = mesh.Corners[cornerIdx];
            if (vi >= mesh.Positions.size())
                break;

            LevelMeshVertex v;
            v.Position = mesh.Positions[vi];
            v.Normal = fn;
            if (f.SmoothingGroup != 0u)
            {
                const uint64 key =
                    (static_cast<uint64>(vi) << 32u) | static_cast<uint64>(f.SmoothingGroup);
                if (const Mathematics::Vector3* sn = smoothNormals.Find(key))
                    v.Normal = sn->NormalizeOr(fn);
            }

            if (f.Uv.Mode == UvMode::Manual && hasManualUv)
                v.Uv0 = mesh.CornerUvs[cornerIdx];
            else
                v.Uv0 = ComputeBoxProjectedUv(v.Position, fn, f.Uv);

            v.Uv1 = hasUv1 ? mesh.CornerUv1[cornerIdx] : Mathematics::Vector2(0.0f, 0.0f);
            v.Color = hasColors ? mesh.VertexColors[vi] : 0xFFFFFFFFu;
            built.Vertices.push_back(v);
        }

        if (built.Vertices.size() - baseVert != f.CornerCount)
        {
            built.Vertices.resize(baseVert);
            continue;
        }

        // Triangulate via Lucia's Mathematics::EarClip in face-local tangent plane.
        std::vector<uint32> localTris;
        if (f.CornerCount == 3u)
        {
            localTris = {0u, 1u, 2u};
        }
        else
        {
            Mathematics::Vector3 right{};
            Mathematics::Vector3 up{};
            BuildTangentBasis(fn, right, up);
            std::vector<Mathematics::Vector2> pts(f.CornerCount);
            std::vector<uint32> poly(f.CornerCount);
            const Mathematics::Vector3& origin = built.Vertices[baseVert].Position;
            for (uint32 c = 0; c < f.CornerCount; ++c)
            {
                const Mathematics::Vector3 d = built.Vertices[baseVert + c].Position - origin;
                pts[c] = Mathematics::Vector2(Mathematics::Vector3::Dot(d, right),
                                              Mathematics::Vector3::Dot(d, up));
                poly[c] = c;
            }
            Mathematics::EarClip(pts, std::move(poly), localTris);
        }

        for (size_t t = 0; t + 2u < localTris.size(); t += 3u)
        {
            const uint32 i0 = baseVert + localTris[t + 0u];
            const uint32 i1 = baseVert + localTris[t + 1u];
            const uint32 i2 = baseVert + localTris[t + 2u];
            built.Indices.push_back(i0);
            built.Indices.push_back(i1);
            built.Indices.push_back(i2);
            built.TriangleMaterialSlots.push_back(f.MaterialSlot);
        }
    }

    // Accumulate MikkTSpace-style UV-gradient tangents per triangle.
    std::vector<Mathematics::Vector3> tan1(built.Vertices.size(), Mathematics::Vector3{});
    std::vector<Mathematics::Vector3> tan2(built.Vertices.size(), Mathematics::Vector3{});
    for (size_t t = 0; t + 2u < built.Indices.size(); t += 3u)
    {
        const uint32 i0 = built.Indices[t + 0u];
        const uint32 i1 = built.Indices[t + 1u];
        const uint32 i2 = built.Indices[t + 2u];
        const auto& v0 = built.Vertices[i0];
        const auto& v1 = built.Vertices[i1];
        const auto& v2 = built.Vertices[i2];

        const Mathematics::Vector3 e1 = v1.Position - v0.Position;
        const Mathematics::Vector3 e2 = v2.Position - v0.Position;
        const float32 du1 = v1.Uv0.x - v0.Uv0.x;
        const float32 dv1 = v1.Uv0.y - v0.Uv0.y;
        const float32 du2 = v2.Uv0.x - v0.Uv0.x;
        const float32 dv2 = v2.Uv0.y - v0.Uv0.y;
        const float32 det = du1 * dv2 - du2 * dv1;
        if (std::fabs(det) < 1.0e-8f)
            continue;
        const float32 r = 1.0f / det;
        const Mathematics::Vector3 sdir((dv2 * e1.x - dv1 * e2.x) * r,
                                        (dv2 * e1.y - dv1 * e2.y) * r,
                                        (dv2 * e1.z - dv1 * e2.z) * r);
        const Mathematics::Vector3 tdir((du1 * e2.x - du2 * e1.x) * r,
                                        (du1 * e2.y - du2 * e1.y) * r,
                                        (du1 * e2.z - du2 * e1.z) * r);
        tan1[i0] = tan1[i0] + sdir;
        tan1[i1] = tan1[i1] + sdir;
        tan1[i2] = tan1[i2] + sdir;
        tan2[i0] = tan2[i0] + tdir;
        tan2[i1] = tan2[i1] + tdir;
        tan2[i2] = tan2[i2] + tdir;
    }

    for (size_t i = 0; i < built.Vertices.size(); ++i)
    {
        const Mathematics::Vector3& n = built.Vertices[i].Normal;
        const Mathematics::Vector3& t = tan1[i];
        Mathematics::Vector3 ortho = (t - n * Mathematics::Vector3::Dot(n, t));
        if (ortho.LengthSquared() < 1.0e-8f)
        {
            Mathematics::Vector3 dummy;
            BuildTangentBasis(n, ortho, dummy);
        }
        else
        {
            ortho = ortho.Normalize();
        }
        const float32 handedness =
            Mathematics::Vector3::Dot(Mathematics::Vector3::Cross(n, ortho), tan2[i]) < 0.0f ? -1.0f
                                                                                             : 1.0f;
        built.Vertices[i].Tangent = Mathematics::Vector4(ortho.x, ortho.y, ortho.z, handedness);
    }

    return built;
}

} // namespace GameEngine::LevelDesign
