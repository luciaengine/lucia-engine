#include "Engine/Rendering/Pipeline/Nodes/ForwardShaderSpecialization.h"

#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShaderGraphMaterial.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/Pipeline/PipelineCache.h"
#include "Rendering/Core/SpecializationConstants.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderComposer.h"

#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace GameEngine::Engine::Renderer
{
namespace
{
constexpr uint32_t kLocalLightsConstant = 300;
constexpr uint32_t kLocalProbesConstant = 301;
constexpr uint32_t kShadowFilterConstant = 303;
constexpr uint32_t kShadowDebugConstant = 304;
constexpr uint32_t kSecondaryLightsConstant = 305;
constexpr uint32_t kAreaLightsConstant = kForwardAreaLightsConstant;
constexpr uint32_t kLocalShadowsConstant = kForwardLocalShadowsConstant;
constexpr uint32_t kShadowTransmittanceConstant = kForwardShadowTransmittanceConstant;
constexpr int32_t kRuntimeShadowFilter = -1;
constexpr int32_t kPcssWithPoissonFallback = -2;

bool EqualsIgnoreCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && EqualsIgnoreCase(text.substr(0, prefix.size()), prefix);
}

bool IsBuiltInHexSafeSurface(std::string_view surfacePath)
{
    if (surfacePath.empty())
        return true;
    static constexpr std::string_view kSafeSurfaces[] = {
        "Surfaces/standard_surface.glsl",
        "Surfaces/standard_pbr.glsl",
        "Surfaces/standard_pbr_extended.glsl",
        "Surfaces/volumetric_six_axis.glsl",
        "Surfaces/unlit_solid.glsl",
        "Surfaces/impostor.glsl",
        "Surfaces/particle_surface.glsl",
        "Surfaces/puddle_ground.glsl",
        "CBT/cbt_surface.glsl",
        "Ocean/ocean_surface.glsl",
        "TerrainGrass/terrain_grass_surface.glsl",
        "TerrainGrass/terrain_grass_drop_surface.glsl",
    };
    for (const auto candidate : kSafeSurfaces)
    {
        if (EqualsIgnoreCase(surfacePath, candidate))
            return true;
    }
    return false;
}

bool IsBuiltInHexSafeInclude(std::string_view includePath)
{
    if (IsBuiltInHexSafeSurface(includePath))
        return true;
    static constexpr std::string_view kSafePrefixes[] = {
        "Includes/",
        "Water/",
        "Ocean/",
        "CBT/",
        "TerrainGrass/",
    };
    for (const auto prefix : kSafePrefixes)
    {
        if (StartsWithIgnoreCase(includePath, prefix))
            return true;
    }
    return false;
}

std::string_view ExtractQuotedInclude(std::string_view line)
{
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front())))
        line.remove_prefix(1);
    if (!line.starts_with("#include"))
        return {};
    line.remove_prefix(8);
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front())))
        line.remove_prefix(1);
    if (line.empty() || line.front() != '"')
        return {};
    line.remove_prefix(1);
    const size_t closeQuote = line.find('"');
    if (closeQuote == std::string_view::npos)
        return {};
    return line.substr(0, closeQuote);
}

template <typename ResolveSurfaceFn>
bool SurfaceTreeReferencesHexTiling(const std::filesystem::path& filePath,
                                    const ResolveSurfaceFn& resolveSurface,
                                    const std::filesystem::path& materialAssetPath,
                                    std::unordered_set<std::string>& visited,
                                    int depth)
{
    if (depth > 8)
        return true;
    const std::string normalized = filePath.lexically_normal().generic_string();
    if (!visited.insert(normalized).second)
        return false;

    std::string text;
    if (!Rendering::ShaderComposer::ReadSourceFileText(filePath, text))
        return true;
    if (text.find("GE_ComputeHexBlendUV") != std::string::npos ||
        text.find("GE_FORWARD_HEX_TILING") != std::string::npos)
        return true;

    size_t pos = 0;
    while (pos < text.size())
    {
        const size_t eol = text.find('\n', pos);
        const std::string_view line(
            text.data() + pos, eol == std::string::npos ? text.size() - pos : eol - pos);
        pos = eol == std::string::npos ? text.size() : eol + 1;

        const std::string_view inc = ExtractQuotedInclude(line);
        if (inc.empty() || IsBuiltInHexSafeInclude(inc))
            continue;

        std::filesystem::path nextPath = filePath.parent_path() / std::filesystem::path(inc);
        if (!std::filesystem::exists(nextPath))
            nextPath = resolveSurface(inc, materialAssetPath);
        if (SurfaceTreeReferencesHexTiling(nextPath, resolveSurface, materialAssetPath, visited, depth + 1))
            return true;
    }
    return false;
}

template <typename EnsureReadyFn, typename ResolveSurfaceFn>
bool MayUseHexTiling(const Material& material,
                     const EnsureReadyFn& ensureReady,
                     const ResolveSurfaceFn& resolveSurface,
                     std::unordered_map<std::string, bool>& surfaceCache)
{
    if (!(material.GetFloat("hexTiling"_sid, 0.0f) < 0.5f))
        return true;

    const auto& spec = material.GetCompileSpec();
    if (IsBuiltInHexSafeSurface(spec.surfaceShaderPath))
        return false;

    const std::string cacheKey =
        spec.surfaceShaderPath + '\n' + material.GetMaterialAssetPath().parent_path().generic_string();
    if (const auto it = surfaceCache.find(cacheKey); it != surfaceCache.end())
        return it->second;

    // Graph detection reads the file. Share that work within this registry walk only.
    if (IsShaderGraphSurfacePath(spec.surfaceShaderPath))
    {
        surfaceCache.emplace(cacheKey, false);
        return false;
    }

    if (!ensureReady())
    {
        surfaceCache.emplace(cacheKey, true);
        return true;
    }

    const auto resolvedPath = resolveSurface(spec.surfaceShaderPath, material.GetMaterialAssetPath());
    std::unordered_set<std::string> visited;
    const bool usesHex = SurfaceTreeReferencesHexTiling(
        resolvedPath, resolveSurface, material.GetMaterialAssetPath(), visited, 0);
    surfaceCache.emplace(cacheKey, usesHex);
    return usesHex;
}
}

bool ForwardShaderSpecialization::HasHexMaterials(RenderServices& services)
{
    const auto epoch = Material::GetGlobalContentEpoch();
    auto& materials = services.Materials();
    const auto& registry = materials.Registry();
    const auto count = registry.GetMaterialCount();
    if (epoch != m_MaterialEpoch || count != m_MaterialCount)
    {
        m_HexMaterials = false;
        auto ensureReady = [&materials]() { return materials.EnsureMaterialBuildContextReady(); };
        auto resolveSurface = [&materials](std::string_view surfacePath,
                                           const std::filesystem::path& materialAssetPath) {
            MaterialDocument doc{};
            doc.surfaceShader.assign(surfacePath);
            return materials.ResolveSurfacePath(doc, materialAssetPath);
        };
        std::unordered_map<std::string, bool> surfaceCache;
        registry.ForEach([this, &ensureReady, &resolveSurface, &surfaceCache](const auto&, const Material& material)
        {
            if (!m_HexMaterials && MayUseHexTiling(material, ensureReady, resolveSurface, surfaceCache))
                m_HexMaterials = true;
        });
        m_MaterialEpoch = epoch;
        m_MaterialCount = count;
    }
    return m_HexMaterials;
}

Rendering::GraphicsPipelineId ForwardShaderSpecialization::ResolveWarmPipeline(
    RenderServices& services, const Rendering::ViewDesc* view, Rendering::GraphicsPipelineId base,
    const Rendering::SpecializationConstants* draw)
{
    auto* device = services.GetDevice();
    if (!device || !base.IsValid() || !device->GetCapabilities().prefersForwardShaderSpecialization)
        return base;

    // PrepareForwardDrawCommand applies the draw first, then RGContext applies the pass.
    auto& cache = device->GetMutablePipelineCache();
    if (draw && !draw->IsEmpty())
    {
        const auto specialized = cache.SpecializeGraphicsPipeline(base, *draw);
        if (specialized.IsValid())
            base = specialized;
    }
    if (view)
    {
        if (const auto pass = Resolve(services, *view))
            return cache.SpecializeGraphicsPipeline(base, *pass);
    }
    return base;
}

std::shared_ptr<const Rendering::SpecializationConstants> ForwardShaderSpecialization::Resolve(
    RenderServices& services, const Rendering::ViewDesc& view)
{
    if (!services.GetDevice() ||
        !services.GetDevice()->GetCapabilities().prefersForwardShaderSpecialization)
        return {};

    int32_t localLights = 0;
    int32_t areaLights = 0;
    int32_t localShadows = 0;
    uint32_t directionalLights = 0;
    for (const auto& light : services.GetWorldLights(view.worldId))
    {
        if (light.type == Components::LightType::Directional)
        {
            ++directionalLights;
        }
        else
        {
            localLights = 1;
            if (light.castsLight != 0u)
            {
                if (light.type == Components::LightType::Area)
                    areaLights = 1;
                if (light.castsShadows != 0u)
                    localShadows = 1;
            }
        }
    }
    // A probe capture view draws without local probes, so a capture never samples a probe cube.
    // A view can warm before IBL is created. Its absent probe table is equivalent to an empty one.
    int32_t localProbes = 0;
    if (const auto* ibl = services.GetFeature<ImageBasedLightingFeature>())
    {
        const auto world = ibl->IsLocalProbeCaptureView(view.id) ? 0 : view.worldId;
        localProbes = ibl->GetLocalProbeCount(world) != 0 ? 1 : 0;
    }
    int32_t shadowFilter = kRuntimeShadowFilter;
    int32_t shadowDebug = 1;
    int32_t shadowTransmittance = 1;
    if (auto* shadows = services.GetFeature<ShadowMapRenderFeature>())
    {
        const auto quality = shadows->ResolveEffectiveFilterQuality(services, view.id);
        if (quality == ShadowFilterQuality::Grid5x5)
            shadowFilter = static_cast<int32_t>(ShadowFilterQuality::Grid5x5);
        else if (quality == ShadowFilterQuality::PCSS)
            shadowFilter = shadows->HasPcssRawDepthForView(view.id)
                               ? static_cast<int32_t>(ShadowFilterQuality::PCSS)
                               : kPcssWithPoissonFallback;
        shadowDebug = shadows->GetDebugMode() != ShadowDebugMode::Off ? 1 : 0;
        shadowTransmittance = shadows->HasTransmittanceShadowForView(view.id) ? 1 : 0;
    }
    const auto* wind = services.FindWorldWeatherWind(view.worldId);
    const int32_t weatherSnow =
        (wind && (wind->Snow.Optics.w > 0.0f || wind->Snow.Cover.x > 0.0f ||
                  wind->Snow.Cover.z > 0.0f || wind->Snow.Cover.w > 0.0f))
            ? 1
            : 0;
    const int32_t weatherRainSkin = (wind && wind->Climate.y > 0.001f) ? 1 : 0;
    const std::array<int32_t, 11> state{
        localLights, localProbes, HasHexMaterials(services) ? 1 : 0, shadowFilter, shadowDebug,
        directionalLights > 1 ? 1 : 0, areaLights, localShadows, shadowTransmittance,
        weatherSnow, weatherRainSkin};
    if (!m_Constants || m_State != state)
    {
        auto constants = std::make_shared<Rendering::SpecializationConstants>();
        // Vulkan specialization booleans occupy four bytes.
        constants->AddConstant(kLocalLightsConstant, static_cast<uint32_t>(state[0]));
        constants->AddConstant(kLocalProbesConstant, static_cast<uint32_t>(state[1]));
        constants->AddConstant(kForwardHexTilingConstant, static_cast<uint32_t>(state[2]));
        constants->AddConstant(kShadowFilterConstant, state[3]);
        constants->AddConstant(kShadowDebugConstant, static_cast<uint32_t>(state[4]));
        constants->AddConstant(kSecondaryLightsConstant, static_cast<uint32_t>(state[5]));
        constants->AddConstant(kAreaLightsConstant, static_cast<uint32_t>(state[6]));
        constants->AddConstant(kLocalShadowsConstant, static_cast<uint32_t>(state[7]));
        constants->AddConstant(kShadowTransmittanceConstant, static_cast<uint32_t>(state[8]));
        constants->AddConstant(kForwardWeatherSnowConstant, static_cast<uint32_t>(state[9]));
        constants->AddConstant(kForwardWeatherRainSkinConstant, static_cast<uint32_t>(state[10]));
        m_Constants = std::move(constants);
        m_State = state;
    }
    return m_Constants;
}
}
