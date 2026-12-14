#pragma once

#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGFullscreen.h"
#include "Types/StringId.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string_view>

namespace GameEngine::Engine::Renderer::Pipeline
{

// Per-view frame-local target VALUES for the RenderGraph path. ViewDesc.targets
// carries old-graph logical ids; the RenderGraph spine value-passes instead (the
// slice-3 contract: effective-target resolution belongs to the caller).
struct ViewTargetsRG
{
    ::GameEngine::Rendering::ViewId View = 0;
    ::GameEngine::Rendering::RenderGraph::RGTexture Color{};
    ::GameEngine::Rendering::RenderGraph::RGTexture Depth{};
    ::GameEngine::Rendering::RenderGraph::RGTexture Resolve{}; // invalid = none
};

// The pool names of a view's targets. The import reads Resolve only at more than one sample.
struct ViewTargetNamesRG
{
    const char* Color = nullptr;
    const char* Depth = nullptr;
    const char* Resolve = nullptr;
};

/// A one-mip, one-layer 2D target of a view at a size. `usage` is a TextureUsage mask.
inline ::GameEngine::Rendering::TextureDesc MakeViewTargetDescRG(const char* debugName, uint32_t width,
                                                                uint32_t height,
                                                                ::GameEngine::Rendering::TextureFormat format,
                                                                uint32_t usage, uint32_t samples)
{
    ::GameEngine::Rendering::TextureDesc desc{};
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.sampleCount = samples;
    desc.format = static_cast<uint32_t>(format);
    desc.usage = usage;
    desc.debugName = debugName;
    return desc;
}

/// Imports a view's targets from the frame's pool at a size: an RGBA16F colour and a depth at `samples`, and at
/// more than one sample an RGBA16F single-sample resolve. A target's debug name is its pool name.
inline ViewTargetsRG ImportViewTargetsRG(::GameEngine::Rendering::RenderGraph::RGFrame& frame,
                                         ::GameEngine::Rendering::ViewId view, const ViewTargetNamesRG& names,
                                         uint32_t width, uint32_t height, uint32_t samples,
                                         ::GameEngine::Rendering::TextureFormat depthFormat)
{
    using ::GameEngine::Rendering::TextureFormat;
    using ::GameEngine::Rendering::TextureUsage;
    constexpr uint32_t kColorUsage =
        static_cast<uint32_t>(TextureUsage::RenderTarget) | static_cast<uint32_t>(TextureUsage::ShaderResource);
    constexpr uint32_t kDepthUsage =
        static_cast<uint32_t>(TextureUsage::DepthStencil) | static_cast<uint32_t>(TextureUsage::ShaderResource);
    constexpr TextureFormat kColorFormat = TextureFormat::R16G16B16A16_FLOAT;
    ViewTargetsRG targets{};
    targets.View = view;
    targets.Color = frame.ImportPersistentTexture(
        names.Color, MakeViewTargetDescRG(names.Color, width, height, kColorFormat, kColorUsage, samples));
    targets.Depth = frame.ImportPersistentTexture(
        names.Depth, MakeViewTargetDescRG(names.Depth, width, height, depthFormat, kDepthUsage, samples));
    if (samples > 1)
        targets.Resolve = frame.ImportPersistentTexture(
            names.Resolve, MakeViewTargetDescRG(names.Resolve, width, height, kColorFormat, kColorUsage, 1u));
    return targets;
}

// Ordered groups of a frame's view targets. The pipeline declares every pass of a stage before any pass of
// the next stage, so a view of a later stage reads what a view of an earlier stage wrote in the same frame.
// Inside a stage the nodes declare in blueprint order across the views of the stage.
struct ViewStagesRG
{
    // One past the last target of each stage, ascending; the last end is the target count. Empty: one stage.
    std::span<const uint32_t> Ends{};
    // Runs before the first stage declares: a frame-scope write that every view of the frame may sample.
    std::function<void(::GameEngine::Rendering::RenderGraph::RGFrame&)> OnFrameDeclared;
    // Runs after the passes of each stage are declared, before the next stage declares. The views of the
    // stage have their outputs on the blackboard.
    std::function<void(::GameEngine::Rendering::RenderGraph::RGFrame&, uint32_t stage)> OnStageDeclared;
};

// A pipeline buffer the way the declaration-time binding table consumes it:
// a physical {buffer, offset, size}. Graph is valid only for device-local
// pipeline buffers — those need declared Read/Write edges; upload-ring
// allocs are host-coherent and get none.
struct PipelineBufferBindingRG
{
    ::GameEngine::Rendering::BufferHandle Buffer{};
    uint64_t Offset = 0;
    uint64_t Size = 0;
    ::GameEngine::Rendering::RenderGraph::RGBuffer Graph{};
    bool IsValid() const { return Buffer.IsValid(); }
    /// This range as a fullscreen pass's buffer input, with Graph as the buffer the pass declares a read of.
    /// The caller sets Binding and IsStorage.
    ::GameEngine::Rendering::RenderGraph::RGFullscreenBufferInput AsFullscreenInput() const
    {
        ::GameEngine::Rendering::RenderGraph::RGFullscreenBufferInput input{};
        input.Buffer = Buffer;
        input.Offset = Offset;
        input.Size = Size;
        input.Declare = Graph;
        return input;
    }
};

// The pipeline's per-frame blackboard. BeginFrame empties the tables at the start of every Declare
// and keeps their storage. Values are RGFrame-local; Frame and FrameIndex are the identity guard
// (as RenderServices::ViewFrameRG): an entry from a dead frame reads as absent.
struct PipelineFrameResources
{
    // A resource name in a view (ViewId 0 = frame scope). The key holds the name's StringId, not the
    // name, so a key copies no string and keeps no reference to the caller's string.
    struct Key
    {
        ::GameEngine::Rendering::ViewId ViewId = 0;
        StringId NameId = 0;
        Key(::GameEngine::Rendering::ViewId viewId, std::string_view name)
            : ViewId(viewId), NameId(HashStringId(name))
        {
        }
        bool operator==(const Key&) const = default;
    };
    struct KeyHash
    {
        uint64_t operator()(const Key& key) const noexcept
        {
            return key.NameId ^ (static_cast<uint64_t>(key.ViewId) * 0x9e3779b97f4a7c15ull);
        }
    };
    // Per-view scalars the pre-pass derives once per frame.
    struct ViewInfo
    {
        bool ResolveFromPipeline = false;
        // Internal (raster) extent — equals Output* except under an active
        // internal-resolution split.
        uint32_t RenderWidth = 0;
        uint32_t RenderHeight = 0;
        // Display extent (the caller's targets). The crossing's output sizes
        // against this ("extent.basis": "output" in the blueprint).
        uint32_t OutputWidth = 0;
        uint32_t OutputHeight = 0;
        bool PixelPerfectCrossing = false;
    };

    ::GameEngine::Rendering::RenderGraph::RGFrame* Frame = nullptr;
    // The RGFrame index of the incarnation Declare ran against. An RGFrame address is used again in
    // later frames, so a pointer match alone can accept a dead frame. FrameResourcesFor compares Frame
    // and FrameIndex.
    uint64_t FrameIndex = 0;
    FastHashMap<Key, ::GameEngine::Rendering::RenderGraph::RGTexture, KeyHash> Textures;
    FastHashMap<Key, PipelineBufferBindingRG, KeyHash> Buffers;
    FastHashMap<::GameEngine::Rendering::ViewId, ViewInfo> Views;
    // Textures holding scene colour stored at a view's pre-exposure P (pre_exposure_snapshot.comp),
    // by render graph resource id: the view's colour target, the blueprint's "preExposed" textures
    // when they materialize, and the ones nodes create (ViewDeclare::MarkPreExposed).
    FastHashMap<uint32_t, ::GameEngine::Rendering::ViewId> PreExposedTextures;

    // Empties every table for the frame Declare runs against. The tables keep their storage.
    void BeginFrame(::GameEngine::Rendering::RenderGraph::RGFrame& frame)
    {
        Frame = &frame;
        FrameIndex = frame.FrameIndex();
        Textures.clear();
        Buffers.clear();
        Views.clear();
        PreExposedTextures.clear();
    }

    // The view's buffer named `name`, else the frame-scope one; invalid when neither is bound.
    PipelineBufferBindingRG FindBufferBinding(::GameEngine::Rendering::ViewId viewId, std::string_view name) const
    {
        if (const auto it = Buffers.find(Key(viewId, name)); it != Buffers.end())
            return it->second;
        if (const auto it = Buffers.find(Key(0, name)); it != Buffers.end())
            return it->second;
        return {};
    }

    // Calls fn(nameId, binding) for the frame-scope entries, then for the view's entries: a per-view
    // name shadows a frame-scope one at the binding table's last-add-wins upsert.
    template <class Fn>
    void ForEachBufferBinding(::GameEngine::Rendering::ViewId viewId, Fn&& fn) const
    {
        if (viewId != 0)
        {
            for (const auto& [key, b] : Buffers)
            {
                if (key.ViewId == 0)
                    fn(key.NameId, b);
            }
        }
        for (const auto& [key, b] : Buffers)
        {
            if (key.ViewId == viewId)
                fn(key.NameId, b);
        }
    }
};

} // namespace GameEngine::Engine::Renderer::Pipeline
