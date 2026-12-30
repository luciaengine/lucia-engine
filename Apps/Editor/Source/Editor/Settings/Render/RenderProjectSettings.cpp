#include "Editor/Settings/Render/RenderProjectSettings.h"

#include "Assets/FileWatchingService.h"
#include "Core/Engine.h"
#include "Editor/Settings/DynamicResolutionProjectSettings.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/SettingsStore.h"
#include "Engine/Rendering/AntiAliasingProjectSettings.h"
#include "Engine/Rendering/LodProjectSettings.h"
#include "Engine/Rendering/NextGenRenderProjectSettings.h"
#include "Engine/Rendering/RenderLayerNames.h"
#include "Inspectors/RenderLayers/RenderLayerField.h"
#include "Engine/Rendering/AntiAliasing.h"
#include "Engine/Rendering/DynamicResolutionController.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Rendering/SurfaceBlend.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Engine/Settings/PlayerSettingsHost.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

void ReloadVmatAcrossLiveRenderer(const std::filesystem::path& filePath)
{
    auto* rs = EngineCore::GetInstance().GetRenderServices();
    if (!rs)
        return;
    if (auto* vm = rs->GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>())
        vm->ReloadBundleFromFile(filePath);
}

std::mutex g_VmatWatchMutex;
std::optional<FileWatchSubscription> g_VmatWatchSubscription;
std::filesystem::path g_WatchedVmatAssetsRoot;

void EnsureVmatWatchSubscription(const std::filesystem::path& projectRoot)
{
    if (projectRoot.empty())
        return;
    std::error_code ec;
    const std::filesystem::path assetsRoot = projectRoot / "Assets";
    if (!std::filesystem::exists(assetsRoot, ec) || ec)
        return;

    std::lock_guard lock(g_VmatWatchMutex);
    if (g_WatchedVmatAssetsRoot == assetsRoot && g_VmatWatchSubscription &&
        g_VmatWatchSubscription->IsValid())
    {
        return;
    }

    g_VmatWatchSubscription.reset();
    g_WatchedVmatAssetsRoot = assetsRoot;
    FilePattern pattern(assetsRoot, ".*", {".vmat"}, true);
    g_VmatWatchSubscription.emplace(FileWatchingService::GetInstance().Subscribe(
        pattern,
        [](const FileChangeEvent& event)
        {
            if (event.Type == FileChangeType::Created || event.Type == FileChangeType::Modified ||
                event.Type == FileChangeType::Renamed)
            {
                ReloadVmatAcrossLiveRenderer(event.Path);
            }
        }));
}

const nlohmann::json& FindRenderingSettings(const SettingsStore& store)
{
    const auto& root = store.Json();
    if (root.is_object())
        if (const auto it = root.find("rendering"); it != root.end() && it->is_object())
            return *it;

    static const nlohmann::json kEmptyRendering = nlohmann::json::object();
    return kEmptyRendering;
}

// Stored as a string so the file stays readable and a future third mode does
// not have to reinterpret a bool.
bool LoadDirectionalShadowStableProjectionValue(const nlohmann::json& rendering)
{
    const auto it = rendering.find("directionalShadowProjection");
    if (it != rendering.end() && it->is_string())
    {
        try
        {
            const std::string mode = it->get<std::string>();
            if (mode == "close")
                return false;
            if (mode == "stable")
                return true;
        }
        catch (...)
        {
        }
    }
    return kDefaultDirectionalShadowStableProjection;
}

// The one value rendering.aaMode could carry that named a per-frame device
// resolution rather than a mode. Retired; understood here and nowhere else, so
// a project still carrying it migrates on its next open and the token is then
// gone. AntiAliasingProjectSettings::ReadFrom reads it as "never chose", which
// is what routes such a project into the materializer below.
constexpr const char* kRetiredAutoAAModeSettingValue = "auto";

// The rendering.msaa value exactly as stored, for a file that has the key at
// all. AntiAliasingProjectSettings::SamplesChosen says whether the parser could
// read it; this says whether there was anything to read, and gives the log
// something to name. The two together separate "named nothing" from "named
// something unusable" without restating the count vocabulary here.
std::optional<std::string> StoredSampleCountValue(const SettingsStore& store)
{
    const nlohmann::json& rendering = FindRenderingSettings(store);
    const auto it = rendering.find("msaa");
    if (it == rendering.end())
        return std::nullopt;
    return it->dump();
}

bool CarriesRetiredAutoToken(const SettingsStore& store)
{
    const nlohmann::json& rendering = FindRenderingSettings(store);
    const auto it = rendering.find("aaMode");
    if (it == rendering.end() || !it->is_string())
        return false;
    std::string value = it->get<std::string>();
    value.erase(std::remove_if(value.begin(), value.end(),
                               [](unsigned char ch) { return std::isspace(ch) != 0; }),
                value.end());
    value = ToLowerAscii(value);
    return value == kRetiredAutoAAModeSettingValue;
}

} // namespace

bool MaterializeDefaultAntiAliasing(SettingsStore& store,
                                    Engine::Renderer::AntiAliasingDeviceCaps caps)
{
    Rendering::AntiAliasingProjectSettings settings = GetAntiAliasingSettings(store);

    // Two retirements with two different triggers, because they need different
    // things to answer them. The MODE needs a device. The COUNT does not: the
    // parser already answered an unusable one against the vocabulary alone, and
    // SetDefaultMSAASampleCount clamps whatever lands per machine — so a stored
    // "auto" is rewritten even under a mode the project HAS chosen, which is
    // the case that would otherwise keep the retired token in the file forever.
    const std::optional<std::string> storedCount = StoredSampleCountValue(store);
    const bool writesMode = !settings.ModeChosen && caps.MaxMsaaSamples != 0u;
    const bool rewritesCount = storedCount.has_value() && !settings.SamplesChosen;
    if (!writesMode && !rewritesCount)
        return false;

    const bool migrating = CarriesRetiredAutoToken(store);
    bool msaa = false;
    if (writesMode)
    {
        const Engine::Renderer::ResolvedAntiAliasing resolved =
            Engine::Renderer::ResolveDefaultAntiAliasing(caps);
        settings.ModeChosen = true;
        settings.AAMode = resolved.Mode;
        // ResolveDefaultAntiAliasing yields MSAA or TAA and never Off. The count
        // is honoured only in msaa mode, so the TAA rung leaves the parsed count
        // alone rather than rewriting a count the user may have set.
        msaa = resolved.Mode == Engine::Renderer::AntiAliasingMode::MSAA;
        if (msaa)
            settings.MsaaSamples = resolved.SampleCount;
    }
    SetAntiAliasingSettings(store, settings);

    std::string error;
    if (!store.Save(&error))
    {
        Logger::Log::Error(
            "Editor: could not write the project's anti-aliasing default to '{}': {}",
            store.GetFilePath().string(), error.empty() ? "unknown error" : error);
        return false;
    }

    if (!writesMode)
    {
        Logger::Log::Warning(
            "Editor: project '{}' stored an unusable MSAA sample count {}; rewrote it as {}x. "
            "The count is a concrete stored setting from now on and travels with the project.",
            store.GetFilePath().string(), *storedCount, settings.MsaaSamples);
        return true;
    }

    const std::string chosen =
        msaa ? ("MSAA " + std::to_string(settings.MsaaSamples) + "x") : std::string("TAA");
    if (migrating)
        Logger::Log::Warning(
            "Editor: project '{}' carried the retired anti-aliasing mode 'auto'; rewrote it as "
            "{} for this device ({}x MSAA max). The mode is a concrete stored setting from now "
            "on and travels with the project.",
            store.GetFilePath().string(), chosen, caps.MaxMsaaSamples);
    else
        Logger::Log::Info(
            "Editor: project '{}' had never chosen an anti-aliasing mode; wrote {} for this "
            "device ({}x MSAA max).",
            store.GetFilePath().string(), chosen, caps.MaxMsaaSamples);
    return true;
}

bool GetDirectionalShadowStableProjection(const SettingsStore& store)
{
    return LoadDirectionalShadowStableProjectionValue(FindRenderingSettings(store));
}

void SetDirectionalShadowStableProjection(SettingsStore& store, bool stable)
{
    nlohmann::json rendering = FindRenderingSettings(store);
    rendering["directionalShadowProjection"] = stable ? "stable" : "close";
    store.SetJson("rendering", rendering);
}

void ApplyProjectRenderSettings(Engine::Renderer::RenderServices& renderServices,
                                const SettingsStore& store)
{
    const nlohmann::json& rendering = FindRenderingSettings(store);

    {
        auto& shadowFeature =
            renderServices.EnsureFeature<Engine::Renderer::ShadowMapRenderFeature>();
        shadowFeature.SetShadowProjection(
            LoadDirectionalShadowStableProjectionValue(rendering)
                ? Engine::Renderer::ShadowProjection::Stable
                : Engine::Renderer::ShadowProjection::Close);
    }

    // AA + render scale, from the struct that owns their serialized shape —
    // including which env overrides outrank it and how far each one reaches,
    // which is the struct's business because every host needs the same answer.
    //
    // A project that has never chosen a mode takes the capability default,
    // which owns the mode AND the sample count together; ApplyAntiAliasingTo
    // resolves that against this RenderServices' device.
    // MaterializeDefaultAntiAliasing writes the same answer into the file when
    // a project is opened, making the in-memory resolve the fallback for a
    // store applied without one: a device-less host, or a window built before
    // the write landed.
    Rendering::AntiAliasingProjectSettings::ReadFrom(rendering).ApplyTo(renderServices);

    Rendering::LodProjectSettings::ReadFrom(rendering, store.GetFilePath()).ApplyTo(renderServices);

    std::filesystem::path assetRoot;
    if (!store.GetFilePath().empty())
    {
        const std::filesystem::path editorDir = store.GetFilePath().parent_path();
        const std::filesystem::path projectDir =
            editorDir.filename() == ".Editor" ? editorDir.parent_path() : editorDir;
        if (!projectDir.empty())
        {
            const std::filesystem::path candidateAssets = projectDir / "Assets";
            assetRoot = std::filesystem::exists(candidateAssets) ? candidateAssets : projectDir;
        }
    }
    Rendering::VirtualMaterialProjectSettings::ReadFrom(rendering).ApplyTo(renderServices, assetRoot);
    Engine::Renderer::SurfaceBlendProjectSettings::ReadFrom(rendering).ApplyTo(renderServices);
    Rendering::NextGenRenderProjectSettings::ReadFrom(rendering).ApplyToProcessOptions();

    // The render layer names are one table for the process, not per RenderServices, so every window's
    // apply sets the same names.
    Rendering::SetRenderLayerNames(Rendering::RenderLayerNames::ReadFrom(rendering));
    RefreshRenderLayerFields();

    Logger::Log::Info(
        "Editor: applied project render settings from '{}': MSAA {} sample(s), AA mode {}",
        store.GetFilePath().string(), renderServices.GetDefaultMSAASampleCount(),
        static_cast<uint32_t>(renderServices.GetDefaultAntiAliasingMode()));
}

Rendering::AntiAliasingProjectSettings GetAntiAliasingSettings(const SettingsStore& store)
{
    return Rendering::AntiAliasingProjectSettings::ReadFrom(FindRenderingSettings(store));
}

void SetAntiAliasingSettings(SettingsStore& store,
                             const Rendering::AntiAliasingProjectSettings& settings)
{
    nlohmann::json rendering = FindRenderingSettings(store);
    settings.WriteTo(rendering);
    store.SetJson("rendering", rendering);
}

Rendering::AntiAliasingProjectSettings LoadProjectAntiAliasingSettings(
    const std::filesystem::path& workspaceRoot)
{
    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    return GetAntiAliasingSettings(store);
}

bool SaveProjectAntiAliasingSettings(const std::filesystem::path& workspaceRoot,
                                     const Rendering::AntiAliasingProjectSettings& settings)
{
    if (workspaceRoot.empty())
        return false;

    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    SetAntiAliasingSettings(store, settings);
    if (!store.Save(&error))
    {
        Logger::Log::Error("Editor: failed to save project anti-aliasing settings: {}", error);
        return false;
    }
    return true;
}

Rendering::VirtualMaterialProjectSettings GetVirtualMaterialSettings(const SettingsStore& store)
{
    return Rendering::VirtualMaterialProjectSettings::ReadFrom(FindRenderingSettings(store));
}

void SetVirtualMaterialSettings(SettingsStore& store,
                                const Rendering::VirtualMaterialProjectSettings& settings)
{
    nlohmann::json rendering = FindRenderingSettings(store);
    settings.WriteTo(rendering);
    store.SetJson("rendering", rendering);
}

Rendering::VirtualMaterialProjectSettings LoadProjectVirtualMaterialSettings(
    const std::filesystem::path& workspaceRoot)
{
    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    return GetVirtualMaterialSettings(store);
}

bool SaveProjectVirtualMaterialSettings(const std::filesystem::path& workspaceRoot,
                                        const Rendering::VirtualMaterialProjectSettings& settings)
{
    if (workspaceRoot.empty())
        return false;

    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    SetVirtualMaterialSettings(store, settings);
    if (!store.Save(&error))
    {
        Logger::Log::Error("Editor: failed to save project virtual material settings: {}", error);
        return false;
    }
    return true;
}

Rendering::NextGenRenderProjectSettings GetNextGenRenderSettings(const SettingsStore& store)
{
    return Rendering::NextGenRenderProjectSettings::ReadFrom(FindRenderingSettings(store));
}

void SetNextGenRenderSettings(SettingsStore& store,
                              const Rendering::NextGenRenderProjectSettings& settings)
{
    nlohmann::json rendering = FindRenderingSettings(store);
    settings.WriteTo(rendering);
    store.SetJson("rendering", rendering);
}

Rendering::NextGenRenderProjectSettings LoadProjectNextGenRenderSettings(
    const std::filesystem::path& workspaceRoot)
{
    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    return GetNextGenRenderSettings(store);
}

bool SaveProjectNextGenRenderSettings(const std::filesystem::path& workspaceRoot,
                                      const Rendering::NextGenRenderProjectSettings& settings)
{
    if (workspaceRoot.empty())
        return false;

    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    SetNextGenRenderSettings(store, settings);
    if (!store.Save(&error))
    {
        Logger::Log::Error("Editor: failed to save next-gen render settings: {}", error);
        return false;
    }
    return true;
}

Engine::Renderer::SurfaceBlendProjectSettings GetSurfaceBlendSettings(const SettingsStore& store)
{
    return Engine::Renderer::SurfaceBlendProjectSettings::ReadFrom(FindRenderingSettings(store));
}

void SetSurfaceBlendSettings(SettingsStore& store,
                             const Engine::Renderer::SurfaceBlendProjectSettings& settings)
{
    nlohmann::json rendering = FindRenderingSettings(store);
    settings.SanitizedForShipping().WriteTo(rendering);
    store.SetJson("rendering", rendering);
}

Engine::Renderer::SurfaceBlendProjectSettings LoadProjectSurfaceBlendSettings(
    const std::filesystem::path& workspaceRoot)
{
    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    return GetSurfaceBlendSettings(store);
}

bool SaveProjectSurfaceBlendSettings(const std::filesystem::path& workspaceRoot,
                                     const Engine::Renderer::SurfaceBlendProjectSettings& settings)
{
    if (workspaceRoot.empty())
        return false;

    SettingsStore store = OpenProjectSettings(workspaceRoot);
    std::string error;
    (void)store.Load(&error);
    SetSurfaceBlendSettings(store, settings);
    if (!store.Save(&error))
    {
        Logger::Log::Error("Editor: failed to save project surface blend settings: {}", error);
        return false;
    }
    return true;
}

void ApplyProjectRenderSettings(Engine::Renderer::RenderServices& renderServices,
                                const std::filesystem::path& projectRoot)
{
    SettingsStore store = OpenProjectSettings(projectRoot);
    std::string error;
    (void)store.Load(&error);
    // Reading the project's own file is the moment its settings are
    // materialized, so this is where a project that has never chosen an
    // anti-aliasing mode gets one written. A no-op for every project that has.
    (void)MaterializeDefaultAntiAliasing(store, renderServices.GetAntiAliasingDeviceCaps());
    ApplyProjectRenderSettings(renderServices, store);
}

void ApplyProjectRenderSettingsToWindows(
    const std::filesystem::path& projectRoot,
    const std::vector<Engine::Renderer::RenderServices*>& renderers,
    Settings::PlayerSettings& playerSettings,
    std::function<std::vector<Engine::Renderer::RenderServices*>()> windowRenderers)
{
    if (renderers.empty() || renderers.front() == nullptr)
        return;
    Engine::Renderer::RenderServices& mainRenderServices = *renderers.front();
    SettingsStore store = OpenProjectSettings(projectRoot);
    std::string error;
    (void)store.Load(&error);
    // Every window's device is the same GPU, so the main one answers for all of them.
    const Engine::Renderer::AntiAliasingDeviceCaps caps =
        mainRenderServices.GetAntiAliasingDeviceCaps();
    (void)MaterializeDefaultAntiAliasing(store, caps);
    for (Engine::Renderer::RenderServices* renderServices : renderers)
        ApplyProjectRenderSettings(*renderServices, store);

    const Rendering::VirtualMaterialProjectSettings vmSettings = GetVirtualMaterialSettings(store);
    // The editor has no game window: the display values keep their defaults and are not applied.
    Settings::PlayerSettingsHost::SetShippedValues(
        playerSettings,
        Settings::PlayerSettingsHost::QualityFromProjectSettings(
            GetAntiAliasingSettings(store), mainRenderServices.GetLODErrorBudgetPx(), caps, &vmSettings),
        {}, caps);
    Settings::PlayerSettingsHost::SetTargets(
        playerSettings, [windowRenderers = std::move(windowRenderers)]
        { return Settings::PlayerSettingsTargets{windowRenderers()}; });
    EnsureVmatWatchSubscription(projectRoot);
}

void StopApplyingPlayerSettingsToWindows(Settings::PlayerSettings& playerSettings)
{
    {
        std::lock_guard lock(g_VmatWatchMutex);
        g_VmatWatchSubscription.reset();
        g_WatchedVmatAssetsRoot.clear();
    }
    Settings::PlayerSettingsHost::SetTargets(playerSettings, {});
}

void RegisterNextGenRenderSettingsCategory(std::function<void()> onProjectRenderSettingsChanged)
{
    using Option = SettingsFieldDescriptor::DropdownField::Option;
    struct NextGenPageState
    {
        std::function<void()> ApplyToAllWindows;
    };
    auto state = std::make_shared<NextGenPageState>();
    state->ApplyToAllWindows = std::move(onProjectRenderSettingsChanged);

    auto load = []()
    {
        return LoadProjectNextGenRenderSettings(EngineCore::GetInstance().GetWorkspaceRoot());
    };
    auto saveAndApply = [state](const auto& mutate)
    {
        Rendering::NextGenRenderProjectSettings settings =
            LoadProjectNextGenRenderSettings(EngineCore::GetInstance().GetWorkspaceRoot());
        mutate(settings);
        if (!SaveProjectNextGenRenderSettings(EngineCore::GetInstance().GetWorkspaceRoot(), settings))
            return;
        settings.ApplyToProcessOptions();
        if (state->ApplyToAllWindows)
            state->ApplyToAllWindows();
    };

    auto addDropdown = [&](SettingsCategoryDescriptor& page, const char* label, const char* keywords,
                           const char* tooltip, const char* section, std::vector<Option> options,
                           auto getter, auto setter)
    {
        SettingsFieldDescriptor row = MakeSettingsFieldRow(label, keywords, tooltip);
        if (section && section[0] != '\0')
            row.SectionHeader = section;
        SettingsFieldDescriptor::DropdownField dropdown;
        dropdown.OptionsProvider = [opts = std::move(options)]() { return opts; };
        dropdown.Get = std::move(getter);
        dropdown.Set = std::move(setter);
        row.Control = std::move(dropdown);
        page.Fields.push_back(std::move(row));
    };

    SettingsCategoryDescriptor page;
    page.CategoryId = "nextGenRendering";
    page.Title = "Rendering Options";
    page.Group = SettingsCategoryGroup::ProjectSettings;
    page.TreeRowClass = "rendering-options-row";
    page.SearchKeywords =
        "restir gi radiance cache svgf denoiser clusterlod avboit oit froxel vrs foveated metalfx debug overlay";
    page.PrepareFields = [](SettingsCategoryDescriptor& p)
    {
        for (SettingsFieldDescriptor& field : p.Fields)
        {
            if (auto* dropdown = std::get_if<SettingsFieldDescriptor::DropdownField>(&field.Control))
                dropdown->DefaultValue = dropdown->Get();
            else if (auto* slider = std::get_if<SettingsFieldDescriptor::SliderField>(&field.Control))
                slider->DefaultValue = slider->Get();
        }
    };

    addDropdown(
        page, "Direct Lighting", "nextgen restir direct lighting clustered reservoir",
        "Selects between clustered forward direct lighting and spatiotemporal ReSTIR direct lighting.",
        "Lighting & GI", {{"clustered", "Clustered"}, {"restir", "ReSTIR DI"}},
        [load]() { return std::string(Rendering::NextGenDirectLightingModeToToken(load().DirectLighting)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::DirectLightingMode mode{};
            if (!Rendering::TryParseNextGenDirectLightingMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.DirectLighting = mode; });
        });

    addDropdown(
        page, "Global Illumination", "nextgen gi world radiance cache ddgi global illumination",
        "Selects between probe-based DDGI and screen-probe + hash-grid World Radiance Cache GI.",
        nullptr, {{"ddgi", "DDGI"}, {"wrc", "World Radiance Cache"}},
        [load]() { return std::string(Rendering::NextGenGiModeToToken(load().GlobalIllumination)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::GiMode mode{};
            if (!Rendering::TryParseNextGenGiMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.GlobalIllumination = mode; });
        });

    addDropdown(
        page, "Specular GI", "nextgen specular gi sssr restir reflections ray query",
        "Selects between screen-space stochastic reflections and ReSTIR Specular GI.",
        nullptr, {{"sssr", "SSSR"}, {"restir", "ReSTIR Specular GI"}},
        [load]() { return std::string(Rendering::NextGenSpecularGiModeToToken(load().SpecularGi)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::SpecularGiMode mode{};
            if (!Rendering::TryParseNextGenSpecularGiMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.SpecularGi = mode; });
        });

    addDropdown(
        page, "Spatiotemporal Denoiser", "nextgen svgf denoiser temporal spatial variance",
        "Enables the SVGF spatiotemporal denoiser over next-gen lighting buffers.",
        nullptr, {{"off", "Off"}, {"svgf", "SVGF Spatiotemporal"}},
        [load]() { return std::string(Rendering::NextGenDenoiserModeToToken(load().Denoiser)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::DenoiserMode mode{};
            if (!Rendering::TryParseNextGenDenoiserMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.Denoiser = mode; });
        });

    addDropdown(
        page, "ClusterLOD Pipeline", "nextgen clusterlod visbuffer mesh shader compute culling hzb",
        "Controls the ClusterLOD visibility-buffer geometry pipeline and execution path.",
        "Geometry & Volumetrics",
        {{"off", "Off"}, {"compute", "Compute SW+HW"}, {"mesh", "Hardware Mesh Shaders"}},
        [load]() { return std::string(Rendering::NextGenClusterLodModeToToken(load().ClusterLod)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::ClusterLodMode mode{};
            if (!Rendering::TryParseNextGenClusterLodMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.ClusterLod = mode; });
        });

    addDropdown(
        page, "Transparency Mode", "nextgen transparency oit avboit sorted voxel",
        "Selects between depth-sorted forward transparency and Adaptive Voxel OIT.",
        nullptr, {{"sorted", "Sorted Transparent"}, {"avboit", "Adaptive Voxel OIT"}},
        [load]() { return std::string(Rendering::NextGenTransparencyModeToToken(load().Transparency)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::TransparencyMode mode{};
            if (!Rendering::TryParseNextGenTransparencyMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.Transparency = mode; });
        });

    addDropdown(
        page, "Froxel Volumetric Lighting", "nextgen volumetric froxel lighting aerial perspective fog",
        "Enables the unified 3D froxel volumetric lighting and aerial perspective pass.",
        nullptr, {{"off", "Off"}, {"unified", "Unified Froxel"}},
        [load]() { return std::string(Rendering::NextGenVolumetricFroxelModeToToken(load().VolumetricFroxel)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::VolumetricFroxelLightingMode mode{};
            if (!Rendering::TryParseNextGenVolumetricFroxelMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.VolumetricFroxel = mode; });
        });

    addDropdown(
        page, "Variable Rate Shading", "nextgen vrs shading rate adaptive foveated",
        "Configures screen-space shading-rate image generation.",
        "Shading & Upscaling", {{"off", "Off"}, {"adaptive", "Adaptive"}, {"foveated", "Foveated"}},
        [load]() { return std::string(Rendering::NextGenVrsModeToToken(load().Vrs)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::VrsMode mode{};
            if (!Rendering::TryParseNextGenVrsMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.Vrs = mode; });
        });

    SettingsFieldDescriptor radiusRow = MakeSettingsFieldRow(
        "VRS Foveation Radius",
        "nextgen vrs foveation radius shading rate",
        "Normalized center radius preserved at full 1x1 rate when Foveated VRS is active.");
    SettingsFieldDescriptor::SliderField radiusSlider;
    radiusSlider.MinValue = Rendering::NextGenRenderProjectSettings::kMinVrsFoveationRadius;
    radiusSlider.MaxValue = Rendering::NextGenRenderProjectSettings::kMaxVrsFoveationRadius;
    radiusSlider.Step = 0.05f;
    radiusSlider.Get = [load]() { return load().VrsFoveationRadius; };
    radiusSlider.Set = [saveAndApply](float v)
    {
        const float clamped = std::clamp(
            v, Rendering::NextGenRenderProjectSettings::kMinVrsFoveationRadius,
            Rendering::NextGenRenderProjectSettings::kMaxVrsFoveationRadius);
        saveAndApply([clamped](auto& s) { s.VrsFoveationRadius = clamped; });
    };
    radiusSlider.Preview = [](float v) { Rendering::Passes::SetVrsFoveationRadius(v); };
    radiusRow.Control = std::move(radiusSlider);
    page.Fields.push_back(std::move(radiusRow));

    addDropdown(
        page, "Denoised Temporal Upscaler", "nextgen metalfx denoised upscaler temporal",
        "Selects hardware-accelerated denoised temporal upscaling when supported by the device.",
        nullptr, {{"off", "Off"}, {"auto", "Auto"}, {"force", "Force"}},
        [load]() { return std::string(Rendering::NextGenDenoisedUpscaleModeToToken(load().DenoisedUpscale)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::DenoisedUpscaleMode mode{};
            if (!Rendering::TryParseNextGenDenoisedUpscaleMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.DenoisedUpscale = mode; });
        });

    addDropdown(
        page, "Frame Generation", "nextgen frame generation interpolation metalfx",
        "Enables optical-flow frame interpolation between rendered frames when supported.",
        nullptr, {{"off", "Off"}, {"metalfx", "MetalFX Frame Interpolation"}},
        [load]() { return std::string(Rendering::NextGenFrameGenerationModeToToken(load().FrameGeneration)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::FrameGenerationMode mode{};
            if (!Rendering::TryParseNextGenFrameGenerationMode(token, mode))
                return;
            saveAndApply([mode](auto& s) { s.FrameGeneration = mode; });
        });

    addDropdown(
        page, "Viewport Debug Overlay", "nextgen debug overlay visualizer vrs restir gi reactive clusterlod",
        "Displays a live fullscreen heatmap diagnostic overlay over the rendered scene.",
        "Diagnostics",
        {{"off", "Off"}, {"vrs", "VRS Rate"}, {"restir", "ReSTIR Confidence"},
         {"gi", "GI Cache Cells"}, {"reactive", "Reactive Mask"}, {"clusterlod", "ClusterLOD IDs"}},
        [load]() { return std::string(Rendering::NextGenDebugViewToToken(load().DebugView)); },
        [saveAndApply](const std::string& token)
        {
            Rendering::Passes::NextGenDebugView view{};
            if (!Rendering::TryParseNextGenDebugView(token, view))
                return;
            saveAndApply([view](auto& s) { s.DebugView = view; });
        });

    SettingsFieldDescriptor splitRow = MakeSettingsFieldRow(
        "Debug Overlay Split",
        "nextgen debug overlay split wipe compare",
        "Diagonal wipe position comparing the shaded scene (right) against the active debug overlay (left).");
    SettingsFieldDescriptor::SliderField splitSlider;
    splitSlider.MinValue = 0.0f;
    splitSlider.MaxValue = 1.0f;
    splitSlider.Step = 0.01f;
    splitSlider.Get = [load]() { return load().DebugSplitPosition; };
    splitSlider.Set = [saveAndApply](float v)
    {
        const float clamped = Math::Clamp01(v);
        saveAndApply([clamped](auto& s) { s.DebugSplitPosition = clamped; });
    };
    splitSlider.Preview = [](float v) { Rendering::Passes::SetNextGenDebugSplitPosition(v); };
    splitRow.Control = std::move(splitSlider);
    page.Fields.push_back(std::move(splitRow));

    EditorSettingsRegistry::Get().RegisterCategory(std::move(page));
}

} // namespace GameEngine::Editor
