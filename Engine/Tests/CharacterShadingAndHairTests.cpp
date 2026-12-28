#include "Engine/Rendering/Decals/DBufferDecal.h"
#include "Engine/Rendering/HairAlembicImporter.h"
#include "Engine/Rendering/HairStrandTypes.h"
#include "Engine/Rendering/Pipeline/Features/VisBufferDecalFeature.h"
#include "Engine/Rendering/SubsurfaceScattering.h"
#include "Mathematics/HalfFloat.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using GameEngine::Mathematics::HalfToFloat;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::Vector4;

// --- Eye PBR pure math mirrors (Engine/Modules/Rendering/Shaders/Surfaces/eye_pbr.glsl) ---

float EyeClamp01(float x)
{
    return Math::Clamp01(x);
}

float EyeSmoothStep(float edge0, float edge1, float x)
{
    const float denom = std::max(edge1 - edge0, 1.0e-5f);
    const float t = EyeClamp01((x - edge0) / denom);
    return t * t * (3.0f - 2.0f * t);
}

float EyeDielectricF0(float ior)
{
    const float safeIor = std::max(ior, 1.0f);
    const float r = (safeIor - 1.0f) / (safeIor + 1.0f);
    return r * r;
}

float EyeSchlickFresnel(float f0, float cosTheta)
{
    const float c = EyeClamp01(1.0f - EyeClamp01(cosTheta));
    const float c2 = c * c;
    return f0 + (1.0f - f0) * (c2 * c2 * c);
}

float EyeGgxDistribution(float nDotH, float roughness)
{
    const float r = std::max(roughness, 0.005f);
    const float a = r * r;
    const float a2 = a * a;
    const float nh = EyeClamp01(nDotH);
    const float d = (nh * nh) * (a2 - 1.0f) + 1.0f;
    return a2 / std::max(3.14159265f * d * d, 1.0e-16f);
}

Vector2 EyeRefractedIrisUv(
    Vector2 uvCentered,
    Vector2 viewTsXY,
    float viewTsZ,
    float irisDepth,
    float corneaIor,
    float irisRadius)
{
    const float safeIor = std::max(corneaIor, 1.0f);
    const float invIor = 1.0f / safeIor;
    const float radial = uvCentered.Length();
    const float lensWeight =
        1.0f - EyeSmoothStep(irisRadius * 0.85f, std::max(irisRadius * 1.15f, irisRadius + 0.02f), radial);
    const float cosThetaI = std::max(viewTsZ, 0.05f);
    const float sin2ThetaI = std::max(0.0f, 1.0f - cosThetaI * cosThetaI);
    const float sin2ThetaT = std::min(0.95f, sin2ThetaI * invIor * invIor);
    const float cosThetaT = std::sqrt(std::max(1.0f - sin2ThetaT, 0.05f));
    const float refrScale = (invIor / std::max(cosThetaT, 0.25f)) * std::max(irisDepth, 0.0f) * lensWeight;
    return uvCentered - viewTsXY * refrScale;
}

float EyeLimbusDarkening(float radialDist, float irisRadius, float limbusWidth, float darkening)
{
    const float w = std::max(limbusWidth, 0.005f);
    const float distFromEdge = (radialDist - irisRadius) / w;
    const float ring = std::exp(-distFromEdge * distFromEdge * 2.5f);
    return EyeClamp01(1.0f - ring * EyeClamp01(darkening));
}

float EyeTearlineFactor(float uvY, float tearlineWidth)
{
    const float w = std::max(tearlineWidth, 0.005f);
    const float lidMargin = std::min(uvY, 1.0f - uvY);
    return 1.0f - EyeSmoothStep(0.0f, w, lidMargin);
}

float EyeBaseRoughness(
    float irisMask,
    float tearlineFactor,
    float corneaRoughness,
    float scleraRoughness,
    float tearlineRoughness,
    float tearlineStrength)
{
    const float dryBase = Math::Lerp(scleraRoughness, std::max(corneaRoughness * 2.2f, 0.08f), irisMask);
    const float wetMix = EyeClamp01(tearlineFactor * tearlineStrength);
    return Math::Lerp(dryBase, tearlineRoughness, wetMix);
}

float EyeDualLobeSpecular(
    float nDotH,
    float nDotV,
    float corneaRoughness,
    float scleraRoughness,
    float corneaIor,
    float scleraIor,
    float irisMask,
    float tearlineFactor,
    float tearlineRoughness,
    float tearlineStrength)
{
    const float wetMix = EyeClamp01(tearlineFactor * tearlineStrength);
    const float sharpRough = Math::Lerp(corneaRoughness, tearlineRoughness, wetMix);
    const float corneaWeight = std::max(EyeClamp01(irisMask), wetMix);
    const float corneaF = EyeSchlickFresnel(EyeDielectricF0(corneaIor), nDotV);
    const float scleraF = EyeSchlickFresnel(EyeDielectricF0(scleraIor), nDotV);
    const float corneaLobe = EyeGgxDistribution(nDotH, sharpRough) * corneaF;
    const float scleraLobe = EyeGgxDistribution(nDotH, scleraRoughness) * scleraF;
    return Math::Lerp(scleraLobe, corneaLobe + scleraLobe * 0.2f, corneaWeight);
}

// --- Test-only Ogawa binary writer for independent round-trip and fuzz verification ---

constexpr uint64_t kTestOgawaDataBit = 1ull << 63u;

void AppendLeU32(std::vector<uint8_t>& out, uint32_t value)
{
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 24u) & 0xFFu));
}

void AppendLeI32(std::vector<uint8_t>& out, int32_t value)
{
    AppendLeU32(out, std::bit_cast<uint32_t>(value));
}

void AppendLeU64(std::vector<uint8_t>& out, uint64_t value)
{
    for (uint32_t shift = 0u; shift < 64u; shift += 8u)
        out.push_back(static_cast<uint8_t>((value >> shift) & 0xFFu));
}

void AppendLeF32(std::vector<uint8_t>& out, float value)
{
    AppendLeU32(out, std::bit_cast<uint32_t>(value));
}

void WriteLeU64At(std::vector<uint8_t>& out, size_t offset, uint64_t value)
{
    for (size_t i = 0u; i < 8u; ++i)
        out[offset + i] = static_cast<uint8_t>((value >> (i * 8u)) & 0xFFu);
}

std::vector<uint8_t> BeginOgawaBuffer()
{
    std::vector<uint8_t> buf = {'O', 'g', 'a', 'w', 'a', 0xFFu, 0x00u, 0x01u};
    AppendLeU64(buf, 0u);
    return buf;
}

uint64_t AppendOgawaData(std::vector<uint8_t>& buf, std::span<const uint8_t> payload)
{
    const uint64_t offset = static_cast<uint64_t>(buf.size());
    AppendLeU64(buf, static_cast<uint64_t>(payload.size()));
    buf.insert(buf.end(), payload.begin(), payload.end());
    return offset | kTestOgawaDataBit;
}

uint64_t AppendOgawaGroup(std::vector<uint8_t>& buf, std::span<const uint64_t> children)
{
    const uint64_t offset = static_cast<uint64_t>(buf.size());
    AppendLeU64(buf, static_cast<uint64_t>(children.size()));
    for (uint64_t child : children)
        AppendLeU64(buf, child);
    return offset;
}

std::vector<uint8_t> MakeTaggedChunk(std::string_view name, std::span<const uint8_t> body)
{
    std::vector<uint8_t> chunk;
    AppendLeU32(chunk, static_cast<uint32_t>(name.size()));
    chunk.insert(chunk.end(), name.begin(), name.end());
    chunk.insert(chunk.end(), body.begin(), body.end());
    return chunk;
}

std::vector<uint8_t> MakeSyntheticTaggedOgawaCurves(
    std::span<const int32_t> counts,
    std::span<const Vector3> positions,
    std::span<const float> widths = {})
{
    std::vector<uint8_t> buf = BeginOgawaBuffer();

    std::vector<uint8_t> countsRaw;
    for (int32_t c : counts)
        AppendLeI32(countsRaw, c);

    std::vector<uint8_t> posRaw;
    for (const Vector3& p : positions)
    {
        AppendLeF32(posRaw, p.x);
        AppendLeF32(posRaw, p.y);
        AppendLeF32(posRaw, p.z);
    }

    const std::vector<uint8_t> countsChunk = MakeTaggedChunk("nVertices", countsRaw);
    const std::vector<uint8_t> posChunk = MakeTaggedChunk("P", posRaw);

    std::vector<uint64_t> curveChildren = {
        AppendOgawaData(buf, countsChunk),
        AppendOgawaData(buf, posChunk),
    };
    if (!widths.empty())
    {
        std::vector<uint8_t> widthsRaw;
        for (float w : widths)
            AppendLeF32(widthsRaw, w);
        const std::vector<uint8_t> widthsChunk = MakeTaggedChunk("widths", widthsRaw);
        curveChildren.push_back(AppendOgawaData(buf, widthsChunk));
    }

    const uint64_t curvesGroup = AppendOgawaGroup(buf, curveChildren);
    const std::array<uint64_t, 1> rootChildren = {curvesGroup};
    const uint64_t rootGroup = AppendOgawaGroup(buf, rootChildren);
    WriteLeU64At(buf, 8u, rootGroup);
    return buf;
}

std::vector<uint8_t> MakeSyntheticAlembicHeaderOgawaCurves(
    std::span<const int32_t> counts,
    std::span<const Vector3> positions,
    std::span<const float> widths)
{
    std::vector<uint8_t> buf = BeginOgawaBuffer();

    // Prepend 16-byte digest key like Alembic array sample payloads.
    std::vector<uint8_t> countsPayload(16u, 0xABu);
    for (int32_t c : counts)
        AppendLeI32(countsPayload, c);

    std::vector<uint8_t> posPayload(16u, 0xCDu);
    for (const Vector3& p : positions)
    {
        AppendLeF32(posPayload, p.x);
        AppendLeF32(posPayload, p.y);
        AppendLeF32(posPayload, p.z);
    }

    std::vector<uint8_t> widthsPayload(16u, 0xEFu);
    for (float w : widths)
        AppendLeF32(widthsPayload, w);

    const std::array<uint64_t, 1> countsSample = {AppendOgawaData(buf, countsPayload)};
    const std::array<uint64_t, 1> posSample = {AppendOgawaData(buf, posPayload)};
    const std::array<uint64_t, 1> widthsSample = {AppendOgawaData(buf, widthsPayload)};

    std::vector<uint8_t> headerBlob;
    const std::string_view schema = "AbcGeom_Curves_v1";
    headerBlob.insert(headerBlob.end(), schema.begin(), schema.end());
    for (std::string_view name : {std::string_view("nVertices"), std::string_view("P"), std::string_view("widths")})
    {
        AppendLeU32(headerBlob, static_cast<uint32_t>(name.size()));
        headerBlob.insert(headerBlob.end(), name.begin(), name.end());
    }

    const std::array<uint64_t, 4> geomChildren = {
        AppendOgawaGroup(buf, countsSample),
        AppendOgawaGroup(buf, posSample),
        AppendOgawaGroup(buf, widthsSample),
        AppendOgawaData(buf, headerBlob),
    };
    const uint64_t geomGroup = AppendOgawaGroup(buf, geomChildren);
    const std::array<uint64_t, 1> rootChildren = {geomGroup};
    const uint64_t rootGroup = AppendOgawaGroup(buf, rootChildren);
    WriteLeU64At(buf, 8u, rootGroup);
    return buf;
}

std::pair<std::vector<HairStrandHeaderGPU>, std::vector<HairStrandVertexGPU>> MakeTestGroom(
    uint32_t strandCount,
    uint32_t vertsPerStrand)
{
    std::vector<HairStrandHeaderGPU> headers;
    std::vector<HairStrandVertexGPU> vertices;
    headers.reserve(strandCount);
    vertices.reserve(size_t(strandCount) * vertsPerStrand);

    for (uint32_t s = 0u; s < strandCount; ++s)
    {
        const float angle = static_cast<float>(s) * 0.7f;
        const float rx = std::cos(angle) * 0.04f;
        const float rz = std::sin(angle) * 0.04f;

        HairStrandHeaderGPU hdr{};
        hdr.FirstVertex = static_cast<uint32_t>(vertices.size());
        hdr.VertexCount = vertsPerStrand;
        hdr.MaterialIndex = 0u;
        headers.push_back(hdr);

        for (uint32_t i = 0u; i < vertsPerStrand; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(vertsPerStrand - 1u);
            const Vector3 pos(rx + std::cos(angle) * 0.01f * u, -0.30f * u, rz + std::sin(angle) * 0.01f * u);
            HairStrandVertexGPU v{};
            v.PositionInvMass = Vector4(pos, (i == 0u) ? 0.0f : 1.0f);
            v.PrevPositionRestLen = Vector4(pos, 0.30f / static_cast<float>(vertsPerStrand - 1u));
            v.VelocityThickness = Vector4(0.0f, 0.0f, 0.0f, 0.003f);
            v.TangentAndCoord = Vector4(0.0f, -1.0f, 0.0f, u);
            vertices.push_back(v);
        }
    }
    return {std::move(headers), std::move(vertices)};
}
} // namespace

TEST(CharacterShadingAndHairTests, EyePbrParallaxLimbusTearlineAndDualLobeBehavePhysically)
{
    // Snell parallax iris refraction shifts opposite the tangent-space view ray inside the iris only.
    const Vector2 centerUv(0.0f, 0.0f);
    const Vector2 normalHit = EyeRefractedIrisUv(centerUv, Vector2(0.0f, 0.0f), 1.0f, 0.08f, 1.376f, 0.22f);
    EXPECT_NEAR(normalHit.x, 0.0f, 1.0e-6f);
    EXPECT_NEAR(normalHit.y, 0.0f, 1.0e-6f);

    const Vector2 obliqueHit = EyeRefractedIrisUv(centerUv, Vector2(0.6f, 0.0f), 0.8f, 0.08f, 1.376f, 0.22f);
    EXPECT_LT(obliqueHit.x, 0.0f);
    EXPECT_NEAR(obliqueHit.y, 0.0f, 1.0e-6f);

    const Vector2 outerSclera(0.40f, 0.0f);
    const Vector2 outerHit = EyeRefractedIrisUv(outerSclera, Vector2(0.6f, 0.0f), 0.8f, 0.08f, 1.376f, 0.22f);
    EXPECT_NEAR(outerHit.x, outerSclera.x, 1.0e-5f);

    // Limbus ring darkens strictly at the iris border and leaves center/outer sclera unattenuated.
    const float atBorder = EyeLimbusDarkening(0.22f, 0.22f, 0.045f, 0.65f);
    const float atPupil = EyeLimbusDarkening(0.05f, 0.22f, 0.045f, 0.65f);
    const float atFarSclera = EyeLimbusDarkening(0.45f, 0.22f, 0.045f, 0.65f);
    EXPECT_NEAR(atBorder, 0.35f, 1.0e-4f);
    EXPECT_GT(atPupil, 0.99f);
    EXPECT_GT(atFarSclera, 0.99f);

    // Tearline meniscus peaks at eyelid edges and lowers roughness.
    EXPECT_NEAR(EyeTearlineFactor(0.0f, 0.06f), 1.0f, 1.0e-5f);
    EXPECT_NEAR(EyeTearlineFactor(1.0f, 0.06f), 1.0f, 1.0e-5f);
    EXPECT_NEAR(EyeTearlineFactor(0.5f, 0.06f), 0.0f, 1.0e-5f);
    const float dryScleraR = EyeBaseRoughness(0.0f, 0.0f, 0.035f, 0.26f, 0.015f, 0.75f);
    const float wetScleraR = EyeBaseRoughness(0.0f, 1.0f, 0.035f, 0.26f, 0.015f, 0.75f);
    EXPECT_LT(wetScleraR, dryScleraR);

    // Dual-lobe specular: sharp cornea peak vastly exceeds softer sclera peak and decays tighter off-peak.
    const float corneaPeak = EyeDualLobeSpecular(1.0f, 1.0f, 0.035f, 0.26f, 1.376f, 1.38f, 1.0f, 0.0f, 0.015f, 0.75f);
    const float scleraPeak = EyeDualLobeSpecular(1.0f, 1.0f, 0.035f, 0.26f, 1.376f, 1.38f, 0.0f, 0.0f, 0.015f, 0.75f);
    const float corneaOff = EyeDualLobeSpecular(0.96f, 1.0f, 0.035f, 0.26f, 1.376f, 1.38f, 1.0f, 0.0f, 0.015f, 0.75f);
    EXPECT_GT(corneaPeak, scleraPeak * 10.0f);
    EXPECT_LT(corneaOff, corneaPeak * 0.05f);
}

TEST(CharacterShadingAndHairTests, SubsurfaceProfilesDualLobeAndLutGenerationAreDeterministic)
{
    const auto presets = GetSubsurfaceProfilePresets();
    ASSERT_EQ(presets.size(), kSubsurfaceProfileCount);

    for (const auto& entry : presets)
    {
        SubsurfaceProfileId parsed{};
        ASSERT_TRUE(TryParseSubsurfaceProfileId(entry.Name, parsed));
        EXPECT_EQ(parsed, entry.Id);
        const SubsurfaceProfileGPU gpu = SubsurfaceProfileGPU::FromProfile(entry.Profile, entry.Id);
        EXPECT_GT(gpu.MeanFreePathAndScale.x, 0.0f);
        EXPECT_GT(gpu.DualLobeParams.x, gpu.DualLobeParams.z);
        EXPECT_GT(entry.Profile.DualLobe.EvaluateDualLobeGgx(1.0f), entry.Profile.DualLobe.EvaluateDualLobeGgx(0.8f));
    }
    SubsurfaceProfileId caseParsed{};
    EXPECT_TRUE(TryParseSubsurfaceProfileId("thinearcartilage", caseParsed));
    EXPECT_EQ(caseParsed, SubsurfaceProfileId::ThinEarCartilage);
    EXPECT_FALSE(TryParseSubsurfaceProfileId("UnknownMaterial", caseParsed));

    // Single-profile backward compatibility vs profile-table lookup.
    SubsurfaceScatteringSettings settings{};
    settings.Profile = SubsurfaceProfile::Marble();
    settings.ProfileId = SubsurfaceProfileId::BotanicalFoliage;
    settings.UseProfileTable = false;
    EXPECT_FLOAT_EQ(settings.ResolveActiveProfile().MeanFreePathMeters.z, SubsurfaceProfile::Marble().MeanFreePathMeters.z);
    settings.UseProfileTable = true;
    EXPECT_FLOAT_EQ(
        settings.ResolveActiveProfile().MeanFreePathMeters.y,
        SubsurfaceProfile::BotanicalFoliage().MeanFreePathMeters.y);

    // Zero curvature equals clamped Lambertian.
    const Vector3 flat = IntegratePreIntegratedSkinScatter(0.4f, 0.0f, SubsurfaceProfile::HumanSkin());
    EXPECT_NEAR(flat.x, 0.4f, 1.0e-5f);
    EXPECT_NEAR(flat.y, 0.4f, 1.0e-5f);
    EXPECT_NEAR(flat.z, 0.4f, 1.0e-5f);

    // Curved human skin and ear cartilage bleed warmer red > green > blue past the terminator.
    const Vector3 skinTerm = IntegratePreIntegratedSkinScatter(-0.15f, 25.0f, SubsurfaceProfile::HumanSkin());
    EXPECT_GT(skinTerm.x, skinTerm.y);
    EXPECT_GT(skinTerm.y, skinTerm.z);
    EXPECT_GT(skinTerm.x, 0.005f);

    // Foliage scatters green furthest across curved leaf edges.
    const Vector3 leafTerm = IntegratePreIntegratedSkinScatter(-0.15f, 25.0f, SubsurfaceProfile::BotanicalFoliage());
    EXPECT_GT(leafTerm.y, leafTerm.x);
    EXPECT_GT(leafTerm.y, leafTerm.z);

    // Deterministic RGBA8 and RGBA16F LUT generation.
    const SubsurfaceLutData lutA = GenerateSubsurfaceProfileLut(SubsurfaceProfile::HumanSkin(), 32u, 16u, SubsurfaceLutFormat::RGBA8);
    const SubsurfaceLutData lutB = GenerateSubsurfaceProfileLut(SubsurfaceProfile::HumanSkin(), 32u, 16u, SubsurfaceLutFormat::RGBA8);
    ASSERT_TRUE(lutA.IsValid());
    EXPECT_EQ(lutA.Pixels, lutB.Pixels);

    const SubsurfaceLutData lutHalf = GenerateSubsurfaceProfileLut(SubsurfaceProfile::HumanSkin(), 32u, 16u, SubsurfaceLutFormat::RGBA16F);
    ASSERT_TRUE(lutHalf.IsValid());
    for (size_t off = 0u; off + 1u < lutHalf.Pixels.size(); off += 2u)
    {
        uint16_t raw = 0u;
        std::memcpy(&raw, lutHalf.Pixels.data() + off, sizeof(raw));
        const float decoded = HalfToFloat(raw);
        EXPECT_TRUE(std::isfinite(decoded));
        EXPECT_GE(decoded, 0.0f);
        EXPECT_LE(decoded, 1.001f);
    }

    const SubsurfaceLutData invalid = GenerateSubsurfaceProfileLut(SubsurfaceProfile::HumanSkin(), 0u, 16u);
    EXPECT_FALSE(invalid.IsValid());
}

TEST(CharacterShadingAndHairTests, DBufferDecalPackingSortingFadeAndChannelMasksWork)
{
    static_assert(sizeof(DBufferDecalGPU) == 160u);
    static_assert(sizeof(VisBufferDecalGPU) == 128u);

    // Mode + channel mask packing round-trips and keeps legacy values mapped to All channels.
    const uint32_t packed = PackDecalModeAndMask(
        DecalBlendMode::Stain, DecalChannelMask::Normal | DecalChannelMask::RoughnessMetallicAO);
    EXPECT_EQ(UnpackDecalBlendMode(packed), DecalBlendMode::Stain);
    EXPECT_EQ(UnpackDecalChannelMask(packed), DecalChannelMask::Normal | DecalChannelMask::RoughnessMetallicAO);
    EXPECT_EQ(UnpackDecalChannelMask(UnpackDecalFlagsFromFloat(0.0f)), DecalChannelMask::All);
    EXPECT_EQ(UnpackDecalBlendMode(UnpackDecalFlagsFromFloat(2.0f)), DecalBlendMode::Additive);

    // Albedo / Normal / ORM + RGBA8 quantization round-trip.
    const Vector4 normPacked = PackDBufferNormal(Vector3(0.0f, 0.6f, 0.8f), 0.75f);
    float normAlpha = 0.0f;
    const Vector3 normDecoded = UnpackDBufferNormal(normPacked, normAlpha);
    EXPECT_NEAR(normDecoded.x, 0.0f, 1.0e-5f);
    EXPECT_NEAR(normDecoded.y, 0.6f, 1.0e-5f);
    EXPECT_NEAR(normDecoded.z, 0.8f, 1.0e-5f);
    EXPECT_NEAR(normAlpha, 0.75f, 1.0e-5f);

    const Vector4 ormPacked = PackDBufferOrm(0.32f, 0.85f, 0.64f, 0.90f);
    const Vector4 ormRound = UnpackDBufferRGBA8(PackDBufferRGBA8(ormPacked));
    float r = 0.0f, m = 0.0f, ao = 0.0f, a = 0.0f;
    UnpackDBufferOrm(ormRound, r, m, ao, a);
    EXPECT_NEAR(r, 0.32f, 1.0f / 255.0f + 1.0e-4f);
    EXPECT_NEAR(m, 0.85f, 1.0f / 255.0f + 1.0e-4f);
    EXPECT_NEAR(ao, 0.64f, 1.0f / 255.0f + 1.0e-4f);
    EXPECT_NEAR(a, 0.90f, 1.0f / 255.0f + 1.0e-4f);

    // Distance, angle, and edge fade curves.
    EXPECT_FLOAT_EQ(EvaluateDecalDistanceFade(50.0f, 0.0f, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(EvaluateDecalDistanceFade(4.0f, 10.0f, 0.5f), 1.0f);
    EXPECT_NEAR(EvaluateDecalDistanceFade(7.5f, 10.0f, 0.5f), 0.5f, 1.0e-5f);
    EXPECT_FLOAT_EQ(EvaluateDecalDistanceFade(10.0f, 10.0f, 0.5f), 0.0f);

    EXPECT_NEAR(EvaluateDecalAngleFade(Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 0.4f), 1.0f, 1.0e-5f);
    EXPECT_FLOAT_EQ(EvaluateDecalAngleFade(Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 0.4f), 0.0f);

    EXPECT_FLOAT_EQ(EvaluateDecalEdgeFade(Vector3(0.0f, 0.0f, 0.0f), 0.1f), 1.0f);
    EXPECT_FLOAT_EQ(EvaluateDecalEdgeFade(Vector3(0.6f, 0.0f, 0.0f), 0.1f), 0.0f);

    // Sort priority ordering: SortOrder ascending, ties broken by Alpha < Multiply < Stain < Additive.
    std::vector<DBufferDecalGPU> list(4u);
    list[0].EmissiveAndOrder.w = 1.0f;
    list[0].ForwardFlags.w = PackDecalModeAndMaskFloat(DecalBlendMode::Additive, DecalChannelMask::All);
    list[1].EmissiveAndOrder.w = 1.0f;
    list[1].ForwardFlags.w = PackDecalModeAndMaskFloat(DecalBlendMode::Alpha, DecalChannelMask::All);
    list[2].EmissiveAndOrder.w = 2.0f;
    list[2].ForwardFlags.w = PackDecalModeAndMaskFloat(DecalBlendMode::Stain, DecalChannelMask::All);
    list[3].EmissiveAndOrder.w = 1.0f;
    list[3].ForwardFlags.w = PackDecalModeAndMaskFloat(DecalBlendMode::Multiply, DecalChannelMask::All);
    SortDBufferDecals(list);
    EXPECT_EQ(UnpackDecalBlendMode(UnpackDecalFlagsFromFloat(list[0].ForwardFlags.w)), DecalBlendMode::Alpha);
    EXPECT_EQ(UnpackDecalBlendMode(UnpackDecalFlagsFromFloat(list[1].ForwardFlags.w)), DecalBlendMode::Multiply);
    EXPECT_EQ(UnpackDecalBlendMode(UnpackDecalFlagsFromFloat(list[2].ForwardFlags.w)), DecalBlendMode::Additive);
    EXPECT_FLOAT_EQ(list[3].EmissiveAndOrder.w, 2.0f);

    // Channel masking: normal-only decal leaves albedo & roughness untouched.
    DBufferSurfaceSample sample{};
    sample.Albedo = Vector3(0.4f, 0.5f, 0.6f);
    sample.Roughness = 0.7f;
    DBufferDecalGPU normalOnly{};
    normalOnly.AlbedoOpacity = Vector4(1.0f, 0.0f, 0.0f, 1.0f);
    normalOnly.NormalAndAo = Vector4(1.0f, 0.0f, 0.0f, 0.1f);
    normalOnly.OrmEdgeFade = Vector4(0.1f, 1.0f, 0.05f, 0.0f);
    normalOnly.ForwardFlags.w = PackDecalModeAndMaskFloat(DecalBlendMode::Alpha, DecalChannelMask::Normal);
    ApplyDBufferDecalToSample(sample, normalOnly, 1.0f);
    EXPECT_FLOAT_EQ(sample.Albedo.x, 0.4f);
    EXPECT_FLOAT_EQ(sample.Roughness, 0.7f);
    EXPECT_GT(sample.Normal.x, 0.99f);

    // Stain decal darkens albedo and adjusts ORM.
    DBufferDecalGPU stain{};
    stain.AlbedoOpacity = Vector4(0.2f, 0.2f, 0.2f, 1.0f);
    stain.OrmEdgeFade = Vector4(0.25f, 0.0f, 0.05f, 0.0f);
    stain.ForwardFlags.w = PackDecalModeAndMaskFloat(
        DecalBlendMode::Stain, DecalChannelMask::Albedo | DecalChannelMask::RoughnessMetallicAO);
    ApplyDBufferDecalToSample(sample, stain, 1.0f);
    EXPECT_LT(sample.Albedo.x, 0.4f);
    EXPECT_NEAR(sample.Roughness, 0.25f, 1.0e-5f);
}

TEST(CharacterShadingAndHairTests, HairLodHysteresisAndCardAndMeshBuildersProduceValidGeometry)
{
    HairLodThresholds thresholds{};
    thresholds.StrandsMaxDistance = 8.0f;
    thresholds.CardsMaxDistance = 24.0f;
    thresholds.MeshMaxDistance = 60.0f;
    thresholds.StrandsMinCoverage = 0.08f;
    thresholds.CardsMinCoverage = 0.025f;
    thresholds.MeshMinCoverage = 0.005f;
    thresholds.HysteresisRatio = 0.12f;

    // Far inside bands transitions monotonically Strands -> Cards -> Mesh -> Culled.
    EXPECT_EQ(SelectHairLodTier(2.0f, 0.50f, HairLodTier::Strands, thresholds), HairLodTier::Strands);
    EXPECT_EQ(SelectHairLodTier(12.0f, 0.05f, HairLodTier::Strands, thresholds), HairLodTier::Cards);
    EXPECT_EQ(SelectHairLodTier(35.0f, 0.015f, HairLodTier::Cards, thresholds), HairLodTier::Mesh);
    EXPECT_EQ(SelectHairLodTier(90.0f, 0.001f, HairLodTier::Mesh, thresholds), HairLodTier::Culled);

    // Dead-band hysteresis holds previous tier around 8.0m boundary.
    EXPECT_EQ(SelectHairLodTier(8.5f, 0.075f, HairLodTier::Strands, thresholds), HairLodTier::Strands);
    EXPECT_EQ(SelectHairLodTier(7.6f, 0.085f, HairLodTier::Cards, thresholds), HairLodTier::Cards);
    EXPECT_EQ(SelectHairLodTier(6.5f, 0.12f, HairLodTier::Cards, thresholds), HairLodTier::Strands);

    // Screen coverage scales monotonically down with distance.
    EXPECT_GT(ComputeHairScreenCoverage(0.5f, 2.0f, 1.5f), ComputeHairScreenCoverage(0.5f, 10.0f, 1.5f));

    // Hair-card strips & simplified mesh LOD builder.
    auto [headers, vertices] = MakeTestGroom(16u, 8u);
    HairStrandHeaderGPU badHdr{};
    badHdr.FirstVertex = static_cast<uint32_t>(vertices.size() + 10u);
    badHdr.VertexCount = 4u;
    headers.push_back(badHdr);

    HairCardBuildSettings cardCfg{};
    cardCfg.StrandsPerCard = 4u;
    cardCfg.SegmentsPerCard = 6u;
    const HairCardGeometry cards = BuildHairCardsFromStrands(headers, vertices, cardCfg);
    ASSERT_TRUE(cards.IsValid());
    EXPECT_EQ(cards.StripCount, 4u);
    EXPECT_EQ(cards.Indices.size(), size_t(4u) * 6u * 6u);
    for (uint32_t idx : cards.Indices)
        EXPECT_LT(idx, cards.Vertices.size());
    for (const HairCardVertex& v : cards.Vertices)
    {
        EXPECT_NEAR(v.Normal.Length(), 1.0f, 1.0e-4f);
        EXPECT_NEAR(Vector3(v.Tangent.x, v.Tangent.y, v.Tangent.z).Length(), 1.0f, 1.0e-4f);
        EXPECT_GE(v.UV.x, 0.0f);
        EXPECT_LE(v.UV.x, 1.0f);
        EXPECT_GE(v.UV.y, 0.0f);
        EXPECT_LE(v.UV.y, 1.0f);
    }

    cardCfg.CrossedQuads = true;
    const HairCardGeometry crossed = BuildHairCardsFromStrands(headers, vertices, cardCfg);
    EXPECT_EQ(crossed.StripCount, cards.StripCount * 2u);
    EXPECT_EQ(crossed.Indices.size(), cards.Indices.size() * 2u);

    HairMeshLodSettings meshCfg{};
    meshCfg.MaxRibbonCount = 2u;
    meshCfg.SegmentsPerRibbon = 3u;
    const HairCardGeometry meshRibbon = BuildHairMeshLodFromStrands(headers, vertices, meshCfg);
    ASSERT_TRUE(meshRibbon.IsValid());
    EXPECT_LT(meshRibbon.Indices.size(), cards.Indices.size());

    meshCfg.SidesPerTube = 6u;
    const HairCardGeometry meshTube = BuildHairMeshLodFromStrands(headers, vertices, meshCfg);
    ASSERT_TRUE(meshTube.IsValid());
    EXPECT_EQ(meshTube.StripCount, 2u);
}

TEST(CharacterShadingAndHairTests, OgawaAlembicImporterRoundTripsValidCurvesAndRejectsMalformedInputs)
{
    const std::array<int32_t, 2> counts = {3, 4};
    const std::array<Vector3, 7> positions = {{
        {0.0f, 0.0f, 0.0f}, {0.0f, -0.1f, 0.02f}, {0.0f, -0.2f, 0.05f},
        {0.1f, 0.0f, 0.0f}, {0.1f, -0.1f, 0.0f}, {0.1f, -0.2f, 0.01f}, {0.1f, -0.3f, 0.03f},
    }};
    const std::array<float, 2> perCurveWidths = {0.004f, 0.008f};

    // Round-trip compact tagged Ogawa curve group.
    const std::vector<uint8_t> taggedBytes = MakeSyntheticTaggedOgawaCurves(counts, positions, perCurveWidths);
    const HairAlembicImportResult taggedRes = ImportHairAlembicFromBytes(taggedBytes);
    ASSERT_TRUE(taggedRes.Success) << taggedRes.Error;
    ASSERT_EQ(taggedRes.Headers.size(), 2u);
    ASSERT_EQ(taggedRes.Vertices.size(), 7u);
    EXPECT_EQ(taggedRes.ComponentSummary.StrandCount, 2u);
    EXPECT_FLOAT_EQ(taggedRes.Vertices[0].PositionInvMass.w, 0.0f);
    EXPECT_FLOAT_EQ(taggedRes.Vertices[1].PositionInvMass.w, 1.0f);
    EXPECT_NEAR(taggedRes.Vertices[0].VelocityThickness.w, 0.002f, 1.0e-6f);
    EXPECT_NEAR(taggedRes.Vertices[3].VelocityThickness.w, 0.004f, 1.0e-6f);
    EXPECT_FLOAT_EQ(taggedRes.Vertices[2].TangentAndCoord.w, 1.0f);
    EXPECT_FLOAT_EQ(taggedRes.Vertices[6].TangentAndCoord.w, 1.0f);

    // Round-trip Alembic header-blob layout with 16-byte digest key prefix and unit scaling.
    const std::array<float, 7> perVertWidths = {0.006f, 0.005f, 0.004f, 0.006f, 0.005f, 0.004f, 0.002f};
    const std::vector<uint8_t> headerBytes =
        MakeSyntheticAlembicHeaderOgawaCurves(counts, positions, perVertWidths);
    HairAlembicImportOptions scaledOpts{};
    scaledOpts.UnitScale = 0.5f;
    const HairAlembicImportResult headerRes = ImportHairAlembicFromBytes(headerBytes, scaledOpts);
    ASSERT_TRUE(headerRes.Success) << headerRes.Error;
    ASSERT_EQ(headerRes.Vertices.size(), 7u);
    EXPECT_NEAR(headerRes.Vertices[3].PositionInvMass.x, 0.05f, 1.0e-6f);
    EXPECT_NEAR(headerRes.Vertices[6].VelocityThickness.w, 0.0005f, 1.0e-6f);

    // Malformed / adversarial inputs must fail cleanly without throwing.
    EXPECT_FALSE(ImportHairAlembicFromBytes({}).Success);

    std::vector<uint8_t> badMagic = taggedBytes;
    badMagic[0] = 'X';
    EXPECT_FALSE(ImportHairAlembicFromBytes(badMagic).Success);

    std::vector<uint8_t> badVersion = taggedBytes;
    badVersion[7] = 0x09u;
    EXPECT_FALSE(ImportHairAlembicFromBytes(badVersion).Success);

    std::vector<uint8_t> badFrozen = taggedBytes;
    badFrozen[5] = 0x42u;
    EXPECT_FALSE(ImportHairAlembicFromBytes(badFrozen).Success);

    std::vector<uint8_t> badRoot = BeginOgawaBuffer();
    WriteLeU64At(badRoot, 8u, 9999u);
    EXPECT_FALSE(ImportHairAlembicFromBytes(badRoot).Success);

    std::vector<uint8_t> truncated(taggedBytes.begin(), taggedBytes.begin() + 24);
    EXPECT_FALSE(ImportHairAlembicFromBytes(truncated).Success);

    // Self-referential cycle must be rejected cleanly.
    std::vector<uint8_t> cycle = BeginOgawaBuffer();
    const uint64_t selfOffset = 16u;
    AppendLeU64(cycle, 1u);
    AppendLeU64(cycle, selfOffset);
    WriteLeU64At(cycle, 8u, selfOffset);
    EXPECT_FALSE(ImportHairAlembicFromBytes(cycle).Success);

    // Invalid vertex count (< 2), position mismatch, non-finite position, and oversized file.
    const std::array<int32_t, 2> tooShortCounts = {1, 4};
    EXPECT_FALSE(ImportHairAlembicFromBytes(MakeSyntheticTaggedOgawaCurves(tooShortCounts, positions)).Success);
    const std::array<int32_t, 2> mismatchCounts = {3, 3};
    EXPECT_FALSE(ImportHairAlembicFromBytes(MakeSyntheticTaggedOgawaCurves(mismatchCounts, positions)).Success);
    const std::array<float, 3> badWidths = {0.004f, 0.004f, 0.004f};
    EXPECT_FALSE(ImportHairAlembicFromBytes(MakeSyntheticTaggedOgawaCurves(counts, positions, badWidths)).Success);

    std::array<Vector3, 7> nanPositions = positions;
    nanPositions[2].y = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ImportHairAlembicFromBytes(MakeSyntheticTaggedOgawaCurves(counts, nanPositions)).Success);

    HairAlembicImportOptions tinyLimit{};
    tinyLimit.MaxFileBytes = 32u;
    EXPECT_FALSE(ImportHairAlembicFromBytes(taggedBytes, tinyLimit).Success);

    EXPECT_FALSE(ImportHairAlembicFromFile(std::filesystem::path("/nonexistent/lucia_missing_groom.abc")).Success);
}
