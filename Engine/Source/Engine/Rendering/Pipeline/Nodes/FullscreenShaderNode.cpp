#include "Engine/Rendering/Pipeline/Nodes/FullscreenShaderNode.h"
#include "Engine/Rendering/Pipeline/ViewExposureCompensation.h"

#include "Core/Engine.h"
#include "Engine/Rendering/Pipeline/PipelineEnumTables.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/MatrixOps.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Types/StringUtils.h"

#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Passes/FinalizeContract.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/Passes/TonemapPass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Materials/Shader/ShaderMetaValidation.h"
#include "Types/FlatSet.h"
#include "Types/InlineVector.h"
#include "Types/StringId.h"

#include <algorithm>
#include <limits>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer { using namespace ::GameEngine::Rendering; }

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace Detail
{

class FullscreenShaderNodeRenderer
{
  public:
    struct PassCustomization
    {
        struct SampledTexture
        {
            const std::string* Binding = nullptr; // A string of the node.
            RenderGraph::RGTexture Texture{};
        };
        struct FloatPushConstant
        {
            const std::string* Name = nullptr; // A string of the node.
            float Value = 0.0f;
        };

        RenderGraph::RGTexture Output{};
        // Textures the pass samples besides its declared inputs: its own output from an earlier
        // frame (a temporal history), so they hold what the output holds.
        InlineVector<SampledTexture, 1> SampledTextures;
        InlineVector<FloatPushConstant, 1> FloatPushConstants;
    };

    using PassCustomizer = std::function<bool(
        ViewDeclare&, const RenderGraph::RGResourceDesc&, PassCustomization&)>;

    static void Declare(
        FullscreenShaderNode& node, ViewDeclare& d,
        const PassCustomizer& customizePass = {});
    static bool HasShaderTextureBinding(
        const FullscreenShaderNode& node, std::string_view binding);
    static std::string MissingServiceTextures(const FullscreenShaderNode& node);
    static bool IsSkippedBy(const FullscreenShaderNode& node, const PostProcessSettings& settings);
    // The settings the node's pass reads for one view: the effective settings with the fields derived
    // from the view's render height. A diagnostic view's Tonemap reads them unexposed and untonemapped.
    static PostProcessSettings ViewSettings(const FullscreenShaderNode& node, RenderServices& services,
                                            GameEngine::Rendering::ViewId viewId, uint64 worldId, uint32 renderHeight);
    static const std::string& NodeId(const FullscreenShaderNode& node)
    {
        return node.m_Id;
    }

#if GE_DEBUG_INSTRUMENTATION
    // Where the names a pass record points to live. An insert into their containers moves or shifts
    // them, so the pass checks at execute that this storage is the one it saw at declare.
    struct NameStorage
    {
        const std::string* InputNames = nullptr;
        std::size_t InputNameCount = 0;
        const std::string* BufferNames = nullptr;
        std::size_t BufferNameCount = 0;
        const std::string* AssetTextureNames = nullptr;
        std::size_t AssetTextureCount = 0;
        bool operator==(const NameStorage&) const = default;
    };
    static NameStorage NameStorageOf(const FullscreenShaderNode& node)
    {
        const auto& assets = node.m_AssetTextures;
        return {node.m_InputNames.data(), node.m_InputNames.size(), node.m_BufferNames.data(),
                node.m_BufferNames.size(), assets.Empty() ? nullptr : &assets.begin()->first, assets.Size()};
    }
#endif
};

} // namespace Detail

namespace
{
// The bindings and graph edges of one fullscreen pass. A name points into a string of the node.
// Past the inline count a list moves to one heap block.
struct TextureBinding
{
    const std::string* Name = nullptr;
    Rendering::TextureHandle Texture{};
    RenderGraph::RGTexture Graph{};
};
struct BufferBinding
{
    const std::string* Name = nullptr;
    Rendering::BufferHandle Buffer{};
    uint64_t Offset = 0;
    uint64_t Size = 0;
};
struct TextureEdge
{
    RenderGraph::RGTexture Texture{};
    bool IsWrite = false;
};
struct BufferEdge
{
    RenderGraph::RGBuffer Buffer{};
    bool IsWrite = false;
    RenderGraph::RGBufferRead ReadAccess = RenderGraph::RGBufferRead::Storage;
};
// The largest fullscreen nodes of the engine's pipelines bind 8 textures, or 4 buffers.
constexpr std::size_t kInlinePassTextures = 8;
constexpr std::size_t kInlinePassBuffers = 4;
using TextureBindingList = InlineVector<TextureBinding, kInlinePassTextures>;
using TextureEdgeList = InlineVector<TextureEdge, kInlinePassTextures>;
using BufferBindingList = InlineVector<BufferBinding, kInlinePassBuffers>;
using BufferEdgeList = InlineVector<BufferEdge, kInlinePassBuffers>;

// The textures only RenderServices can provide, by the shader binding name a node lists in
// "serviceTextures". The bind and the refusal of an unlisted one both read this table.
enum class ServiceTexture : uint8_t
{
    CubeLut3D,
    CubeLut1DStrip,
    BloomLensDirt,
};

struct ServiceTextureName
{
    std::string_view Name;
    ServiceTexture Texture;
};

constexpr ServiceTextureName kServiceTextures[] = {
    {"uLut3d", ServiceTexture::CubeLut3D},
    {"uLut1d", ServiceTexture::CubeLut1DStrip},
    {"uLensDirt", ServiceTexture::BloomLensDirt},
};

const ServiceTextureName* FindServiceTexture(std::string_view name)
{
    for (const ServiceTextureName& entry : kServiceTextures)
    {
        if (entry.Name == name)
            return &entry;
    }
    return nullptr;
}

// ~6e-4 tolerance: below any user-visible PP slider step, above
// PostProcessVolume float-blend noise.
constexpr float kSkipEpsilon = 1.0f / 1024.0f;

// A named gate reads 1.0 (active) or 0.0; a name the settings do not know reads
// as active, so a typo keeps the input bound rather than silently dropping it.
bool IsGateInactive(const PostProcessSettings& settings, const std::string& gate)
{
    float value = 1.0f;
    return settings.TryReadField(gate, value) && std::abs(value) <= kSkipEpsilon;
}

// The same shader packages can run under different pass ids and resource names.
enum class CloudStage { None, March, Resolve, FrontMask, Composite, Layer };

CloudStage CloudStageFor(std::string_view package)
{
    if (package == "Shaders/volumetric_clouds_march.shaderpkg")
        return CloudStage::March;
    if (package == "Shaders/volumetric_clouds_resolve.shaderpkg")
        return CloudStage::Resolve;
    if (package == "Shaders/volumetric_clouds_front_mask.shaderpkg")
        return CloudStage::FrontMask;
    if (package == "Shaders/volumetric_clouds_composite.shaderpkg")
        return CloudStage::Composite;
    if (package == "Shaders/atmospheric_cloud_layer.shaderpkg")
        return CloudStage::Layer;
    return CloudStage::None;
}

// Cloud marching, temporal rejection and composition must all see the same foreground.
// Match the primary surface that produced the color. Raster ocean depth is the fallback
// while traced depth is unavailable. Leave explicitly authored depth inputs alone.
RenderGraph::RGTexture ResolveInputTexture(const ViewDeclare& d, CloudStage cloud,
                                           std::string_view binding, std::string_view ref)
{
    if (cloud != CloudStage::None && binding == "uDepth" && ref == Names::View::DepthResolved)
    {
        const auto traced = d.FindPublishedViewTexture(d.View.id, Names::View::PathTracingCloudDepth);
        if (traced.IsValid())
            return traced;
        const auto depth = d.FindPublishedViewTexture(d.View.id, Names::View::DepthResolvedPostOcean);
        if (depth.IsValid())
            return depth;
    }
    return d.ResolveTexture(ref);
}

// An outside import counts as attachable: the graph does not know its usage. Any other texture
// must state RenderTarget, as RGPassBuilder::AttachColor requires.
bool IsColorAttachable(const RenderGraph::RGResourceDesc& desc)
{
    return desc.UsageNotStated || (desc.Usage & static_cast<uint32_t>(TextureUsage::RenderTarget)) != 0u;
}
} // namespace

FullscreenShaderNode::~FullscreenShaderNode()
{
    if (m_Device)
    {
        if (m_LinearClampSampler.IsValid())
        {
            m_Device->DestroySampler(m_LinearClampSampler);
            m_LinearClampSampler = {};
        }
        if (m_PointClampSampler.IsValid())
        {
            m_Device->DestroySampler(m_PointClampSampler);
            m_PointClampSampler = {};
        }
        if (m_LinearRepeatSampler.IsValid())
        {
            m_Device->DestroySampler(m_LinearRepeatSampler);
            m_LinearRepeatSampler = {};
        }
    }
    m_BasePipelineId = {};
    m_Set0Desc.layout = {};
    m_ShaderMeta.reset();
    m_Device = nullptr;
}

bool FullscreenShaderNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_Json = std::move(nodeJson);
    m_Inputs.Clear();
    m_InputGates.Clear();
    m_OptionalInputs.clear();
    m_AssetTextures.Clear();
    m_InputUsages.Clear();
    m_Buffers.Clear();
    m_BufferUsages.Clear();
    m_Samplers.Clear();
    m_OutputRef = Names::View::Resolve;
    m_DepthOutputRef.clear();
    m_ShaderPkg.clear();
    m_RequiredPackage.clear();
    m_VsBytes.clear();
    m_FsBytes.clear();
    m_BasePipelineId = {};
    m_Set0Desc.layout = {};
    m_ShaderMeta.reset();
    m_PipelineDebugName.clear();
    m_AlphaBlend = false;
    m_BlendMode = BlendMode::Disabled;
    m_ElideWhenIdentity = false;
    m_PushConstantDefaults.clear();
    m_PPOverrides = false;
    m_VertexCount = 3;
    m_InstanceCount = 1;
    m_SkipWhenFields.clear();
    m_PassthroughInputName.clear();
    m_ServiceTextureBindings.clear();
    m_InputNames.clear();
    m_BufferNames.clear();
    m_LoggedShaderPkgLoadFailure = false;
    m_LoggedMetaValidationIssues = false;
    m_LoggedMissingBindings = false;
    m_LoggedMissingBufferBindings = false;
    m_UsePingPongFullscreenChain = false;
    m_PingPongSceneColorBinding = "uSceneColor";
    m_PingPongPassCountField.clear();
    m_LoggedPingPongMissingSceneInput = false;
    m_LoggedPingPongBadPassCountField = false;

    try
    {
        const auto j = nlohmann::json::parse(m_Json);
        if (!j.is_object())
        {
            if (outError)
                *outError = "node JSON is not an object";
            return false;
        }

        if (j.contains("output") && j["output"].is_string())
            m_OutputRef = j["output"].get<std::string>();
        if (j.contains("depthOutput") && j["depthOutput"].is_string())
            m_DepthOutputRef = j["depthOutput"].get<std::string>();

        if (j.contains("inputs") && j["inputs"].is_object())
        {
            for (auto it = j["inputs"].begin(); it != j["inputs"].end(); ++it)
            {
                if (!it.value().is_string())
                    continue;
                m_Inputs.InsertOrAssign(it.key(), it.value().get<std::string>());
            }
        }
        if (j.contains("assetTextures") && j["assetTextures"].is_object())
        {
            for (auto it = j["assetTextures"].begin(); it != j["assetTextures"].end(); ++it)
            {
                if (it.value().is_string())
                    m_AssetTextures.InsertOrAssign(it.key(), it.value().get<std::string>());
            }
        }
        if (j.contains("inputUsages") && j["inputUsages"].is_object())
        {
            for (auto it = j["inputUsages"].begin(); it != j["inputUsages"].end(); ++it)
            {
                if (!it.value().is_string())
                    continue;
                m_InputUsages.InsertOrAssign(it.key(), it.value().get<std::string>());
            }
        }

        if (j.contains("samplers") && j["samplers"].is_object())
        {
            for (auto it = j["samplers"].begin(); it != j["samplers"].end(); ++it)
            {
                if (!it.value().is_string())
                    continue;
                m_Samplers.InsertOrAssign(it.key(), it.value().get<std::string>());
            }
        }

        if (j.contains("buffers") && j["buffers"].is_object())
        {
            for (auto it = j["buffers"].begin(); it != j["buffers"].end(); ++it)
            {
                if (!it.value().is_string())
                    continue;
                m_Buffers.InsertOrAssign(it.key(), it.value().get<std::string>());
            }
        }
        if (j.contains("bufferUsages") && j["bufferUsages"].is_object())
        {
            for (auto it = j["bufferUsages"].begin(); it != j["bufferUsages"].end(); ++it)
            {
                if (!it.value().is_string())
                    continue;
                m_BufferUsages.InsertOrAssign(it.key(), it.value().get<std::string>());
            }
        }

        if (j.contains("alphaBlend") && j["alphaBlend"].is_boolean())
            m_AlphaBlend = j["alphaBlend"].get<bool>();

        if (j.contains("elideWhenIdentity") && j["elideWhenIdentity"].is_boolean())
            m_ElideWhenIdentity = j["elideWhenIdentity"].get<bool>();

        // Optional explicit blend mode (overrides alphaBlend).
        // "Disabled" (default), "Alpha", "Additive"
        if (j.contains("blendMode") && j["blendMode"].is_string())
        {
            const std::string v = j["blendMode"].get<std::string>();
            if (auto mode = BlendModeTable().Lookup(v))
                m_BlendMode = *mode;
            else
                WarnUnknownEnumOnce("BlendMode", v, BlendModeTable().ValidNames());
        }

        if (j.contains("shaderPkg") && j["shaderPkg"].is_string())
            m_ShaderPkg = j["shaderPkg"].get<std::string>();

        if (j.contains("proceduralDraw"))
        {
            const auto& draw = j["proceduralDraw"];
            if (!draw.is_object() || !draw.contains("vertexCount") ||
                !draw.contains("instanceCount") || !draw["vertexCount"].is_number_integer() ||
                !draw["instanceCount"].is_number_integer())
            {
                if (outError)
                    *outError = "proceduralDraw requires integer vertexCount and instanceCount";
                return false;
            }
            const auto vertices = draw["vertexCount"].get<int64_t>();
            const auto instances = draw["instanceCount"].get<int64_t>();
            if (vertices < 3 || vertices > 65535 || vertices % 3 != 0 ||
                instances < 1 || instances > 1048576)
            {
                if (outError)
                    *outError = "proceduralDraw requires 3..65535 vertices in triangles and 1..1048576 instances";
                return false;
            }
            m_VertexCount = static_cast<uint32_t>(vertices);
            m_InstanceCount = static_cast<uint32_t>(instances);
        }

        if (j.contains("requiresPackage"))
        {
            if (!j["requiresPackage"].is_string() || j["requiresPackage"].get<std::string>().empty())
            {
                if (outError)
                    *outError = "FullscreenShader node 'requiresPackage' must be a non-empty package name.";
                return false;
            }
            m_RequiredPackage = j["requiresPackage"].get<std::string>();
        }

        // Parse push constant defaults: "pushConstants": { "exposure": 1.0, "ditherMode": 0 }
        if (j.contains("pushConstants") && j["pushConstants"].is_object())
        {
            for (auto it = j["pushConstants"].begin(); it != j["pushConstants"].end(); ++it)
            {
                PushConstantEntry entry{};
                entry.Name = it.key();
                if (it.value().is_number_float())
                {
                    entry.ValueType = PushConstantEntry::Type::Float;
                    entry.Value.F = it.value().get<float>();
                }
                else if (it.value().is_number_integer())
                {
                    entry.ValueType = PushConstantEntry::Type::Int;
                    entry.Value.I = it.value().get<int32_t>();
                }
                else
                {
                    continue; // skip unsupported types
                }
                m_PushConstantDefaults.push_back(entry);
            }
        }

        if (j.contains("ppOverrides") && j["ppOverrides"].is_boolean())
            m_PPOverrides = j["ppOverrides"].get<bool>();

        // Ping-pong chain: "pingPongChain": true, or an object naming the
        // scene-color binding the chain rethreads between segments.
        if (j.contains("pingPongChain"))
        {
            const auto& pch = j["pingPongChain"];
            if (pch.is_boolean())
                m_UsePingPongFullscreenChain = pch.get<bool>();
            else if (pch.is_object())
            {
                m_UsePingPongFullscreenChain = true;
                if (pch.contains("sceneColorBinding") && pch["sceneColorBinding"].is_string())
                    m_PingPongSceneColorBinding = pch["sceneColorBinding"].get<std::string>();
                if (pch.contains("passCountField") && pch["passCountField"].is_string())
                    m_PingPongPassCountField = pch["passCountField"].get<std::string>();
            }
        }

        // Skip-pass gating. Pass is skipped when all named PP fields are within
        // epsilon of their target values. The gate reads PostProcessSettings
        // directly and is independent of ppOverrides — chain passes (Bloom*)
        // that don't ingest PP fields themselves can still be gated by the
        // upstream effect's amplitude (e.g. BloomBlur* gated on bloomIntensity).
        if (j.contains("skipWhen") && j["skipWhen"].is_object())
        {
            for (auto it = j["skipWhen"].begin(); it != j["skipWhen"].end(); ++it)
            {
                if (!it.value().is_number())
                    continue;
                SkipWhenField entry{};
                entry.Name = it.key();
                entry.Value = it.value().get<float>();
                m_SkipWhenFields.push_back(std::move(entry));
            }
        }

        if (j.contains("inputGates") && j["inputGates"].is_object())
        {
            for (auto it = j["inputGates"].begin(); it != j["inputGates"].end(); ++it)
            {
                if (it.value().is_string())
                    m_InputGates.InsertOrAssign(it.key(), it.value().get<std::string>());
            }
        }

        if (j.contains("optionalInputs") && j["optionalInputs"].is_array())
        {
            for (const auto& name : j["optionalInputs"])
            {
                if (name.is_string())
                    m_OptionalInputs.push_back(name.get<std::string>());
            }
        }

        if (j.contains("stitchWhenSkipped") && j["stitchWhenSkipped"].is_boolean())
            m_StitchWhenSkipped = j["stitchWhenSkipped"].get<bool>();

        if (j.contains("passthroughInput") && j["passthroughInput"].is_string())
            m_PassthroughInputName = j["passthroughInput"].get<std::string>();

        if (j.contains("serviceTextures") && j["serviceTextures"].is_array())
        {
            for (const auto& v : j["serviceTextures"])
            {
                if (v.is_string())
                    m_ServiceTextureBindings.push_back(v.get<std::string>());
            }
        }

        if (m_ShaderPkg.empty())
        {
            if (outError)
                *outError = "FullscreenShader node requires 'shaderPkg' (.shaderpkg path/name).";
            return false;
        }
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }

    // Pre-build stable name arrays for zero-copy lambda captures.
    m_InputNames.reserve(m_Inputs.Size());
    for (const auto& in : m_Inputs)
        m_InputNames.push_back(in.first);
    m_BufferNames.reserve(m_Buffers.Size());
    for (const auto& in : m_Buffers)
        m_BufferNames.push_back(in.first);

    return true;
}

bool TemporalFullscreenShaderNode::Initialize(std::string nodeId, std::string nodeJson,
                                              std::string* outError)
{
    const std::string temporalJson = nodeJson;
    if (!FullscreenShaderNode::Initialize(std::move(nodeId), std::move(nodeJson), outError))
        return false;

    m_HistoryBinding.clear();
    m_HistoryValidPushConstant.clear();
    m_History.Clear();
    try
    {
        const auto j = nlohmann::json::parse(temporalJson);
        if (!j.contains("temporalHistory") || !j["temporalHistory"].is_object())
        {
            if (outError)
                *outError = "TemporalFullscreenShader requires a 'temporalHistory' object.";
            return false;
        }

        const auto& history = j["temporalHistory"];
        if (history.contains("binding") && history["binding"].is_string())
            m_HistoryBinding = history["binding"].get<std::string>();
        if (history.contains("validPushConstant") &&
            history["validPushConstant"].is_string())
        {
            m_HistoryValidPushConstant =
                history["validPushConstant"].get<std::string>();
        }
        if (m_HistoryBinding.empty())
        {
            if (outError)
                *outError = "TemporalFullscreenShader temporalHistory requires 'binding'.";
            return false;
        }
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

bool TemporalFullscreenShaderNode::ComputeHistoryValid(uint64_t historyFrame,
                                                       uint64_t lastWrittenFrame,
                                                       uint64_t frameIndex, uint32_t prevWidth,
                                                       uint32_t prevHeight, uint32_t width,
                                                       uint32_t height, uint64_t prevWorldId,
                                                       uint64_t worldId, bool historyFresh)
{
    // Frame-adjacent continuity is this node's rule: a feedback effect has no
    // reprojection to bridge a gap with. The pool's freshness answer is the
    // condition no counter can see — a same-name physical that no longer holds
    // what this view wrote (idle age-out, a resize or usage-widening realloc, a
    // device rebuild).
    const bool continuous = lastWrittenFrame != std::numeric_limits<uint64_t>::max() &&
                            lastWrittenFrame + 1ull == frameIndex;
    const bool extentStable = prevWidth == width && prevHeight == height;
    const bool worldStable = prevWorldId == worldId;
    return historyFrame > 0 && continuous && extentStable && worldStable && !historyFresh;
}

void TemporalFullscreenShaderNode::DeclareForView(ViewDeclare& d)
{
    Detail::FullscreenShaderNodeRenderer::Declare(
        *this, d,
        [this](ViewDeclare& d, const RenderGraph::RGResourceDesc& outputDesc,
               Detail::FullscreenShaderNodeRenderer::PassCustomization& customization)
        {
            if (outputDesc.SampleCount != 1)
            {
                if (!m_HistoryValidPushConstant.empty())
                    customization.FloatPushConstants.PushBack({&m_HistoryValidPushConstant, 0.0f});
                return true;
            }

            if (!Detail::FullscreenShaderNodeRenderer::HasShaderTextureBinding(
                    *this, m_HistoryBinding) &&
                !m_LoggedMissingHistoryBinding)
            {
                m_LoggedMissingHistoryBinding = true;
                Logger::Log::Warning(
                    "RenderPipeline TemporalFullscreenShader '{}' shaderpkg is missing history "
                    "binding '{}'.",
                    Detail::FullscreenShaderNodeRenderer::NodeId(*this), m_HistoryBinding);
            }

            const uint32_t viewId = static_cast<uint32_t>(d.View.id);
            const uint64_t worldId = d.View.worldId;
            const uint64_t frameIndex = d.Frame.FrameIndex();
            auto& history = m_History.GetOrInsert(viewId);
            const uint32_t parity = static_cast<uint32_t>(history.HistoryFrame & 1ull);
            Rendering::TextureDesc historyDesc{};
            historyDesc.width = outputDesc.Width;
            historyDesc.height = outputDesc.Height;
            historyDesc.depth = 1;
            historyDesc.mipLevels = 1;
            historyDesc.arrayLayers = 1;
            historyDesc.sampleCount = 1;
            historyDesc.format = outputDesc.Format;
            historyDesc.usage = static_cast<uint32_t>(
                Rendering::TextureUsage::RenderTarget |
                Rendering::TextureUsage::ShaderResource);
            historyDesc.persistent = true;
            historyDesc.debugName = "Fullscreen.TemporalHistory";

            if (history.TextureNames[0].empty())
            {
                for (uint32_t slot = 0; slot < 2; ++slot)
                    history.TextureNames[slot] = std::format("Pipeline.Fullscreen.{}.History.View{}.{}",
                                                             Detail::FullscreenShaderNodeRenderer::NodeId(*this), viewId, slot);
            }
            RenderGraph::RGTexture historyWrite =
                d.Frame.ImportPersistentTexture(history.TextureNames[parity].c_str(), historyDesc);
            bool historyReadFresh = false;
            RenderGraph::RGTexture historyRead = d.Frame.ImportPersistentTexture(
                history.TextureNames[parity ^ 1u].c_str(), historyDesc, &historyReadFresh);
            const bool historyValid = ComputeHistoryValid(
                history.HistoryFrame, history.LastWrittenFrame, frameIndex, history.Width,
                history.Height, outputDesc.Width, outputDesc.Height, history.WorldId, worldId,
                historyReadFresh);
            if (!historyRead.IsValid() || !historyWrite.IsValid())
            {
                if (!m_HistoryValidPushConstant.empty())
                    customization.FloatPushConstants.PushBack({&m_HistoryValidPushConstant, 0.0f});
                history.LastWrittenFrame = std::numeric_limits<uint64_t>::max();
                history.HistoryFrame = 0;
            }
            else
            {
                if (!m_HistoryValidPushConstant.empty())
                {
                    customization.FloatPushConstants.PushBack(
                        {&m_HistoryValidPushConstant, historyValid ? 1.0f : 0.0f});
                }
                customization.Output = historyWrite;
                customization.SampledTextures.PushBack({&m_HistoryBinding, historyRead});
                // The renderer declares the pass unconditionally once this
                // customization is accepted, and its fullscreen draw covers
                // every texel of this parity's history: discharge the pool's
                // freshness arm so the next frame's read of it is trusted.
                d.Frame.MarkPersistentTextureInitialized(historyWrite);
                history.LastWrittenFrame = frameIndex;
                history.HistoryFrame++;
            }

            history.WorldId = worldId;
            history.Width = outputDesc.Width;
            history.Height = outputDesc.Height;
            return true;
        });
}

void FullscreenShaderNode::EnsureCachedResources(GameEngine::Rendering::IDevice* device)
{
    if (!device)
        return;

    if (m_Device && m_Device != device)
    {
        // Device changed: best-effort cleanup on the old device, then rebuild.
        if (m_LinearClampSampler.IsValid())
        {
            m_Device->DestroySampler(m_LinearClampSampler);
            m_LinearClampSampler = {};
        }
        if (m_PointClampSampler.IsValid())
        {
            m_Device->DestroySampler(m_PointClampSampler);
            m_PointClampSampler = {};
        }
        if (m_LinearRepeatSampler.IsValid())
        {
            m_Device->DestroySampler(m_LinearRepeatSampler);
            m_LinearRepeatSampler = {};
        }
        m_BasePipelineId = {};
        m_Set0Desc.layout = {};
        m_ShaderMeta.reset();
    }
    m_Device = device;

    if (!m_PointClampSampler.IsValid())
        m_PointClampSampler = device->CreateSampler(Rendering::SamplerDesc::PointClamp("Pipeline.PointClamp"));
    if (!m_LinearClampSampler.IsValid())
    {
        auto sd = GameEngine::Rendering::SamplerDesc::MaterialLinearClamp("Pipeline_FS_LinearClamp");
        m_LinearClampSampler = device->CreateSampler(sd);
    }
    if (!m_LinearRepeatSampler.IsValid())
    {
        auto sd = GameEngine::Rendering::SamplerDesc::MaterialLinearRepeat("Pipeline_FS_LinearRepeat");
        m_LinearRepeatSampler = device->CreateSampler(sd);
    }

    if (!m_BasePipelineId.IsValid())
    {
        // Build stable debug name storage so the interned desc keeps a
        // stable string view.
        m_PipelineDebugName = std::string("Pipeline.FullscreenShader.") + m_Id;

        if (m_VsBytes.empty() || m_FsBytes.empty() || !m_ShaderMeta)
        {
            GameEngine::Rendering::ShaderPackage pkg{};
            std::string loadErr;
            // Try pre-loaded cache first (populated by background thread during Init).
            bool loaded = m_RenderServices
                ? m_RenderServices->Spine().TryConsumePreLoadedShaderPackage(m_ShaderPkg, pkg)
                : false;
            if (!loaded && !GameEngine::Rendering::LoadShaderPkg(
                                m_ShaderPkg, device->PreferredShaderSource(), pkg, &loadErr))
            {
                if (!m_LoggedShaderPkgLoadFailure)
                {
                    m_LoggedShaderPkgLoadFailure = true;
                    Logger::Log::Warning("RenderPipeline FullscreenShader '{}': failed to load shaderpkg '{}': {}", m_Id, m_ShaderPkg, loadErr);
                }
            }
            else
            {
                auto itVs = pkg.stageBytes.find("vs");
                auto itFs = pkg.stageBytes.find("fs");
                if (itVs == pkg.stageBytes.end() || itVs->second.empty() || itFs == pkg.stageBytes.end() || itFs->second.empty())
                {
                    if (!m_LoggedShaderPkgLoadFailure)
                    {
                        m_LoggedShaderPkgLoadFailure = true;
                        Logger::Log::Warning("RenderPipeline FullscreenShader '{}': shaderpkg '{}' missing vs/fs stage bytes", m_Id, m_ShaderPkg);
                    }
                }
                else
                {
                    m_VsBytes = std::move(itVs->second);
                    m_FsBytes = std::move(itFs->second);
                    m_ShaderMeta = std::make_unique<GameEngine::Rendering::ShaderMeta>(std::move(pkg.meta));
                    m_ServiceTexturesChecked = false;
                    m_HasMissingServiceTextures = false;
                }
            }
        }

        if (m_VsBytes.empty() || m_FsBytes.empty())
        {
            // Shader bytes not available; don't create a pipeline.
            return;
        }

        GameEngine::Rendering::GraphicsPipelineDesc gd{};
        gd.Kind = GameEngine::Rendering::GraphicsPipelineKind::VertexFragment;
        gd.VertexShader = std::make_shared<const std::vector<uint8_t>>(m_VsBytes);
        gd.PixelShader  = std::make_shared<const std::vector<uint8_t>>(m_FsBytes);
        gd.DebugName = m_PipelineDebugName;

        // A compositor with a depth output writes the depth matching its selected color.
        gd.Rasterization.cullMode = GameEngine::Rendering::CullModeFlagBits::None;
        gd.DepthStencil.depthTestEnable = !m_DepthOutputRef.empty();
        gd.DepthStencil.depthWriteEnable = !m_DepthOutputRef.empty();
        gd.DepthStencil.depthCompareOp = GameEngine::Rendering::CompareOp::Always;
        GameEngine::Rendering::DynamicStateInfo dyn{};
        dyn.states = {GameEngine::Rendering::DynamicState::Viewport, GameEngine::Rendering::DynamicState::Scissor};
        gd.DynamicState = dyn;
        const BlendMode mode = (m_BlendMode != BlendMode::Disabled) ? m_BlendMode : (m_AlphaBlend ? BlendMode::Alpha : BlendMode::Disabled);
        if (mode == BlendMode::Alpha || mode == BlendMode::Additive)
        {
            GameEngine::Rendering::ColorBlendAttachmentState blend{};
            blend.blendEnable = true;
            if (mode == BlendMode::Alpha)
            {
                blend.srcColorBlendFactor = GameEngine::Rendering::BlendFactor::SrcAlpha;
                blend.dstColorBlendFactor = GameEngine::Rendering::BlendFactor::OneMinusSrcAlpha;
                blend.srcAlphaBlendFactor = GameEngine::Rendering::BlendFactor::SrcAlpha;
                blend.dstAlphaBlendFactor = GameEngine::Rendering::BlendFactor::OneMinusSrcAlpha;
            }
            else // Additive
            {
                blend.srcColorBlendFactor = GameEngine::Rendering::BlendFactor::One;
                blend.dstColorBlendFactor = GameEngine::Rendering::BlendFactor::One;
                blend.srcAlphaBlendFactor = GameEngine::Rendering::BlendFactor::One;
                blend.dstAlphaBlendFactor = GameEngine::Rendering::BlendFactor::One;
            }
            gd.ColorBlend.attachments = {blend};
        }

        if (m_ShaderMeta)
        {
            // Validate shader meta and emit issues once.
            if (!m_LoggedMetaValidationIssues)
            {
                const auto report = GameEngine::Rendering::ValidateShaderMeta(*m_ShaderMeta, 128);
                if (!report.Issues.empty())
                {
                    m_LoggedMetaValidationIssues = true;
                    for (const auto& iss : report.Issues)
                    {
                        const auto sev = static_cast<uint32_t>(iss.Severity);
                        if (iss.Severity == GameEngine::Rendering::IssueSeverity::Error)
                        {
                            Logger::Log::Error("RenderPipeline FullscreenShader '{}' meta [{}:{}]: {}", m_Id, sev, iss.Code, iss.Message);
                        }
                        else if (iss.Severity == GameEngine::Rendering::IssueSeverity::Warning)
                        {
                            Logger::Log::Warning("RenderPipeline FullscreenShader '{}' meta [{}:{}]: {}", m_Id, sev, iss.Code, iss.Message);
                        }
                        else
                        {
                            Logger::Log::Info("RenderPipeline FullscreenShader '{}' meta [{}:{}]: {}", m_Id, sev, iss.Code, iss.Message);
                        }
                    }
                }
            }

            // Apply the meta to the typed desc: it interns the set layouts and fills the push constants. The patch
            // callback keeps the set-0 layout for each draw. The Vulkan backend decides descriptor-buffer use when it
            // creates a layout, so this node sets no flag.
            m_Set0Desc.layout = {};
            auto patchLayout = [this](uint32_t setIndex, GameEngine::Rendering::DescriptorSetLayoutDesc& dsl) {
                if (setIndex == 0)
                    m_Set0Desc.layout = dsl;
            };

            std::string err;
            if (!GameEngine::Rendering::MaterialHelper::ApplyShaderMetaToGraphicsDesc(
                    *device,
                    *m_ShaderMeta,
                    gd,
                    GameEngine::Rendering::MaterialBuilder::MergeMode::Auto,
                    {true, 128},
                    patchLayout,
                    &err))
            {
                // Keep going; the backend may still reflect in dev builds.
                Logger::Log::Warning("RenderPipeline FullscreenShader '{}': failed to apply shader meta from shaderpkg '{}': {}", m_Id, m_ShaderPkg, err);
            }

            // Validate that declared node inputs exist in the shader's set0 bindings (by name).
            if (!m_LoggedMissingBindings && !m_Inputs.Empty())
            {
                FlatSet<std::string> set0Names;
                for (const auto& s : m_ShaderMeta->Sets)
                {
                    if (s.Set != 0)
                        continue;
                    for (const auto& b : s.Bindings)
                    {
                        if (!b.Name.empty())
                            set0Names.Insert(b.Name);
                    }
                    break;
                }
                std::vector<std::string> missing;
                for (const auto& in : m_Inputs)
                {
                    if (!set0Names.Contains(in.first))
                    {
                        missing.push_back(in.first);
                    }
                }
                for (const auto& in : m_AssetTextures)
                {
                    if (!set0Names.Contains(in.first))
                        missing.push_back(in.first);
                }
                if (!missing.empty())
                {
                    m_LoggedMissingBindings = true;
                    std::string list;
                    for (size_t i = 0; i < missing.size(); ++i)
                    {
                        if (i)
                            list += ", ";
                        list += missing[i];
                    }
                    Logger::Log::Warning(
                        "RenderPipeline FullscreenShader '{}' shaderpkg '{}' is missing bindings for inputs: {}",
                        m_Id,
                        m_ShaderPkg,
                        list);
                }
            }

            if (!m_LoggedMissingBufferBindings && !m_Buffers.Empty())
            {
                FlatSet<std::string> set0Names;
                for (const auto& s : m_ShaderMeta->Sets)
                {
                    if (s.Set != 0)
                        continue;
                    for (const auto& b : s.Bindings)
                    {
                        if (!b.Name.empty())
                            set0Names.Insert(b.Name);
                    }
                    break;
                }
                std::vector<std::string> missing;
                for (const auto& in : m_Buffers)
                {
                    if (!set0Names.Contains(in.first))
                        missing.push_back(in.first);
                }
                if (!missing.empty())
                {
                    m_LoggedMissingBufferBindings = true;
                    std::string list;
                    for (size_t i = 0; i < missing.size(); ++i)
                    {
                        if (i)
                            list += ", ";
                        list += missing[i];
                    }
                    Logger::Log::Warning(
                        "RenderPipeline FullscreenShader '{}' shaderpkg '{}' is missing bindings for buffers: {}",
                        m_Id,
                        m_ShaderPkg,
                        list);
                }
            }
        }

        m_BasePipelineId = device->InternGraphicsPipeline(std::move(gd));
    }
}

GameEngine::Rendering::SamplerHandle
FullscreenShaderNode::SamplerForPreset(std::string_view preset) const
{
    if (EqualsIgnoreCase(preset, "linearrepeat") ||
        EqualsIgnoreCase(preset, "linear_repeat") ||
        EqualsIgnoreCase(preset, "repeat") ||
        EqualsIgnoreCase(preset, "wrap"))
        return m_LinearRepeatSampler.IsValid() ? m_LinearRepeatSampler : m_LinearClampSampler;
    return m_LinearClampSampler;
}

void FullscreenShaderNode::Declare(RenderPipelineInstance& instance,
                                   const PipelineDeclareContext& /*ctx*/)
{
    m_RenderServices = &instance.GetRenderServices();
    if (!m_RequiredPackage.empty() &&
        !m_RenderServices->IsPackageAvailable(m_RequiredPackage))
        return;
    EnsureCachedResources(m_RenderServices->GetDevice());
}

void FullscreenShaderNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    // The gates of the live declare (Detail::FullscreenShaderNodeRenderer::Declare): with a missing
    // package, shader or service texture, or skipWhen fields that all hold, the node draws nothing.
    // The live pass resolves its depth attachment from the graph. A color-only
    // prewarm key is invalid for fragment shaders that write depth.
    if (!m_DepthOutputRef.empty())
        return;
    if (!m_RequiredPackage.empty() && !ahead.Services.IsPackageAvailable(m_RequiredPackage))
        return;
    EnsureCachedResources(ahead.Services.GetDevice());
    if (!m_Device || !m_BasePipelineId.IsValid() ||
        !Detail::FullscreenShaderNodeRenderer::MissingServiceTextures(*this).empty())
        return;
    if (Detail::FullscreenShaderNodeRenderer::IsSkippedBy(
            *this, Detail::FullscreenShaderNodeRenderer::ViewSettings(*this, ahead.Services, ahead.View.id,
                                                                      ahead.View.worldId, ahead.RenderHeight)))
        return;
    if (const std::optional<GameEngine::Rendering::PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputRef))
        m_Device->RequestGraphicsPipeline(m_BasePipelineId, *key);
    // A draw into a multisampled View.Color is resolved after the node's last pass.
    if (m_OutputRef == Names::View::Color)
        ahead.RequestMsaaColorResolvePipeline();
}

bool FullscreenShaderNode::HasPassthroughSource() const
{
    return !m_PassthroughInputName.empty() || m_Inputs.Size() == 1;
}

void FullscreenShaderNode::StitchThrough(ViewDeclare& d)
{
    if (d.IsVersionedTexture(m_OutputRef))
        return;
    // A cloud intermediate is not a color filter. In particular, a mask that could not draw
    // must not expose its only input (the temporal cloud color) as a mask for transparent draws.
    if (m_PassthroughInputName.empty() && d.View.purpose == ViewPurpose::EditorScene &&
        m_Device && m_Device->BuildsPipelineRequestsOffCallingThread())
    {
        const auto cloud = CloudStageFor(m_ShaderPkg);
        if (cloud == CloudStage::March || cloud == CloudStage::Resolve || cloud == CloudStage::FrontMask)
            return;
    }
    // A view of the node's own input ref. ResolveTexture reads it before anything changes m_Inputs.
    std::string_view srcRef;
    if (!m_PassthroughInputName.empty())
    {
        if (const std::string* ref = m_Inputs.Find(m_PassthroughInputName))
            srcRef = *ref;
    }
    else if (m_Inputs.Size() == 1)
    {
        // Every single-input stage passes its sole input through — the old
        // graph auto-detected exactly this (the generic implicit rule).
        srcRef = m_Inputs.begin()->second;
    }
    if (srcRef.empty())
    {
        if (!m_LoggedStitchIssue)
        {
            m_LoggedStitchIssue = true;
            Logger::Log::Warning(
                "RenderPipeline FullscreenShader '{}': skipped with {} inputs and no "
                "passthroughInput — output '{}' is not threaded this frame",
                m_Id, m_Inputs.Size(), m_OutputRef);
        }
        return;
    }
    if (d.IsVersionedTexture(srcRef))
        return;
    const RenderGraph::RGTexture src = d.ResolveTexture(srcRef);
    if (src.IsValid())
        d.PublishTexture(m_OutputRef, src);
}

void FullscreenShaderNode::WritePushConstantDefaults(
    Rendering::NamedPushConstantWriter& writer) const
{
    for (const auto& entry : m_PushConstantDefaults)
    {
        switch (entry.ValueType)
        {
        case PushConstantEntry::Type::Float:
            writer.Add(entry.Name, entry.Value.F);
            break;
        case PushConstantEntry::Type::Int:
            writer.Add(entry.Name, entry.Value.I);
            break;
        }
    }
}

void FullscreenShaderNode::WriteReflectedPPFields(Rendering::NamedPushConstantWriter& writer,
                                                  const Rendering::BlockLayout& block,
                                                  const PostProcessSettings& settings,
                                                  const CubeLutGpuBindingState& cubeLut,
                                                  float shaderAnimationTime) const
{
    if (!m_PPOverrides)
        return;
    for (const auto& member : block.Members)
    {
        // Any fullscreen shader can declare a member with this name to receive
        // the engine's shader animation time in seconds.
        if (member.Name == "shaderAnimationTime")
        {
            writer.Add(member.Name, shaderAnimationTime);
            continue;
        }
        if (settings.TryWriteField(member.Name, writer))
            continue;
        (void)TextureService::TryWriteCubeLutPushMember(member.Name, cubeLut, writer);
    }
}

void FullscreenShaderNode::DeclareForView(ViewDeclare& d)
{
    Detail::FullscreenShaderNodeRenderer::Declare(*this, d);
}

bool Detail::FullscreenShaderNodeRenderer::HasShaderTextureBinding(
    const FullscreenShaderNode& node, std::string_view binding)
{
    if (!node.m_ShaderMeta)
        return false;

    for (const auto& set : node.m_ShaderMeta->Sets)
    {
        if (set.Set != 0)
            continue;
        for (const auto& candidate : set.Bindings)
        {
            if (candidate.Name == binding)
                return true;
        }
        break;
    }
    return false;
}

// A node with skipWhen fields is skipped when every field reads its skip value. A field that the
// settings do not know runs the node.
bool Detail::FullscreenShaderNodeRenderer::IsSkippedBy(const FullscreenShaderNode& node,
                                                       const PostProcessSettings& settings)
{
    if (node.m_SkipWhenFields.empty())
        return false;
    for (const auto& f : node.m_SkipWhenFields)
    {
        float v = 0.0f;
        if (!settings.TryReadField(f.Name, v) || std::abs(v - f.Value) > kSkipEpsilon)
            return false;
    }
    return true;
}

PostProcessSettings Detail::FullscreenShaderNodeRenderer::ViewSettings(const FullscreenShaderNode& node,
                                                                      RenderServices& services,
                                                                      GameEngine::Rendering::ViewId viewId,
                                                                      uint64 worldId, uint32 renderHeight)
{
    PostProcessSettings settings = services.GetEffectivePostProcessSettings(viewId, worldId);
    // A diagnostic view writes display-range values, not scene radiance, so it
    // reaches the display unexposed and untonemapped.
    if (node.m_Id == "Tonemap" && worldId != 0)
    {
        auto* shadows = services.GetFeature<ShadowMapRenderFeature>();
        if (shadows != nullptr && shadows->ShowsDiagnosticValues())
        {
            settings.Exposure = 1.0f;
            settings.DayCycleExposureEv = 0.0f;
            settings.AutoExposureActive = false;
            settings.ViewOutput = PostProcessViewOutput::NoLook; // preserve the diagnostic values
        }
    }
    // The same volume stack can feed views with different render heights, so the
    // per-view derived push fields (bloom + fog-glow pyramid scales) resolve here.
    settings.ResolveDerivedForRenderHeight(renderHeight);
    return settings;
}

// A shader binding a service texture (kServiceTextures) that its node does not list would get a
// placeholder of the wrong kind (a 2D texture for the Cube LUT's sampler3D), so the node refuses.
std::string Detail::FullscreenShaderNodeRenderer::MissingServiceTextures(const FullscreenShaderNode& node)
{
    std::string missing;
    for (const ServiceTextureName& entry : kServiceTextures)
    {
        const std::string_view name = entry.Name;
        if (!HasShaderTextureBinding(node, name))
            continue;
        if (std::find(node.m_ServiceTextureBindings.begin(), node.m_ServiceTextureBindings.end(), name) !=
            node.m_ServiceTextureBindings.end())
            continue;
        if (!missing.empty())
            missing += ", ";
        missing += "\"";
        missing += name;
        missing += "\"";
    }
    return missing;
}

void Detail::FullscreenShaderNodeRenderer::Declare(
    FullscreenShaderNode& node, ViewDeclare& d,
    const PassCustomizer& customizePass)
{
    auto* services = &d.Services;
    node.m_RenderServices = services;
    if (!node.m_RequiredPackage.empty() && !services->IsPackageAvailable(node.m_RequiredPackage))
    {
        node.StitchThrough(d);
        return;
    }
    node.EnsureCachedResources(services->GetDevice());

    if (!node.m_BasePipelineId.IsValid())
    {
        // Headless / shader unavailable (warn-once already emitted by
        // EnsureCachedResources): the chain must not break.
        node.StitchThrough(d);
        return;
    }

    if (!node.m_ServiceTexturesChecked)
    {
        node.m_ServiceTexturesChecked = true;
        const std::string missing = MissingServiceTextures(node);
        node.m_HasMissingServiceTextures = !missing.empty();
        if (node.m_HasMissingServiceTextures && !node.m_LoggedMissingServiceTextures)
        {
            node.m_LoggedMissingServiceTextures = true;
            Logger::Log::Error(
                "RenderPipeline FullscreenShader '{}': shaderpkg '{}' samples {} but the node does not list "
                "it; the node does not run. Add the names to the \"serviceTextures\" array of node '{}' (for "
                "the Cube LUT's tables, sampled by the Tonemap and HDRColorFx nodes: \"serviceTextures\": "
                "[\"uLut3d\", \"uLut1d\"], with a LinearClamp sampler for each).",
                node.m_Id, node.m_ShaderPkg, missing, node.m_Id);
        }
    }
    if (node.m_HasMissingServiceTextures)
    {
        node.StitchThrough(d);
        return;
    }

    const auto viewId = d.View.id;
    const uint64 worldId = d.View.worldId;

    // PP settings evaluated ONCE at declaration — the skip gate and the
    // exec-time push constants must agree (captured by value below).
    const PostProcessSettings* cachedSettings = d.CachedPostProcess;
    PostProcessSettings localSettings;
    const bool needsTonemapDiagCopy = node.m_Id == "Tonemap" && worldId != 0;
    if (!cachedSettings || needsTonemapDiagCopy)
    {
        localSettings = ViewSettings(node, *services, viewId, worldId, d.RenderHeight);
        cachedSettings = &localSettings;
    }
    const PostProcessSettings& settings = *cachedSettings;

    // The old SetActivationPredicate, evaluated at declaration: skipped =
    // not declared (+ the chain variable threads through).
    if (IsSkippedBy(node, settings))
    {
        if (node.m_StitchWhenSkipped && node.HasPassthroughSource())
            node.StitchThrough(d);
        return;
    }

    // Ask for every stage on the activation frame, even when its producer is still building.
    // Check the actual target format before resolving any inputs or advancing temporal history.
    const CloudStage cloud = CloudStageFor(node.m_ShaderPkg);
    const bool versionedOutput = d.IsVersionedTexture(node.m_OutputRef);
    RenderGraph::RGTexture cloudOutput{};
    if (cloud != CloudStage::None && d.View.purpose == ViewPurpose::EditorScene &&
        node.m_DepthOutputRef.empty() && node.m_Device->BuildsPipelineRequestsOffCallingThread())
    {
        const auto previous = d.FindPublishedViewTexture(viewId, node.m_OutputRef);
        cloudOutput = d.ResolveTexture(node.m_OutputRef);
        if (cloudOutput.IsValid())
        {
            // Materializing a regular target also publishes it. Keep the allocation private
            // until the draw is declared, including when a later input or buffer is missing.
            if (!versionedOutput && !previous.IsValid())
                d.PublishTexture(node.m_OutputRef, {});
            const auto& desc = d.Frame.Graph().ResourceDesc(cloudOutput.Id);
            const RenderGraph::RGAttachmentKeyInput color{0, false, static_cast<TextureFormat>(desc.Format),
                                                          desc.SampleCount};
            const auto key = RenderGraph::DeriveFormatKey(&color, 1, node.m_Device->GetSwapchainTextureFormat());
            const auto state = node.m_Device->RequestGraphicsPipeline(node.m_BasePipelineId, key);
            if (state == PipelineBuildState::Pending)
                services->Views().RequestViewFrame(viewId);

            // ResolveTexture can create a texture that nobody wrote. Only a published upstream
            // cloud result can feed a dependent stage. A custom graph can omit a binding.
            const auto published = [&](const char* binding) {
                const auto* ref = node.m_Inputs.Find(binding);
                return !ref || d.FindPublishedViewTexture(viewId, *ref).IsValid();
            };
            if (state != PipelineBuildState::Warm || !published("uNearField") ||
                !published("uMarch") || !published("uClouds"))
            {
                if (cloud == CloudStage::Composite || cloud == CloudStage::Layer)
                    node.StitchThrough(d);
                return;
            }
        }
    }

    // Identity elision (FinalCopy): a pure single-input copy whose input is
    // already single-sample adds nothing — thread the chain variable. The
    // old graph reached the same end state by culling the copy once the
    // spine redirected View.Resolve away from it; here it is structural and
    // explicit. Never elides a blending stage or a multisampled input (the
    // copy IS the resolve fallback then).
    //
    // An extent mismatch is NOT an identity, whatever the formats say: under an
    // internal-resolution split the stage's input and output sit on opposite
    // sides of the crossing, and eliding would publish the internal-extent
    // texture under the display-extent name — a silent resolution downgrade of
    // everything downstream, or (when the output is the smaller of the two) a
    // downscale of the finished image. Running the stage performs the resample
    // the extents ask for.
    // An input that is not a render target is not an identity either: hosts
    // attach the published image as a color target.
    if (!versionedOutput && node.m_ElideWhenIdentity && node.m_Inputs.Size() == 1 &&
        !d.IsVersionedTexture(node.m_Inputs.begin()->second) && !node.m_AlphaBlend &&
        node.m_BlendMode == FullscreenShaderNode::BlendMode::Disabled)
    {
        const RenderGraph::RGTexture in = d.ResolveTexture(node.m_Inputs.begin()->second);
        // The output is RESOLVED, not peeked: the extent that decides identity
        // is the one the stage would actually render into, and resolving is
        // idempotent within the frame (the stage resolves the same ref below).
        const RenderGraph::RGTexture out = cloudOutput.IsValid() ? cloudOutput : d.ResolveTexture(node.m_OutputRef);
        if (in.IsValid() && d.Frame.Graph().ResourceDesc(in.Id).SampleCount == 1)
        {
            const auto& inDesc = d.Frame.Graph().ResourceDesc(in.Id);
            const bool sameExtent =
                !out.IsValid() || (d.Frame.Graph().ResourceDesc(out.Id).Width == inDesc.Width &&
                                   d.Frame.Graph().ResourceDesc(out.Id).Height == inDesc.Height);
            if (sameExtent && IsColorAttachable(inDesc))
            {
                d.PublishTexture(node.m_OutputRef, in);
                return;
            }
        }
    }

    // Inputs and buffers resolve at declaration; an unresolved ref declines the stage (stitch keeps the chain
    // alive). Render-graph textures resolve their physical handles in Execute so transient textures are realized
    // first. A binding name points into a string of the node, which the pass record already refers to.
    TextureBindingList textureBindings;
    TextureEdgeList textureEdges;
    for (const auto& name : node.m_InputNames)
    {
        if (const std::string* gate = node.m_InputGates.Find(name); gate && IsGateInactive(settings, *gate))
        {
            textureBindings.PushBack({&name, services->Textures().GetDefaultBlackTexture()});
            continue;
        }
        const auto& ref = *node.m_Inputs.Find(name);
        const RenderGraph::RGTexture t = ResolveInputTexture(d, cloud, name, ref);
        if (!t.IsValid() &&
            std::find(node.m_OptionalInputs.begin(), node.m_OptionalInputs.end(), name) != node.m_OptionalInputs.end())
        {
            textureBindings.PushBack({&name, services->Textures().GetDefaultBlackTexture()});
            continue;
        }
        if (!t.IsValid())
        {
            if (!node.m_LoggedUnresolvedInput)
            {
                node.m_LoggedUnresolvedInput = true;
                Logger::Log::Warning(
                    "RenderPipeline FullscreenShader '{}': input '{}' ref '{}' did not resolve "
                    "— stage skipped (chain threads through)",
                    node.m_Id, name, ref);
            }
            node.StitchThrough(d);
            return;
        }
        // A StorageReadWrite input is declared as a sampled read.
        bool isWrite = false;
        if (const std::string* usage = node.m_InputUsages.Find(name))
            isWrite = ParsePipelineBindingAccess(*usage) == PipelineBindingAccess::Write;
        // A declined stage stitches, so the chain stays alive.
        if (Detail::DeclinesSampledInputOfOtherSampleClass(
                d.Frame.Graph().ResourceDesc(t.Id).SampleCount, Detail::IsMultisampledBinding(node.m_ShaderMeta.get(), name),
                isWrite, node.m_LoggedMultisampledInput, "FullscreenShader", node.m_Id, name,
                "the stage is skipped and the chain threads through"))
        {
            node.StitchThrough(d);
            return;
        }
        textureEdges.PushBack({t, isWrite});
        textureBindings.PushBack({&name, {}, t});
    }

    // Asset textures are ordinary descriptors, not render-graph resources.
    // Resolve them after package availability gating so a disabled package
    // never probes its unmounted source.
    GameEngine::AssetManager* assets = GameEngine::EngineCore::GetInstance().TryGetAssetManager();
    if (!node.m_AssetTextures.Empty() && assets)
    {
        for (const auto& [name, path] : node.m_AssetTextures)
        {
            const GUID guid = assets->ResolveAssetGuid(path);
            const Rendering::TextureHandle texture = services->Textures().GetOrUpload(guid);
            if (texture.IsValid())
                textureBindings.PushBack({&name, texture});
        }
    }

    BufferBindingList bufferBindings;
    BufferEdgeList bufferEdges;
    for (const auto& name : node.m_BufferNames)
    {
        const PipelineBufferBindingRG b = d.ResolveBuffer(*node.m_Buffers.Find(name));
        if (!b.IsValid())
        {
            if (!node.m_LoggedMissingBufferBindings)
            {
                node.m_LoggedMissingBufferBindings = true;
                Logger::Log::Warning(
                    "RenderPipeline FullscreenShader '{}': buffer '{}' ref '{}' did not resolve "
                    "— stage skipped (chain threads through)",
                    node.m_Id, name, *node.m_Buffers.Find(name));
            }
            node.StitchThrough(d);
            return;
        }
        if (b.Graph.IsValid())
        {
            // A StorageReadWrite buffer is declared as a read.
            bool isWrite = false;
            if (const std::string* usage = node.m_BufferUsages.Find(name))
                isWrite = ParsePipelineBindingAccess(*usage) == PipelineBindingAccess::Write;
            RenderGraph::RGBufferRead readAccess = RenderGraph::RGBufferRead::Storage;
            uint32_t binding = 0;
            Rendering::DescriptorType dtype{};
            if (!isWrite && node.m_ShaderMeta &&
                Rendering::TryGetSet0BindingByName(*node.m_ShaderMeta, name, binding, dtype) &&
                dtype == Rendering::DescriptorType::UniformBuffer)
                readAccess = RenderGraph::RGBufferRead::Uniform;
            bufferEdges.PushBack({b.Graph, isWrite, readAccess});
        }
        bufferBindings.PushBack({&name, b.Buffer, b.Offset, b.Size});
    }
    // The view's exposure compensation state is a per-view input the engine provides, like the view's
    // exposure: a shader that declares uCompensation (Includes/exposure_compensation.glsl) reads it
    // without a pipeline entry, while the view's Auto exposure resolves it. Otherwise the binding takes
    // the placeholder, which reads as not written.
    if (settings.IsAutoExposureActive())
    {
        static const std::string kCompensationBinding = "uCompensation";
        uint32_t binding = 0;
        Rendering::DescriptorType dtype{};
        if (node.m_ShaderMeta && !node.m_Buffers.Contains(kCompensationBinding) &&
            Rendering::TryGetSet0BindingByName(*node.m_ShaderMeta, kCompensationBinding, binding, dtype))
        {
            const PipelineBufferBindingRG compensation = ResolveViewExposureCompensation(d);
            if (compensation.IsValid())
            {
                bufferEdges.PushBack({compensation.Graph, false, RenderGraph::RGBufferRead::Storage});
                bufferBindings.PushBack({&kCompensationBinding, compensation.Buffer, compensation.Offset, compensation.Size});
            }
        }
    }

    // Output resolved LAST: a declined stage never materializes a pool
    // texture nothing writes. (The old presentation-target/backbuffer
    // fallback dies — the frame driver owns the backbuffer.)
    const RenderGraph::RGTexture out = cloudOutput.IsValid() ? cloudOutput : d.ResolveTexture(node.m_OutputRef);
    if (!out.IsValid())
    {
        if (!node.m_LoggedUnresolvedOutput)
        {
            node.m_LoggedUnresolvedOutput = true;
            Logger::Log::Warning(
                "RenderPipeline FullscreenShader '{}': output ref '{}' did not resolve — "
                "stage skipped (chain threads through)",
                node.m_Id, node.m_OutputRef);
        }
        node.StitchThrough(d);
        return;
    }
    // A stage sampling its own color attachment is a Vulkan feedback loop the
    // graph would silently merge (the combined access takes the write layout)
    // — reachable when chain threading desynchronizes a ping-pong pair.
    // Decline + stitch; only Sampled (non-write) inputs participate.
    for (const TextureEdge& edge : textureEdges)
    {
        if (edge.IsWrite || edge.Texture.Id != out.Id)
            continue;
        if (!node.m_LoggedSelfReferentialOutput)
        {
            node.m_LoggedSelfReferentialOutput = true;
            Logger::Log::Warning(
                "RenderPipeline FullscreenShader '{}': input and output resolve to the same "
                "texture (feedback loop) — stage skipped (chain threads through)",
                node.m_Id);
        }
        node.StitchThrough(d);
        return;
    }
    // Desc snapshots BY VALUE — references into the resource table don't
    // survive later resolves (the materializer can grow it).
    const RenderGraph::RGResourceDesc od = d.Frame.Graph().ResourceDesc(out.Id);

    RenderGraph::RGTexture depthOutput{};
    if (!node.m_DepthOutputRef.empty())
    {
        depthOutput = d.ResolveTexture(node.m_DepthOutputRef);
        if (!depthOutput.IsValid())
            return;
        const auto depthDescription = d.Frame.Graph().ResourceDesc(depthOutput.Id);
        if (depthDescription.Width != od.Width || depthDescription.Height != od.Height ||
            depthDescription.SampleCount != od.SampleCount)
            return;
    }

    PassCustomization customization{};
    if (customizePass && !customizePass(d, od, customization))
    {
        node.StitchThrough(d);
        return;
    }
    for (const PassCustomization::SampledTexture& sampled : customization.SampledTextures)
    {
        if (!sampled.Texture.IsValid())
            continue;
        textureEdges.PushBack({sampled.Texture, false});
        textureBindings.PushBack({sampled.Binding, {}, sampled.Texture});
    }
    const RenderGraph::RGTexture passOutput =
        customization.Output.IsValid() ? customization.Output : out;

    // MSAA resolve pair: only when targeting the multisampled View.Color
    // with a single-sample, format-matched, distinct resolve. The resolve pass
    // is declared after the chain's final segment.
    RenderGraph::RGTexture resolvePair{};
    if (out.Id == d.ViewColor.Id && d.ViewResolve.IsValid() && d.ViewResolve.Id != out.Id &&
        od.SampleCount > 1)
    {
        const RenderGraph::RGResourceDesc rd = d.Frame.Graph().ResourceDesc(d.ViewResolve.Id);
        if (Passes::CanResolveMsaaColor(static_cast<Rendering::TextureFormat>(od.Format), od.SampleCount,
                                        static_cast<Rendering::TextureFormat>(rd.Format), rd.SampleCount))
        {
            resolvePair = d.ViewResolve;
        }
        else
        {
            static std::atomic<int> sResolveWarnBudget{8};
            if (sResolveWarnBudget.fetch_sub(1, std::memory_order_relaxed) > 0)
                Logger::Log::Warning(
                    "RenderPipeline FullscreenShader '{}': skipping resolve pair due to an "
                    "invalid resolve target (colorSamples={}, resolveSamples={}, colorFmt={}, "
                    "resolveFmt={}).",
                    node.m_Id, od.SampleCount, rd.SampleCount, od.Format, rd.Format);
        }
    }

    const bool blendEnabled = (node.m_BlendMode != FullscreenShaderNode::BlendMode::Disabled) || node.m_AlphaBlend;
    const uint32_t outW = od.Width;
    const uint32_t outH = od.Height;
    const float shaderAnimationTime = services->GetShaderAnimationTimeSeconds();

    // CubeLUT GPU binding captured at declaration (identity fallbacks).
    CubeLutGpuBindingState cubeLut{};
    if (node.m_PPOverrides)
        (void)services->Textures().TryGetCubeLutGpuBinding(
            services->GetEffectivePostProcessSettings(viewId, worldId), cubeLut);

    Rendering::TextureHandle bloomLensDirt{};
    {
        GUID::Data raw{};
        static_assert(sizeof(raw) == sizeof(settings.BloomLensDirtAssetGuidWords));
        std::memcpy(raw.data(), settings.BloomLensDirtAssetGuidWords,
                    sizeof(settings.BloomLensDirtAssetGuidWords));
        const GUID guid(raw);
        if (!guid.IsNull())
            bloomLensDirt = services->Textures().GetOrUpload(guid);
    }

    // Ping-pong chain: run the same fullscreen draw N times, rethreading the
    // scene-color binding through two transient targets (iterative effects,
    // e.g. an iterative fullscreen filter). Segment count comes from the DECLARATION-captured
    // settings, so only live segments are declared — no zeroed tail passes.
    int32_t chainCount = 1;
    size_t sceneColorIdx = std::numeric_limits<size_t>::max();
    if (node.m_UsePingPongFullscreenChain)
    {
        for (size_t i = 0; i < node.m_InputNames.size(); ++i)
        {
            if (node.m_InputNames[i] == node.m_PingPongSceneColorBinding)
            {
                sceneColorIdx = i;
                break;
            }
        }
        if (sceneColorIdx == std::numeric_limits<size_t>::max())
        {
            if (!node.m_LoggedPingPongMissingSceneInput)
            {
                node.m_LoggedPingPongMissingSceneInput = true;
                Logger::Log::Warning(
                    "RenderPipeline FullscreenShader '{}': pingPongChain enabled but no input "
                    "binding named '{}' (check node 'inputs') — running a single pass",
                    node.m_Id, node.m_PingPongSceneColorBinding);
            }
        }
        else
        {
            float passCount = 1.0f;
            if (!node.m_PingPongPassCountField.empty() &&
                settings.TryReadField(node.m_PingPongPassCountField, passCount))
            {
                chainCount = std::clamp(static_cast<int32_t>(passCount + 0.5f), 1,
                                        FullscreenShaderNode::kMaxPingPongChainSegments);
            }
            else if (!node.m_LoggedPingPongBadPassCountField)
            {
                node.m_LoggedPingPongBadPassCountField = true;
                Logger::Log::Warning(
                    "RenderPipeline FullscreenShader '{}': pingPongChain has no resolvable "
                    "'passCountField' ('{}') — running a single pass",
                    node.m_Id, node.m_PingPongPassCountField);
            }
        }
    }

    RenderGraph::RGTexture ping[2]{};
    if (chainCount > 1)
    {
        Rendering::TextureDesc pdesc{};
        pdesc.width = od.Width;
        pdesc.height = od.Height;
        pdesc.depth = 1;
        pdesc.mipLevels = 1;
        pdesc.arrayLayers = 1;
        pdesc.sampleCount = 1;
        pdesc.format = od.Format;
        pdesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                            Rendering::TextureUsage::ShaderResource);
        const std::string& pingAName = d.PassName(".PingA");
        const std::string& pingBName = d.PassName(".PingB");
        pdesc.debugName = pingAName.c_str();
        ping[0] = d.Frame.CreateTexture(pingAName.c_str(), pdesc);
        pdesc.debugName = pingBName.c_str();
        ping[1] = d.Frame.CreateTexture(pingBName.c_str(), pdesc);
        if (!ping[0].IsValid() || !ping[1].IsValid())
            chainCount = 1;
    }

    // The textures standing in for the output (a temporal history written and read back, the
    // ping-pong chain) hold scene colour at the frame's pre-exposure when the output does.
    if (d.IsPreExposed(out))
    {
        d.MarkPreExposed(passOutput);
        for (const PassCustomization::SampledTexture& sampled : customization.SampledTextures)
            d.MarkPreExposed(sampled.Texture);
        d.MarkPreExposed(ping[0]);
        d.MarkPreExposed(ping[1]);
    }

    static const char* const kSegSuffix[FullscreenShaderNode::kMaxPingPongChainSegments] = {"", ".Pp1", ".Pp2", ".Pp3"};

    for (int32_t seg = 0; seg < chainCount; ++seg)
    {
        const bool finalSeg = (seg == chainCount - 1);
        // Segment source/target: scene -> A -> B -> A -> ... -> out.
        const RenderGraph::RGTexture segSrc = (seg == 0) ? RenderGraph::RGTexture{} : ping[(seg - 1) & 1];
        const RenderGraph::RGTexture finalOut = passOutput;
        const RenderGraph::RGTexture segOut = finalSeg ? finalOut : ping[seg & 1];

        TextureBindingList segmentTextureBindings = textureBindings;
        if (seg > 0)
        {
            segmentTextureBindings[sceneColorIdx].Texture = {};
            segmentTextureBindings[sceneColorIdx].Graph = segSrc;
        }

        d.Frame.AddPass(
            d.PassName(kSegSuffix[seg]).c_str(), Rendering::PassPhase::kPostProcess,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(node.m_BasePipelineId);
                for (size_t i = 0; i < textureEdges.Size(); ++i)
                {
                    const RenderGraph::RGTexture t = (seg > 0 && i == sceneColorIdx) ? segSrc : textureEdges[i].Texture;
                    if (textureEdges[i].IsWrite)
                        p.Write(t, RenderGraph::RGTextureWrite::Storage);
                    else
                        p.Read(t, RenderGraph::RGTextureRead::Sampled);
                }
                for (const BufferEdge& edge : bufferEdges)
                {
                    if (edge.IsWrite)
                        p.Write(edge.Buffer, RenderGraph::RGBufferWrite::Storage);
                    else
                        p.Read(edge.Buffer, edge.ReadAccess);
                }

                RenderGraph::RGAttachmentOps ops{};
                // Full-screen overwrite: DontCare unless blending reads the dst.
                // Deliberate change from the old unconditional Load (a Load here
                // would also derive a read that keeps dead producers alive) —
                // flagged for the gate-1 visual pass. Non-final chain segments
                // always fully overwrite their ping target.
                if (versionedOutput)
                    ops.Load = RenderGraph::RGLoadOp::Clear;
                else
                    ops.Load = (blendEnabled && finalSeg) ? RenderGraph::RGLoadOp::Load
                                                          : RenderGraph::RGLoadOp::DontCare;
                ops.Store = RenderGraph::RGStoreOp::Store;
                p.AttachColor(0, segOut, ops);
                if (depthOutput.IsValid())
                {
                    RenderGraph::RGAttachmentOps depthOps{};
                    depthOps.Load = RenderGraph::RGLoadOp::DontCare;
                    depthOps.Store = RenderGraph::RGStoreOp::Store;
                    p.AttachDepth(depthOutput, depthOps, RenderGraph::RGDepthAccess::ReadWrite);
                }
            },
            [&node, textureBindings = std::move(segmentTextureBindings), bufferBindings, settings, cubeLut,
             bloomLensDirt, shaderAnimationTime, floatPushConstants = customization.FloatPushConstants,
#if GE_DEBUG_INSTRUMENTATION
             declaredNameStorage = NameStorageOf(node),
#endif
             outW, outH](
                RenderGraph::RGContext& ctx)
            {
#if GE_DEBUG_INSTRUMENTATION
                assert(declaredNameStorage == NameStorageOf(node) &&
                       "FullscreenShader: a binding name container changed between declare and execute");
#endif
                auto* cl = ctx.Cmd;
                auto* device = ctx.GetDevice();
                if (!cl || !device || !node.m_BasePipelineId.IsValid())
                    return;
                const Rendering::PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(node.m_BasePipelineId);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);

                // The block is pushed whenever the shader declares one: the JSON defaults, the Tonemap output
                // encoding, then the post-process fields of the settings that the declare captured. A member that
                // gets no value is zero.
                if (node.m_ShaderMeta && !node.m_ShaderMeta->PushConstants.empty())
                {
                    Rendering::NamedPushConstantWriter pcw(*node.m_ShaderMeta,
                                                           node.m_ShaderMeta->PushConstants[0].Name);
                    if (pcw.IsValid())
                    {
                        node.WritePushConstantDefaults(pcw);

                        if (node.m_Id == "Tonemap")
                        {
                            // The per-view Tonemap only maps scene HDR ->
                            // display-referred LINEAR; it never applies the output
                            // transfer function. Exactly one terminal pass owns
                            // the encode (FinalSRGBEncode or the hardware sRGB
                            // swapchain). This node's source is the pipeline's
                            // scene-HDR chain, upstream of any UI blend, so its
                            // input space is linear in every output config.
                            pcw.Add("outEncoding",
                                    Passes::SelectTonemapOutEncoding(
                                        device, Passes::FinalizeInputSpace::Linear));
                            const auto hdrState = device->GetHdrOutputState();
                            const auto& hdrMetadata = hdrState.staticMetadata;
                            const float outputMaxLinear =
                                Rendering::GetHdrOutputMaxLinearValue(hdrState);
                            pcw.Add("dayCycleExposureEv", settings.DayCycleExposureEv);
                            pcw.Add("paperWhiteNits", hdrMetadata.paperWhiteNits);
                            pcw.Add("maxOutputNits",
                                    std::max(hdrMetadata.paperWhiteNits,
                                             hdrMetadata.paperWhiteNits * outputMaxLinear));
                        }

                        node.WriteReflectedPPFields(pcw, node.m_ShaderMeta->PushConstants[0].Block, settings,
                                               cubeLut, shaderAnimationTime);
                        if (node.m_Id == "Tonemap")
                        {
                            // The view's output overrides the blended look after
                            // the reflected write; no volume authors it.
                            if (settings.ViewOutput == PostProcessViewOutput::NoLook)
                                pcw.Add("look", Passes::kTonemapNoLookArm);
                        }
                        for (const PassCustomization::FloatPushConstant& constant : floatPushConstants)
                        {
                            pcw.Add(*constant.Name, constant.Value);
                        }

                        pcw.Flush(cl);
                    }
                }

                // Viewport from the DECLARED output extent (the old swapchain /
                // 1280x720 fallback chain dies — the desc is always known here).
                cl->SetViewport(0.0f, 0.0f, (float)outW, (float)outH);
                cl->SetScissor(0, 0, (int)outW, (int)outH);

                if (node.m_ShaderMeta && !node.m_Set0Desc.layout.bindings.empty())
                {
                    auto set0 = device->CreateDescriptorSet(node.m_Set0Desc);

                    // Track which reflected set0 bindings we actually write so the
                    // unwired remainder can be safely defaulted below.
                    Detail::WrittenSet0Bindings writtenBindings;

                    uint32_t binding = 0;
                    Rendering::DescriptorType dtype{};
                    for (const auto& bb : bufferBindings)
                    {
                        if (!bb.Buffer.IsValid())
                            continue;
                        if (Rendering::TryGetSet0BindingByName(*node.m_ShaderMeta, *bb.Name, binding, dtype))
                        {
                            if (dtype == Rendering::DescriptorType::StorageBuffer)
                            {
                                device->UpdateStorageBufferBinding(set0, binding, bb.Buffer,
                                                                   static_cast<size_t>(bb.Offset),
                                                                   static_cast<size_t>(bb.Size));
                                writtenBindings.PushBack(binding);
                            }
                            else if (dtype == Rendering::DescriptorType::UniformBuffer)
                            {
                                device->UpdateBufferBinding(set0, binding, bb.Buffer,
                                                            static_cast<size_t>(bb.Offset),
                                                            static_cast<size_t>(bb.Size));
                                writtenBindings.PushBack(binding);
                            }
                        }
                    }

                    Rendering::NamedDescriptorWriter wdesc(device, set0, *node.m_ShaderMeta, 0);
                    for (const auto& tb : textureBindings)
                    {
                        const Rendering::TextureHandle texture = tb.Graph.IsValid() ? ctx.GetTexture(tb.Graph) : tb.Texture;
                        if (!texture.IsValid() || !wdesc.Has(*tb.Name))
                            continue;
                        std::string_view samplerPreset;
                        if (const std::string* preset = node.m_Samplers.Find(*tb.Name))
                            samplerPreset = *preset;
                        if (!Rendering::TryGetSet0BindingByName(*node.m_ShaderMeta, *tb.Name, binding, dtype))
                            continue;
                        const auto layoutBinding = std::find_if(node.m_Set0Desc.layout.bindings.begin(),
                            node.m_Set0Desc.layout.bindings.end(),
                            [binding](const auto& entry) { return entry.binding == binding; });
                        if (layoutBinding == node.m_Set0Desc.layout.bindings.end())
                            continue;
                        const auto sampler = Detail::RequiresPointSampling(
                            device->GetTextureFormat(texture), device->GetCapabilities())
                            ? node.m_PointClampSampler : node.SamplerForPreset(samplerPreset);
                        if (layoutBinding->type == Rendering::DescriptorType::Texture)
                            wdesc.AddTexture(*tb.Name, texture);
                        else if (layoutBinding->type == Rendering::DescriptorType::CombinedImageSampler &&
                                 sampler.IsValid())
                            wdesc.AddCombinedImageSampler(*tb.Name, texture, sampler);
                        else
                            continue;
                        writtenBindings.PushBack(binding);
                    }
                    for (const auto& layoutBinding : node.m_Set0Desc.layout.bindings)
                    {
                        if (layoutBinding.type != Rendering::DescriptorType::Sampler)
                            continue;
                        Rendering::DescriptorSetUpdate update{};
                        update.binding = layoutBinding.binding;
                        update.type = Rendering::DescriptorType::Sampler;
                        update.samplers = {node.m_LinearClampSampler};
                        device->UpdateDescriptorSet(set0, update);
                        writtenBindings.PushBack(layoutBinding.binding);
                    }
                    for (const auto& svc : node.m_ServiceTextureBindings)
                    {
                        if (!wdesc.Has(svc))
                            continue;
                        Rendering::TextureHandle svcTex{};
                        if (const ServiceTextureName* service = FindServiceTexture(svc))
                        {
                            switch (service->Texture)
                            {
                            case ServiceTexture::CubeLut3D:
                                svcTex = cubeLut.Lut3D;
                                break;
                            case ServiceTexture::CubeLut1DStrip:
                                svcTex = cubeLut.Lut1DStrip;
                                break;
                            case ServiceTexture::BloomLensDirt:
                                svcTex = bloomLensDirt;
                                break;
                            }
                        }
                        if (svcTex.IsValid())
                        {
                            wdesc.AddCombinedImageSampler(svc, svcTex, node.m_LinearClampSampler);
                            if (Rendering::TryGetSet0BindingByName(*node.m_ShaderMeta, svc, binding, dtype))
                                writtenBindings.PushBack(binding);
                        }
                    }
                    // tonemap.frag's ACES 2 tier tables: engine-owned static
                    // data (set 0, binding 2), not graph-wired — bound whenever
                    // the shader declares the block (the Tonemap node, and any
                    // shader including tonemap_aces2.glsl).
                    if (wdesc.Has("Aces2Tables"))
                    {
                        const Rendering::BufferHandle aces2Tables =
                            Rendering::Passes::GetAces2TablesBuffer(device);
                        if (aces2Tables.IsValid())
                        {
                            wdesc.AddStorageBuffer("Aces2Tables", aces2Tables, 0,
                                                   Rendering::Passes::GetAces2TablesBufferBytes());
                            if (Rendering::TryGetSet0BindingByName(*node.m_ShaderMeta, "Aces2Tables", binding, dtype))
                                writtenBindings.PushBack(binding);
                        }
                    }
                    wdesc.Flush();

                    // Any reflected set0 binding the rendergraph didn't wire is left
                    // unbound by the writes above — on a device without
                    // nullDescriptor that is a VUID + undefined read. Default-fill
                    // the remainder with safe placeholders (real binds above win).
                    const Rendering::BufferHandle defaultBuffer =
                        node.m_RenderServices ? node.m_RenderServices->GetDefaultPlaceholderBuffer()
                                         : Rendering::BufferHandle{};
                    const Rendering::TextureHandle defaultTexture =
                        node.m_RenderServices ? node.m_RenderServices->Textures().GetDefaultBlackTexture()
                                         : Rendering::TextureHandle{};
                    Detail::DefaultFillUnwrittenSet0Bindings(
                        device, set0, node.m_Set0Desc.layout, *node.m_ShaderMeta, writtenBindings, defaultBuffer,
                        defaultTexture, node.m_LinearClampSampler, node.m_Id, node.m_LoggedDefaultedBindings);

                    cl->BindDescriptorSet(0, set0, pipe);
                }

                cl->Draw(node.m_VertexCount, node.m_InstanceCount);
            });
    }
    if (resolvePair.IsValid())
    {
        const Rendering::Passes::MsaaResolveViewBuffers resolveView =
            MsaaResolveViewBuffersFor(d.ResolveBuffer(Names::Res::ViewParams), ResolveViewExposureHistory(d),
                                      d.Services.GetDefaultPlaceholderBuffer());
        Rendering::Passes::AddMsaaColorResolvePassRG(d.Frame, passOutput, resolvePair, d.ViewBloomSampleDelta,
                                                     resolveView, d.PassName("ColorResolve").c_str());
    }

    // The chain variable: downstream resolvers of the output ref see THIS
    // stage's output from here on.
    d.PublishTexture(node.m_OutputRef, passOutput);
}

bool DepthPixelationNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    auto j = nlohmann::json::parse(nodeJson);
    m_SourceRef = j.contains("source") ? j.at("source").get<std::string>()
                                      : j.at("inputs").at("uSceneColor").get<std::string>();
    m_ResultRef = j.at("output").get<std::string>();
    j["inputs"] = nlohmann::json::object();
    j["buffers"] = {{"PixelationParams", "Pixelation.Params"}};
    j["bufferUsages"] = {{"PixelationParams", "ConstantBuffer"}};
    j["samplers"] = nlohmann::json::object();
    j.erase("skipWhen");
    j.erase("passthroughInput");
    j["depthOutput"] = "Pixelation.OutputDepth";
    j["ppOverrides"] = true;
    for (int i = 0; i < RenderServices::DepthPixelationViews::kMaxBands; ++i)
        for (const char* kind : {"Color", "Depth"})
        {
            const std::string band = "Band" + std::to_string(i);
            const std::string binding = "u" + band + kind;
            j["inputs"][binding] = "Pixelation." + band + kind;
            j["samplers"][binding] = "LinearClamp";
        }
    j["inputs"]["uSkyColor"] = "Pixelation.SkyColor";
    j["samplers"]["uSkyColor"] = "LinearClamp";
    return FullscreenShaderNode::Initialize(std::move(nodeId), j.dump(), outError);
}

void DepthPixelationNode::DeclareForView(ViewDeclare& d)
{
    const auto* bands = d.Services.FindDepthPixelationViews(d.View.id);
    const auto& pp = d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    const bool simple = pp.DepthPixelationSimpleScreenSpace != 0;
    if (!bands || (pp.DepthPixelationIntensity <= 0 && pp.DepthPixelationDebugRanges == 0))
    {
        d.PublishTexture(m_ResultRef, d.ResolveTexture(m_SourceRef));
        return;
    }
    const auto sky = bands->Views[simple ? 0 : RenderServices::DepthPixelationViews::kSkyIndex];
    const auto skyColor = d.FindPublishedViewTexture(sky, m_SourceRef);
    if (!skyColor.IsValid())
    {
        d.PublishTexture(m_ResultRef, d.ResolveTexture(m_SourceRef));
        return;
    }
    d.PublishTexture("Pixelation.SkyColor", skyColor);
    struct alignas(16) PixelationParams
    {
        std::array<std::array<float, 4>, 11> BandUV;
        std::array<std::array<float, 4>, 11> BandGrid;
        std::array<float, 4> DisplayMode;
        std::array<float, 16> InvProjection;
    };
    const auto params = d.Frame.AllocUpload<PixelationParams>();
    if (!params.Valid()) return;
    if (simple)
        params.Ptr->BandUV.fill(bands->UVTransforms[0]);
    else
        params.Ptr->BandUV = bands->UVTransforms;
    params.Ptr->InvProjection = {};
    if (simple)
    {
        // Reconstruct against the full-resolution source camera, including
        // its stabilization and guard pixels.
        const auto& rasterCamera = *d.Services.Views().FindCameraData(bands->Cameras[0]);
        const auto inverse = GameEngine::Mathematics::Inverse(rasterCamera.proj);
        std::memcpy(params.Ptr->InvProjection.data(), inverse.Data(), sizeof(rasterCamera.proj));
    }
    params.Ptr->DisplayMode = {0, simple ? 1.0f : 0.0f, 0, 0};
    for (int i = 0; i <= RenderServices::DepthPixelationViews::kSkyIndex; ++i)
    {
        float pixelWidth, pixelHeight;
        if (pp.DepthPixelationAutoBandResolution != 0 || pp.DepthPixelationResolutionMode == 1)
        {
            float divisor = pp.GetDepthPixelationBandDivisor(i);
            if (pp.DepthPixelationAutoBandResolution != 0)
            {
                const int exponent = i == RenderServices::DepthPixelationViews::kSkyIndex
                    ? 0 : std::max(0, std::clamp(pp.DepthPixelationBandCount, 1, 10) - 1 - i);
                divisor = static_cast<float>(std::clamp(pp.DepthPixelationAutoFarPixelSize, 1, 2) * (1 << exponent));
            }
            divisor = std::isfinite(divisor) ? std::max(1.0f, divisor) : 1.0f;
            pixelWidth = pixelHeight = divisor;
        }
        else
        {
            const auto extent = RenderServices::DepthPixelationRasterExtent(pp, i, d.OutputWidth, d.OutputHeight);
            pixelWidth = float(d.OutputWidth) / extent[0];
            pixelHeight = float(d.OutputHeight) / extent[1];
        }
        // All display grids share the same origin. Exact screen-pixel steps
        // keep Auto's powers of two nested even at odd viewport dimensions.
        // Camera stabilization affects sampling, not the display-cell borders.
        params.Ptr->BandGrid[i] = {pixelWidth / std::max(1u, d.OutputWidth),
                                  pixelHeight / std::max(1u, d.OutputHeight), 0, 0};
    }
    d.PublishBuffer("Pixelation.Params", {params.Buffer, params.Offset, sizeof(PixelationParams), {}});
    for (int i = 0; i < RenderServices::DepthPixelationViews::kMaxBands; ++i)
    {
        const auto child = simple ? sky : (bands->Views[i] != 0 ? bands->Views[i] : sky);
        auto color = simple ? skyColor : d.FindPublishedViewTexture(child, m_SourceRef);
        // Bands have no depth prepass: their color raster writes coverage.
        // The pipeline's early DepthResolved copy precedes that raster and
        // contains the previous frame. Sample the single-sample attachment
        // itself so coverage and color come from the same camera/frame.
        auto depth = d.FindPublishedViewTexture(child, "View.Depth");
        if (!color.IsValid() || !depth.IsValid())
        {
            d.PublishTexture(m_ResultRef, d.ResolveTexture(m_SourceRef));
            return;
        }
        const std::string band = "Pixelation.Band" + std::to_string(i);
        d.PublishTexture(band + "Color", color);
        d.PublishTexture(band + "Depth", depth);
    }
    // The parent never rasterizes the scene. Rebuild its depth from the same
    // selected band samples as color so overlays remain correctly occluded.
    auto compositeDepth = d.ViewDepth;
    // Give the screen-space compositor its own depth attachment before
    // copying display depth back for editor overlays.
    if (simple || !compositeDepth.IsValid() || d.Frame.Graph().ResourceDesc(compositeDepth.Id).SampleCount != 1)
    {
        TextureDesc td{};
        td.width = d.OutputWidth;
        td.height = d.OutputHeight;
        td.depth = td.mipLevels = td.arrayLayers = td.sampleCount = 1;
        td.format = compositeDepth.IsValid() ? d.Frame.Graph().ResourceDesc(compositeDepth.Id).Format
                                            : static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
        compositeDepth = d.Frame.ImportPersistentTexture(d.PassName("CompositeDepth").c_str(), td);
    }
    d.PublishTexture("Pixelation.OutputDepth", compositeDepth);
    FullscreenShaderNode::DeclareForView(d);
    d.PublishTexture(Names::View::DepthResolved, compositeDepth);
    if (d.ViewDepth.IsValid() && compositeDepth.Id != d.ViewDepth.Id && m_DepthCopy.EnsureLoaded(d.Services.GetDevice()))
        m_DepthCopy.Declare(d.Frame, compositeDepth, d.ViewDepth, d.OutputWidth, d.OutputHeight,
                           d.PassName("CopyDisplayDepth"));
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
