#include "Editor/Settings/Render/RenderProjectSettings.h"

#include "../TestTempDir.h"
#include "Core/Engine.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/SettingsStore.h"
#include "Engine/Rendering/NextGenRenderProjectSettings.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

namespace
{
using namespace GameEngine;

struct ScopedNextGenOptionsGuard
{
    Rendering::Passes::VrsMode Vrs = Rendering::Passes::GetVrsMode();
    float Radius = Rendering::Passes::GetVrsFoveationRadius();
    Rendering::Passes::TransparencyMode Oit = Rendering::Passes::GetTransparencyMode();
    Rendering::Passes::DirectLightingMode Direct = Rendering::Passes::GetDirectLightingMode();
    Rendering::Passes::GiMode Gi = Rendering::Passes::GetGiMode();
    Rendering::Passes::SpecularGiMode Specular = Rendering::Passes::GetSpecularGiMode();
    Rendering::Passes::DenoiserMode Denoiser = Rendering::Passes::GetDenoiserMode();
    Rendering::Passes::DenoisedUpscaleMode Upscale = Rendering::Passes::GetDenoisedUpscaleMode();
    Rendering::Passes::FrameGenerationMode FrameGen = Rendering::Passes::GetFrameGenerationMode();
    Rendering::Passes::ClusterLodMode Clod = Rendering::Passes::GetClusterLodMode();
    Rendering::Passes::VolumetricFroxelLightingMode Froxel = Rendering::Passes::GetVolumetricFroxelLightingMode();
    Rendering::Passes::NextGenDebugView Debug = Rendering::Passes::GetNextGenDebugView();
    float DebugSplit = Rendering::Passes::GetNextGenDebugSplitPosition();

    ~ScopedNextGenOptionsGuard()
    {
        Rendering::Passes::SetVrsMode(Vrs);
        Rendering::Passes::SetVrsFoveationRadius(Radius);
        Rendering::Passes::SetTransparencyMode(Oit);
        Rendering::Passes::SetDirectLightingMode(Direct);
        Rendering::Passes::SetGiMode(Gi);
        Rendering::Passes::SetSpecularGiMode(Specular);
        Rendering::Passes::SetDenoiserMode(Denoiser);
        Rendering::Passes::SetDenoisedUpscaleMode(Upscale);
        Rendering::Passes::SetFrameGenerationMode(FrameGen);
        Rendering::Passes::SetClusterLodMode(Clod);
        Rendering::Passes::SetVolumetricFroxelLightingMode(Froxel);
        Rendering::Passes::SetNextGenDebugView(Debug);
        Rendering::Passes::SetNextGenDebugSplitPosition(DebugSplit);
    }
};

} // namespace

TEST(NextGenRenderSettingsTests, ProjectSettingsJsonRoundTripAndProcessApplication)
{
    ScopedNextGenOptionsGuard guard{};
    const GameEngine::TestUtils::ScopedTempDir tempDir(
        GameEngine::TestUtils::MakeUniqueTempDirectory("nextgen_settings_roundtrip"));

    Rendering::NextGenRenderProjectSettings written{};
    written.DirectLighting = Rendering::Passes::DirectLightingMode::RestirDI;
    written.GlobalIllumination = Rendering::Passes::GiMode::WorldRadianceCache;
    written.SpecularGi = Rendering::Passes::SpecularGiMode::RestirSpecularGI;
    written.Denoiser = Rendering::Passes::DenoiserMode::SpatiotemporalSVGF;
    written.ClusterLod = Rendering::Passes::ClusterLodMode::MeshShader;
    written.Transparency = Rendering::Passes::TransparencyMode::AdaptiveVoxelOit;
    written.VolumetricFroxel = Rendering::Passes::VolumetricFroxelLightingMode::Unified;
    written.Vrs = Rendering::Passes::VrsMode::Foveated;
    written.VrsFoveationRadius = 0.65f;
    written.DenoisedUpscale = Rendering::Passes::DenoisedUpscaleMode::Auto;
    written.FrameGeneration = Rendering::Passes::FrameGenerationMode::MetalFX;
    written.DebugView = Rendering::Passes::NextGenDebugView::GiCacheCells;
    written.DebugSplitPosition = 0.35f;

    ASSERT_TRUE(Editor::SaveProjectNextGenRenderSettings(tempDir.Path(), written));
    const Rendering::NextGenRenderProjectSettings loaded =
        Editor::LoadProjectNextGenRenderSettings(tempDir.Path());
    EXPECT_EQ(loaded, written);

    loaded.ApplyToProcessOptions();
    EXPECT_EQ(Rendering::Passes::GetDirectLightingMode(), Rendering::Passes::DirectLightingMode::RestirDI);
    EXPECT_EQ(Rendering::Passes::GetGiMode(), Rendering::Passes::GiMode::WorldRadianceCache);
    EXPECT_EQ(Rendering::Passes::GetSpecularGiMode(), Rendering::Passes::SpecularGiMode::RestirSpecularGI);
    EXPECT_EQ(Rendering::Passes::GetDenoiserMode(), Rendering::Passes::DenoiserMode::SpatiotemporalSVGF);
    EXPECT_EQ(Rendering::Passes::GetClusterLodMode(), Rendering::Passes::ClusterLodMode::MeshShader);
    EXPECT_EQ(Rendering::Passes::GetTransparencyMode(), Rendering::Passes::TransparencyMode::AdaptiveVoxelOit);
    EXPECT_EQ(Rendering::Passes::GetVolumetricFroxelLightingMode(),
              Rendering::Passes::VolumetricFroxelLightingMode::Unified);
    EXPECT_EQ(Rendering::Passes::GetVrsMode(), Rendering::Passes::VrsMode::Foveated);
    EXPECT_NEAR(Rendering::Passes::GetVrsFoveationRadius(), 0.65f, 1e-4f);
    EXPECT_EQ(Rendering::Passes::GetDenoisedUpscaleMode(), Rendering::Passes::DenoisedUpscaleMode::Auto);
    EXPECT_EQ(Rendering::Passes::GetFrameGenerationMode(), Rendering::Passes::FrameGenerationMode::MetalFX);
    EXPECT_EQ(Rendering::Passes::GetNextGenDebugView(), Rendering::Passes::NextGenDebugView::GiCacheCells);
    EXPECT_NEAR(Rendering::Passes::GetNextGenDebugSplitPosition(), 0.35f, 1e-4f);
}

TEST(NextGenRenderSettingsTests, RegisterCategoryExposesRowsAndSavesEditsThroughCallback)
{
    ScopedNextGenOptionsGuard guard{};
    const GameEngine::TestUtils::ScopedTempDir tempDir(
        GameEngine::TestUtils::MakeUniqueTempDirectory("nextgen_settings_page"));
    const std::filesystem::path prevWorkspace = EngineCore::GetInstance().GetWorkspaceRoot();
    EngineCore::GetInstance().SetWorkspaceRoot(tempDir.Path());

    int applyCalls = 0;
    Editor::RegisterNextGenRenderSettingsCategory([&applyCalls]() { ++applyCalls; });

    Editor::SettingsCategoryDescriptor page;
    ASSERT_TRUE(Editor::EditorSettingsRegistry::Get().TryGet("nextGenRendering", page));
    EXPECT_EQ(page.Title, "Rendering Options");
    EXPECT_EQ(page.TreeRowClass, "rendering-options-row");
    EXPECT_EQ(page.Group, Editor::SettingsCategoryGroup::ProjectSettings);
    EXPECT_GE(page.Fields.size(), 12u);

    auto findField = [&page](const char* label) -> const Editor::SettingsFieldDescriptor*
    {
        for (const auto& f : page.Fields)
        {
            if (f.Label == label)
                return &f;
        }
        return nullptr;
    };

    const auto* dlField = findField("Direct Lighting");
    const auto* dbgField = findField("Viewport Debug Overlay");
    ASSERT_NE(dlField, nullptr);
    ASSERT_NE(dbgField, nullptr);

    const auto* dlDropdown = std::get_if<Editor::SettingsFieldDescriptor::DropdownField>(&dlField->Control);
    const auto* dbgDropdown = std::get_if<Editor::SettingsFieldDescriptor::DropdownField>(&dbgField->Control);
    ASSERT_NE(dlDropdown, nullptr);
    ASSERT_NE(dbgDropdown, nullptr);

    EXPECT_EQ(dlDropdown->Get(), "clustered");
    dlDropdown->Set("restir");
    EXPECT_EQ(dlDropdown->Get(), "restir");
    EXPECT_GE(applyCalls, 1);

    dbgDropdown->Set("vrs");
    EXPECT_EQ(dbgDropdown->Get(), "vrs");
    EXPECT_EQ(Rendering::Passes::GetNextGenDebugView(), Rendering::Passes::NextGenDebugView::VrsRate);

    const auto* splitField = findField("Debug Overlay Split");
    ASSERT_NE(splitField, nullptr);
    const auto* splitSlider = std::get_if<Editor::SettingsFieldDescriptor::SliderField>(&splitField->Control);
    ASSERT_NE(splitSlider, nullptr);
    splitSlider->Set(0.45f);
    EXPECT_NEAR(splitSlider->Get(), 0.45f, 1e-4f);
    EXPECT_NEAR(Rendering::Passes::GetNextGenDebugSplitPosition(), 0.45f, 1e-4f);

    Editor::RegisterNextGenRenderSettingsCategory({});
    EngineCore::GetInstance().SetWorkspaceRoot(prevWorkspace);
}
