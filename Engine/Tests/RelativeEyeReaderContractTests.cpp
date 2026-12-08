// The passes that measure from the eye read the eye relative to the render origin (ge_cameraPosRel), never the
// 32-bit full-world eye, which steps by 31.25 mm at 300 km. The tests read the repository source
// (GE_RENDERER_REPO_ROOT): a shader-only edit does not restage a copy.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{

std::string ReadRepositoryFile(const char* repoRelative)
{
#ifndef GE_RENDERER_REPO_ROOT
    (void)repoRelative;
    return {};
#else
    std::ifstream stream(std::filesystem::path(GE_RENDERER_REPO_ROOT) / repoRelative, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
#endif
}

// The source does not read the full-world eye of the view parameters, and reads `relativeEye`.
void ExpectReadsOnlyTheRelativeEye(const char* repoRelative, const char* relativeEye)
{
    const std::string source = ReadRepositoryFile(repoRelative);
    ASSERT_FALSE(source.empty()) << "cannot read " << repoRelative;
    EXPECT_EQ(source.find("ge_cameraPosWS"), std::string::npos) << repoRelative << " reads ge_cameraPosWS";
    EXPECT_NE(source.find(relativeEye), std::string::npos) << repoRelative << " does not read " << relativeEye;
}

} // namespace

TEST(RelativeEyeReaderContract, TheVolumetricCloudsMarchFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/VolumetricClouds/Shaders/volumetric_clouds_march.frag",
                                  "ViewParams.ge_cameraPosRel");
}

TEST(RelativeEyeReaderContract, TheCloudLayerMarchesFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/atmospheric_cloud_layer.frag",
                                  "ViewParams.ge_cameraPosRel");
}

TEST(RelativeEyeReaderContract, ARainStreakMeasuresFromTheRelativeEye)
{
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/rain_streaks.vert", "ViewParams.ge_cameraPosRel");
    ExpectReadsOnlyTheRelativeEye("Engine/Modules/Rendering/Shaders/rain_streaks.frag", "ViewParams.ge_cameraPosRel");
}
