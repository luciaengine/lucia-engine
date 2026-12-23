#include <gtest/gtest.h>

#include "Components/Rendering/IesProfile.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Engine/Rendering/Pipeline/Nodes/LightUploadNode.h"

#include <cmath>
#include <cstring>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace GameEngine::Components;
using namespace GameEngine::Engine::Renderer::Pipeline::Nodes;

namespace
{
constexpr float kFourPi = 12.56637061f;

std::string MakeIes(const std::string& tag, int photometricType, const std::vector<float>& vertical,
                    const std::vector<float>& horizontal, const std::vector<float>& candela, float multiplier = 1.0f,
                    const std::string& tilt = "TILT=NONE", const std::string& trailing = "",
                    const std::string& tiltBlock = "")
{
    std::ostringstream out;
    if (!tag.empty())
        out << tag << "\n";
    out << "[TEST] synthetic LM-63 profile\n[MANUFAC] IesProfileTests\n" << tilt << "\n";
    if (!tiltBlock.empty())
        out << tiltBlock;
    out << "1 1000 " << multiplier << " " << vertical.size() << " " << horizontal.size() << " " << photometricType
        << " 2 0 0 0 1 0 100\n";
    for (float value : vertical)
        out << value << " ";
    out << "\n";
    for (float value : horizontal)
        out << value << " ";
    out << "\n";
    for (float value : candela)
        out << value << " ";
    out << "\n" << trailing;
    return out.str();
}

std::string MakeUniformIes(const std::string& tag = "[IESNA:LM-63-2002]")
{
    return MakeIes(tag, 1, {0.0f, 180.0f}, {0.0f, 90.0f}, {10.0f, 10.0f, 10.0f, 10.0f});
}

std::string MakeAnisotropicIes()
{
    // Two horizontal rows: axial vertical profile 100 -> 10 -> 0 candela.
    return MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f, 180.0f}, {0.0f, 90.0f},
                   {100.0f, 10.0f, 0.0f, 100.0f, 10.0f, 0.0f});
}

bool ParseText(const std::string& text, IesProfile& profile, std::string* error = nullptr)
{
    std::string localError;
    std::string& target = error ? *error : localError;
    return IesProfile::Parse(text, profile, target);
}
} // namespace

TEST(IesProfile, ParsesAllLm63FormatVersions)
{
    const std::vector<std::pair<std::string, IesVersion>> formats = {
        {"", IesVersion::Lm63_1986},
        {"IESNA91", IesVersion::Lm63_1991},
        {"IESNA:LM-63-1995", IesVersion::Lm63_1995},
        {"IESNA:LM-63-2002", IesVersion::Lm63_2002},
        {"IES:LM-63-2019", IesVersion::Lm63_2019},
        {"[IESNA91]", IesVersion::Lm63_1991},
        {"[IESNA:LM-63-1995]", IesVersion::Lm63_1995},
        {"[IESNA:LM-63-2002]", IesVersion::Lm63_2002},
        {"[IESNA:LM-63-2019]", IesVersion::Lm63_2019},
    };
    for (const auto& [tag, expected] : formats)
    {
        IesProfile profile;
        std::string error;
        ASSERT_TRUE(ParseText(MakeUniformIes(tag), profile, &error)) << tag << ": " << error;
        EXPECT_EQ(profile.Version(), expected);
        EXPECT_EQ(profile.PhotometricType(), IesPhotometricType::TypeC);
    }
}

TEST(IesProfile, AppliesCandelaMultiplierAndNormalizesToPeak)
{
    IesProfile profile;
    std::string error;
    ASSERT_TRUE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f},
                                  {10.0f, 20.0f, 30.0f, 50.0f}, 2.5f),
                          profile, &error))
        << error;
    EXPECT_FLOAT_EQ(profile.PeakCandela(), 125.0f);
    EXPECT_FLOAT_EQ(profile.Sample(0.0f, 0.0f), 10.0f * 2.5f / 125.0f);
    EXPECT_FLOAT_EQ(profile.Sample(90.0f, 90.0f), 1.0f);
}

TEST(IesProfile, RejectsMalformedFilesWithSpecificErrors)
{
    std::vector<std::pair<std::string, std::string>> cases;
    cases.push_back({"", "no numeric"});
    cases.push_back({MakeIes("[IESNA:LM-63-2099]", 1, {0.0f, 90.0f}, {0.0f, 90.0f}, {1.0f, 1.0f, 1.0f, 1.0f}),
                     "Unsupported IES LM-63 format tag"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 4, {0.0f, 90.0f}, {0.0f, 90.0f}, {1.0f, 1.0f, 1.0f, 1.0f}),
                     "photometric type"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 0.0f),
                     "multiplier"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 0.0f}, {0.0f, 90.0f}, {1.0f, 1.0f, 1.0f, 1.0f}),
                     "strictly increasing"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 181.0f}, {0.0f, 90.0f}, {1.0f, 1.0f, 1.0f, 1.0f}),
                     "vertical angle"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 361.0f}, {1.0f, 1.0f, 1.0f, 1.0f}),
                     "horizontal angle"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f}, {1.0f, -2.0f, 1.0f, 1.0f}),
                     "negative"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 1.0f,
                             "TILT=OTHER.ies"),
                     "TILT"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 1.0f,
                             "TILT=NONE", "42 43\n"),
                     "trailing"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f}, {0.0f, 0.0f, 0.0f, 0.0f}),
                     "no positive value"});
    cases.push_back({MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f},
                             {1.0f, std::nanf(""), 1.0f, 1.0f}),
                     "finite"});

    for (const auto& [text, expectedFragment] : cases)
    {
        IesProfile profile;
        std::string error;
        EXPECT_FALSE(ParseText(text, profile, &error));
        EXPECT_NE(error.find(expectedFragment), std::string::npos) << error;
    }

    IesProfile profile;
    std::string error;
    EXPECT_FALSE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f},
                                   {1.0f, 1.0f, 1.0f}), profile, &error));
    EXPECT_NE(error.find("missing"), std::string::npos);
}

TEST(IesProfile, ParsesEmbeddedTiltTableAtZeroDegrees)
{
    IesProfile profile;
    std::string error;
    ASSERT_TRUE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f},
                                  {10.0f, 20.0f, 30.0f, 40.0f}, 1.0f, "TILT=INCLUDE", "",
                                  "1\n3\n0 45 90\n2.0 1.0 0.5\n"),
                          profile, &error))
        << error;
    EXPECT_FLOAT_EQ(profile.PeakCandela(), 80.0f);
    EXPECT_FLOAT_EQ(profile.Sample(90.0f, 90.0f), 1.0f);
}

TEST(IesProfile, ParsesLm63TiltIncludeBeforePhotometricHeader)
{
    // Valid IESNA LM-63-2002 file with TILT=INCLUDE: geometry, count, angles, and
    // multiplying factors appear immediately after TILT=INCLUDE, before numLamps.
    const std::string validLm63 =
        "IESNA:LM-63-2002\n"
        "[TEST] LM-63 TILT=INCLUDE ordering\n"
        "[MANUFAC] IesProfileTests\n"
        "TILT=INCLUDE\n"
        "2\n"
        "4\n"
        "-15 15 45 90\n"
        "0.8 1.6 1.0 0.5\n"
        "1 1000 2.5 2 2 1 2 0 0 0\n"
        "1 1 100\n"
        "0 90\n"
        "0 90\n"
        "10 20\n"
        "30 40\n";

    IesProfile profile;
    std::string error;
    ASSERT_TRUE(ParseText(validLm63, profile, &error)) << error;
    // At 0 degrees, linear interpolation between (-15, 0.8) and (15, 1.6) yields 1.2.
    // Peak candela = 40 * 2.5 * 1.2 = 120.
    EXPECT_FLOAT_EQ(profile.PeakCandela(), 120.0f);
    EXPECT_FLOAT_EQ(profile.Sample(0.0f, 0.0f), 0.25f);
    EXPECT_FLOAT_EQ(profile.Sample(90.0f, 0.0f), 0.5f);
    EXPECT_FLOAT_EQ(profile.Sample(0.0f, 90.0f), 0.75f);
    EXPECT_FLOAT_EQ(profile.Sample(90.0f, 90.0f), 1.0f);

    // Placing the tilt table after the candela table is invalid in LM-63 and must be rejected.
    IesProfile invalidProfile;
    std::string invalidError;
    EXPECT_FALSE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f},
                                   {10.0f, 20.0f, 30.0f, 40.0f}, 1.0f, "TILT=INCLUDE", "1 3 0 45 90 2.0 1.0 0.5\n"),
                           invalidProfile, &invalidError));
}

TEST(IesProfile, BilinearInterpolationAndVerticalBounds)
{
    IesProfile profile;
    std::string error;
    ASSERT_TRUE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f},
                                  {10.0f, 20.0f, 30.0f, 50.0f}),
                          profile, &error))
        << error;
    EXPECT_NEAR(profile.Sample(0.0f, 0.0f), 0.2f, 1e-6f);
    EXPECT_NEAR(profile.Sample(90.0f, 0.0f), 0.4f, 1e-6f);
    EXPECT_NEAR(profile.Sample(0.0f, 90.0f), 0.6f, 1e-6f);
    EXPECT_NEAR(profile.Sample(90.0f, 90.0f), 1.0f, 1e-6f);
    EXPECT_NEAR(profile.Sample(45.0f, 0.0f), 0.3f, 1e-6f);
    EXPECT_NEAR(profile.Sample(0.0f, 45.0f), 0.4f, 1e-6f);
    EXPECT_NEAR(profile.Sample(45.0f, 45.0f), 0.55f, 1e-6f);
    EXPECT_FLOAT_EQ(profile.Sample(120.0f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(profile.Sample(-10.0f, 0.0f), 0.0f);
}

TEST(IesProfile, FoldsQuadrantAndHalfSphereSymmetry)
{
    IesProfile quadrant;
    std::string error;
    ASSERT_TRUE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f},
                                  {10.0f, 10.0f, 30.0f, 30.0f}),
                          quadrant, &error))
        << error;
    EXPECT_NEAR(quadrant.Sample(45.0f, 270.0f), 1.0f, 1e-6f);
    EXPECT_NEAR(quadrant.Sample(45.0f, 180.0f), quadrant.Sample(45.0f, 0.0f), 1e-6f);
    EXPECT_NEAR(quadrant.Sample(45.0f, 360.0f), quadrant.Sample(45.0f, 0.0f), 1e-6f);
    EXPECT_NEAR(quadrant.SampleDirection(0.0f, 0.0f, 1.0f), quadrant.Sample(0.0f, 0.0f), 1e-6f);
    EXPECT_NEAR(quadrant.SampleDirection(1.0f, 0.0f, 0.0f), quadrant.Sample(90.0f, 0.0f), 1e-6f);
    EXPECT_NEAR(quadrant.SampleDirection(0.0f, 1.0f, 0.0f), quadrant.Sample(90.0f, 90.0f), 1e-6f);

    IesProfile half;
    ASSERT_TRUE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 90.0f, 180.0f},
                                  {10.0f, 10.0f, 20.0f, 20.0f, 30.0f, 30.0f}),
                          half, &error))
        << error;
    EXPECT_NEAR(half.Sample(45.0f, 350.0f), half.Sample(45.0f, 10.0f), 1e-5f);
    EXPECT_NEAR(half.Sample(45.0f, 190.0f), half.Sample(45.0f, 170.0f), 1e-5f);
}

TEST(IesProfile, WrapsFullHorizontalRangeAndHandlesTypeAElevation)
{
    IesProfile full;
    std::string error;
    ASSERT_TRUE(ParseText(MakeIes("[IESNA:LM-63-2002]", 1, {0.0f, 90.0f}, {0.0f, 180.0f, 360.0f},
                                  {10.0f, 10.0f, 20.0f, 20.0f, 30.0f, 30.0f}),
                          full, &error))
        << error;
    EXPECT_NEAR(full.Sample(45.0f, 350.0f), full.Sample(45.0f, -10.0f), 1e-5f);
    EXPECT_NEAR(full.Sample(45.0f, 370.0f), full.Sample(45.0f, 10.0f), 1e-5f);
    EXPECT_NEAR(full.Sample(45.0f, 10.0f), (10.0f + 10.0f * 10.0f / 180.0f) / 30.0f, 1e-5f);
    EXPECT_NEAR(full.Sample(45.0f, 350.0f), (20.0f + 170.0f / 180.0f * 10.0f) / 30.0f, 1e-5f);

    IesProfile typeA;
    ASSERT_TRUE(ParseText(MakeIes("[IESNA:LM-63-2002]", 3, {-90.0f, 0.0f, 90.0f}, {0.0f, 90.0f},
                                  {0.0f, 0.5f, 1.0f, 0.0f, 0.5f, 1.0f}),
                          typeA, &error))
        << error;
    EXPECT_EQ(typeA.PhotometricType(), IesPhotometricType::TypeA);
    // A horizontal beam (+Z) is native elevation +90 for types A and B.
    EXPECT_NEAR(typeA.SampleDirection(0.0f, 0.0f, 1.0f), 1.0f, 1e-6f);
    EXPECT_NEAR(typeA.SampleDirection(0.0f, 0.0f, -1.0f), 0.0f, 1e-6f);
}

TEST(IesProfile, EffectiveSolidAngleAndLumenConversionFollowDistribution)
{
    IesProfile uniform;
    IesProfile shaped;
    std::string error;
    ASSERT_TRUE(ParseText(MakeUniformIes(), uniform, &error)) << error;
    ASSERT_TRUE(ParseText(MakeAnisotropicIes(), shaped, &error)) << error;

    EXPECT_NEAR(uniform.EffectiveSolidAngleSr(), kFourPi, 0.01f);
    EXPECT_GT(shaped.EffectiveSolidAngleSr(), 0.0f);
    EXPECT_LT(shaped.EffectiveSolidAngleSr(), kFourPi - 1.0f);

    Light lumenLight;
    lumenLight.Intensity = 1000.0f;
    lumenLight.IntensityUnit = LightUnit::Lumen;
    lumenLight.Type = LightType::Point;
    lumenLight.Color[0] = lumenLight.Color[1] = lumenLight.Color[2] = 1.0f;
    lumenLight.UseColorTemperature = false;
    float color[3] = {};
    float isotropicIntensity = 0.0f;
    float uniformIntensity = 0.0f;
    float shapedIntensity = 0.0f;
    ResolveLightColorIntensity(lumenLight, color, isotropicIntensity);
    ResolveLightColorIntensity(lumenLight, color, uniformIntensity, &uniform);
    ResolveLightColorIntensity(lumenLight, color, shapedIntensity, &shaped);
    EXPECT_NEAR(uniformIntensity, isotropicIntensity, 1e-4f);
    EXPECT_GT(shapedIntensity, isotropicIntensity);

    lumenLight.Intensity = 203.0f;
    lumenLight.IntensityUnit = LightUnit::Candela;
    float candelaIntensity = 0.0f;
    ResolveLightColorIntensity(lumenLight, color, candelaIntensity, &shaped);
    EXPECT_NEAR(candelaIntensity, 1.0f, 1e-5f);
}

TEST(IesProfile, LibraryRegistersReservedIdsAndRejectsDuplicates)
{
    IesProfile profile;
    std::string error;
    ASSERT_TRUE(ParseText(MakeUniformIes(), profile, &error)) << error;
    LightProfileLibrary library;
    EXPECT_TRUE(library.Register(32768, profile, &error));
    EXPECT_FALSE(library.Register(32768, profile, &error));
    EXPECT_NE(error.find("already registered"), std::string::npos);
    EXPECT_FALSE(library.Register(1024, profile, &error));
    EXPECT_NE(error.find("reserved range"), std::string::npos);
    EXPECT_NE(library.Find(32768), nullptr);
    EXPECT_EQ(library.Find(33000), nullptr);
}

TEST(IesProfile, UploadNodeAssignsDeduplicatedSlotsAndPacksCanonicalGrid)
{
    IesProfile uniform;
    IesProfile shaped;
    std::string error;
    ASSERT_TRUE(ParseText(MakeUniformIes(), uniform, &error)) << error;
    ASSERT_TRUE(ParseText(MakeAnisotropicIes(), shaped, &error)) << error;
    LightProfileLibrary library;
    ASSERT_TRUE(library.Register(32768, uniform, &error)) << error;
    ASSERT_TRUE(library.Register(33000, shaped, &error)) << error;

    std::vector<LightUploadNode::GPULightPacked> packed(6);
    packed[0].type = 1u;
    packed[0].lightFunctionId = 32768;
    packed[1].type = 2u;
    packed[1].lightFunctionId = 33000;
    packed[2].type = 1u;
    packed[2].lightFunctionId = 32768;
    packed[3].type = 1u;
    packed[3].lightFunctionId = 12345;
    packed[4].type = 4u;
    packed[4].lightFunctionId = 32768;
    packed[5].type = 2u;
    packed[5].lightFunctionId = 33000;

    const uint32_t count =
        LightUploadNode::AssignLightProfileSlots(std::span<LightUploadNode::GPULightPacked>(packed), library);
    ASSERT_EQ(count, 2u);
    EXPECT_EQ(packed[0].iesProfileSlot, 0);
    EXPECT_EQ(packed[1].iesProfileSlot, 1);
    EXPECT_EQ(packed[2].iesProfileSlot, 0);
    EXPECT_EQ(packed[3].iesProfileSlot, -1);
    EXPECT_EQ(packed[4].iesProfileSlot, -1);
    EXPECT_EQ(packed[5].iesProfileSlot, 1);

    std::vector<float> floats;
    ASSERT_EQ(LightUploadNode::PackLightProfileTable(std::span<const LightUploadNode::GPULightPacked>(packed),
                                                     library, floats),
              2u);
    ASSERT_EQ(floats.size(), size_t(kIesProfileHeaderFloats) + 2u * kIesProfileSampleCount);
    uint32_t header[4] = {};
    std::memcpy(header, floats.data(), sizeof(header));
    EXPECT_EQ(header[0], 2u);
    EXPECT_EQ(header[1], kIesProfileVerticalSamples);
    EXPECT_EQ(header[2], kIesProfileHorizontalSamples);
    EXPECT_EQ(header[3], 0u);

    const float* uniformGrid = floats.data() + kIesProfileHeaderFloats;
    EXPECT_NEAR(uniformGrid[0], 1.0f, 1e-6f);
    EXPECT_NEAR(uniformGrid[kIesProfileSampleCount - 1u], 1.0f, 1e-6f);

    const float* shapedGrid = uniformGrid + kIesProfileSampleCount;
    EXPECT_NEAR(shapedGrid[0], 1.0f, 1e-6f);
    const uint32_t midRow = 32u;
    const float midGamma = 180.0f * float(midRow) / float(kIesProfileVerticalSamples - 1u);
    EXPECT_NEAR(shapedGrid[midRow * kIesProfileHorizontalSamples], shaped.Sample(midGamma, 0.0f), 1e-5f);
    EXPECT_NEAR(shapedGrid[midRow * kIesProfileHorizontalSamples], 0.0984127f, 1e-4f);
    EXPECT_NEAR(shapedGrid[(kIesProfileVerticalSamples - 1u) * kIesProfileHorizontalSamples], 0.0f, 1e-6f);
    const float midGammaRadians = midGamma * 3.14159265359f / 180.0f;
    const float beta = 2.0f * 3.14159265359f * 17.0f / float(kIesProfileHorizontalSamples);
    EXPECT_NEAR(shapedGrid[midRow * kIesProfileHorizontalSamples + 17u],
                shaped.SampleDirection(std::sin(midGammaRadians) * std::cos(beta),
                                       std::sin(midGammaRadians) * std::sin(beta),
                                       std::cos(midGammaRadians)),
                1e-5f);
}

TEST(IesProfile, UploadNodeCapsProfilesPerViewAtSixteen)
{
    LightProfileLibrary library;
    std::string error;
    for (uint16_t i = 0; i < 17; ++i)
    {
        IesProfile profile;
        ASSERT_TRUE(ParseText(MakeUniformIes(), profile, &error)) << error;
        ASSERT_TRUE(library.Register(static_cast<uint16_t>(32768u + i), std::move(profile), &error)) << error;
    }
    std::vector<LightUploadNode::GPULightPacked> packed(17);
    for (uint16_t i = 0; i < 17; ++i)
    {
        packed[i].type = 1u;
        packed[i].lightFunctionId = 32768 + i;
    }
    const uint32_t count =
        LightUploadNode::AssignLightProfileSlots(std::span<LightUploadNode::GPULightPacked>(packed), library);
    EXPECT_EQ(count, kIesProfileMaxPerView);
    EXPECT_EQ(packed[15].iesProfileSlot, 15);
    EXPECT_EQ(packed[16].iesProfileSlot, -1);
}
