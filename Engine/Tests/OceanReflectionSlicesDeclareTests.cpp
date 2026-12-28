// The water surface keeps writing the screen-space reflection slices the world pass started, so the
// reflections replace the water's own reflection: with reflections active its pass attaches the
// three slices the world pass wrote, at the world pass's locations, loaded and stored, and with
// reflections off it attaches none, and it draws with the program that writes them. The
// reflections trace from the depth with the water in it, and march a pyramid built from that
// same depth. A water body that is not drawn declares no ocean pass, above and below the sea.
// Part of RenderPipelineDeclareTests.
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/DepthResolveNode.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/Nodes/FullscreenShaderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ScreenSpaceReflectionsNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/VolumetricFogNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Matrix4x4.h"
#include "Ocean/OceanRenderFeature.h"
#include "Ocean/OceanRenderNode.h"
#include "Ocean/OceanSurfaceMaterial.h"
#include "HeldPipelineBuilds.h"
#include "RGPassQuery.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RendererProfile.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "SharedHeadlessDevice.h"
#include "Types/StringUtils.h"
#include "StagedTestPaths.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Engine::Renderer::Pipeline;
namespace RGQuery = GameEngine::Testing::RGQuery;

namespace
{
struct FramePools
{
    RenderGraph::RGResourcePool Persistent;
    RenderGraph::RGTransientPool Transient;
    RenderGraph::RGUploadRing Ring;
    explicit FramePools(IDevice* d) : Persistent(d), Transient(d), Ring(d, 2, 262144) {}
};

TextureDesc TargetDesc(TextureFormat format, uint32_t usage)
{
    TextureDesc d{};
    d.width = 64;
    d.height = 64;
    d.depth = 1;
    d.mipLevels = 1;
    d.arrayLayers = 1;
    d.sampleCount = 1;
    d.format = static_cast<uint32_t>(format);
    d.usage = usage;
    return d;
}

struct WaterSliceDecl
{
    bool SurfaceDrawn = false;  // an OceanSurface pass was declared
    bool SurfaceReadsSceneGrab = false; // the OceanSurface pass samples the view's scene grab
    std::string SurfaceSampled;         // the names the OceanSurface pass samples, for a failure message
    std::set<std::string> OceanPasses;  // the passes whose name starts with "Ocean", over every frame declared
    bool SlicesWritten = false; // the world pass published the three written slices
    uint32_t SlicesAttached = 0;
    bool LoadedAndStored = true;
    bool AtTheWorldLocations = true;
    bool ReflectionsDeclared = false;           // a reflection pass reads anything
    bool ReflectionsReadPostOceanDepth = false; // a reflection pass samples the depth with the water
    bool ReflectionsReadPreOceanDepth = false;  // a reflection pass samples the depth without it
    std::set<std::string> CloudPassesReadingSceneDepth;
    bool CustomCloudDepthPreserved = false;
    bool DistinctTracedDepth = false;
    std::set<std::string> CloudPassesReadingTracedDepth;
    // The reflection pyramid (View.SSRHiZ): built this frame, the name of the depth its build reads,
    // and whether every pass that wrote that depth ran after the last write of the view depth.
    bool PyramidBuilt = false;
    std::string PyramidSource;
    bool PyramidSourceAfterLastDepthWrite = false;
    bool PyramidUsesPublishedDepth = false;
    bool IntersectSamplesPyramidSource = false;
    bool FogSamplesPyramidSource = false;
    uint32_t PostWorldResolves = 0;
    // The surface registrations for the world pass's keywords, with and without the slices keyword.
    bool SlicesProgramRegistered = false;
    bool ColorOnlyProgramRegistered = false;
    int SlicesProgramHighestLocation = -1; // the highest color location its fragment stage writes
};

// The highest color location the fragment stage of `material` writes, or -1 with no color output.
int HighestFragmentColorLocation(const GameEngine::Engine::Renderer::Material& material)
{
    const auto& meta = material.GetShaderMeta();
    if (!meta)
        return -1;
    const auto fs = meta->Stages.find("fs");
    if (fs == meta->Stages.end())
        return -1;
    int highest = -1;
    for (const auto& output : fs->second.Outputs)
        if (!output.Builtin)
            highest = std::max(highest, static_cast<int>(output.Location));
    return highest;
}

RenderPipelineBlueprint::Pass Step(const char* id, const char* type, const char* json)
{
    RenderPipelineBlueprint::Pass p;
    p.id = id;
    p.type = type;
    p.enabled = true;
    p.perView = true;
    p.passJson = json;
    return p;
}

/// WorldRender + OceanRender over one single-sample view looking at a water body, with screen-space
/// reflections active or not for the view; with `withReflectionsNode`, the reflections node after
/// the water as in the shipped ForwardPlus graph; with `withFog`, the volumetric fog after the
/// reflections, active for the view.
class WaterReflectionSlices
{
  public:
    using WaterBodyBox = GameEngine::Ocean::OceanRenderFeature::WaterBodyBox;
    // Before Up: the camera's height above the sea level and the water bodies, confining the surface
    // or not. Without it the camera is 50 m up and one drawn body confines the surface.
    void SetWater(float cameraY, std::vector<WaterBodyBox> bodies, bool confineSurface)
    {
        m_CameraY = cameraY;
        m_Bodies = std::move(bodies);
        m_BodiesConfineSurface = confineSurface;
    }

    bool Up(IDevice* device, bool reflectionsActive, bool withReflectionsNode = false, bool waterInView = true,
            bool withFog = false)
    {
        m_Device = device;
        m_WithReflectionsNode = withReflectionsNode;
        m_WaterInView = waterInView;
        m_WithFog = withFog;
        m_Rs = std::make_unique<RenderServices>();
        if (!m_Rs->Initialize(device))
            return false;
        // The ocean surface material compiles through the real composer from the staged shader
        // mirror; without it the surface never draws.
        Rendering::MaterialBuildContext mbc{};
        mbc.AdapterShaderDir = GameEngine::TestPaths::StagedRenderingShadersDir();
        mbc.CacheRoot = std::filesystem::temp_directory_path() / "ge_ocean_reflection_slices_cache";
        mbc.IncludeDirs = {mbc.AdapterShaderDir};
        mbc.PackageShaderDirs = {mbc.AdapterShaderDir};
        m_Rs->Materials().SetMaterialBuildContext(mbc);
        // Looking along +Z from 50 m above the sea at water 150 m ahead.
        const Mathematics::Matrix4x4 view = Mathematics::Matrix4x4::LookAt(
            Mathematics::Vector3(0.0f, m_CameraY, 0.0f), Mathematics::Vector3(0.0f, m_CameraY, 1.0f),
            Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        const Mathematics::Matrix4x4 projection =
            Mathematics::Matrix4x4::PerspectiveReverseZ(1.0471976f, 1.0f, 0.5f, 600.0f);
        const Mathematics::Matrix4x4 viewProj = projection * view;
        CameraData camera{};
        camera.view = view;
        camera.proj = projection;
        camera.viewProj = viewProj;
        camera.cameraPos.y = m_CameraY;
        const CameraId cam = m_Rs->Views().AllocateCamera("WaterSlicesCam");
        m_Rs->Views().SetCameraData(cam, ::GameEngine::Tests::TestCameraWithEye(camera), {0.5f, 600.0f});
        m_View = m_Rs->Views().AllocateView("WaterSlicesView", cam);
        m_Rs->Views().SetViewRenderLayerMask(m_View, GameEngine::Rendering::RenderLayerMask::Default());
        Rendering::ViewClearConfig clear{};
        clear.clearColor = true;
        clear.clearDepth = true;
        m_Rs->Views().SetViewTargets(m_View, 0, 0, 0, clear);
        PostProcessSettings pp{};
        pp.SSSRIntensity = reflectionsActive ? 1.0f : 0.0f;
        pp.VolumetricFogIntensity = withFog ? 1.0f : 0.0f;
        pp.VolumetricFogDensity = 0.02f;
        m_Rs->Views().SetViewPostProcessOverride(m_View, pp);

        auto& ocean = m_Rs->EnsureFeature<GameEngine::Ocean::OceanRenderFeature>();
        if (!ocean.Initialize(device))
            return false;
        ocean.SetHasOcean(true);
        // The underwater look is on, so a camera below the sea level is under the water.
        auto params = ocean.GetParams();
        params.Underwater = 1u;
        ocean.SetParams(params);
        WaterBodyBox water{};
        // In front of the camera, or behind it when the view must not see water.
        water.CenterXZ.y = waterInView ? 150.0f : -150.0f;
        water.HalfExtentXZ.x = 40.0f;
        water.HalfExtentXZ.y = 40.0f;
        if (m_Bodies.empty())
            ocean.SetWaterBodies({water}, true);
        else
            ocean.SetWaterBodies(m_Bodies, m_BodiesConfineSurface);
        m_Rs->EnsureFeature<ImageBasedLightingFeature>().Initialize(device);

        return m_Registry.Register(
                   "DepthResolve", [] { return std::make_unique<Nodes::DepthResolveNode>(); }, true) &&
               m_Registry.Register(
                   "ViewParamsUpload", [] { return std::make_unique<Nodes::ViewParamsUploadNode>(); }, true) &&
               m_Registry.Register(
                   "ScreenSpaceReflections", [] { return std::make_unique<Nodes::ScreenSpaceReflectionsNode>(); },
                   true) &&
               m_Registry.Register(
                   "WorldRender", [] { return std::make_unique<Nodes::WorldRenderNode>(); }, true) &&
               m_Registry.Register(
                   "VolumetricFog", [] { return std::make_unique<Nodes::VolumetricFogNode>(); }, true) &&
               m_Registry.Register(
                   "FullscreenShader", [] { return std::make_unique<Nodes::FullscreenShaderNode>(); }, true) &&
               m_Registry.Register(
                   "TemporalFullscreenShader", [] { return std::make_unique<Nodes::TemporalFullscreenShaderNode>(); },
                   true) &&
               m_Registry.Register(
                   "OceanRender", [] { return std::make_unique<GameEngine::Ocean::OceanRenderNode>(); }, true);
    }

    // The first frame registers the ocean's surface contributor and its material may compile over a
    // few frames: declare until the surface draws, or a bounded number of frames when it never does.
    // The graph frames are numbered from `firstFrame`.
    WaterSliceDecl Declare(uint64_t firstFrame = 0, bool probeClouds = false, bool publishTracedDepth = false)
    {
        RenderPipelineBlueprint bp;
        bp.pipelineName = "WaterReflectionSlices";
        bp.passes.push_back(Step("ViewParams", "ViewParamsUpload", R"({"id":"ViewParams","type":"ViewParamsUpload"})"));
        // The view depth resolved before the water draws, as in the shipped graph.
        bp.passes.push_back(Step("DepthResolve", "DepthResolve", R"({"id":"DepthResolve","type":"DepthResolve"})"));
        // A distinct texture stands in for traced primary hits on devices without ray queries.
        if (publishTracedDepth)
            bp.passes.push_back(Step("PrimaryDepth", "DepthResolve",
                R"({"output":"View.PathTracingCloudDepth","poolName":"WaterSlices.PrimaryDepth.View"})"));
        const bool includeOcean = !probeClouds || m_WaterInView;
        if (includeOcean)
            bp.passes.push_back(Step("Ocean", "OceanRender", R"({"id":"Ocean","type":"OceanRender"})"));
        bp.passes.push_back(Step("World", "WorldRender", R"({"id":"World","type":"WorldRender"})"));
        if (includeOcean)
            bp.passes.push_back(Step("OceanUnderwater", "OceanRender",
                                     R"({"id":"OceanUnderwater","type":"OceanRender","mode":"underwater"})"));
        bp.worldColorResolveTargetRef = "SceneColor";
        bp.resources.push_back(
            {"SceneColor",
             R"({"kind":"texture","scope":"perView","format":"R16G16B16A16_FLOAT","extent":{"scale":[1,1]},"usage":["renderTarget","shaderResource"]})"});
        if (m_WithReflectionsNode)
        {
            bp.passes.push_back(
                Step("Sssr", "ScreenSpaceReflections",
                     R"({"id":"Sssr","type":"ScreenSpaceReflections","input":"SceneColor","output":"HDRSSSR"})"));
            bp.resources.push_back(
                {"HDRSSSR",
                 R"({"kind":"texture","scope":"perView","format":"R16G16B16A16_FLOAT","extent":{"scale":[1,1]},"usage":["renderTarget","shaderResource","unorderedAccess"]})"});
            bp.outputs.push_back({"FinalColor", "HDRSSSR"});
        }
        else
            bp.outputs.push_back({"FinalColor", "SceneColor"});
        if (m_WithFog)
            bp.passes.push_back(Step("Fog", "VolumetricFog",
                                     m_WithReflectionsNode
                                         ? R"({"id":"Fog","type":"VolumetricFog","output":"HDRSSSR"})"
                                         : R"({"id":"Fog","type":"VolumetricFog","output":"SceneColor"})"));
        if (probeClouds)
        {
            // Only the depth binding matters here. Declare the real shader packages under independent
            // pass names and discard the recording before any draws with these partial bindings.
            const auto probe = [&](const char* id, const char* package, const char* input, bool temporal = false) {
                bp.resources.push_back(
                    {id, R"({"kind":"texture","scope":"perView","format":"R16G16B16A16_FLOAT","extent":{"scale":[1,1]},"usage":["renderTarget","shaderResource"]})"});
                const char* type = temporal ? "TemporalFullscreenShader" : "FullscreenShader";
                std::string json = std::string(R"({"shaderPkg":"Shaders/)") + package +
                                   R"(.shaderpkg","inputs":{"uDepth":")" + input + R"("},"output":")" + id + '"';
                if (temporal)
                    json += R"(,"temporalHistory":{"binding":"uHistory"})";
                json += '}';
                bp.passes.push_back(Step(id, type, json.c_str()));
            };
            probe("CloudMarch", "volumetric_clouds_march", "View.DepthResolved");
            probe("CloudResolve", "volumetric_clouds_resolve", "View.DepthResolved", true);
            probe("CloudComposite", "volumetric_clouds_composite", "View.DepthResolved");
            probe("CloudLayer", "atmospheric_cloud_layer", "View.DepthResolved");
            probe("CloudCustom", "volumetric_clouds_composite", "View.Depth");
        }
        RenderPipelineInstance instance(*m_Rs, m_Registry);
        instance.SetBlueprint(bp);
        constexpr uint32_t kMaxFrames = 30;
        WaterSliceDecl last;
        std::set<std::string> oceanPasses;
        for (uint32_t i = 0; i < kMaxFrames && !(m_WaterInView ? last.SurfaceDrawn : last.ReflectionsDeclared); ++i)
        {
            last = DeclareOneFrame(instance, firstFrame + i, probeClouds);
            oceanPasses.insert(last.OceanPasses.begin(), last.OceanPasses.end());
            if (!includeOcean)
                break;
        }
        last.OceanPasses = oceanPasses;
        // The surface registers one program per set of its pass keywords on first use: the
        // registrations present are the programs it drew with.
        auto worldKeywords = MaterialKeyword::None;
        if (const auto kw = m_Rs->GetWorldPassKeywords(m_View))
            worldKeywords = *kw;
        auto& registry = m_Rs->Materials().Registry();
        const MaterialKeyword colorOnly = worldKeywords & ~MaterialKeyword::SSSRNormalRoughness;
        const GameEngine::Engine::Renderer::Material* slices =
            registry.Find(GameEngine::Ocean::OceanSurfaceMaterialGuid(colorOnly | MaterialKeyword::SSSRNormalRoughness));
        last.SlicesProgramRegistered = slices != nullptr;
        last.ColorOnlyProgramRegistered = registry.Find(GameEngine::Ocean::OceanSurfaceMaterialGuid(colorOnly)) != nullptr;
        if (slices)
            last.SlicesProgramHighestLocation = HighestFragmentColorLocation(*slices);
        return last;
    }

    void Down()
    {
        if (!m_Rs)
            return;
        m_Device->WaitForIdle();
        m_Rs->Shutdown();
    }

  private:
    WaterSliceDecl DeclareOneFrame(RenderPipelineInstance& instance, uint64_t index, bool probeClouds)
    {
        WaterSliceDecl out;
        FramePools pools(m_Device);
        RenderGraph::RGFrame frame(m_Device, &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(index);
        const RenderGraph::RGTexture color = frame.ImportPersistentTexture(
            "WS.Color",
            TargetDesc(TextureFormat::R16G16B16A16_FLOAT,
                       static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource)));
        const RenderGraph::RGTexture depth = frame.ImportPersistentTexture(
            "WS.Depth",
            TargetDesc(TextureFormat::D32_FLOAT,
                       static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource)));
        m_Rs->BeginWorldDrawFrame();
        m_Rs->BuildWorldBatchKeys();
        const std::vector<ViewTargetsRG> targets = {ViewTargetsRG{m_View, color, depth, {}}};
        const std::vector<Rendering::ViewDesc> views(m_Rs->Views().GetViews().begin(),
                                                     m_Rs->Views().GetViews().end());
        instance.Declare(frame, targets, views);

        const RenderGraph::RGGraph& g = frame.Graph();
        RenderGraph::RGPassId surface{};
        for (const RenderGraph::RGAccessRecord& a : g.Accesses())
        {
            const char* pn = g.PassName(a.Pass);
            const char* rn = g.ResourceName(a.Resource);
            if (!pn || !rn)
                continue;
            const std::string pass(pn), resource(rn);
            const bool sampled = a.Access == RenderGraph::RGAccess::Sampled ||
                                 a.Access == RenderGraph::RGAccess::SampledCompute;
            if (pass.rfind("Ocean", 0) == 0)
                out.OceanPasses.insert(pass);
            if (pass.find("OceanSurface") != std::string::npos)
            {
                out.SurfaceDrawn = true;
                surface = a.Pass;
                // The surface declares its textures from the vertex stage on (the cascades displace it).
                const bool surfaceSampled = sampled || a.Access == RenderGraph::RGAccess::SampledVertex;
                if (surfaceSampled)
                    out.SurfaceSampled += resource + ' ';
                if (surfaceSampled && resource == "OceanSceneGrab.View" + std::to_string(m_View))
                    out.SurfaceReadsSceneGrab = true;
            }
            // The reflection passes carry the blueprint step's id.
            const bool reflectionPass = pass.find(".Sssr.") != std::string::npos;
            if (reflectionPass)
                out.ReflectionsDeclared = true;
            if (sampled && reflectionPass && resource.find("DepthResolved") != std::string::npos)
            {
                if (resource.find("DepthResolvedPostOcean") != std::string::npos)
                    out.ReflectionsReadPostOceanDepth = true;
                else
                    out.ReflectionsReadPreOceanDepth = true;
            }
        }
        const auto* resources = instance.FrameResourcesFor(&frame);
        RenderGraph::RGTexture publishedDepth{};
        if (resources)
            if (const auto it = resources->Textures.find({m_View, Names::View::DepthResolvedPostOcean});
                it != resources->Textures.end())
                publishedDepth = it->second;
        if (probeClouds)
        {
            RenderGraph::RGTexture tracedDepth{};
            if (resources)
                if (const auto it = resources->Textures.find({m_View, "View.PathTracingCloudDepth"});
                    it != resources->Textures.end())
                    tracedDepth = it->second;
            out.DistinctTracedDepth = tracedDepth.IsValid() && publishedDepth.IsValid() &&
                                      tracedDepth.Id != publishedDepth.Id;
            auto sceneDepth = publishedDepth;
            if (!m_WaterInView && resources)
                if (const auto it = resources->Textures.find({m_View, Names::View::DepthResolved});
                    it != resources->Textures.end())
                    sceneDepth = it->second;
            for (const auto& a : g.Accesses())
            {
                const char* pass = g.PassName(a.Pass);
                if (!pass || a.Access != RenderGraph::RGAccess::Sampled)
                    continue;
                for (const char* id : {"CloudMarch", "CloudResolve", "CloudComposite", "CloudLayer"})
                {
                    if (!RGQuery::Matches(pass, RGQuery::Family{id}))
                        continue;
                    if (sceneDepth.IsValid() && a.Resource == sceneDepth.Id)
                        out.CloudPassesReadingSceneDepth.insert(id);
                    if (tracedDepth.IsValid() && a.Resource == tracedDepth.Id)
                        out.CloudPassesReadingTracedDepth.insert(id);
                }
                if (a.Resource == depth.Id && RGQuery::Matches(pass, RGQuery::Family{"CloudCustom"}))
                    out.CustomCloudDepthPreserved = true;
            }
            frame.DiscardRecordedPasses();
            return out;
        }
        DescribeReflectionPyramid(g, depth, publishedDepth, out);
        // The world pass's slice locations (ReflectionsProvider): normal 1, weight 2, radiance 3.
        const std::pair<const char*, uint32_t> slices[] = {{"View.NormalRoughness.Written", 1u},
                                                           {"View.SSRSpecularWeight.Written", 2u},
                                                           {"View.SSRSpecularRadiance.Written", 3u}};
        out.SlicesWritten = resources != nullptr;
        for (const auto& [name, location] : slices)
        {
            RenderGraph::RGTexture slice{};
            if (resources)
                if (const auto it = resources->Textures.find({m_View, name}); it != resources->Textures.end())
                    slice = it->second;
            if (!slice.IsValid())
            {
                out.SlicesWritten = false;
                continue;
            }
            for (const auto& att : frame.Attachments())
            {
                if (!out.SurfaceDrawn || att.Pass != surface || att.IsDepth || att.Tex != slice.Id)
                    continue;
                ++out.SlicesAttached;
                out.LoadedAndStored &= att.Ops.Load == RenderGraph::RGLoadOp::Load &&
                                       att.Ops.Store == RenderGraph::RGStoreOp::Store;
                out.AtTheWorldLocations &= att.Slot == location;
            }
        }
        frame.MarkOutput(color);
        frame.Execute();
        m_Device->WaitForIdle();
        return out;
    }

    // The pyramid's build: the depth it reads, and the passes that wrote that depth against the
    // last write of the view depth ("WS.Depth"). Passes are numbered in declaration order.
    static void DescribeReflectionPyramid(const RenderGraph::RGGraph& g, RenderGraph::RGTexture depth,
                                          RenderGraph::RGTexture publishedDepth, WaterSliceDecl& out)
    {
        const auto nameOf = [&](RenderGraph::RGResourceId id) {
            const char* n = g.ResourceName(id);
            return std::string(n ? n : "");
        };
        RenderGraph::RGPassId lastDepthWrite = 0;
        bool depthWritten = false;
        std::set<RenderGraph::RGPassId> depthReaders;
        std::vector<RenderGraph::RGPassId> pyramidPasses;
        for (const RenderGraph::RGAccessRecord& a : g.Accesses())
        {
            const std::string resource = nameOf(a.Resource);
            if (a.Resource == depth.Id && a.Access == RenderGraph::RGAccess::DepthWrite)
            {
                lastDepthWrite = depthWritten ? std::max(lastDepthWrite, a.Pass) : a.Pass;
                depthWritten = true;
            }
            if (a.Resource == depth.Id && a.Access == RenderGraph::RGAccess::Sampled)
                depthReaders.insert(a.Pass);
            if (a.Access == RenderGraph::RGAccess::StorageWrite && resource.find("SSRHiZ") != std::string::npos)
                pyramidPasses.push_back(a.Pass);
        }
        out.PyramidBuilt = !pyramidPasses.empty();
        RenderGraph::RGResourceId source = RenderGraph::kInvalidId;
        for (const RenderGraph::RGAccessRecord& a : g.Accesses())
        {
            const bool pyramidPass =
                std::find(pyramidPasses.begin(), pyramidPasses.end(), a.Pass) != pyramidPasses.end();
            // The pyramid build samples its depth source; it reads its own mips as storage.
            const bool sampled = a.Access == RenderGraph::RGAccess::Sampled ||
                                 a.Access == RenderGraph::RGAccess::SampledCompute;
            if (pyramidPass && sampled && nameOf(a.Resource).find("SSRHiZ") == std::string::npos)
                source = a.Resource;
        }
        if (source == RenderGraph::kInvalidId)
            return;
        out.PyramidSource = nameOf(source);
        out.PyramidUsesPublishedDepth = publishedDepth.IsValid() && source == publishedDepth.Id;
        std::set<RenderGraph::RGPassId> postWorldWriters;
        bool sourceWritten = false;
        bool afterLastDepthWrite = depthWritten;
        for (const RenderGraph::RGAccessRecord& a : g.Accesses())
        {
            if (a.Pass > lastDepthWrite && depthReaders.contains(a.Pass) && RenderGraph::IsWrite(a.Access) &&
                nameOf(a.Resource).find("DepthResolved") != std::string::npos)
                postWorldWriters.insert(a.Pass);
            if (a.Resource != source)
                continue;
            if (RenderGraph::IsWrite(a.Access))
            {
                sourceWritten = true;
                afterLastDepthWrite &= a.Pass > lastDepthWrite && depthReaders.contains(a.Pass);
            }
            const char* pn = g.PassName(a.Pass);
            const bool sampled = a.Access == RenderGraph::RGAccess::Sampled ||
                                 a.Access == RenderGraph::RGAccess::SampledCompute;
            if (sampled && pn)
            {
                if (RGQuery::Matches(pn, RGQuery::Family{"Sssr"}) && RGQuery::Matches(pn, RGQuery::Family{"Intersect"}))
                    out.IntersectSamplesPyramidSource = true;
                if (RGQuery::Matches(pn, RGQuery::Subtree{"VolumetricFog"}))
                    out.FogSamplesPyramidSource = true;
            }
        }
        out.PostWorldResolves = static_cast<uint32_t>(postWorldWriters.size());
        out.PyramidSourceAfterLastDepthWrite = sourceWritten && afterLastDepthWrite;
    }

    IDevice* m_Device = nullptr;
    float m_CameraY = 50.0f;
    std::vector<WaterBodyBox> m_Bodies;
    bool m_BodiesConfineSurface = true;
    bool m_WithReflectionsNode = false;
    bool m_WaterInView = true;
    bool m_WithFog = false;
    std::unique_ptr<RenderServices> m_Rs;
    RenderPipelineNodeRegistry m_Registry;
    Rendering::ViewId m_View{};
};
} // namespace

// The water keeps writing the reflection slices the world pass started. Compatibility water writes
// none: its surface has no cooked reflection variant, so the world pass's slices stay under it.
TEST(RenderPipelineDeclareTests, WaterSurfaceKeepsWritingTheReflectionSlices)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    WaterReflectionSlices withReflections;
    ASSERT_TRUE(withReflections.Up(device, true));
    const WaterSliceDecl on = withReflections.Declare();
    withReflections.Down();
    ASSERT_TRUE(on.SurfaceDrawn) << "positive control: the water surface must draw";
    ASSERT_TRUE(on.SlicesWritten) << "positive control: the world pass must write the slices";
    if (Rendering::RendererProfile::FromCapabilities(device->GetCapabilities()).IsCompat())
    {
        EXPECT_EQ(on.SlicesAttached, 0u) << "compatibility water writes no reflection slice: the world pass's stay";
        return;
    }
    EXPECT_EQ(on.SlicesAttached, 3u) << "the water must attach the normal, weight and radiance slices";
    EXPECT_TRUE(on.LoadedAndStored) << "the slices hold what the world pass wrote: load and store them";
    EXPECT_TRUE(on.AtTheWorldLocations) << "the water writes the slices at the world pass's locations";

    WaterReflectionSlices withoutReflections;
    ASSERT_TRUE(withoutReflections.Up(device, false));
    const WaterSliceDecl off = withoutReflections.Declare();
    withoutReflections.Down();
    ASSERT_TRUE(off.SurfaceDrawn) << "positive control: the water surface must draw without reflections";
    EXPECT_EQ(off.SlicesAttached, 0u) << "without reflections the water attaches no slice";
}

// The pass attaches the slices only when the surface draws with the program that writes them: the
// surface's registration for its pass keywords carries the slices keyword, and its fragment stage
// writes locations 1 to 3. A surface that drew the color-only program would leave the slices'
// clear values under the water, and the reflections would skip it. Compatibility water draws the
// color-only program.
TEST(RenderPipelineDeclareTests, WaterSurfaceDrawsTheProgramThatWritesTheSlices)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    WaterReflectionSlices withReflections;
    ASSERT_TRUE(withReflections.Up(device, true));
    const WaterSliceDecl on = withReflections.Declare();
    withReflections.Down();
    ASSERT_TRUE(on.SurfaceDrawn) << "positive control: the water surface must draw";
    if (Rendering::RendererProfile::FromCapabilities(device->GetCapabilities()).IsCompat())
    {
        EXPECT_TRUE(on.ColorOnlyProgramRegistered) << "compatibility water draws the color-only program";
        EXPECT_FALSE(on.SlicesProgramRegistered) << "compatibility water has no cooked slices program";
        return;
    }
    ASSERT_EQ(on.SlicesAttached, 3u) << "positive control: the pass must attach the slices";
    EXPECT_TRUE(on.SlicesProgramRegistered) << "the surface must register the program with the slices keyword";
    EXPECT_FALSE(on.ColorOnlyProgramRegistered) << "with the slices attached the surface must not draw the color-only program";
    EXPECT_EQ(on.SlicesProgramHighestLocation, 3) << "the slices program must write locations 1 to 3";

    WaterReflectionSlices withoutReflections;
    ASSERT_TRUE(withoutReflections.Up(device, false));
    const WaterSliceDecl off = withoutReflections.Declare();
    withoutReflections.Down();
    ASSERT_TRUE(off.SurfaceDrawn) << "positive control: the water surface must draw without reflections";
    EXPECT_TRUE(off.ColorOnlyProgramRegistered) << "without reflections the surface draws the color-only program";
    EXPECT_FALSE(off.SlicesProgramRegistered) << "without reflections the surface registers no slices program";
}

// The water is not in the depth the prepass resolves: a reflection traced from that depth starts at
// the seabed or the sky under the water, and the composite skips sky pixels. The reflections read
// the depth the ocean's step resolves after the surface when the water draws.
TEST(RenderPipelineDeclareTests, ReflectionsTraceFromTheDepthWithTheWater)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WaterReflectionSlices rig;
    ASSERT_TRUE(rig.Up(device, true, true));
    const WaterSliceDecl decl = rig.Declare();
    rig.Down();
    ASSERT_TRUE(decl.SurfaceDrawn) << "positive control: the water surface must draw";
    ASSERT_TRUE(decl.ReflectionsDeclared) << "positive control: the reflections must declare";
    EXPECT_TRUE(decl.ReflectionsReadPostOceanDepth)
        << "the reflections must sample View.DepthResolvedPostOcean when the water draws";
    EXPECT_FALSE(decl.ReflectionsReadPreOceanDepth)
        << "the reflections must not trace from the depth without the water";
}

TEST(RenderPipelineDeclareTests, CloudsStopAtTheWaterSurfaceAndRespectExplicitDepth)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    for (bool water : {false, true})
    {
        SCOPED_TRACE(water);
        WaterReflectionSlices rig;
        ASSERT_TRUE(rig.Up(device, false, false, water));
        const auto decl = rig.Declare(0, true);
        rig.Down();
        ASSERT_EQ(decl.SurfaceDrawn, water);
        const std::set<std::string> expected = {"CloudMarch", "CloudResolve", "CloudComposite", "CloudLayer"};
        EXPECT_EQ(decl.CloudPassesReadingSceneDepth, expected);
        EXPECT_TRUE(decl.CustomCloudDepthPreserved);
    }
}

TEST(RenderPipelineDeclareTests, CloudsPreferTracedPrimaryDepthOverRasterOceanDepth)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WaterReflectionSlices rig;
    ASSERT_TRUE(rig.Up(device, false, false, true));
    const auto decl = rig.Declare(0, /*probeClouds=*/true, /*publishTracedDepth=*/true);
    rig.Down();
    ASSERT_TRUE(decl.SurfaceDrawn);
    ASSERT_TRUE(decl.DistinctTracedDepth);
    const std::set<std::string> expected = {"CloudMarch", "CloudResolve", "CloudComposite", "CloudLayer"};
    EXPECT_EQ(decl.CloudPassesReadingTracedDepth, expected);
    EXPECT_TRUE(decl.CloudPassesReadingSceneDepth.empty());
    EXPECT_TRUE(decl.CustomCloudDepthPreserved);
}

// An editor view may turn clouds on after the pipeline's startup requests. Hold the builds
// across a declaration, then release them without changing the view or its cloud settings.
TEST(RenderPipelineDeclareTests, EditorCloudActivationWaitsOffThreadAndRetriesWithoutPublishingUnwrittenInputs)
{
    const auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    RenderServices rs;
    ASSERT_TRUE(rs.Initialize(device.get()));
    const auto camera = rs.Views().AllocateCamera("CloudCamera");
    CameraData data{};
    data.view = Mathematics::Matrix4x4::Identity();
    data.proj = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0471976f, 1.0f, 0.5f, 600.0f);
    data.viewProj = data.proj;
    rs.Views().SetCameraData(camera, ::GameEngine::Tests::TestCameraWithEye(data), {0.5f, 600.0f});
    const auto view = rs.Views().AllocateView("CloudView", camera, ViewPurpose::EditorScene,
                                               ViewParticipation::OnDemand);
    rs.Views().SetViewRenderLayerMask(view, GameEngine::Rendering::RenderLayerMask::Default());
    rs.Views().SetViewTargets(view, 0, 0, 0, {});
    PostProcessSettings settings{};
    settings.CloudsDensityMultiplier = 1.0f;
    settings.CloudsRadius = 5000.0f;
    settings.CloudsThickness = 500.0f;
    ASSERT_TRUE(settings.IsVolumetricCloudsActive());
    rs.Views().SetViewPostProcessOverride(view, settings);

    RenderPipelineNodeRegistry registry;
    Nodes::RegisterEngineNodeTypes(registry);
    RenderPipelineBlueprint bp;
    bp.pipelineName = "CloudActivation";
    bp.passes.push_back(Step("Params", "VolumetricCloudsParamsUpload", R"({"buffer":"CloudParams"})"));
    bp.passes.push_back(Step("Fields", "VolumetricCloudsVolume", R"({"nearField":"CustomField"})"));
    bp.passes.push_back(Step("Lighting", "VolumetricCloudsWorldCoupling", R"({"nearField":"CustomField"})"));
    // The test only declares the depth and cloud dependencies. Discard these partial bindings before execution.
    bp.passes.push_back(Step("March", "FullscreenShader",
        R"({"shaderPkg":"Shaders/volumetric_clouds_march.shaderpkg","inputs":{"uNearField":"CustomField","uDepth":"View.DepthResolved"},"output":"MarchColor"})"));
    bp.passes.push_back(Step("Temporal", "TemporalFullscreenShader",
        R"({"shaderPkg":"Shaders/volumetric_clouds_resolve.shaderpkg","inputs":{"uMarch":"MarchColor","uDepth":"View.DepthResolved"},"temporalHistory":{"binding":"uHistory"},"output":"TemporalColor","stitchWhenSkipped":false})"));
    bp.passes.push_back(Step("Mask", "FullscreenShader",
        R"({"shaderPkg":"Shaders/volumetric_clouds_front_mask.shaderpkg","inputs":{"uClouds":"TemporalColor"},"output":"CloudFrontMask"})"));
    bp.passes.push_back(Step("Composite", "FullscreenShader",
        R"({"shaderPkg":"Shaders/volumetric_clouds_composite.shaderpkg","inputs":{"uClouds":"TemporalColor","uSceneColor":"View.Color"},"passthroughInput":"uSceneColor","output":"CompositeColor"})"));
    // Both stages have a real producer and target but no parameter buffer. Neither a fresh
    // allocation nor the single input of the mask is a valid result of a declined draw.
    bp.passes.push_back(Step("MissingParams", "FullscreenShader",
        R"({"shaderPkg":"Shaders/volumetric_clouds_march.shaderpkg","inputs":{"uNearField":"CustomField","uDepth":"View.DepthResolved"},"buffers":{"CloudParams":"Missing"},"output":"UnwrittenMarch"})"));
    bp.passes.push_back(Step("MissingMaskParams", "FullscreenShader",
        R"({"shaderPkg":"Shaders/volumetric_clouds_front_mask.shaderpkg","inputs":{"uClouds":"TemporalColor"},"buffers":{"CloudParams":"Missing"},"output":"UnwrittenMask"})"));
    for (const char* name : {"MarchColor", "TemporalColor", "CloudFrontMask", "CompositeColor",
                              "UnwrittenMarch", "UnwrittenMask"})
        bp.resources.push_back(
            {name, R"({"kind":"texture","scope":"perView","format":"R16G16B16A16_FLOAT","extent":{"scale":[1,1]},"usage":["renderTarget","shaderResource"]})"});
    bp.outputs = {{"FinalColor", "CompositeColor"}, {"History", "TemporalColor"}, {"Mask", "CloudFrontMask"},
                  {"Sky", "CloudPanorama"}, {"BadMarch", "UnwrittenMarch"}, {"BadMask", "UnwrittenMask"}};
    {
        RenderPipelineInstance instance(rs, registry);
        instance.SetBlueprint(bp);
        FramePools pools(device.get());
        GameEngine::Testing::HeldPipelineBuilds held(*device);
        const auto declare = [&](uint64_t frameIndex, bool warm) {
            RenderGraph::RGFrame frame(device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
            frame.BeginFrame(frameIndex);
            const auto color = frame.ImportPersistentTexture(
                "Scene", TargetDesc(TextureFormat::R16G16B16A16_FLOAT,
                                    static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource)));
            const auto depth = frame.ImportPersistentTexture(
                "Depth", TargetDesc(TextureFormat::D32_FLOAT,
                                    static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource)));
            ViewDesc active = *rs.Views().FindViewDesc(view);
            active.participationFrames = 1;
            const ViewTargetsRG target{view, color, depth, {}};
            instance.Declare(frame, {&target, 1}, {&active, 1});
            for (const char* id : {"Fields", "Lighting", "March", "Temporal", "Mask", "Composite"})
                EXPECT_EQ(RGQuery::CountDeclared(frame.Graph(), RGQuery::Family{id}) > 0, warm) << id;
            const auto finalColor = instance.GetOutputRG(view, "FinalColor");
            EXPECT_TRUE(finalColor.IsValid());
            EXPECT_EQ(finalColor.Id == color.Id, !warm);
            for (const char* output : {"History", "Mask", "Sky"})
                EXPECT_EQ(instance.GetOutputRG(view, output).IsValid(), warm) << output;
            EXPECT_FALSE(instance.GetOutputRG(view, "BadMarch").IsValid());
            EXPECT_FALSE(instance.GetOutputRG(view, "BadMask").IsValid());
            frame.DiscardRecordedPasses();
        };
        declare(0, false);
        EXPECT_EQ(rs.Views().FindViewDesc(view)->participationFrames, 2u);
        EXPECT_GE(held.RunAll(), 9u) << "five compute and four graphics pipelines must build together";
        declare(1, true);
        held.RunAll();
    }
    rs.Shutdown();
}

// The reflections march a pyramid and confirm a hit against the depth: both must be the same depth,
// taken after its last writer, or a ray toward the water crosses at the seabed in the pyramid and
// is rejected against the water. The surface changes depth when it draws. With no water the
// post-ocean view name can alias the copy taken after the world pass, shared with the fog.
TEST(RenderPipelineDeclareTests, ReflectionPyramidIsBuiltFromTheDepthItsHitsAreTestedAgainst)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    WaterReflectionSlices water;
    ASSERT_TRUE(water.Up(device, true, true));
    const WaterSliceDecl withWater = water.Declare();
    water.Down();
    ASSERT_TRUE(withWater.SurfaceDrawn) << "positive control: the water surface must draw";
    ASSERT_TRUE(withWater.ReflectionsDeclared) << "positive control: the reflections must declare";
    ASSERT_TRUE(withWater.PyramidBuilt) << "the reflections must build their pyramid this frame";
    EXPECT_NE(withWater.PyramidSource.find("DepthResolvedPostOcean"), std::string::npos)
        << "with water the pyramid must be built from the depth after the surface, not " << withWater.PyramidSource;
    EXPECT_TRUE(withWater.PyramidSourceAfterLastDepthWrite)
        << "the pyramid's depth must be taken after the last write of the view depth";
    EXPECT_TRUE(withWater.PyramidUsesPublishedDepth);
    EXPECT_TRUE(withWater.IntersectSamplesPyramidSource) << "the hit test must read the pyramid's depth";

    WaterReflectionSlices dry;
    ASSERT_TRUE(dry.Up(device, true, true, false, true));
    const WaterSliceDecl withoutWater = dry.Declare();
    dry.Down();
    ASSERT_TRUE(withoutWater.ReflectionsDeclared) << "positive control: the reflections must declare";
    EXPECT_FALSE(withoutWater.SurfaceDrawn) << "positive control: the water is behind the camera";
    ASSERT_TRUE(withoutWater.PyramidBuilt) << "the reflections must build their pyramid this frame";
    EXPECT_TRUE(withoutWater.PyramidUsesPublishedDepth) << withoutWater.PyramidSource;
    EXPECT_EQ(withoutWater.PostWorldResolves, 1u) << "the reflections and the fog share one post-world resolve";
    EXPECT_TRUE(withoutWater.PyramidSourceAfterLastDepthWrite)
        << "the pyramid's depth must be taken after the last write of the view depth";
    EXPECT_TRUE(withoutWater.IntersectSamplesPyramidSource) << "the hit test must read the pyramid's depth";
    EXPECT_TRUE(withoutWater.FogSamplesPyramidSource) << "the fog must reuse the depth sampled by reflections";
}

// The surface finds the view's scene grab ready in the graph frame that grabbed it. The frames are
// numbered from 100, above every device frame slot, so a reader that takes the slot finds no grab.
TEST(RenderPipelineDeclareTests, WaterSurfaceReadsTheSceneGrabOfItsGraphFrame)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr uint64_t kFirstFrameAboveEverySlot = 100u;
    WaterReflectionSlices rig;
    ASSERT_TRUE(rig.Up(device, false));
    const WaterSliceDecl decl = rig.Declare(kFirstFrameAboveEverySlot);
    rig.Down();
    ASSERT_TRUE(decl.SurfaceDrawn) << "positive control: the water surface must draw";
    EXPECT_TRUE(decl.SurfaceReadsSceneGrab)
        << "the surface must sample the scene grab made in its own graph frame; it samples: " << decl.SurfaceSampled;
}

namespace
{
std::string JoinPassNames(const std::set<std::string>& names)
{
    return GameEngine::Join(names, " ");
}

// A body 150 m ahead of the camera that confines the surface.
WaterReflectionSlices::WaterBodyBox BodyAhead(bool drawn)
{
    WaterReflectionSlices::WaterBodyBox body{};
    body.CenterXZ.y = 150.0f;
    body.HalfExtentXZ.x = 40.0f;
    body.HalfExtentXZ.y = 40.0f;
    body.Drawn = drawn;
    return body;
}
} // namespace

// A camera below the sea level, with no underwater volume, is under the water only while some water
// there is drawn: with every body that confines the surface hidden the frame declares no ocean pass.
// A drawn body behind the camera, or an ocean that no body confines, keeps the surface.
TEST(RenderPipelineDeclareTests, ACameraBelowTheSeaDeclaresNoWaterWhenEveryConfiningBodyIsHidden)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr float kBelowTheSea = -5.0f;
    WaterReflectionSlices::WaterBodyBox drawnBehind = BodyAhead(true);
    drawnBehind.CenterXZ.y = -150.0f;

    WaterReflectionSlices allHidden;
    allHidden.SetWater(kBelowTheSea, {BodyAhead(false)}, true);
    ASSERT_TRUE(allHidden.Up(device, false, false, false));
    const WaterSliceDecl hidden = allHidden.Declare();
    allHidden.Down();
    EXPECT_TRUE(hidden.OceanPasses.empty()) << "every confining body hidden; declared: " << JoinPassNames(hidden.OceanPasses);

    WaterReflectionSlices oneDrawn;
    oneDrawn.SetWater(kBelowTheSea, {BodyAhead(false), drawnBehind}, true);
    ASSERT_TRUE(oneDrawn.Up(device, false));
    const WaterSliceDecl drawn = oneDrawn.Declare();
    oneDrawn.Down();
    EXPECT_TRUE(drawn.SurfaceDrawn) << "a drawn body keeps the water; declared: " << JoinPassNames(drawn.OceanPasses);

    WaterReflectionSlices unbounded;
    unbounded.SetWater(kBelowTheSea, {BodyAhead(false)}, false);
    ASSERT_TRUE(unbounded.Up(device, false));
    const WaterSliceDecl open = unbounded.Declare();
    unbounded.Down();
    EXPECT_TRUE(open.SurfaceDrawn) << "an ocean no body confines is drawn; declared: " << JoinPassNames(open.OceanPasses);
}

// Above the sea, a confined ocean whose only body is hidden declares no ocean pass; drawn, it
// declares the surface.
TEST(RenderPipelineDeclareTests, AConfinedOceanWhoseBodyIsHiddenDeclaresNoOceanPass)
{
    auto* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    constexpr float kAboveTheSea = 50.0f;
    WaterReflectionSlices hiddenRig;
    hiddenRig.SetWater(kAboveTheSea, {BodyAhead(false)}, true);
    ASSERT_TRUE(hiddenRig.Up(device, false, false, false));
    const WaterSliceDecl hidden = hiddenRig.Declare();
    hiddenRig.Down();
    EXPECT_TRUE(hidden.OceanPasses.empty()) << "the body is hidden; declared: " << JoinPassNames(hidden.OceanPasses);

    WaterReflectionSlices drawnRig;
    drawnRig.SetWater(kAboveTheSea, {BodyAhead(true)}, true);
    ASSERT_TRUE(drawnRig.Up(device, false));
    const WaterSliceDecl drawn = drawnRig.Declare();
    drawnRig.Down();
    EXPECT_TRUE(drawn.SurfaceDrawn) << "positive control: the drawn body's surface; declared: " << JoinPassNames(drawn.OceanPasses);
}
