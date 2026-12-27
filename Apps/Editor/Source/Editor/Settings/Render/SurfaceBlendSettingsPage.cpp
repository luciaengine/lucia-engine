#include "Editor/Settings/Render/SurfaceBlendSettingsPage.h"

#include "Core/Engine.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/Render/RenderProjectSettings.h"
#include "Editor/Settings/SettingsStore.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlend.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Types/ParseNumber.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

using Option = SettingsFieldDescriptor::DropdownField::Option;
using Engine::Renderer::SurfaceBlendProjectSettings;

struct PageState
{
    std::function<void()> ApplyToAllWindows;
};

SurfaceBlendProjectSettings Load()
{
    return LoadProjectSurfaceBlendSettings(EngineCore::GetInstance().GetWorkspaceRoot());
}

void ApplyLive(const SurfaceBlendProjectSettings& settings)
{
    if (auto* rs = EngineCore::GetInstance().GetRenderServices())
    {
        auto& feature = rs->EnsureFeature<Engine::Renderer::SurfaceBlendFeature>();
        const auto sanitized = settings.SanitizedForShipping();
        feature.SetProjectSettings(sanitized.Settings);
        if (feature.HasEditorOverrideSettings())
        {
            auto live = sanitized.Settings;
            const auto existing = feature.ResolveEffectiveSettings({});
            live.DebugMode = existing.DebugMode;
            live.SplitPosition = existing.SplitPosition;
            if (live.DebugMode != Components::SurfaceBlendDebugMode::Off)
                feature.SetEditorOverrideSettings(live);
            else
                feature.ClearEditorOverrideSettings();
        }
    }
}

bool Save(const SurfaceBlendProjectSettings& settings)
{
    return SaveProjectSurfaceBlendSettings(EngineCore::GetInstance().GetWorkspaceRoot(), settings);
}

template <typename Fn>
void SaveAndApply(PageState& state, Fn&& mutate)
{
    SurfaceBlendProjectSettings current = Load();
    mutate(current.Settings);
    if (!Save(current))
        Logger::Log::Warning("SurfaceBlendSettings: failed to save ProjectSettings.json");
    ApplyLive(current);
    if (state.ApplyToAllWindows)
        state.ApplyToAllWindows();
}

std::vector<Option> PresetOptions()
{
    return {
        Option{"0", "None"},
        Option{"1", "Small"},
        Option{"2", "Medium"},
        Option{"3", "Large"},
        Option{"4", "Extra Large"},
    };
}

std::vector<Option> QualityOptions()
{
    return {
        Option{"0", "Low"},
        Option{"1", "Medium"},
        Option{"2", "High"},
        Option{"3", "Ultra"},
    };
}

} // namespace

void RegisterSurfaceBlendSettingsCategory(std::function<void()> onProjectRenderSettingsChanged)
{
    auto state = std::make_shared<PageState>();
    state->ApplyToAllWindows = std::move(onProjectRenderSettingsChanged);

    SettingsCategoryDescriptor page;
    page.CategoryId = "surfaceBlending";
    page.Title = "Surface Blending";
    page.Group = SettingsCategoryGroup::ProjectSettings;
    page.TreeRowClass = "surface-blending-row";
    page.SearchKeywords =
        "surface blend mesh terrain seamless seam auto blend trees rocks cliffs props dither noise quality preset";
    page.Description =
        "Project-wide screen-space arbitrary mesh-to-mesh and mesh-to-terrain seam blending defaults, "
        "including Auto-Blend Placed Assets on Terrain.";

    auto addToggle = [&](const char* label, const char* keywords, const char* tooltip, const char* section,
                         auto getter, auto setter, bool defaultVal) {
        SettingsFieldDescriptor row = MakeSettingsFieldRow(label, keywords, tooltip);
        if (section)
            row.SectionHeader = section;
        SettingsFieldDescriptor::ToggleField toggle;
        toggle.DefaultValue = defaultVal;
        toggle.Get = [getter]() { return getter(Load().Settings); };
        toggle.Set = [state, getter, setter](bool v) {
            if (getter(Load().Settings) == v)
                return;
            SaveAndApply(*state, [setter, v](auto& s) { setter(s, v); });
        };
        row.Control = std::move(toggle);
        page.Fields.push_back(std::move(row));
    };

    auto addSlider = [&](const char* label, const char* keywords, const char* tooltip, const char* section,
                         float minVal, float maxVal, float step, auto getter, auto setter) {
        SettingsFieldDescriptor row = MakeSettingsFieldRow(label, keywords, tooltip);
        if (section)
            row.SectionHeader = section;
        SettingsFieldDescriptor::SliderField slider;
        slider.MinValue = minVal;
        slider.MaxValue = maxVal;
        slider.Step = step;
        slider.Get = [getter]() { return getter(Load().Settings); };
        slider.Set = [state, setter](float v) {
            SaveAndApply(*state, [setter, v](auto& s) { setter(s, v); });
        };
        slider.Preview = [setter](float v) {
            SurfaceBlendProjectSettings preview = Load();
            setter(preview.Settings, v);
            ApplyLive(preview);
        };
        row.Control = std::move(slider);
        page.Fields.push_back(std::move(row));
    };

    auto addDropdown = [&](const char* label, const char* keywords, const char* tooltip, const char* section,
                           std::vector<Option> (*optionsFn)(), auto getter, auto setter) {
        SettingsFieldDescriptor row = MakeSettingsFieldRow(label, keywords, tooltip);
        if (section)
            row.SectionHeader = section;
        SettingsFieldDescriptor::DropdownField dropdown;
        dropdown.OptionsProvider = optionsFn;
        dropdown.Get = [getter]() { return std::to_string(getter(Load().Settings)); };
        dropdown.Set = [state, setter, optionCount = optionsFn().size()](const std::string& token) {
            const auto value = ParseUnsigned(token);
            if (!value || *value >= optionCount)
                return;
            SaveAndApply(*state, [setter, selection = static_cast<int>(*value)](auto& settings) {
                setter(settings, selection);
            });
        };
        row.Control = std::move(dropdown);
        page.Fields.push_back(std::move(row));
    };

    addToggle("Enable Surface Blending", "surface blend enable toggle",
              "Master switch for screen-space mesh-to-mesh and mesh-to-terrain blending.", "General",
              [](const auto& s) { return s.Enabled; },
              [](auto& s, bool v) { s.Enabled = v; }, true);

    addToggle("Auto-Blend Placed Assets on Terrain", "auto blend terrain trees rocks boulders cliffs props",
              "Automatically apply terrain seam blending to placed trees, rocks, boulders, cliffs, and static props.",
              "Auto-Blend Placed Assets on Terrain",
              [](const auto& s) { return s.AutoBlendPlacedAssetsOnTerrain; },
              [](auto& s, bool v) { s.AutoBlendPlacedAssetsOnTerrain = v; }, true);

    addToggle("Auto-Blend Terrain Surfaces", "auto blend terrain cbtterrain",
              "Include Terrain and CBTTerrain surfaces in automatic terrain seam blending.", nullptr,
              [](const auto& s) { return s.AutoBlendTerrain; },
              [](auto& s, bool v) { s.AutoBlendTerrain = v; }, true);

    addToggle("Auto-Blend Trees & Foliage", "auto blend trees forest foliage trunks",
              "Automatically blend placed trees and forest stands into terrain.", nullptr,
              [](const auto& s) { return s.AutoBlendTreesAndFoliage; },
              [](auto& s, bool v) { s.AutoBlendTreesAndFoliage = v; }, true);

    addToggle("Auto-Blend Rocks & Static Props", "auto blend rocks boulders cliffs props",
              "Automatically blend rocks, boulders, cliffs, and static props into terrain.", nullptr,
              [](const auto& s) { return s.AutoBlendRocksAndStaticProps; },
              [](auto& s, bool v) { s.AutoBlendRocksAndStaticProps = v; }, true);

    addToggle("Exclude Characters & Dynamic Actors", "exclude characters dynamic actors skinned",
              "Keep skinned characters and dynamic physics actors excluded from terrain blending by default.", nullptr,
              [](const auto& s) { return s.ExcludeCharactersAndDynamicActors; },
              [](auto& s, bool v) { s.ExcludeCharactersAndDynamicActors = v; }, true);

    addDropdown("Auto Large Asset Preset", "auto large asset rocks trees cliffs preset",
                "Default blend size preset for placed trees, rocks, boulders, and cliffs.", nullptr,
                &PresetOptions,
                [](const auto& s) { return static_cast<int>(s.AutoLargeAssetPreset); },
                [](auto& s, int v) { s.AutoLargeAssetPreset = static_cast<Components::SurfaceBlendPreset>(std::clamp(v, 0, 4)); });

    addDropdown("Auto Small Prop Preset", "auto small prop preset",
                "Default blend size preset for smaller static props placed on terrain.", nullptr,
                &PresetOptions,
                [](const auto& s) { return static_cast<int>(s.AutoSmallPropPreset); },
                [](auto& s, int v) { s.AutoSmallPropPreset = static_cast<Components::SurfaceBlendPreset>(std::clamp(v, 0, 4)); });

    addSlider("Large Asset Threshold (m)", "auto threshold bounding radius meters",
              "World bounding radius above which static props use the Large Asset preset instead of Small Prop.",
              nullptr, 0.05f, 5.0f, 0.05f,
              [](const auto& s) { return s.AutoLargeAssetThresholdMeters; },
              [](auto& s, float v) { s.AutoLargeAssetThresholdMeters = std::clamp(v, 0.05f, 10.0f); });

    addToggle("Blend All Meshes By Default", "blend all meshes global scope",
              "Blend all opaque meshes with each other globally without adding per-entity components.",
              "Global Scope & Quality",
              [](const auto& s) { return s.BlendAllMeshesByDefault; },
              [](auto& s, bool v) { s.BlendAllMeshesByDefault = v; }, false);

    addDropdown("Quality Preset", "quality low medium high ultra",
                "Hardware quality tier scaling sample count, screen radius cap, and bilateral anti-halo checks.", nullptr,
                &QualityOptions,
                [](const auto& s) { return static_cast<int>(s.Quality); },
                [](auto& s, int v) { s.Quality = static_cast<Components::SurfaceBlendQuality>(std::clamp(v, 0, 3)); });

    addSlider("Small Preset Radius (m)", "small radius meters",
              "World-space seam radius for Small preset.", "Preset Radii & Organic Seam", 0.02f, 2.0f, 0.01f,
              [](const auto& s) { return s.PresetRadiusMeters[1]; },
              [](auto& s, float v) { s.PresetRadiusMeters[1] = std::clamp(v, 0.01f, 4.0f); });

    addSlider("Medium Preset Radius (m)", "medium radius meters",
              "World-space seam radius for Medium preset.", nullptr, 0.02f, 2.5f, 0.01f,
              [](const auto& s) { return s.PresetRadiusMeters[2]; },
              [](auto& s, float v) { s.PresetRadiusMeters[2] = std::clamp(v, 0.01f, 4.0f); });

    addSlider("Large Preset Radius (m)", "large radius meters",
              "World-space seam radius for Large preset.", nullptr, 0.05f, 3.0f, 0.02f,
              [](const auto& s) { return s.PresetRadiusMeters[3]; },
              [](auto& s, float v) { s.PresetRadiusMeters[3] = std::clamp(v, 0.01f, 4.0f); });

    addSlider("Extra Large Preset Radius (m)", "extra large radius meters",
              "World-space seam radius for Extra Large preset.", nullptr, 0.10f, 4.0f, 0.05f,
              [](const auto& s) { return s.PresetRadiusMeters[4]; },
              [](auto& s, float v) { s.PresetRadiusMeters[4] = std::clamp(v, 0.01f, 4.0f); });

    addSlider("Noise Amplitude", "organic noise amplitude breakup",
              "Strength of organic noise edge breakup along seams.", nullptr, 0.0f, 1.0f, 0.02f,
              [](const auto& s) { return s.NoiseAmplitude; },
              [](auto& s, float v) { s.NoiseAmplitude = Math::Clamp01(v); });

    addSlider("Noise Scale", "organic noise scale frequency",
              "Spatial frequency of organic seam breakup noise.", nullptr, 0.5f, 20.0f, 0.25f,
              [](const auto& s) { return s.NoiseScale; },
              [](auto& s, float v) { s.NoiseScale = std::clamp(v, 0.1f, 50.0f); });

    addToggle("Dithered Blending", "dithered smooth blend toggle",
              "Use stochastic dithering instead of smooth blending to keep PBR micro-detail razor sharp.", nullptr,
              [](const auto& s) { return s.DitheredBlend; },
              [](auto& s, bool v) { s.DitheredBlend = v; }, false);

    EditorSettingsRegistry::Get().RegisterCategory(std::move(page));
}

bool ApplySurfaceBlendToolSettings(Engine::Renderer::SurfaceBlendFeature& feature,
                                   const std::filesystem::path& workspaceRoot,
                                   const Engine::Renderer::SurfaceBlendSettings& settings,
                                   bool persistToProject)
{
    Engine::Renderer::SurfaceBlendProjectSettings project{};
    project.Settings = settings;
    const auto sanitized = project.SanitizedForShipping();

    feature.SetProjectSettings(sanitized.Settings);
    if (settings.DebugMode != Components::SurfaceBlendDebugMode::Off || !persistToProject)
        feature.SetEditorOverrideSettings(settings);
    else
        feature.ClearEditorOverrideSettings();

    if (!persistToProject || workspaceRoot.empty())
        return true;

    return SaveProjectSurfaceBlendSettings(workspaceRoot, sanitized);
}

} // namespace GameEngine::Editor
