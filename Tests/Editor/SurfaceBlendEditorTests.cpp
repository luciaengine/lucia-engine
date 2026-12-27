#include <gtest/gtest.h>

#include "Components/Rendering/PostProcessEffects/SurfaceBlendEffect.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/Render/RenderProjectSettings.h"
#include "Editor/Settings/Render/SurfaceBlendSettingsPage.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/SurfaceBlendInspector.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/EnumField.h"
#include "UI/Controls/Label.h"
#include "UI/UIElement.h"
#include "UI/UIEvents.h"
#include "UIElementSearch.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <variant>

using namespace GameEngine;
using EditorTesting::FindFirst;
using EditorTesting::FindLabel;

namespace
{

void ClickButton(Button& button)
{
    UIEvent e{};
    e.Id = kEventButtonClick;
    e.Target = &button;
    e.CurrentTarget = &button;
    button.DispatchEvent(e);
}

Button* FindButtonByText(UIElement& root, std::string_view text)
{
    if (auto* b = dynamic_cast<Button*>(&root))
    {
        if (b->GetText() == text || FindLabel(*b, text) != nullptr)
            return b;
    }
    for (const auto& child : root.GetChildren())
    {
        if (auto* found = FindButtonByText(*child, text))
            return found;
    }
    return nullptr;
}

} // namespace

TEST(SurfaceBlendEditorTests, SurfaceBlendInspectorRegistersAndSupportsUndoRedo)
{
    ECS::World world;
    Editor::UndoRedoService undo;
    Editor::EditorChangeNotifications notifications;
    UIElement root;

    Components::SurfaceBlend initial{};
    initial.Enabled = true;
    initial.Preset = Components::SurfaceBlendPreset::Medium;
    initial.CustomRadius = 0.0f;
    initial.BlendGroupMask = 0x01u;
    const ECS::EntityHandle entity = world.Create(initial).GetHandle();

    RegisterSurfaceBlendInspector();
    InspectorFn* inspector = InspectorRegistry::Get().TryGetComponentInspector<Components::SurfaceBlend>();
    ASSERT_NE(inspector, nullptr);

    InspectorContext ctx{};
    ctx.Parent = &root;
    ctx.World = &world;
    ctx.Entity = entity;
    ctx.Undo = &undo;
    ctx.ChangeNotifications = &notifications;
    (*inspector)(ctx);

    EXPECT_NE(FindLabel(root, "Enabled"), nullptr);
    EXPECT_NE(FindLabel(root, "Blend Size"), nullptr);
    EXPECT_NE(FindLabel(root, "Custom Radius (m)"), nullptr);
    EXPECT_NE(FindLabel(root, "Blend Group Mask"), nullptr);
    EXPECT_NE(FindLabel(root, "Exclude Group Mask"), nullptr);
    EXPECT_NE(FindLabel(root, "Exclude Auto-Blend"), nullptr);

    Button* optOutBtn = FindButtonByText(root, "Opt Out (None)");
    ASSERT_NE(optOutBtn, nullptr);
    ClickButton(*optOutBtn);

    const auto* afterOptOut = world.GetComponent<Components::SurfaceBlend>(entity);
    ASSERT_NE(afterOptOut, nullptr);
    EXPECT_EQ(afterOptOut->Preset, Components::SurfaceBlendPreset::None);
    EXPECT_FALSE(afterOptOut->Enabled);
    EXPECT_TRUE(afterOptOut->ExcludeFromAutoBlend);
    ASSERT_TRUE(undo.CanUndo());

    undo.Undo();
    const auto* restored = world.GetComponent<Components::SurfaceBlend>(entity);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->Preset, Components::SurfaceBlendPreset::Medium);
    EXPECT_TRUE(restored->Enabled);
    EXPECT_FALSE(restored->ExcludeFromAutoBlend);

    undo.Redo();
    const auto* redone = world.GetComponent<Components::SurfaceBlend>(entity);
    ASSERT_NE(redone, nullptr);
    EXPECT_EQ(redone->Preset, Components::SurfaceBlendPreset::None);
    EXPECT_FALSE(redone->Enabled);
}

TEST(SurfaceBlendEditorTests, SurfaceBlendEffectInspectorRegistersAndBuildsControls)
{
    ECS::World world;
    Editor::UndoRedoService undo;
    Editor::EditorChangeNotifications notifications;
    UIElement root;

    Components::SurfaceBlendEffect effect{};
    effect.DebugMode = 3; // SplitCompare -> shows Split Position slider
    const ECS::EntityHandle entity = world.Create(effect).GetHandle();

    RegisterSurfaceBlendEffectInspector();
    InspectorFn* inspector = InspectorRegistry::Get().TryGetComponentInspector<Components::SurfaceBlendEffect>();
    ASSERT_NE(inspector, nullptr);

    InspectorContext ctx{};
    ctx.Parent = &root;
    ctx.World = &world;
    ctx.Entity = entity;
    ctx.Undo = &undo;
    ctx.ChangeNotifications = &notifications;
    (*inspector)(ctx);

    EXPECT_NE(FindLabel(root, "Blend Strength"), nullptr);
    EXPECT_NE(FindLabel(root, "Auto-Blend on Terrain"), nullptr);
    EXPECT_NE(FindLabel(root, "Quality Preset"), nullptr);
    EXPECT_NE(FindLabel(root, "Debug View"), nullptr);
    EXPECT_NE(FindLabel(root, "Split Position"), nullptr);
    EXPECT_NE(FindLabel(root, "Small Radius (m)"), nullptr);
    EXPECT_NE(FindLabel(root, "XL Radius (m)"), nullptr);
    EXPECT_NE(FindLabel(root, "Noise Amplitude"), nullptr);
    EXPECT_NE(FindLabel(root, "Dithered Blend"), nullptr);
}

TEST(SurfaceBlendEditorTests, SurfaceBlendBridgeInspectorRegistersAndSupportsUndoRedo)
{
    ECS::World world;
    Editor::UndoRedoService undo;
    Editor::EditorChangeNotifications notifications;
    UIElement root;

    Components::SurfaceBlendBridge initial{};
    initial.Profile = Components::SurfaceBlendBridgeProfile::RootCollar;
    initial.Width = 1.35f;
    initial.RiseHeight = 0.65f;
    const ECS::EntityHandle entity = world.Create(initial).GetHandle();

    RegisterSurfaceBlendBridgeInspector();
    InspectorFn* inspector = InspectorRegistry::Get().TryGetComponentInspector<Components::SurfaceBlendBridge>();
    ASSERT_NE(inspector, nullptr);

    InspectorContext ctx{};
    ctx.Parent = &root;
    ctx.World = &world;
    ctx.Entity = entity;
    ctx.Undo = &undo;
    ctx.ChangeNotifications = &notifications;
    (*inspector)(ctx);

    EXPECT_NE(FindLabel(root, "Enabled"), nullptr);
    EXPECT_NE(FindLabel(root, "Profile"), nullptr);
    EXPECT_NE(FindLabel(root, "Width (m)"), nullptr);
    EXPECT_NE(FindLabel(root, "Rise Height (m)"), nullptr);
    EXPECT_NE(FindLabel(root, "Fillet Curve"), nullptr);
    EXPECT_NE(FindLabel(root, "Radial Segments"), nullptr);
    EXPECT_NE(FindLabel(root, "Profile Rings"), nullptr);
    EXPECT_NE(FindLabel(root, "Noise Amplitude"), nullptr);
    EXPECT_NE(FindLabel(root, "Clump Lobes"), nullptr);

    Button* resetBtn = FindButtonByText(root, "Reset");
    ASSERT_NE(resetBtn, nullptr);
    ClickButton(*resetBtn);

    const auto* afterReset = world.GetComponent<Components::SurfaceBlendBridge>(entity);
    ASSERT_NE(afterReset, nullptr);
    EXPECT_EQ(afterReset->Profile, Components::SurfaceBlendBridgeProfile::ConcaveFillet);
    EXPECT_FLOAT_EQ(afterReset->Width, 0.70f);
    ASSERT_TRUE(undo.CanUndo());

    undo.Undo();
    const auto* restored = world.GetComponent<Components::SurfaceBlendBridge>(entity);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->Profile, Components::SurfaceBlendBridgeProfile::RootCollar);
    EXPECT_FLOAT_EQ(restored->Width, 1.35f);
}

TEST(SurfaceBlendEditorTests, SurfaceBlendSettingsPageRegistersExpectedProjectFields)
{
    Editor::RegisterSurfaceBlendSettingsCategory({});
    Editor::SettingsCategoryDescriptor page{};
    ASSERT_TRUE(Editor::EditorSettingsRegistry::Get().TryGet("surfaceBlending", page));
    EXPECT_EQ(page.Title, "Surface Blending");
    EXPECT_EQ(page.Group, Editor::SettingsCategoryGroup::ProjectSettings);

    auto hasField = [&](std::string_view label) {
        return std::any_of(page.Fields.begin(), page.Fields.end(),
                           [&](const Editor::SettingsFieldDescriptor& f) { return f.Label == label; });
    };

    EXPECT_TRUE(hasField("Enable Surface Blending"));
    EXPECT_TRUE(hasField("Auto-Blend Placed Assets on Terrain"));
    EXPECT_TRUE(hasField("Auto-Blend Terrain Surfaces"));
    EXPECT_TRUE(hasField("Auto-Blend Trees & Foliage"));
    EXPECT_TRUE(hasField("Auto-Blend Rocks & Static Props"));
    EXPECT_TRUE(hasField("Exclude Characters & Dynamic Actors"));
    EXPECT_TRUE(hasField("Blend All Meshes By Default"));
    EXPECT_TRUE(hasField("Quality Preset"));
    EXPECT_TRUE(hasField("Dithered Blending"));
}

TEST(SurfaceBlendEditorTests, DropdownsIgnoreMalformedAndUnlistedSelections)
{
    const auto changes = std::make_shared<int>(0);
    Editor::RegisterSurfaceBlendSettingsCategory([changes]() { ++*changes; });
    Editor::SettingsCategoryDescriptor page{};
    ASSERT_TRUE(Editor::EditorSettingsRegistry::Get().TryGet("surfaceBlending", page));

    int dropdowns = 0;
    for (const auto& field : page.Fields)
    {
        const auto* dropdown = std::get_if<Editor::SettingsFieldDescriptor::DropdownField>(&field.Control);
        if (!dropdown)
            continue;
        ++dropdowns;
        ASSERT_TRUE(dropdown->Set);
        for (const char* invalid : {"1junk", "-1", "99", "4294967296", ""})
        {
            dropdown->Set(invalid);
            ASSERT_EQ(*changes, 0) << field.Label << " accepted " << invalid;
        }
        const auto options = dropdown->OptionsProvider();
        dropdown->Set(std::to_string(options.size()));
        ASSERT_EQ(*changes, 0) << field.Label;
        for (const auto& option : options)
        {
            dropdown->Set(option.Value);
            EXPECT_EQ(*changes, 1) << field.Label << " rejected " << option.Value;
            *changes = 0;
        }
    }
    EXPECT_EQ(dropdowns, 3);
}

TEST(SurfaceBlendEditorTests, SurfaceBlendPanelCssRespectsSingleSelectorAndMinFontSizeRules)
{
    const std::filesystem::path cssPath =
        std::filesystem::path(GE_SOURCE_DIR) / "Apps/Editor/Assets/UI/controls/SurfaceBlend/SurfaceBlendPanel.css";
    std::ifstream in(cssPath);
    ASSERT_TRUE(in.is_open()) << "Could not open " << cssPath.string();
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string css = buffer.str();

    // Strip /* ... */ comments before validating selectors and font-size rules.
    std::string cleaned;
    cleaned.reserve(css.size());
    for (size_t i = 0; i < css.size(); ++i)
    {
        if (i + 1 < css.size() && css[i] == '/' && css[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < css.size() && !(css[i] == '*' && css[i + 1] == '/'))
                ++i;
            ++i;
            continue;
        }
        cleaned.push_back(css[i]);
    }

    size_t pos = 0;
    int ruleCount = 0;
    while (pos < cleaned.size())
    {
        const size_t openBrace = cleaned.find('{', pos);
        if (openBrace == std::string::npos)
            break;
        const size_t closeBrace = cleaned.find('}', openBrace);
        ASSERT_NE(closeBrace, std::string::npos);

        std::string selector = cleaned.substr(pos, openBrace - pos);
        auto trim = [](std::string& s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
                s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
                s.pop_back();
        };
        trim(selector);
        ++ruleCount;

        // Single selector per rule: no comma-separated lists and no ancestor/descendant combinators.
        EXPECT_EQ(selector.find(','), std::string::npos) << "Comma selector in: " << selector;
        EXPECT_EQ(selector.find(' '), std::string::npos) << "Descendant selector in: " << selector;
        EXPECT_EQ(selector.find('>'), std::string::npos) << "Child combinator in: " << selector;

        const std::string body = cleaned.substr(openBrace + 1, closeBrace - openBrace - 1);
        const size_t fsPos = body.find("font-size");
        if (fsPos != std::string::npos)
        {
            const size_t colon = body.find(':', fsPos);
            const size_t px = body.find("px", colon);
            if (colon != std::string::npos && px != std::string::npos)
            {
                std::string numStr = body.substr(colon + 1, px - colon - 1);
                trim(numStr);
                const float pxVal = std::stof(numStr);
                EXPECT_GE(pxVal, 12.0f) << "Font size < 12px in rule: " << selector;
            }
        }
        pos = closeBrace + 1;
    }
    EXPECT_GT(ruleCount, 5);
}

TEST(SurfaceBlendEditorTests, SceneViewSurfaceBlendToolPersistsToProjectSettingsWithoutDebugMode)
{
    const std::filesystem::path tmpWorkspace =
        std::filesystem::temp_directory_path() / "lucia_sb_tool_persist_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpWorkspace, ec);
    std::filesystem::create_directories(tmpWorkspace / ".Editor", ec);

    Engine::Renderer::SurfaceBlendFeature feature;
    Engine::Renderer::SurfaceBlendSettings edited{};
    edited.Enabled = false;
    edited.AutoBlendPlacedAssetsOnTerrain = false;
    edited.BlendAllMeshesByDefault = true;
    edited.UseWorldSpaceNoise = false;
    edited.DitheredBlend = true;
    edited.Quality = Components::SurfaceBlendQuality::High;
    edited.PresetRadiusMeters[2] = 0.44f;
    edited.PresetSoftness[2] = 0.72f;
    edited.NoiseAmplitude = 0.52f;
    edited.NoiseScale = 5.5f;
    edited.DebugMode = Components::SurfaceBlendDebugMode::SeamWeightHeatmap;
    edited.SplitPosition = 0.30f;

    ASSERT_TRUE(Editor::ApplySurfaceBlendToolSettings(feature, tmpWorkspace, edited, /*persistToProject=*/true));

    // Live Editor viewport keeps the active diagnostic debug mode.
    const auto live = feature.ResolveEffectiveSettings({});
    EXPECT_EQ(live.DebugMode, Components::SurfaceBlendDebugMode::SeamWeightHeatmap);
    EXPECT_FLOAT_EQ(live.SplitPosition, 0.30f);

    // Persisted .Editor/ProjectSettings.json stores every project setting but strips diagnostic views.
    const auto reloadedViaEditor = Editor::LoadProjectSurfaceBlendSettings(tmpWorkspace);
    const auto reloadedViaEngine = Engine::Renderer::SurfaceBlendProjectSettings::Load(tmpWorkspace);
    for (const auto& s : {reloadedViaEditor.Settings, reloadedViaEngine.Settings})
    {
        EXPECT_FALSE(s.Enabled);
        EXPECT_FALSE(s.AutoBlendPlacedAssetsOnTerrain);
        EXPECT_TRUE(s.BlendAllMeshesByDefault);
        EXPECT_FALSE(s.UseWorldSpaceNoise);
        EXPECT_TRUE(s.DitheredBlend);
        EXPECT_EQ(s.Quality, Components::SurfaceBlendQuality::High);
        EXPECT_NEAR(s.PresetRadiusMeters[2], 0.44f, 1e-4f);
        EXPECT_NEAR(s.PresetSoftness[2], 0.72f, 1e-4f);
        EXPECT_NEAR(s.NoiseAmplitude, 0.52f, 1e-4f);
        EXPECT_NEAR(s.NoiseScale, 5.5f, 1e-4f);
        EXPECT_EQ(s.DebugMode, Components::SurfaceBlendDebugMode::Off);
        EXPECT_FLOAT_EQ(s.SplitPosition, 0.5f);
    }

    // Live-only updates (slider drag / debug view toggle) must not overwrite ProjectSettings.json.
    auto previewOnly = edited;
    previewOnly.NoiseAmplitude = 0.99f;
    ASSERT_TRUE(Editor::ApplySurfaceBlendToolSettings(feature, tmpWorkspace, previewOnly, /*persistToProject=*/false));
    EXPECT_NEAR(feature.ResolveEffectiveSettings({}).NoiseAmplitude, 0.99f, 1e-4f);
    EXPECT_NEAR(Editor::LoadProjectSurfaceBlendSettings(tmpWorkspace).Settings.NoiseAmplitude, 0.52f, 1e-4f);

    std::filesystem::remove_all(tmpWorkspace, ec);
}
