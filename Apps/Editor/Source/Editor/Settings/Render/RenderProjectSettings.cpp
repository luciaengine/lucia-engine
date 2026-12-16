#include "Editor/Settings/Render/RenderProjectSettings.h"

#include "Editor/Settings/DynamicResolutionProjectSettings.h"
#include "Editor/Settings/SettingsStore.h"
#include "Engine/Rendering/AntiAliasingProjectSettings.h"
#include "Engine/Rendering/LodProjectSettings.h"
#include "Engine/Rendering/RenderLayerNames.h"
#include "Inspectors/RenderLayers/RenderLayerField.h"
#include "Engine/Rendering/AntiAliasing.h"
#include "Engine/Rendering/DynamicResolutionController.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Settings/PlayerSettingsHost.h"
#include "Logger/Logger.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>

namespace GameEngine::Editor
{
namespace
{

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

    // The editor has no game window: the display values keep their defaults and are not applied.
    Settings::PlayerSettingsHost::SetShippedValues(
        playerSettings,
        Settings::PlayerSettingsHost::QualityFromProjectSettings(
            GetAntiAliasingSettings(store), mainRenderServices.GetLODErrorBudgetPx(), caps),
        {}, caps);
    Settings::PlayerSettingsHost::SetTargets(
        playerSettings, [windowRenderers = std::move(windowRenderers)]
        { return Settings::PlayerSettingsTargets{windowRenderers()}; });
}

void StopApplyingPlayerSettingsToWindows(Settings::PlayerSettings& playerSettings)
{
    Settings::PlayerSettingsHost::SetTargets(playerSettings, {});
}

} // namespace GameEngine::Editor
