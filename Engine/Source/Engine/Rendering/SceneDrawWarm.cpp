#include "SceneDrawWarm.h"

#include "Engine/Rendering/DepthDrawRecorder.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PipelineVariantCache.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Logger/Logger.h"

namespace GameEngine::Engine::Renderer
{
std::vector<SceneColorDrawKey> EnumerateSceneColorDrawKeys(const Material& material,
                                                           Rendering::VertexAttributeFlags boundVertexFlags,
                                                           bool fades,
                                                           Rendering::MaterialKeyword worldPassKeywords,
                                                           ReliefDepthSource relief)
{
    const Rendering::MaterialKeyword head = WorldEntityColorKeywords(
        worldPassKeywords, material.GetVariantKey().materialKeywords, material.GetAlphaMode(), relief);
    std::vector<SceneColorDrawKey> keys{{boundVertexFlags, head, ColorDepthTest::Material}};
    if (ColorTestsPrepassCoverage(material.GetVariantKey().materialKeywords, material.GetAlphaMode(), relief,
                                  material.GetDepthTestOverride().value_or(true),
                                  SurfaceWritesImpostorDepth(material.GetCompileSpec().surfaceShaderPath)))
        keys.push_back({boundVertexFlags, head, ColorDepthTest::EqualToPrepass});
    if (fades)
        keys.push_back({boundVertexFlags, head | Rendering::MaterialKeyword::LodCrossfade, ColorDepthTest::Material});
    return keys;
}

size_t SceneDrawWarm::NotedDrawHash::operator()(const std::pair<uint64_t, GUID>& draw) const noexcept
{
    const size_t h = std::hash<uint64_t>{}(draw.first);
    return h ^ (std::hash<GUID>{}(draw.second) + 0x9e3779b9 + (h << 6) + (h >> 2));
}

void SceneDrawWarm::Note(Rendering::MeshGPUHandle mesh, const GUID& materialGuid)
{
    if (!mesh.IsValid() || materialGuid.IsNull())
        return;
    const auto drawKey = std::make_pair(static_cast<uint64_t>(mesh), materialGuid);
    if (m_KnownSet.insert(drawKey).second)
        m_KnownDraws.push_back({mesh, materialGuid});
    if (!m_Noted.insert(drawKey).second)
        return;
    m_Pending.push_back({mesh, materialGuid});
    if (m_EpisodeOpen)
        return;
    m_EpisodeOpen = true;
    m_EpisodeStart = std::chrono::steady_clock::now();
    m_EpisodeFrames = 0;
    m_EpisodeDraws = 0;
}

size_t SceneDrawWarm::Step(RenderServices& renderServices)
{
    // Detect sample-count changes on any active world view (e.g. MSAA 4x <-> FXAA/TAA 1x)
    // and automatically re-warm known scene draws for the new sample count.
    std::vector<WorldView> views;
    bool sampleCountChanged = false;
    for (const Rendering::ViewDesc& view : renderServices.Views().GetViews())
    {
        const std::optional<Rendering::MaterialKeyword> keywords =
            renderServices.Views().GetViewDeclaredWorldPassKeywords(view.id);
        const Rendering::PipelineFormatKey formats = renderServices.Views().GetViewWorldColorFormatKey(view.id);
        if (keywords && formats.ColorCount != 0)
        {
            const ReliefDepthSource relief = renderServices.Views().GetViewWorldReliefDepthSource(view.id);
            const Rendering::PipelineFormatKey prepassFormats =
                relief != ReliefDepthSource::NoPrepass ? renderServices.Views().GetViewPrepassFormatKey(view.id)
                                                       : Rendering::PipelineFormatKey{};
            const uint32_t samples = std::max<uint32_t>(1u, formats.RasterizationSamples);
            if (const uint32_t* prev = m_LastWarmedViewSamples.Find(static_cast<uint64_t>(view.id)))
            {
                if (*prev != samples)
                    sampleCountChanged = true;
            }
            m_LastWarmedViewSamples.InsertOrAssign(static_cast<uint64_t>(view.id), samples);
            views.push_back({*keywords, relief, formats, prepassFormats});
        }
    }
    if (sampleCountChanged && !m_KnownDraws.empty())
    {
        const Rendering::MeshGPURegistry& meshes = renderServices.GetMeshGPURegistry();
        std::erase_if(m_KnownDraws, [this, &meshes](const NotedDraw& draw) {
            if (meshes.Find(draw.Mesh) != nullptr)
                return false;
            m_KnownSet.erase({static_cast<uint64_t>(draw.Mesh), draw.Material});
            return true;
        });
        for (const NotedDraw& draw : m_KnownDraws)
        {
            if (m_Noted.insert({static_cast<uint64_t>(draw.Mesh), draw.Material}).second)
                m_Pending.push_back(draw);
        }
        if (!m_Pending.empty() && !m_EpisodeOpen)
        {
            m_EpisodeOpen = true;
            m_EpisodeStart = std::chrono::steady_clock::now();
            m_EpisodeFrames = 0;
            m_EpisodeDraws = 0;
        }
    }

    if (!m_EpisodeOpen)
        return 0;
    ++m_EpisodeFrames;
    if (m_Pending.empty())
    {
        SettleEpisode(renderServices);
        return 0;
    }
    if (views.empty())
        return 0;

    size_t requested = 0;
    std::erase_if(m_Pending, [this, &renderServices, &views, &requested](const NotedDraw& draw) {
        const bool done = WarmDraw(draw, renderServices, views);
        if (!done)
            return false;
        m_Noted.erase({static_cast<uint64_t>(draw.Mesh), draw.Material});
        if (renderServices.GetMeshGPURegistry().Find(draw.Mesh))
        {
            ++requested;
            m_Awaiting.Insert(draw.Material);
        }
        return true;
    });
    m_EpisodeDraws += static_cast<uint32_t>(requested);
    SettleEpisode(renderServices);
    return requested;
}

void SceneDrawWarm::SettleEpisode(RenderServices& renderServices)
{
    const MaterialSystem& materials = renderServices.Materials();
    std::vector<GUID> built;
    for (const GUID& guid : m_Awaiting)
    {
        const Material* material = materials.Registry().Find(guid);
        if (!material || !materials.Variants().HasPipelineBuildsInFlight(*material))
            built.push_back(guid);
    }
    for (const GUID& guid : built)
        m_Awaiting.Erase(guid);
    if (!m_Pending.empty() || !m_Awaiting.Empty())
        return;
    m_EpisodeOpen = false;
    // An episode that settles in the frame that requested it waited for nothing (a warm draw noted
    // again, a unit spawned with a warm material): no line.
    if (m_EpisodeFrames <= 1)
        return;
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_EpisodeStart).count();
    Logger::Log::Info("Scene draw warm: the pipelines of {} draw(s) are ready {:.0f} ms after the first "
                      "draw was noted, over {} frame(s)",
                      m_EpisodeDraws, ms, m_EpisodeFrames);
}

bool SceneDrawWarm::WarmDraw(const NotedDraw& draw, RenderServices& renderServices, const std::vector<WorldView>& views)
{
    const Rendering::MeshGPURegistry& meshes = renderServices.GetMeshGPURegistry();
    const Rendering::MeshGPUEntry* entry = meshes.Find(draw.Mesh);
    if (!entry)
        return true; // unregistered since it was noted: nothing to warm
    const Material* material = renderServices.Materials().Registry().Find(draw.Material);
    if (!material || !material->GetGraphicsPipelineId().IsValid())
        return false;
    Rendering::MeshGPUEntryBindings bindings{};
    if (!meshes.TryGetDrawableBindings(*entry, bindings))
        return false;
    const bool wantsSmoothNormal =
        Rendering::HasKeyword(material->GetVariantKey().materialKeywords,
                              Rendering::MaterialKeyword::ParallaxSilhouette);
    const Rendering::VertexAttributeFlags bound =
        BoundStreamVertexFlags(*entry, bindings, material->IgnoresVertexColor(), wantsSmoothNormal);
    const bool fades = SceneDrawHasCrossfadeTail(renderServices.GetProfile(), entry->lodCount,
                                                 meshes.CarriesFarTerms(draw.Mesh));
    PipelineVariantCache& variants = renderServices.Materials().Variants();
    const Rendering::FrontFace frontFace = renderServices.GetFrontFace();
    for (const WorldView& view : views)
        for (const SceneColorDrawKey& key :
             EnumerateSceneColorDrawKeys(*material, bound, fades, view.Keywords, view.Relief))
            variants.WarmColorVariant(*material, key.VertexFlags, entry->topology, key.PassKeywords,
                                      frontFace, key.DepthTest, view.Formats);
    if (FilterDepthPassMaterial(DepthPassType::Prepass, material->GetAlphaMode(),
                                Rendering::HasKeyword(material->GetVariantKey().materialKeywords,
                                                      Rendering::MaterialKeyword::Transmission)) ==
        DepthPassMaterialFilter::Draws)
    {
        const EntityDepthHead head = ChooseEntityDepthHead(*material, *entry, bindings, DepthPassType::Prepass,
                                                           kEntityDepthPassKeywords,
                                                           renderServices.GetProfile().IsCompat());
        if (!head.Choice.UseSharedDepth)
            for (const WorldView& view : views)
                variants.WarmPrepassVariant(*material, head.DrawVertexFlags, entry->topology, head.Choice.Keywords,
                                            frontFace, view.PrepassFormats);
        if (fades && DepthPassDrawsCrossfadeTails(DepthPassType::Prepass))
        {
            const DepthSegmentPipelineChoice tail = ChooseDepthSegmentPipeline(
                head.Choice.Keywords, head.Choice.UseSharedDepth, head.Choice.ComposesFragment, true);
            for (const WorldView& view : views)
                variants.WarmPrepassVariant(*material, head.DrawVertexFlags, entry->topology, tail.Keywords,
                                            frontFace, view.PrepassFormats);
        }
    }
    return true;
}

size_t SceneDrawWarm::WarmForSampleCount(RenderServices& renderServices, uint32_t targetSampleCount)
{
    uint32_t samples = targetSampleCount;
    if (samples != 1u && samples != 2u && samples != 4u && samples != 8u)
        samples = 1u;
    std::vector<WorldView> views;
    for (const Rendering::ViewDesc& view : renderServices.Views().GetViews())
    {
        const std::optional<Rendering::MaterialKeyword> keywords =
            renderServices.Views().GetViewDeclaredWorldPassKeywords(view.id);
        Rendering::PipelineFormatKey formats = renderServices.Views().GetViewWorldColorFormatKey(view.id);
        if (keywords && formats.ColorCount != 0)
        {
            formats.RasterizationSamples = static_cast<uint8_t>(samples);
            ReliefDepthSource relief = renderServices.Views().GetViewWorldReliefDepthSource(view.id);
            if (samples == 1u && relief == ReliefDepthSource::PrepassReadableMultisample)
                relief = ReliefDepthSource::PrepassReadable;
            else if (samples > 1u && relief == ReliefDepthSource::PrepassReadable)
                relief = ReliefDepthSource::PrepassReadableMultisample;
            Rendering::PipelineFormatKey prepassFormats =
                relief != ReliefDepthSource::NoPrepass ? renderServices.Views().GetViewPrepassFormatKey(view.id)
                                                       : Rendering::PipelineFormatKey{};
            prepassFormats.RasterizationSamples = static_cast<uint8_t>(samples);
            views.push_back({*keywords, relief, formats, prepassFormats});
        }
    }
    if (views.empty() || m_KnownDraws.empty())
        return 0;

    const Rendering::MeshGPURegistry& meshes = renderServices.GetMeshGPURegistry();
    std::erase_if(m_KnownDraws, [this, &meshes](const NotedDraw& draw) {
        if (meshes.Find(draw.Mesh) != nullptr)
            return false;
        m_KnownSet.erase({static_cast<uint64_t>(draw.Mesh), draw.Material});
        return true;
    });

    size_t requested = 0;
    for (const NotedDraw& draw : m_KnownDraws)
    {
        if (WarmDraw(draw, renderServices, views))
        {
            ++requested;
            m_Awaiting.Insert(draw.Material);
        }
        else if (m_Noted.insert({static_cast<uint64_t>(draw.Mesh), draw.Material}).second)
        {
            m_Pending.push_back(draw);
        }
    }
    if ((requested > 0 || !m_Pending.empty()) && !m_EpisodeOpen)
    {
        m_EpisodeOpen = true;
        m_EpisodeStart = std::chrono::steady_clock::now();
        m_EpisodeFrames = 0;
        m_EpisodeDraws = static_cast<uint32_t>(requested);
    }
    else if (requested > 0)
    {
        m_EpisodeDraws += static_cast<uint32_t>(requested);
    }
    return requested;
}

} // namespace GameEngine::Engine::Renderer
