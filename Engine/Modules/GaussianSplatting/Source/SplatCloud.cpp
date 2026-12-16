#include "GaussianSplatting/SplatCloud.h"

#include "Mathematics/Interpolation.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GaussianSplatting
{
namespace
{

constexpr float32 kShC0 = 0.28209479177387814f;
constexpr float32 kShC1 = 0.4886025119029199f;
constexpr float32 kShC2[5] = {
    1.0925484305920792f,
   -1.0925484305920792f,
    0.31539156525252005f,
   -1.0925484305920792f,
    0.5462742152960396f,
};
constexpr float32 kShC3[7] = {
   -0.5900435899266435f,
    2.890611442640554f,
   -0.4570457994644658f,
    0.3731763325901154f,
   -0.4570457994644658f,
    1.445305721320277f,
   -0.5900435899266435f,
};

float32 Sigmoid(float32 x)
{
    if (x >= 0.0f)
    {
        const float32 e = std::exp(-x);
        return 1.0f / (1.0f + e);
    }
    const float32 e = std::exp(x);
    return e / (1.0f + e);
}

float32 SafeLogit(float32 p)
{
    const float32 c = std::clamp(p, 1.0e-4f, 1.0f - 1.0e-4f);
    return std::log(c / (1.0f - c));
}

template <typename T>
void AppendLe(std::vector<uint8>& out, const T& value)
{
    const size_t pos = out.size();
    out.resize(pos + sizeof(T));
    std::memcpy(out.data() + pos, &value, sizeof(T));
}

template <typename T>
bool ReadLe(std::span<const uint8> bytes, size_t& cursor, T& out)
{
    if (cursor + sizeof(T) > bytes.size())
    {
        return false;
    }
    std::memcpy(&out, bytes.data() + cursor, sizeof(T));
    cursor += sizeof(T);
    return true;
}

uint32 PlyTypeSize(std::string_view typeName)
{
    if (typeName == "char" || typeName == "int8" || typeName == "uchar" || typeName == "uint8") return 1u;
    if (typeName == "short" || typeName == "int16" || typeName == "ushort" || typeName == "uint16") return 2u;
    if (typeName == "int" || typeName == "int32" || typeName == "uint" || typeName == "uint32" || typeName == "float" || typeName == "float32") return 4u;
    if (typeName == "double" || typeName == "float64") return 8u;
    return 0u;
}

float32 ReadPlyScalar(const uint8* ptr, std::string_view typeName)
{
    if (typeName == "float" || typeName == "float32")
    {
        float32 v = 0.0f;
        std::memcpy(&v, ptr, sizeof(float32));
        return v;
    }
    if (typeName == "double" || typeName == "float64")
    {
        float64 v = 0.0;
        std::memcpy(&v, ptr, sizeof(float64));
        return static_cast<float32>(v);
    }
    if (typeName == "uchar" || typeName == "uint8")
    {
        return static_cast<float32>(ptr[0]) / 255.0f;
    }
    if (typeName == "int" || typeName == "int32")
    {
        int32 v = 0;
        std::memcpy(&v, ptr, sizeof(int32));
        return static_cast<float32>(v);
    }
    if (typeName == "uint" || typeName == "uint32")
    {
        uint32 v = 0;
        std::memcpy(&v, ptr, sizeof(uint32));
        return static_cast<float32>(v);
    }
    return 0.0f;
}

} // namespace

void SplatCloud::RecomputeBounds()
{
    Bounds = Mathematics::AABB::Empty();
    for (const SplatGaussian& g : Splats)
    {
        const float32 maxScale = std::max({g.Scale.x, g.Scale.y, g.Scale.z, 0.0f}) * 3.0f;
        Bounds.Expand(g.Position - Mathematics::Vector3{maxScale, maxScale, maxScale});
        Bounds.Expand(g.Position + Mathematics::Vector3{maxScale, maxScale, maxScale});
    }
}

Mathematics::Vector3 SplatCloud::EvaluateColor(size_t index, const Mathematics::Vector3& viewDirFromCamera) const
{
    if (index >= Splats.size())
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    const SplatGaussian& g = Splats[index];
    Mathematics::Vector3 result = Mathematics::Vector3{0.5f, 0.5f, 0.5f} + g.ShDc * kShC0;

    if (ShDegree >= 1u)
    {
        const Mathematics::Vector3 dir = viewDirFromCamera.NormalizeOr({0.0f, 0.0f, 1.0f});
        const float32 x = dir.x;
        const float32 y = dir.y;
        const float32 z = dir.z;

        const size_t restPerChannel = (ShDegree == 1u) ? 3u : (ShDegree == 2u ? 8u : 15u);
        auto coeff = [&](uint32 channel, size_t k) -> float32
        {
            return (k < restPerChannel && channel * restPerChannel + k < 45u)
                ? g.ShRest[channel * 15u + k]
                : 0.0f;
        };

        for (uint32 c = 0; c < 3u; ++c)
        {
            const float32 c1Val =
                kShC1 * (-y * coeff(c, 0) + z * coeff(c, 1) - x * coeff(c, 2));
            result[c] += c1Val;

            if (ShDegree >= 2u)
            {
                const float32 xx = x * x, yy = y * y, zz = z * z;
                const float32 xy = x * y, yz = y * z, xz = x * z;
                const float32 c2Val =
                    kShC2[0] * xy * coeff(c, 3) +
                    kShC2[1] * yz * coeff(c, 4) +
                    kShC2[2] * (2.0f * zz - xx - yy) * coeff(c, 5) +
                    kShC2[3] * xz * coeff(c, 6) +
                    kShC2[4] * (xx - yy) * coeff(c, 7);
                result[c] += c2Val;

                if (ShDegree >= 3u)
                {
                    const float32 c3Val =
                        kShC3[0] * y * (3.0f * xx - yy) * coeff(c, 8) +
                        kShC3[1] * xy * z * coeff(c, 9) +
                        kShC3[2] * y * (4.0f * zz - xx - yy) * coeff(c, 10) +
                        kShC3[3] * z * (2.0f * zz - 3.0f * xx - 3.0f * yy) * coeff(c, 11) +
                        kShC3[4] * x * (4.0f * zz - xx - yy) * coeff(c, 12) +
                        kShC3[5] * z * (xx - yy) * coeff(c, 13) +
                        kShC3[6] * x * (xx - 3.0f * yy) * coeff(c, 14);
                    result[c] += c3Val;
                }
            }
        }
    }

    return Mathematics::Vector3{
        std::max(0.0f, result.x),
        std::max(0.0f, result.y),
        std::max(0.0f, result.z),
    };
}

Mathematics::Matrix3x3 SplatCloud::ComputeCovariance3D(size_t index) const
{
    if (index >= Splats.size())
    {
        return Mathematics::Matrix3x3::Identity();
    }
    const SplatGaussian& g = Splats[index];
    const glm::quat q = g.Rotation.Normalized().GetGLM();
    const glm::mat3 R = glm::mat3_cast(q);
    const glm::mat3 S(
        g.Scale.x, 0.0f, 0.0f,
        0.0f, g.Scale.y, 0.0f,
        0.0f, 0.0f, g.Scale.z);
    const glm::mat3 M = R * S;
    const glm::mat3 Sigma = M * glm::transpose(M);
    return Mathematics::Matrix3x3(Sigma);
}

SplatCloud LoadSplatCloudFromPly(std::span<const uint8> bytes, std::string* outError)
{
    SplatCloud cloud;
    if (bytes.size() < 16u)
    {
        if (outError) *outError = "PLY buffer too small";
        return cloud;
    }

    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    size_t headerEnd = text.find("end_header\n");
    size_t headerStep = 11u;
    if (headerEnd == std::string_view::npos)
    {
        headerEnd = text.find("end_header\r\n");
        headerStep = 12u;
    }
    if (headerEnd == std::string_view::npos)
    {
        if (outError) *outError = "Missing PLY end_header marker";
        return cloud;
    }

    const std::string_view headerView = text.substr(0, headerEnd);
    const std::vector<std::string_view> headerLines = Split(headerView, '\n');
    bool isAscii = false;
    bool isBinaryLe = false;
    bool inVertexElement = false;
    size_t vertexCount = 0;

    struct Prop
    {
        std::string Name;
        std::string Type;
        uint32 ByteSize = 4;
        uint32 ByteOffset = 0;
        int32 SemanticSlot = -1;
    };
    std::vector<Prop> props;
    uint32 vertexStride = 0;
    size_t maxRestIndex = 0;
    bool hasRest = false;

    auto collectTokens = [](std::string_view lineView, std::vector<std::string_view>& outTokens)
    {
        outTokens.clear();
        for (std::string_view field : SplitAtAnyOf(lineView, " \t\r"))
        {
            if (!field.empty())
                outTokens.push_back(field);
        }
    };

    std::vector<std::string_view> tokens;
    for (std::string_view rawLine : headerLines)
    {
        collectTokens(rawLine, tokens);
        if (tokens.empty())
            continue;
        const std::string_view tok = tokens[0];
        if (tok == "format" && tokens.size() >= 2)
        {
            const std::string_view fmt = tokens[1];
            if (fmt == "ascii") isAscii = true;
            else if (fmt == "binary_little_endian") isBinaryLe = true;
        }
        else if (tok == "element" && tokens.size() >= 3)
        {
            const std::string_view elemName = tokens[1];
            const uint64 count = ParseUnsigned(tokens[2]).value_or(0u);
            inVertexElement = (elemName == "vertex");
            if (inVertexElement) vertexCount = static_cast<size_t>(count);
        }
        else if (tok == "property" && inVertexElement && tokens.size() >= 3)
        {
            const std::string_view ptype = tokens[1];
            const std::string_view pname = tokens[2];
            if (ptype == "list") continue;
            Prop p;
            p.Type = std::string(ptype);
            p.Name = std::string(pname);
            p.ByteSize = PlyTypeSize(p.Type);
            p.ByteOffset = vertexStride;
            vertexStride += p.ByteSize;

            if (pname == "x") p.SemanticSlot = 0;
            else if (pname == "y") p.SemanticSlot = 1;
            else if (pname == "z") p.SemanticSlot = 2;
            else if (pname == "f_dc_0" || pname == "red") p.SemanticSlot = 3;
            else if (pname == "f_dc_1" || pname == "green") p.SemanticSlot = 4;
            else if (pname == "f_dc_2" || pname == "blue") p.SemanticSlot = 5;
            else if (pname == "opacity") p.SemanticSlot = 6;
            else if (pname == "scale_0") p.SemanticSlot = 7;
            else if (pname == "scale_1") p.SemanticSlot = 8;
            else if (pname == "scale_2") p.SemanticSlot = 9;
            else if (pname == "rot_0") p.SemanticSlot = 10;
            else if (pname == "rot_1") p.SemanticSlot = 11;
            else if (pname == "rot_2") p.SemanticSlot = 12;
            else if (pname == "rot_3") p.SemanticSlot = 13;
            else if (pname.starts_with("f_rest_"))
            {
                if (const auto parsedIdx = ParseInt(pname.substr(7)))
                {
                    if (*parsedIdx >= 0 && *parsedIdx < 45)
                    {
                        p.SemanticSlot = 100 + static_cast<int32>(*parsedIdx);
                        hasRest = true;
                        maxRestIndex = std::max(maxRestIndex, static_cast<size_t>(*parsedIdx));
                    }
                }
            }
            props.push_back(std::move(p));
        }
    }

    if ((!isAscii && !isBinaryLe) || vertexCount == 0 || props.empty())
    {
        if (outError) *outError = "Unsupported PLY format or zero vertices";
        return cloud;
    }

    if (hasRest)
    {
        const size_t perChannel = (maxRestIndex + 1u) / 3u;
        if (perChannel >= 15u) cloud.ShDegree = 3u;
        else if (perChannel >= 8u) cloud.ShDegree = 2u;
        else if (perChannel >= 3u) cloud.ShDegree = 1u;
    }

    const size_t dataStart = headerEnd + headerStep;
    cloud.Splats.resize(vertexCount);

    auto applyProp = [&](SplatGaussian& g, int32 slot, const std::string& pname, float32 v, size_t restCountPerCh)
    {
        if (slot == 0) g.Position.x = v;
        else if (slot == 1) g.Position.y = v;
        else if (slot == 2) g.Position.z = v;
        else if (slot == 3) g.ShDc.x = (pname == "red" && v > 1.0f) ? (v / 255.0f - 0.5f) / kShC0 : v;
        else if (slot == 4) g.ShDc.y = (pname == "green" && v > 1.0f) ? (v / 255.0f - 0.5f) / kShC0 : v;
        else if (slot == 5) g.ShDc.z = (pname == "blue" && v > 1.0f) ? (v / 255.0f - 0.5f) / kShC0 : v;
        else if (slot == 6) g.Opacity = Sigmoid(v);
        else if (slot == 7) g.Scale.x = std::exp(std::clamp(v, -12.0f, 6.0f));
        else if (slot == 8) g.Scale.y = std::exp(std::clamp(v, -12.0f, 6.0f));
        else if (slot == 9) g.Scale.z = std::exp(std::clamp(v, -12.0f, 6.0f));
        else if (slot == 10) g.Rotation.GetGLM().w = v;
        else if (slot == 11) g.Rotation.GetGLM().x = v;
        else if (slot == 12) g.Rotation.GetGLM().y = v;
        else if (slot == 13) g.Rotation.GetGLM().z = v;
        else if (slot >= 100 && restCountPerCh > 0)
        {
            const size_t rawIdx = static_cast<size_t>(slot - 100);
            const size_t ch = rawIdx / restCountPerCh;
            const size_t k = rawIdx % restCountPerCh;
            if (ch < 3u && k < 15u)
            {
                g.ShRest[ch * 15u + k] = v;
            }
        }
    };

    const size_t restCountPerCh = (cloud.ShDegree == 3u) ? 15u : (cloud.ShDegree == 2u ? 8u : (cloud.ShDegree == 1u ? 3u : 0u));

    if (isBinaryLe)
    {
        if (dataStart + vertexCount * vertexStride > bytes.size())
        {
            cloud.Splats.clear();
            if (outError) *outError = "Truncated binary PLY payload";
            return cloud;
        }
        const uint8* ptr = bytes.data() + dataStart;
        for (size_t i = 0; i < vertexCount; ++i)
        {
            const uint8* row = ptr + i * vertexStride;
            SplatGaussian& g = cloud.Splats[i];
            for (const Prop& p : props)
            {
                if (p.SemanticSlot < 0) continue;
                applyProp(g, p.SemanticSlot, p.Name, ReadPlyScalar(row + p.ByteOffset, p.Type), restCountPerCh);
            }
            const glm::quat q = g.Rotation.GetGLM();
            const float32 len = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
            g.Rotation = (len > 1.0e-6f) ? Mathematics::Quaternion(q.w / len, q.x / len, q.y / len, q.z / len)
                                         : Mathematics::Quaternion::Identity();
        }
    }
    else
    {
        const std::vector<std::string_view> dataLines = Split(text.substr(dataStart), '\n');
        if (dataLines.size() < vertexCount)
        {
            cloud.Splats.clear();
            if (outError) *outError = "Truncated ASCII PLY rows";
            return cloud;
        }
        for (size_t i = 0; i < vertexCount; ++i)
        {
            collectTokens(dataLines[i], tokens);
            SplatGaussian& g = cloud.Splats[i];
            for (size_t col = 0; col < props.size() && col < tokens.size(); ++col)
            {
                const auto parsed = ParseLeadingFloat(tokens[col]);
                if (!parsed) break;
                if (props[col].SemanticSlot >= 0)
                {
                    applyProp(g, props[col].SemanticSlot, props[col].Name, *parsed, restCountPerCh);
                }
            }
            const glm::quat q = g.Rotation.GetGLM();
            const float32 len = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
            g.Rotation = (len > 1.0e-6f) ? Mathematics::Quaternion(q.w / len, q.x / len, q.y / len, q.z / len)
                                         : Mathematics::Quaternion::Identity();
        }
    }

    cloud.RecomputeBounds();
    return cloud;
}

std::vector<uint8> SaveSplatCloudToSog(const SplatCloud& cloud)
{
    std::vector<uint8> out;
    out.insert(out.end(), {'S', 'O', 'G', '1'});
    const uint32 count = static_cast<uint32>(cloud.Splats.size());
    AppendLe(out, count);
    AppendLe(out, cloud.ShDegree);

    if (count == 0)
    {
        return out;
    }

    Mathematics::Vector3 pMin = cloud.Splats[0].Position;
    Mathematics::Vector3 pMax = cloud.Splats[0].Position;
    float32 sMin = -12.0f, sMax = 6.0f;
    for (const SplatGaussian& g : cloud.Splats)
    {
        pMin.x = std::min(pMin.x, g.Position.x);
        pMin.y = std::min(pMin.y, g.Position.y);
        pMin.z = std::min(pMin.z, g.Position.z);
        pMax.x = std::max(pMax.x, g.Position.x);
        pMax.y = std::max(pMax.y, g.Position.y);
        pMax.z = std::max(pMax.z, g.Position.z);
    }

    AppendLe(out, pMin.x); AppendLe(out, pMin.y); AppendLe(out, pMin.z);
    AppendLe(out, pMax.x); AppendLe(out, pMax.y); AppendLe(out, pMax.z);
    AppendLe(out, sMin);   AppendLe(out, sMax);

    const float32 dx = std::max(pMax.x - pMin.x, 1.0e-5f);
    const float32 dy = std::max(pMax.y - pMin.y, 1.0e-5f);
    const float32 dz = std::max(pMax.z - pMin.z, 1.0e-5f);
    const size_t restPerCh = (cloud.ShDegree == 3u) ? 15u : (cloud.ShDegree == 2u ? 8u : (cloud.ShDegree == 1u ? 3u : 0u));

    for (const SplatGaussian& g : cloud.Splats)
    {
        const uint16 qx = static_cast<uint16>(std::lround(Math::Clamp01((g.Position.x - pMin.x) / dx) * 65535.0f));
        const uint16 qy = static_cast<uint16>(std::lround(Math::Clamp01((g.Position.y - pMin.y) / dy) * 65535.0f));
        const uint16 qz = static_cast<uint16>(std::lround(Math::Clamp01((g.Position.z - pMin.z) / dz) * 65535.0f));
        AppendLe(out, qx); AppendLe(out, qy); AppendLe(out, qz);

        auto quantLogScale = [&](float32 s) -> uint8
        {
            const float32 ls = std::clamp(std::log(std::max(s, 1.0e-6f)), sMin, sMax);
            return static_cast<uint8>(std::lround(((ls - sMin) / (sMax - sMin)) * 255.0f));
        };
        out.push_back(quantLogScale(g.Scale.x));
        out.push_back(quantLogScale(g.Scale.y));
        out.push_back(quantLogScale(g.Scale.z));
        out.push_back(static_cast<uint8>(std::lround(Math::Clamp01(g.Opacity) * 255.0f)));

        const glm::quat q = g.Rotation.Normalized().GetGLM();
        auto quantSigned = [](float32 v) -> uint8
        {
            return static_cast<uint8>(std::lround((std::clamp(v, -1.0f, 1.0f) * 0.5f + 0.5f) * 255.0f));
        };
        out.push_back(quantSigned(q.w));
        out.push_back(quantSigned(q.x));
        out.push_back(quantSigned(q.y));
        out.push_back(quantSigned(q.z));

        auto quantSh = [](float32 v, float32 range) -> uint8
        {
            return static_cast<uint8>(std::lround((std::clamp(v, -range, range) / (2.0f * range) + 0.5f) * 255.0f));
        };
        out.push_back(quantSh(g.ShDc.x, 4.0f));
        out.push_back(quantSh(g.ShDc.y, 4.0f));
        out.push_back(quantSh(g.ShDc.z, 4.0f));

        for (size_t c = 0; c < 3u; ++c)
        {
            for (size_t k = 0; k < restPerCh; ++k)
            {
                out.push_back(quantSh(g.ShRest[c * 15u + k], 1.5f));
            }
        }
    }

    (void)SafeLogit(0.5f);
    return out;
}

SplatCloud LoadSplatCloudFromSog(std::span<const uint8> bytes, std::string* outError)
{
    SplatCloud cloud;
    if (bytes.size() < 12u || std::memcmp(bytes.data(), "SOG1", 4) != 0)
    {
        if (outError) *outError = "Invalid SOG1 magic header";
        return cloud;
    }

    size_t cursor = 4u;
    uint32 count = 0;
    if (!ReadLe(bytes, cursor, count) || !ReadLe(bytes, cursor, cloud.ShDegree))
    {
        if (outError) *outError = "Truncated SOG1 header";
        return cloud;
    }
    if (count == 0)
    {
        return cloud;
    }

    float32 minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0, sMin = 0, sMax = 0;
    if (!ReadLe(bytes, cursor, minX) || !ReadLe(bytes, cursor, minY) || !ReadLe(bytes, cursor, minZ) ||
        !ReadLe(bytes, cursor, maxX) || !ReadLe(bytes, cursor, maxY) || !ReadLe(bytes, cursor, maxZ) ||
        !ReadLe(bytes, cursor, sMin) || !ReadLe(bytes, cursor, sMax))
    {
        if (outError) *outError = "Truncated SOG1 bounds";
        return cloud;
    }

    const size_t restPerCh = (cloud.ShDegree == 3u) ? 15u : (cloud.ShDegree == 2u ? 8u : (cloud.ShDegree == 1u ? 3u : 0u));
    const size_t recBytes = 6u + 4u + 4u + 3u + 3u * restPerCh;
    if (cursor + static_cast<size_t>(count) * recBytes > bytes.size())
    {
        if (outError) *outError = "Truncated SOG1 splat stream";
        return cloud;
    }

    cloud.Splats.resize(count);
    for (uint32 i = 0; i < count; ++i)
    {
        uint16 qx = 0, qy = 0, qz = 0;
        ReadLe(bytes, cursor, qx);
        ReadLe(bytes, cursor, qy);
        ReadLe(bytes, cursor, qz);

        SplatGaussian& g = cloud.Splats[i];
        g.Position.x = minX + (static_cast<float32>(qx) / 65535.0f) * (maxX - minX);
        g.Position.y = minY + (static_cast<float32>(qy) / 65535.0f) * (maxY - minY);
        g.Position.z = minZ + (static_cast<float32>(qz) / 65535.0f) * (maxZ - minZ);

        auto dequantScale = [&](uint8 b) -> float32
        {
            const float32 ls = sMin + (static_cast<float32>(b) / 255.0f) * (sMax - sMin);
            return std::exp(ls);
        };
        g.Scale.x = dequantScale(bytes[cursor++]);
        g.Scale.y = dequantScale(bytes[cursor++]);
        g.Scale.z = dequantScale(bytes[cursor++]);
        g.Opacity = static_cast<float32>(bytes[cursor++]) / 255.0f;

        auto dequantSigned = [&](uint8 b) -> float32
        {
            return (static_cast<float32>(b) / 255.0f - 0.5f) * 2.0f;
        };
        const float32 qw = dequantSigned(bytes[cursor++]);
        const float32 qvx = dequantSigned(bytes[cursor++]);
        const float32 qvy = dequantSigned(bytes[cursor++]);
        const float32 qvz = dequantSigned(bytes[cursor++]);
        const float32 qlen = std::sqrt(qw * qw + qvx * qvx + qvy * qvy + qvz * qvz);
        g.Rotation = (qlen > 1.0e-6f)
            ? Mathematics::Quaternion(qw / qlen, qvx / qlen, qvy / qlen, qvz / qlen)
            : Mathematics::Quaternion::Identity();

        auto dequantSh = [&](uint8 b, float32 range) -> float32
        {
            return (static_cast<float32>(b) / 255.0f - 0.5f) * (2.0f * range);
        };
        g.ShDc.x = dequantSh(bytes[cursor++], 4.0f);
        g.ShDc.y = dequantSh(bytes[cursor++], 4.0f);
        g.ShDc.z = dequantSh(bytes[cursor++], 4.0f);

        for (size_t c = 0; c < 3u; ++c)
        {
            for (size_t k = 0; k < restPerCh; ++k)
            {
                g.ShRest[c * 15u + k] = dequantSh(bytes[cursor++], 1.5f);
            }
        }
    }

    cloud.RecomputeBounds();
    return cloud;
}

} // namespace GameEngine::GaussianSplatting
