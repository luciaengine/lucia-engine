#include "Editor/BuildExporters/MobileBuildExporter.h"
#include "Editor/Registries/BuildExporterRegistry.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <variant>
#include <vector>

TEST(MobileBuildExporterTests, RegistersBothExportersAndProjectSettings)
{
    using namespace GameEngine::Editor;
    RegisterMobileBuildExporters();
    for (const std::string platform : {"Android", "iOS"})
    {
        BuildExporterDescriptor exporter;
        ASSERT_TRUE(BuildExporterRegistry::Get().TryFindForPlatform(platform, exporter));
        EXPECT_EQ(exporter.ExporterId, "mobile." + platform);
        SettingsCategoryDescriptor category;
        ASSERT_TRUE(EditorSettingsRegistry::Get().TryGet("build." + platform + ".mobile", category));
        EXPECT_EQ(category.ParentCategoryId, "build." + platform);
        EXPECT_EQ(category.Group, SettingsCategoryGroup::ProjectSettings);
        EXPECT_EQ(category.TreeRowClass, "mobile-build-row");
        std::vector<std::string> labels;
        for (const auto& field : category.Fields)
            labels.push_back(field.Label);
        if (platform == "Android")
        {
            EXPECT_EQ(labels, (std::vector<std::string>{
                "Engine checkout", "Application identifier", "Build number", "Screen orientation",
                "Package format", "Android SDK", "Android NDK", "Release keystore", "Keystore alias"}));
        }
        else
        {
            EXPECT_EQ(labels, (std::vector<std::string>{
                "Engine checkout", "Application identifier", "Build number", "Screen orientation",
                "Package format", "Signing team", "Device UDID"}));
        }
        const auto* orientation = std::get_if<SettingsFieldDescriptor::DropdownField>(&category.Fields[3].Control);
        ASSERT_NE(orientation, nullptr);
        EXPECT_EQ(orientation->Options, (std::vector<std::string>{"Landscape", "Portrait", "Auto"}));
        const auto* format = std::get_if<SettingsFieldDescriptor::DropdownField>(&category.Fields[4].Control);
        ASSERT_NE(format, nullptr);
        EXPECT_EQ(format->Options, platform == "Android"
            ? (std::vector<std::string>{"apk", "aab"})
            : (std::vector<std::string>{"app", "ipa"}));
    }
}
