// Post-process effect registry icons: every registered effect declares a distinct editor icon
// path that exists in Apps/Editor/Assets and rasterizes cleanly through ThorVG. Missing files
// or reused icons silently fall back or collide in the Add Effect picker and Inspector header.

#include "Assets/SvgRasterizer.h"
#include "Engine/Rendering/PostProcessEffectRegistry.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>

namespace
{
constexpr std::string_view kEditorMount = "editor:";
constexpr uint32_t kTestRasterSize = 32u;

std::string ReadTextFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return {};
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

bool HasVisiblePixel(const GameEngine::SvgRasterizedImage& image)
{
    const size_t pixelCount = static_cast<size_t>(image.Width) * static_cast<size_t>(image.Height);
    for (size_t pixel = 0; pixel < pixelCount; ++pixel)
    {
        if (image.Data[pixel * 4u + 3u] > 0u)
            return true;
    }
    return false;
}
} // namespace

TEST(PostProcessEffectIconsTests, EveryRegisteredEffectHasADistinctRasterizableIcon)
{
    size_t count = 0;
    std::map<std::string, std::string> iconOwners;

    GameEngine::Rendering::PostProcessEffectRegistry::ForEach(
        [&](const GameEngine::Rendering::PostProcessEffectDescriptor& descriptor)
        {
            ++count;
            ASSERT_FALSE(descriptor.IconPath.empty())
                << descriptor.ComponentName << " declares no IconPath";

            const std::string_view relativePath = descriptor.IconPath.starts_with(kEditorMount)
                ? descriptor.IconPath.substr(kEditorMount.size())
                : descriptor.IconPath;

            const auto [ownerIt, inserted] =
                iconOwners.emplace(std::string(relativePath), std::string(descriptor.ComponentName));
            EXPECT_TRUE(inserted)
                << descriptor.ComponentName << " shares icon '" << relativePath << "' with " << ownerIt->second;

            const std::filesystem::path artwork =
                std::filesystem::path(GE_EDITOR_SOURCE_DIR) / "Assets" / relativePath;
            ASSERT_TRUE(std::filesystem::exists(artwork))
                << descriptor.ComponentName << " names '" << descriptor.IconPath << "', which does not exist at "
                << artwork.string();

            const std::string svgUtf8 = ReadTextFile(artwork);
            ASSERT_FALSE(svgUtf8.empty())
                << descriptor.ComponentName << " icon is empty: " << artwork.string();

            GameEngine::SvgRasterizedImage image{};
            ASSERT_TRUE(GameEngine::RasterizeSvgToRgbaAtDimensions(
                svgUtf8, kTestRasterSize, kTestRasterSize, image))
                << descriptor.ComponentName << " icon failed to rasterize: " << artwork.string();
            EXPECT_EQ(image.Width, kTestRasterSize);
            EXPECT_EQ(image.Height, kTestRasterSize);
            ASSERT_NE(image.Data, nullptr);
            EXPECT_TRUE(HasVisiblePixel(image))
                << descriptor.ComponentName << " icon rasterized blank: " << artwork.string();
        });

    EXPECT_GT(count, 0u);
}
