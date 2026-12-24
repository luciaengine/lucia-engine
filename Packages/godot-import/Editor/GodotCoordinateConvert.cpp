#include "GodotCoordinateConvert.h"

#include "Components/Transform.h"
#include "Mathematics/MatrixOps.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <vector>

namespace GameEngine::GodotImport
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

GodotBasisData MakeIdentityBasis()
{
    return GodotBasisData{};
}

GodotBasisData BasisFromEuler(const Mathematics::Vector3& euler, int64_t order)
{
    const float cx = std::cos(euler.x), sx = std::sin(euler.x);
    const float cy = std::cos(euler.y), sy = std::sin(euler.y);
    const float cz = std::cos(euler.z), sz = std::sin(euler.z);

    const GodotBasisData rx{{1.0f, 0.0f, 0.0f, 0.0f, cx, -sx, 0.0f, sx, cx}};
    const GodotBasisData ry{{cy, 0.0f, sy, 0.0f, 1.0f, 0.0f, -sy, 0.0f, cy}};
    const GodotBasisData rz{{cz, -sz, 0.0f, sz, cz, 0.0f, 0.0f, 0.0f, 1.0f}};

    auto mul = [](const GodotBasisData& a, const GodotBasisData& b) {
        GodotBasisData r;
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                r.Rows[row * 3 + col] = a.Rows[row * 3 + 0] * b.Rows[0 * 3 + col] +
                                        a.Rows[row * 3 + 1] * b.Rows[1 * 3 + col] +
                                        a.Rows[row * 3 + 2] * b.Rows[2 * 3 + col];
        return r;
    };

    // Godot EulerOrder: 0=XYZ, 1=XZY, 2=YXZ (default), 3=YZX, 4=ZXY, 5=ZYX.
    switch (order)
    {
    case 0: return mul(mul(rx, ry), rz);
    case 1: return mul(mul(rx, rz), ry);
    case 3: return mul(mul(ry, rz), rx);
    case 4: return mul(mul(rz, rx), ry);
    case 5: return mul(mul(rz, ry), rx);
    case 2:
    default: return mul(mul(ry, rx), rz);
    }
}

GodotBasisData BasisFromQuat(const Mathematics::Quaternion& q)
{
    const auto& g = q.GetGLM();
    const float x = g.x, y = g.y, z = g.z, w = g.w;
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    GodotBasisData b;
    b.Rows = {
        1.0f - 2.0f * (yy + zz), 2.0f * (xy - wz), 2.0f * (xz + wy),
        2.0f * (xy + wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz - wx),
        2.0f * (xz - wy), 2.0f * (yz + wx), 1.0f - 2.0f * (xx + yy)
    };
    return b;
}

float BasisDeterminant(const Mathematics::Matrix3x3& m)
{
    return glm::determinant(m.GetGLM());
}

struct ObjVertex
{
    Mathematics::Vector3 Pos;
    Mathematics::Vector3 Normal;
    Mathematics::Vector2 Uv;
};

struct ObjTriangle
{
    uint32_t I0 = 0;
    uint32_t I1 = 0;
    uint32_t I2 = 0;
};

void AppendOrientedTri(const std::vector<ObjVertex>& verts, std::vector<ObjTriangle>& tris,
                       uint32_t i0, uint32_t i1, uint32_t i2, const Mathematics::Vector3& refNormal)
{
    const Mathematics::Vector3 e1 = verts[i1].Pos - verts[i0].Pos;
    const Mathematics::Vector3 e2 = verts[i2].Pos - verts[i0].Pos;
    if (Mathematics::Vector3::Dot(Mathematics::Vector3::Cross(e1, e2), refNormal) < 0.0f)
        std::swap(i1, i2);
    tris.push_back({i0, i1, i2});
}

bool WriteMeshObj(const std::filesystem::path& dstObj,
                  const std::vector<ObjVertex>& verts,
                  const std::vector<ObjTriangle>& tris,
                  const char* objectName,
                  std::string* outError)
{
    std::error_code ec;
    std::filesystem::create_directories(dstObj.parent_path(), ec);
    std::ofstream out(dstObj, std::ios::binary);
    if (!out.is_open())
    {
        if (outError)
            *outError = "Failed to open output OBJ: " + PathToUtf8(dstObj);
        return false;
    }

    out << std::setprecision(7);
    out << "o " << objectName << "\n";
    for (const ObjVertex& v : verts)
        out << "v " << v.Pos.x << ' ' << v.Pos.y << ' ' << v.Pos.z << "\n";
    for (const ObjVertex& v : verts)
        out << "vt " << v.Uv.x << ' ' << v.Uv.y << "\n";
    for (const ObjVertex& v : verts)
        out << "vn " << v.Normal.x << ' ' << v.Normal.y << ' ' << v.Normal.z << "\n";
    for (const ObjTriangle& t : tris)
    {
        const uint32_t a = t.I0 + 1u;
        const uint32_t b = t.I1 + 1u;
        const uint32_t c = t.I2 + 1u;
        out << "f " << a << '/' << a << '/' << a << ' '
            << b << '/' << b << '/' << b << ' '
            << c << '/' << c << '/' << c << "\n";
    }
    return out.good();
}

} // namespace

bool ConvertedTransform::IsDecomposable() const
{
    return Mathematics::IsRotationTimesScale(Basis);
}

void ConvertedTransform::Decompose(Mathematics::Quaternion& outRotation, Mathematics::Vector3& outScale) const
{
    Components::Transform tmp;
    tmp.Basis = Basis;
    Mathematics::Vector3 scale = tmp.GetScale();
    if (BasisDeterminant(Basis) < 0.0f)
    {
        scale.x = -scale.x;
        tmp.Basis[0] = -tmp.Basis[0];
    }
    outScale = scale;
    outRotation = tmp.GetRotation();
}

Mathematics::Vector3 ConvertGodotPosition(const Mathematics::Vector3& godotPos)
{
    return {godotPos.x, godotPos.y, -godotPos.z};
}

Mathematics::Quaternion ConvertGodotQuaternion(const Mathematics::Quaternion& godotQuat)
{
    const auto& g = godotQuat.GetGLM();
    // Similarity transform by S = diag(1, 1, -1) flips x and y imaginary components and preserves z and w.
    const float x = -g.x;
    const float y = -g.y;
    const float z = g.z;
    const float w = g.w;
    const float lenSq = x * x + y * y + z * z + w * w;
    if (lenSq > 1.0e-12f)
    {
        const float inv = 1.0f / std::sqrt(lenSq);
        return Mathematics::Quaternion(w * inv, x * inv, y * inv, z * inv);
    }
    return Mathematics::Quaternion::Identity();
}

Mathematics::Quaternion GodotEulerToLuciaQuaternion(const Mathematics::Vector3& euler, int64_t order)
{
    ConvertedTransform xf;
    xf.Basis = ConvertGodotBasis(BasisFromEuler(euler, order));
    Mathematics::Quaternion rot;
    Mathematics::Vector3 scale;
    xf.Decompose(rot, scale);
    return rot;
}

Mathematics::Matrix3x3 ConvertGodotBasis(const GodotBasisData& godotBasis)
{
    // Similarity transform B_L = S * B_G * S with S = diag(1, 1, -1).
    const auto& r = godotBasis.Rows;
    const Mathematics::Vector3 row0{r[0], r[1], -r[2]};
    const Mathematics::Vector3 row1{r[3], r[4], -r[5]};
    const Mathematics::Vector3 row2{-r[6], -r[7], r[8]};
    return Mathematics::Matrix3x3::FromRows(row0, row1, row2);
}

ConvertedTransform ConvertGodotTransform(const GodotTransform3DData& godotTransform)
{
    ConvertedTransform out;
    out.Position = ConvertGodotPosition(godotTransform.Origin);
    out.Basis = ConvertGodotBasis(godotTransform.Basis);
    return out;
}

GodotTransform3DData ExtractGodotNodeTransform(const GodotPropertyMap& props)
{
    if (const GodotValue* xfVal = props.Find("transform"))
    {
        if (const GodotTransform3DData* xf = xfVal->TryTransform3D())
            return *xf;
    }

    GodotTransform3DData out;
    out.Basis = MakeIdentityBasis();
    if (const GodotValue* posVal = props.Find("position"))
    {
        if (const Mathematics::Vector3* p = posVal->TryVec3())
            out.Origin = *p;
    }
    if (const GodotValue* basisVal = props.Find("basis"))
    {
        if (const GodotBasisData* b = basisVal->TryBasis())
            out.Basis = *b;
    }
    else if (const GodotValue* quatVal = props.Find("quaternion"))
    {
        if (const Mathematics::Quaternion* q = quatVal->TryQuat())
            out.Basis = BasisFromQuat(*q);
    }
    else if (const GodotValue* rotVal = props.Find("rotation"))
    {
        if (const Mathematics::Vector3* r = rotVal->TryVec3())
        {
            const GodotValue* orderVal = props.Find("rotation_order");
            const int64_t order = orderVal ? orderVal->AsInt(2) : 2;
            out.Basis = BasisFromEuler(*r, order);
        }
    }
    if (const GodotValue* scaleVal = props.Find("scale"))
    {
        if (const Mathematics::Vector3* s = scaleVal->TryVec3())
        {
            for (int row = 0; row < 3; ++row)
            {
                out.Basis.Rows[row * 3 + 0] *= s->x;
                out.Basis.Rows[row * 3 + 1] *= s->y;
                out.Basis.Rows[row * 3 + 2] *= s->z;
            }
        }
    }
    return out;
}

GodotTransform3DData MultiplyGodotTransform(const GodotTransform3DData& parent, const GodotTransform3DData& child)
{
    GodotTransform3DData out;
    const auto& a = parent.Basis.Rows;
    const auto& b = child.Basis.Rows;
    for (int row = 0; row < 3; ++row)
    {
        for (int col = 0; col < 3; ++col)
        {
            out.Basis.Rows[row * 3 + col] = a[row * 3 + 0] * b[0 * 3 + col] +
                                            a[row * 3 + 1] * b[1 * 3 + col] +
                                            a[row * 3 + 2] * b[2 * 3 + col];
        }
    }
    out.Origin.x = a[0] * child.Origin.x + a[1] * child.Origin.y + a[2] * child.Origin.z + parent.Origin.x;
    out.Origin.y = a[3] * child.Origin.x + a[4] * child.Origin.y + a[5] * child.Origin.z + parent.Origin.y;
    out.Origin.z = a[6] * child.Origin.x + a[7] * child.Origin.y + a[8] * child.Origin.z + parent.Origin.z;
    return out;
}

Mathematics::Matrix3x3 ApplyGltfAlignment(const Mathematics::Matrix3x3& luciaBasis)
{
    // R_y(180 deg) = diag(-1, 1, -1) composed with Lucia's default MirrorAxis={true,false,false}
    // yields diag(1, 1, -1), matching ConvertGodotPosition / ConvertGodotBasis.
    const Mathematics::Matrix3x3 rotY180 = Mathematics::Matrix3x3::FromRows(
        {-1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, -1.0f});
    return luciaBasis * rotY180;
}

bool ConvertObjFileRightToLeft(const std::filesystem::path& srcObj,
                               const std::filesystem::path& dstObj,
                               std::string* outError)
{
    std::ifstream in(srcObj, std::ios::binary);
    if (!in.is_open())
    {
        if (outError)
            *outError = "Failed to open source OBJ: " + PathToUtf8(srcObj);
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(dstObj.parent_path(), ec);
    std::ofstream out(dstObj, std::ios::binary);
    if (!out.is_open())
    {
        if (outError)
            *outError = "Failed to write converted OBJ: " + PathToUtf8(dstObj);
        return false;
    }

    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string_view trimmed = TrimWhitespaceView(line);
        if (trimmed.starts_with("v "))
        {
            std::istringstream ss{std::string(trimmed.substr(2))};
            double x = 0.0, y = 0.0, z = 0.0;
            if (ss >> x >> y >> z)
            {
                out << "v " << std::setprecision(9) << x << ' ' << y << ' ' << -z;
                std::string rest;
                std::getline(ss, rest);
                out << rest << "\n";
                continue;
            }
        }
        else if (trimmed.starts_with("vn "))
        {
            std::istringstream ss{std::string(trimmed.substr(3))};
            double nx = 0.0, ny = 0.0, nz = 0.0;
            if (ss >> nx >> ny >> nz)
            {
                out << "vn " << std::setprecision(9) << nx << ' ' << ny << ' ' << -nz << "\n";
                continue;
            }
        }
        else if (trimmed.starts_with("f "))
        {
            std::istringstream ss{std::string(trimmed.substr(2))};
            std::vector<std::string> tokens;
            std::string tok;
            while (ss >> tok)
                tokens.push_back(std::move(tok));
            if (tokens.size() >= 3)
            {
                std::reverse(tokens.begin(), tokens.end());
                out << "f";
                for (const std::string& t : tokens)
                    out << ' ' << t;
                out << "\n";
                continue;
            }
        }
        out << line << "\n";
    }
    return out.good();
}

bool WriteCylinderObj(const std::filesystem::path& dstObj,
                      float topRadius,
                      float bottomRadius,
                      float height,
                      uint32_t radialSegments,
                      bool capTop,
                      bool capBottom,
                      std::string* outError)
{
    const uint32_t segs = std::max(radialSegments, 3u);
    const float h = std::max(height, 1.0e-4f);
    const float halfH = h * 0.5f;
    const float rTop = std::max(topRadius, 0.0f);
    const float rBot = std::max(bottomRadius, 0.0f);
    const float slope = (rBot - rTop) / h;

    std::vector<ObjVertex> verts;
    std::vector<ObjTriangle> tris;

    const uint32_t sideStart = static_cast<uint32_t>(verts.size());
    for (uint32_t y = 0; y <= 1u; ++y)
    {
        const float v = static_cast<float>(y);
        const float radius = y == 0u ? rTop : rBot;
        const float py = y == 0u ? halfH : -halfH;
        for (uint32_t x = 0; x <= segs; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(segs);
            const float theta = u * 2.0f * kPi;
            const float s = std::sin(theta);
            const float c = std::cos(theta);
            Mathematics::Vector3 n{s, slope, c};
            n = n.NormalizeOr({0.0f, 1.0f, 0.0f});
            verts.push_back({{radius * s, py, radius * c}, n, {u, 1.0f - v}});
        }
    }

    const uint32_t stride = segs + 1u;
    for (uint32_t x = 0; x < segs; ++x)
    {
        const uint32_t a = sideStart + x;
        const uint32_t b = sideStart + stride + x;
        const uint32_t c = sideStart + stride + x + 1u;
        const uint32_t d = sideStart + x + 1u;
        const Mathematics::Vector3 refN = (verts[a].Normal + verts[c].Normal).NormalizeOr({0.0f, 1.0f, 0.0f});
        AppendOrientedTri(verts, tris, a, b, d, refN);
        AppendOrientedTri(verts, tris, b, c, d, refN);
    }

    auto emitCap = [&](bool top, float radius)
    {
        if (radius <= 1.0e-5f)
            return;
        const Mathematics::Vector3 capN = top ? Mathematics::Vector3{0.0f, 1.0f, 0.0f}
                                              : Mathematics::Vector3{0.0f, -1.0f, 0.0f};
        const float py = top ? halfH : -halfH;
        const uint32_t center = static_cast<uint32_t>(verts.size());
        verts.push_back({{0.0f, py, 0.0f}, capN, {0.5f, 0.5f}});
        const uint32_t ringStart = static_cast<uint32_t>(verts.size());
        for (uint32_t x = 0; x <= segs; ++x)
        {
            const float theta = (2.0f * kPi * static_cast<float>(x)) / static_cast<float>(segs);
            const float s = std::sin(theta);
            const float c = std::cos(theta);
            verts.push_back({{radius * s, py, radius * c}, capN, {s * 0.5f + 0.5f, c * 0.5f + 0.5f}});
        }
        for (uint32_t x = 0; x < segs; ++x)
            AppendOrientedTri(verts, tris, center, ringStart + x, ringStart + x + 1u, capN);
    };

    if (capTop)
        emitCap(true, rTop);
    if (capBottom)
        emitCap(false, rBot);

    return WriteMeshObj(dstObj, verts, tris, "Cylinder", outError);
}

bool WriteCapsuleObj(const std::filesystem::path& dstObj,
                     float radius,
                     float totalHeight,
                     uint32_t radialSegments,
                     uint32_t rings,
                     std::string* outError)
{
    const float r = std::max(radius, 1.0e-4f);
    const float cylHalfH = std::max(0.0f, (totalHeight * 0.5f) - r);
    const uint32_t segs = std::max(radialSegments, 6u);
    const uint32_t capRings = std::max(rings, 2u);

    std::vector<ObjVertex> verts;
    std::vector<ObjTriangle> tris;

    const uint32_t totalLat = capRings * 2u + 1u;
    for (uint32_t lat = 0; lat <= totalLat; ++lat)
    {
        float phi = 0.0f;
        float yOffset = 0.0f;
        if (lat <= capRings)
        {
            phi = (static_cast<float>(lat) / static_cast<float>(capRings)) * (kPi * 0.5f);
            yOffset = cylHalfH;
        }
        else
        {
            const uint32_t lowerIdx = lat - (capRings + 1u);
            phi = (kPi * 0.5f) + (static_cast<float>(lowerIdx) / static_cast<float>(capRings)) * (kPi * 0.5f);
            yOffset = -cylHalfH;
        }
        const float sinP = std::sin(phi);
        const float cosP = std::cos(phi);
        const float py = r * cosP + yOffset;
        const float v = (totalHeight > 1.0e-4f) ? ((py + totalHeight * 0.5f) / totalHeight) : 0.5f;

        for (uint32_t lon = 0; lon <= segs; ++lon)
        {
            const float u = static_cast<float>(lon) / static_cast<float>(segs);
            const float theta = u * 2.0f * kPi;
            const float sinT = std::sin(theta);
            const float cosT = std::cos(theta);
            const Mathematics::Vector3 n{sinP * sinT, cosP, sinP * cosT};
            verts.push_back({{r * n.x, py, r * n.z}, n, {u, v}});
        }
    }

    const uint32_t stride = segs + 1u;
    for (uint32_t lat = 0; lat < totalLat; ++lat)
    {
        for (uint32_t lon = 0; lon < segs; ++lon)
        {
            const uint32_t a = lat * stride + lon;
            const uint32_t b = (lat + 1u) * stride + lon;
            const uint32_t c = (lat + 1u) * stride + lon + 1u;
            const uint32_t d = lat * stride + lon + 1u;
            const Mathematics::Vector3 refN = (verts[a].Normal + verts[c].Normal).NormalizeOr({0.0f, 1.0f, 0.0f});
            AppendOrientedTri(verts, tris, a, b, d, refN);
            AppendOrientedTri(verts, tris, b, c, d, refN);
        }
    }

    return WriteMeshObj(dstObj, verts, tris, "Capsule", outError);
}

} // namespace GameEngine::GodotImport
