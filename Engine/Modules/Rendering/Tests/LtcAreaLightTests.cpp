#include "Rendering/Materials/LtcAreaLight.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

namespace
{

using GameEngine::ColorLinear;
using GameEngine::Mathematics::Matrix3x3;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::Vector4;
using namespace GameEngine::Rendering;

constexpr float kPi = std::numbers::pi_v<float>;

float MatrixDeterminant(const Matrix3x3& m)
{
    const auto& g = m.GetGLM();
    return g[0][0] * (g[1][1] * g[2][2] - g[2][1] * g[1][2])
         - g[1][0] * (g[0][1] * g[2][2] - g[2][1] * g[0][2])
         + g[2][0] * (g[0][1] * g[1][2] - g[1][1] * g[0][2]);
}

bool IsFiniteColor(const ColorLinear& c)
{
    return std::isfinite(c.r) && std::isfinite(c.g) && std::isfinite(c.b) && std::isfinite(c.a);
}

TEST(LtcAreaLightLut, SharedTableIsValidFiniteAndPositiveDeterminant)
{
    const LtcLutTable& lut = GetSharedLtcLutTable();
    ASSERT_TRUE(lut.IsValid());
    EXPECT_EQ(lut.GetResolution(), kLtcLutSize);

    const std::size_t expectedCount = static_cast<std::size_t>(kLtcLutSize) * static_cast<std::size_t>(kLtcLutSize);
    EXPECT_EQ(lut.GetMatrixData().size(), expectedCount);
    EXPECT_EQ(lut.GetMagFresnelData().size(), expectedCount);

    for (std::size_t i = 0; i < expectedCount; ++i)
    {
        const Vector4& packed = lut.GetMatrixData()[i];
        const Vector4& mag = lut.GetMagFresnelData()[i];

        EXPECT_TRUE(std::isfinite(packed.x));
        EXPECT_TRUE(std::isfinite(packed.y));
        EXPECT_TRUE(std::isfinite(packed.z));
        EXPECT_TRUE(std::isfinite(packed.w));

        const Matrix3x3 invM = UnpackLtcInverseMatrix(packed);
        EXPECT_GT(MatrixDeterminant(invM), 0.0f);

        EXPECT_TRUE(std::isfinite(mag.x));
        EXPECT_TRUE(std::isfinite(mag.y));
        EXPECT_TRUE(std::isfinite(mag.z));
        EXPECT_GE(mag.x, 0.0f);
        EXPECT_LE(mag.x, 1.0f);
        EXPECT_GE(mag.y, 0.0f);
        EXPECT_LE(mag.y, mag.x + 1e-6f);
        EXPECT_FLOAT_EQ(mag.z, 1.0f);
    }
}

TEST(LtcAreaLightLut, FresnelIncreasesTowardGrazingForSmoothSurface)
{
    const LtcLutTable& lut = GetSharedLtcLutTable();

    const LtcSample normalIncidence = lut.Sample(0.05f, 1.0f);
    const LtcSample midAngle = lut.Sample(0.05f, 0.5f);
    const LtcSample grazing = lut.Sample(0.05f, 0.05f);

    EXPECT_GT(normalIncidence.Norm, 0.9f);
    EXPECT_LT(normalIncidence.Fresnel, 0.02f);
    EXPECT_GT(midAngle.Fresnel, normalIncidence.Fresnel);
    EXPECT_GT(grazing.Fresnel, midAngle.Fresnel);
}

TEST(LtcAreaLightLut, GenerationIsDeterministic)
{
    const LtcLutTable first = GenerateLtcLutTable(16u);
    const LtcLutTable second = GenerateLtcLutTable(16u);

    ASSERT_EQ(first.GetMatrixData().size(), second.GetMatrixData().size());
    for (std::size_t i = 0; i < first.GetMatrixData().size(); ++i)
    {
        EXPECT_FLOAT_EQ(first.GetMatrixData()[i].x, second.GetMatrixData()[i].x);
        EXPECT_FLOAT_EQ(first.GetMatrixData()[i].y, second.GetMatrixData()[i].y);
        EXPECT_FLOAT_EQ(first.GetMatrixData()[i].z, second.GetMatrixData()[i].z);
        EXPECT_FLOAT_EQ(first.GetMatrixData()[i].w, second.GetMatrixData()[i].w);
        EXPECT_FLOAT_EQ(first.GetMagFresnelData()[i].x, second.GetMagFresnelData()[i].x);
        EXPECT_FLOAT_EQ(first.GetMagFresnelData()[i].y, second.GetMagFresnelData()[i].y);
    }
}

TEST(LtcAreaLightGeometry, UniformHemisphereDiffuseIntegralMatchesLambertianConstant)
{
    constexpr float kExtent = 10000.0f;
    constexpr float kHeight = 0.01f;
    const std::array<Vector3, 4> hemisphereQuad {
        Vector3(-kExtent, -kExtent, kHeight),
        Vector3( kExtent, -kExtent, kHeight),
        Vector3( kExtent,  kExtent, kHeight),
        Vector3(-kExtent,  kExtent, kHeight)
    };

    const float quadFormFactor = EvaluatePolygonFormFactor(hemisphereQuad, Matrix3x3::Identity(), false);
    EXPECT_NEAR(quadFormFactor, 1.0f, 1e-3f);

    // 8-vertex regular octagon covering the upper hemisphere.
    std::array<Vector3, 8> hemisphereOctagon {};
    for (std::size_t i = 0; i < 8; ++i)
    {
        const float angle = (2.0f * kPi * static_cast<float>(i)) / 8.0f;
        hemisphereOctagon[i] = Vector3(kExtent * std::cos(angle), kExtent * std::sin(angle), kHeight);
    }
    const float octagonFormFactor = EvaluatePolygonFormFactor(hemisphereOctagon, Matrix3x3::Identity(), false);
    EXPECT_NEAR(octagonFormFactor, 1.0f, 1e-3f);

    RectAreaLightDesc light;
    light.Center = Vector3(0.0f, kHeight, 0.0f);
    light.Normal = Vector3(0.0f, -1.0f, 0.0f);
    light.Right = Vector3(1.0f, 0.0f, 0.0f);
    light.Width = 2.0f * kExtent;
    light.Height = 2.0f * kExtent;
    light.Color = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);
    light.Intensity = 1.0f;
    light.IntensityUnit = AreaLightIntensityUnit::Radiance;

    LtcSurfaceParams surface;
    surface.DiffuseAlbedo = ColorLinear(0.6f, 0.3f, 0.15f, 1.0f);
    surface.SpecularF0 = ColorLinear(0.04f, 0.04f, 0.04f, 1.0f);
    surface.Roughness = 0.5f;

    const LtcAreaLightResult result = EvaluateRectAreaLight(
        light, surface, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));

    EXPECT_NEAR(result.DiffuseFormFactor, 1.0f, 1e-3f);
    EXPECT_NEAR(result.Diffuse.r, surface.DiffuseAlbedo.r, 1e-3f);
    EXPECT_NEAR(result.Diffuse.g, surface.DiffuseAlbedo.g, 1e-3f);
    EXPECT_NEAR(result.Diffuse.b, surface.DiffuseAlbedo.b, 1e-3f);
}

TEST(LtcAreaLightGeometry, BackFacingAndBelowHorizonYieldZeroRadiance)
{
    const std::array<Vector3, 4> belowHorizon {
        Vector3(-2.0f, -2.0f, -1.0f),
        Vector3( 2.0f, -2.0f, -1.0f),
        Vector3( 2.0f,  2.0f, -1.0f),
        Vector3(-2.0f,  2.0f, -1.0f)
    };
    EXPECT_FLOAT_EQ(EvaluatePolygonFormFactor(belowHorizon, Matrix3x3::Identity(), false), 0.0f);
    EXPECT_FLOAT_EQ(EvaluatePolygonFormFactor(belowHorizon, Matrix3x3::Identity(), true), 0.0f);

    // Reversed (CW) winding faces away from origin.
    const std::array<Vector3, 4> backFacingPoly {
        Vector3(-1.0f,  1.0f, 2.0f),
        Vector3( 1.0f,  1.0f, 2.0f),
        Vector3( 1.0f, -1.0f, 2.0f),
        Vector3(-1.0f, -1.0f, 2.0f)
    };
    EXPECT_FLOAT_EQ(EvaluatePolygonFormFactor(backFacingPoly, Matrix3x3::Identity(), false), 0.0f);
    EXPECT_GT(EvaluatePolygonFormFactor(backFacingPoly, Matrix3x3::Identity(), true), 0.0f);

    RectAreaLightDesc oneSidedBackLight;
    oneSidedBackLight.Center = Vector3(0.0f, 3.0f, 0.0f);
    oneSidedBackLight.Normal = Vector3(0.0f, 1.0f, 0.0f); // Facing away from receiver at origin.
    oneSidedBackLight.Right = Vector3(1.0f, 0.0f, 0.0f);
    oneSidedBackLight.Width = 2.0f;
    oneSidedBackLight.Height = 2.0f;
    oneSidedBackLight.Intensity = 5.0f;
    oneSidedBackLight.TwoSided = false;

    const LtcSurfaceParams surface;
    const LtcAreaLightResult oneSidedResult = EvaluateRectAreaLight(
        oneSidedBackLight, surface, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    EXPECT_FLOAT_EQ(oneSidedResult.DiffuseFormFactor, 0.0f);
    EXPECT_FLOAT_EQ(oneSidedResult.SpecularFormFactor, 0.0f);
    EXPECT_FLOAT_EQ(oneSidedResult.Diffuse.r, 0.0f);
    EXPECT_FLOAT_EQ(oneSidedResult.Specular.r, 0.0f);

    RectAreaLightDesc twoSidedBackLight = oneSidedBackLight;
    twoSidedBackLight.TwoSided = true;
    const LtcAreaLightResult twoSidedResult = EvaluateRectAreaLight(
        twoSidedBackLight, surface, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));

    RectAreaLightDesc frontLight = oneSidedBackLight;
    frontLight.Normal = Vector3(0.0f, -1.0f, 0.0f);
    const LtcAreaLightResult frontResult = EvaluateRectAreaLight(
        frontLight, surface, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));

    EXPECT_NEAR(twoSidedResult.DiffuseFormFactor, frontResult.DiffuseFormFactor, 1e-5f);
    EXPECT_NEAR(twoSidedResult.SpecularFormFactor, frontResult.SpecularFormFactor, 1e-5f);
}

TEST(LtcAreaLightGeometry, HorizonClippingSplitsQuadAccuratelyAndSmoothly)
{
    // Front-facing vertical quads at y = +2 (normal pointing toward origin along -Y)
    // use CW winding as seen from origin (+X -> -X at bottom, -X -> +X at top) so cross(p_i, p_{i+1})
    // points toward the emitter and yields a positive z irradiance component.
    // A single corner dipping below z = 0 splits the quad into a 5-vertex pentagon.
    const std::array<Vector3, 4> oneCornerBelow {
        Vector3( 1.0f, 2.0f,  1.0f),
        Vector3(-1.0f, 2.0f, -0.5f),
        Vector3(-1.0f, 2.0f,  1.0f),
        Vector3( 1.0f, 2.0f,  2.5f)
    };
    std::array<Vector3, kLtcMaxClippedVertices> clipped {};
    const std::size_t clippedCount = ClipPolygonAboveHorizon(oneCornerBelow, clipped);
    EXPECT_EQ(clippedCount, 5u);
    for (std::size_t i = 0; i < clippedCount; ++i)
        EXPECT_GE(clipped[i].z, -1e-6f);

    // Vertically centered quad sitting at y = 2: exact half should be visible above z = 0.
    const std::array<Vector3, 4> straddlingQuad {
        Vector3( 1.0f, 2.0f, -1.0f),
        Vector3(-1.0f, 2.0f, -1.0f),
        Vector3(-1.0f, 2.0f,  1.0f),
        Vector3( 1.0f, 2.0f,  1.0f)
    };
    const std::array<Vector3, 4> upperHalfOnly {
        Vector3( 1.0f, 2.0f, 0.0f),
        Vector3(-1.0f, 2.0f, 0.0f),
        Vector3(-1.0f, 2.0f, 1.0f),
        Vector3( 1.0f, 2.0f, 1.0f)
    };
    const float straddlingFF = EvaluatePolygonFormFactor(straddlingQuad, Matrix3x3::Identity(), false);
    const float upperHalfFF = EvaluatePolygonFormFactor(upperHalfOnly, Matrix3x3::Identity(), false);
    EXPECT_GT(straddlingFF, 0.0f);
    EXPECT_NEAR(straddlingFF, upperHalfFF, 1e-5f);

    // Sweep an origin-facing quad at constant distance from +60 deg above the horizon down to
    // -30 deg below it so distance attenuation is constant and irradiance decreases monotonically
    // and smoothly through the horizon crossing without popping.
    constexpr int kSteps = 45;
    constexpr float kRadius = 3.0f;
    constexpr float kHalfSize = 0.5f;
    float previousFF = 2.0f;
    float maxStepDelta = 0.0f;
    for (int step = 0; step <= kSteps; ++step)
    {
        const float elevDeg = 60.0f - 90.0f * (static_cast<float>(step) / static_cast<float>(kSteps));
        const float elevRad = elevDeg * (kPi / 180.0f);
        const float cosE = std::cos(elevRad);
        const float sinE = std::sin(elevRad);

        const Vector3 center(0.0f, kRadius * cosE, kRadius * sinE);
        const Vector3 right(1.0f, 0.0f, 0.0f);
        const Vector3 up(0.0f, -sinE, cosE);
        // Reverse X direction on bottom/top edges so cross(p_i, p_{i+1}) points toward the emitter.
        const std::array<Vector3, 4> sweepQuad {
            center + right * kHalfSize - up * kHalfSize,
            center - right * kHalfSize - up * kHalfSize,
            center - right * kHalfSize + up * kHalfSize,
            center + right * kHalfSize + up * kHalfSize
        };
        const float ff = EvaluatePolygonFormFactor(sweepQuad, Matrix3x3::Identity(), false);
        EXPECT_TRUE(std::isfinite(ff));
        EXPECT_GE(ff, 0.0f);
        if (step > 0)
        {
            EXPECT_LE(ff, previousFF + 1e-5f);
            maxStepDelta = std::max(maxStepDelta, std::abs(previousFF - ff));
        }
        previousFF = ff;
    }

    EXPECT_LT(maxStepDelta, 0.01f);
    EXPECT_FLOAT_EQ(previousFF, 0.0f);
}

TEST(LtcAreaLightGeometry, DegenerateAndCoplanarEdgesReturnFiniteZero)
{
    const std::array<Vector3, 3> collinear {
        Vector3(0.0f, 0.0f, 1.0f),
        Vector3(0.0f, 0.0f, 1.0f),
        Vector3(0.0f, 0.0f, 1.0f)
    };
    EXPECT_FLOAT_EQ(EvaluatePolygonFormFactor(collinear, Matrix3x3::Identity(), false), 0.0f);

    const std::array<Vector3, 4> originVertices {
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(1.0f, 0.0f, 0.0f),
        Vector3(0.0f, 1.0f, 0.0f)
    };
    const float originFF = EvaluatePolygonFormFactor(originVertices, Matrix3x3::Identity(), false);
    EXPECT_TRUE(std::isfinite(originFF));
    EXPECT_FLOAT_EQ(originFF, 0.0f);

    RectAreaLightDesc zeroAreaLight;
    zeroAreaLight.Width = 0.0f;
    zeroAreaLight.Height = 1.0f;
    const LtcAreaLightResult result = EvaluateRectAreaLight(
        zeroAreaLight, LtcSurfaceParams {}, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    EXPECT_TRUE(IsFiniteColor(result.Diffuse));
    EXPECT_TRUE(IsFiniteColor(result.Specular));
    EXPECT_FLOAT_EQ(result.Diffuse.r, 0.0f);
    EXPECT_FLOAT_EQ(result.Specular.r, 0.0f);
}

TEST(LtcAreaLightPhotometry, FarFieldConvergesToPointLightInverseSquareLaw)
{
    RectAreaLightDesc light;
    light.Normal = Vector3(0.0f, -1.0f, 0.0f);
    light.Right = Vector3(1.0f, 0.0f, 0.0f);
    light.Width = 1.0f;
    light.Height = 1.0f;
    light.Color = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);
    light.Intensity = 10.0f;
    light.IntensityUnit = AreaLightIntensityUnit::Radiance;

    LtcSurfaceParams surface;
    surface.DiffuseAlbedo = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);

    const auto evaluateAtDistance = [&](float distance) -> LtcAreaLightResult
    {
        light.Center = Vector3(0.0f, distance, 0.0f);
        return EvaluateRectAreaLight(
            light, surface, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    };

    const float area = light.Width * light.Height;
    const LtcAreaLightResult at20 = evaluateAtDistance(20.0f);
    const LtcAreaLightResult at40 = evaluateAtDistance(40.0f);
    const LtcAreaLightResult at80 = evaluateAtDistance(80.0f);

    const float expected20 = area / (kPi * 20.0f * 20.0f);
    const float expected40 = area / (kPi * 40.0f * 40.0f);
    const float expected80 = area / (kPi * 80.0f * 80.0f);

    EXPECT_NEAR(at20.DiffuseFormFactor, expected20, expected20 * 0.01f);
    EXPECT_NEAR(at40.DiffuseFormFactor, expected40, expected40 * 0.01f);
    EXPECT_NEAR(at80.DiffuseFormFactor, expected80, expected80 * 0.01f);

    EXPECT_NEAR(at20.Diffuse.r / at40.Diffuse.r, 4.0f, 0.02f);
    EXPECT_NEAR(at40.Diffuse.r / at80.Diffuse.r, 4.0f, 0.02f);
}

TEST(LtcAreaLightPhotometry, CandelaAndLumenUnitsAreConsistentWithArea)
{
    RectAreaLightDesc smallPanel;
    smallPanel.Center = Vector3(0.0f, 30.0f, 0.0f);
    smallPanel.Normal = Vector3(0.0f, -1.0f, 0.0f);
    smallPanel.Right = Vector3(1.0f, 0.0f, 0.0f);
    smallPanel.Width = 1.0f;
    smallPanel.Height = 1.0f;
    smallPanel.Intensity = 406.0f;
    smallPanel.IntensityUnit = AreaLightIntensityUnit::Candela;

    RectAreaLightDesc largePanel = smallPanel;
    largePanel.Width = 2.0f;
    largePanel.Height = 2.0f;

    LtcSurfaceParams surface;
    surface.DiffuseAlbedo = ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);

    const LtcAreaLightResult smallRes = EvaluateRectAreaLight(
        smallPanel, surface, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    const LtcAreaLightResult largeRes = EvaluateRectAreaLight(
        largePanel, surface, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));

    // At far field, constant candela produces constant illuminance regardless of emitter area.
    EXPECT_NEAR(smallRes.Diffuse.r, largeRes.Diffuse.r, smallRes.Diffuse.r * 0.02f);

    // For a one-sided Lambertian panel, pi * candela lumens yields the same radiance as candela.
    const float candelaRad = ResolveAreaLightRadiance(100.0f, AreaLightIntensityUnit::Candela, 2.0f, false);
    const float lumenRad = ResolveAreaLightRadiance(100.0f * kPi, AreaLightIntensityUnit::Lumen, 2.0f, false);
    const float twoSidedLumenRad = ResolveAreaLightRadiance(100.0f * kPi, AreaLightIntensityUnit::Lumen, 2.0f, true);
    EXPECT_NEAR(candelaRad, lumenRad, 1e-6f);
    EXPECT_NEAR(twoSidedLumenRad, 0.5f * lumenRad, 1e-6f);
}

TEST(LtcAreaLightShading, SpecularHighlightTightensMonotonicallyAsRoughnessDecreases)
{
    const std::array<float, 5> roughnessLevels {0.8f, 0.6f, 0.4f, 0.25f, 0.1f};

    const Vector3 pos(0.0f, 0.0f, 0.0f);
    const Vector3 normal(0.0f, 1.0f, 0.0f);
    const Vector3 viewDir(0.0f, 1.0f, 0.0f);

    RectAreaLightDesc onAxisLight;
    onAxisLight.Center = Vector3(0.0f, 4.0f, 0.0f);
    onAxisLight.Normal = Vector3(0.0f, -1.0f, 0.0f);
    onAxisLight.Right = Vector3(1.0f, 0.0f, 0.0f);
    onAxisLight.Width = 0.75f;
    onAxisLight.Height = 0.75f;
    onAxisLight.Intensity = 4.0f;

    // Place the off-axis light at 80 deg (same distance 4.0) so it lies cleanly outside the
    // GGX tail shoulder peak (~45 deg at roughness 0.6) and decreases monotonically as the
    // specular lobe tightens from roughness 0.8 down to 0.1.
    constexpr float kOffAxisRad = 80.0f * (kPi / 180.0f);
    const float sinOff = std::sin(kOffAxisRad);
    const float cosOff = std::cos(kOffAxisRad);
    RectAreaLightDesc offAxisLight = onAxisLight;
    offAxisLight.Center = Vector3(4.0f * sinOff, 4.0f * cosOff, 0.0f);
    offAxisLight.Normal = Vector3(-sinOff, -cosOff, 0.0f);
    offAxisLight.Right = Vector3(0.0f, 0.0f, 1.0f);

    float prevOnAxis = -1.0f;
    float prevOffAxis = std::numeric_limits<float>::max();
    float prevContrast = -1.0f;

    for (float roughness : roughnessLevels)
    {
        LtcSurfaceParams surface;
        surface.DiffuseAlbedo = ColorLinear(0.2f, 0.2f, 0.2f, 1.0f);
        surface.SpecularF0 = ColorLinear(0.04f, 0.04f, 0.04f, 1.0f);
        surface.Roughness = roughness;

        const LtcAreaLightResult onRes = EvaluateRectAreaLight(onAxisLight, surface, pos, normal, viewDir);
        const LtcAreaLightResult offRes = EvaluateRectAreaLight(offAxisLight, surface, pos, normal, viewDir);

        EXPECT_TRUE(IsFiniteColor(onRes.Specular));
        EXPECT_TRUE(IsFiniteColor(offRes.Specular));
        EXPECT_GT(onRes.Specular.r, prevOnAxis);
        EXPECT_LT(offRes.Specular.r, prevOffAxis);

        const float contrast = onRes.Specular.r / std::max(offRes.Specular.r, 1e-6f);
        EXPECT_GT(contrast, prevContrast);

        prevOnAxis = onRes.Specular.r;
        prevOffAxis = offRes.Specular.r;
        prevContrast = contrast;
    }
}

TEST(LtcAreaLightVisibility, FilterStabilizesNoiseWithoutNegativesOrNans)
{
    const std::array<float, 24> noisySamples {
        0.2f, 0.8f, 0.3f, 0.7f, 0.25f, 0.85f, 0.15f, 0.9f,
        0.35f, 0.65f, 0.2f, 0.75f, 0.3f, 0.8f, 0.25f, 0.7f,
        0.4f, 0.6f, 0.2f, 0.85f, 0.3f, 0.75f, 0.25f, 0.8f
    };
    const std::array<float, 5> neighborhood {0.45f, 0.50f, 0.55f, 0.48f, 0.52f};

    AreaLightVisibilityFilterParams params;
    params.BlendFactor = 0.15f;
    params.VarianceGamma = 1.25f;
    params.DepthThreshold = 0.05f;

    std::vector<float> filtered;
    filtered.reserve(noisySamples.size());
    float history = noisySamples[0];
    for (std::size_t i = 0; i < noisySamples.size(); ++i)
    {
        history = FilterAreaLightVisibility(
            noisySamples[i], history, neighborhood, 10.0f, 10.0f, i > 0, params);
        EXPECT_TRUE(std::isfinite(history));
        EXPECT_GE(history, 0.0f);
        EXPECT_LE(history, 1.0f);
        filtered.push_back(history);
    }

    const auto computeVariance = [](std::span<const float> values) -> float
    {
        float sum = 0.0f;
        for (float v : values)
            sum += v;
        const float mean = sum / static_cast<float>(values.size());
        float var = 0.0f;
        for (float v : values)
            var += (v - mean) * (v - mean);
        return var / static_cast<float>(values.size());
    };

    const std::span<const float> rawTail(noisySamples.data() + 4, noisySamples.size() - 4);
    const std::span<const float> filteredTail(filtered.data() + 4, filtered.size() - 4);
    EXPECT_LT(computeVariance(filteredTail), computeVariance(rawTail) * 0.25f);

    // Outlier history far outside neighborhood variance must be clamped down.
    const std::array<float, 5> tightNeighborhood {0.10f, 0.12f, 0.11f, 0.09f, 0.10f};
    const float clamped = FilterAreaLightVisibility(0.10f, 1.0f, tightNeighborhood, 5.0f, 5.0f, true, params);
    EXPECT_LT(clamped, 0.15f);

    // Disocclusion snaps cleanly to current frame sample.
    const float disoccluded = FilterAreaLightVisibility(0.8f, 0.1f, neighborhood, 10.0f, 15.0f, true, params);
    EXPECT_FLOAT_EQ(disoccluded, 0.8f);

    // Invalid history snaps cleanly to current frame sample.
    const float firstFrame = FilterAreaLightVisibility(0.65f, 0.0f, neighborhood, 10.0f, 10.0f, false, params);
    EXPECT_FLOAT_EQ(firstFrame, 0.65f);

    // NaNs, infinities, and out-of-range inputs are sanitized safely.
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    const std::array<float, 4> dirtyNeighborhood {nanVal, -5.0f, infVal, 2.0f};
    const float sanitized = FilterAreaLightVisibility(nanVal, -infVal, dirtyNeighborhood, 5.0f, 5.0f, true, params);
    EXPECT_TRUE(std::isfinite(sanitized));
    EXPECT_GE(sanitized, 0.0f);
    EXPECT_LE(sanitized, 1.0f);
}

} // namespace
