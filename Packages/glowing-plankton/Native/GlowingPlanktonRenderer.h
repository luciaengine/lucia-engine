#pragma once

#include "GlowingPlanktonAssets.h"
#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonSim.h"

#include "Mathematics/Vector3.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <glm/mat4x4.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::GlowingPlankton
{

struct PlanktonCameraParams
{
    Mathematics::Vector3 Pos{};
    Mathematics::Vector3 Right{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Forward{0.0f, 0.0f, -1.0f};
    float TanHalfFovY = 0.5f;
    float Aspect = 16.0f / 9.0f;
    float NearPlane = 0.1f;
    float FarPlane = 200.0f;
};

struct PlanktonFrameOutput
{
    Rendering::TextureHandle Hdr{};
    Rendering::TextureHandle Bloom{};
    Rendering::TextureHandle RayDist{};
    Rendering::RenderGraph::RGTexture HdrRG{};
    Rendering::RenderGraph::RGTexture BloomRG{};
    Rendering::RenderGraph::RGTexture RayDistRG{};
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    Rendering::RenderGraph::RGFrameStamp RenderedFor{};
};

class GlowingPlanktonRenderer
{
public:
    explicit GlowingPlanktonRenderer(Rendering::IDevice& device);
    ~GlowingPlanktonRenderer();

    GlowingPlanktonRenderer(const GlowingPlanktonRenderer&) = delete;
    GlowingPlanktonRenderer& operator=(const GlowingPlanktonRenderer&) = delete;

    bool IsReady() const noexcept { return m_Initialized && !m_Failed; }

    // Records the full simulation + rendering pass DAG into `frame` and returns outputs for compositing.
    bool Render(Rendering::RenderGraph::RGFrame& frame,
                std::uint32_t width,
                std::uint32_t height,
                const PlanktonCameraParams& camera,
                const Components::GlowingPlankton& settings,
                const PlanktonStepOutput& step,
                PlanktonFrameOutput& out);

    // Resets simulation textures (e.g. on restart or quality tier change).
    void ResetFields();

private:
    struct GpuTex
    {
        Rendering::TextureHandle Handle{};
        std::uint32_t Width = 0u;
        std::uint32_t Height = 0u;
        std::uint32_t MipLevels = 1u;
        Rendering::TextureFormat Format = Rendering::TextureFormat::R16G16B16A16_FLOAT;
        bool Initialized = false;
        bool Depth = false;
    };

    struct PassPipe
    {
        Rendering::GraphicsPipelineId Pipeline{};
        Rendering::DescriptorSetDesc SetDesc{};
        bool Valid() const noexcept { return Pipeline.IsValid(); }
    };

    bool Initialize(QualityTier tier);
    bool CreatePipelines();
    bool UploadStaticAssets();
    bool CreateSimTextures(QualityTier tier);
    bool EnsureViewportTargets(std::uint32_t width, std::uint32_t height);
    void DestroySimTextures();
    void DestroyViewportTargets();
    void DestroyTex(GpuTex& tex);
    void DestroyAll();

    Rendering::RenderGraph::RGTexture ImportTex(Rendering::RenderGraph::RGFrame& frame,
                                                const char* name,
                                                const GpuTex& tex,
                                                Rendering::ResourceState initialState);
    bool UploadInitialBytes(Rendering::RenderGraph::RGFrame& frame,
                            const char* passName,
                            GpuTex& tex,
                            const void* data,
                            std::size_t bytesPerPixel,
                            Rendering::RenderGraph::RGTexture& outRG);
    void AddMipPass(Rendering::RenderGraph::RGFrame& frame,
                    const char* passName,
                    const GpuTex& tex,
                    Rendering::RenderGraph::RGTexture rgTex);
    void AddFullscreenPass(Rendering::RenderGraph::RGFrame& frame,
                           const char* passName,
                           const PassPipe& pipe,
                           std::uint32_t w,
                           std::uint32_t h,
                           const std::vector<Rendering::RenderGraph::RGTexture>& reads,
                           const std::vector<std::pair<std::uint32_t, GpuTex*>>& sampledBindings,
                           GpuTex& colorTarget,
                           Rendering::RenderGraph::RGTexture colorRG,
                           std::uint32_t uboBinding,
                           const Rendering::RenderGraph::RGUploadRing::Alloc& ubo,
                           std::size_t uboSize,
                           bool additive = false,
                           bool clearColor = false);

    PassPipe BuildFullscreenPipe(const char* debugName,
                                 const std::uint8_t* fragSpv,
                                 std::size_t fragSize,
                                 std::uint32_t numSamplers,
                                 bool hasUbo,
                                 Rendering::TextureFormat colorFmt,
                                 bool additive = false,
                                 bool mrtFloatDist = false);

    Rendering::IDevice& m_Device;
    bool m_Initialized = false;
    bool m_Failed = false;
    bool m_StaticUploaded = false;
    bool m_H0Uploaded = false;
    bool m_SimNeedsClear = true;
    QualityTier m_ActiveTier = QualityTier::High;
    float m_SkyTime = -99.0f;

    PlanktonAssetBundle m_Assets;
    bool m_AssetsLoaded = false;
    std::vector<float> m_H0Data;

    // Samplers
    Rendering::SamplerHandle m_LinearClamp{};
    Rendering::SamplerHandle m_LinearRepeat{};
    Rendering::SamplerHandle m_LinearRepeatClampV{};
    Rendering::SamplerHandle m_PointClamp{};
    Rendering::SamplerHandle m_PointRepeat{};

    // Static geometry
    Rendering::BufferHandle m_TriIB{};
    Rendering::BufferHandle m_RockVBO{};
    Rendering::BufferHandle m_RockIBO{};
    Rendering::BufferHandle m_StarVBO{};
    std::array<Rendering::BufferHandle, Rendering::IDevice::kMaxSupportedFramesInFlight> m_DropVBOs{};
    std::uint32_t m_StarCount = 0u;

    // Static photo textures
    GpuTex m_ShoreTex{};
    GpuTex m_MilkyTex{};
    GpuTex m_PebDTex{};
    GpuTex m_PebNTex{};
    std::vector<GpuTex> m_RockDTex;
    std::vector<GpuTex> m_RockNTex;
    GpuTex m_H0Tex{};

    // Simulation textures
    GpuTex m_Fa{};
    GpuTex m_Fb{};
    GpuTex m_Surf{};
    std::array<GpuTex, 2> m_Rip{};
    int m_RipIdx = 0;
    GpuTex m_Rlow{};
    GpuTex m_RipN{};
    std::array<GpuTex, 2> m_Vel{};
    int m_VelIdx = 0;
    GpuTex m_Div{};
    std::array<GpuTex, 2> m_Pr{};
    int m_PrIdx = 0;
    std::array<GpuTex, 2> m_Plk{};
    int m_PlkIdx = 0;
    std::array<GpuTex, 2> m_Part{};
    int m_PartIdx = 0;
    GpuTex m_Sky{};

    // Viewport-sized targets
    std::uint32_t m_VpW = 0u;
    std::uint32_t m_VpH = 0u;
    GpuTex m_Hdr{};
    GpuTex m_RayDist{};
    GpuTex m_RockR{};
    GpuTex m_RockDepth{};
    GpuTex m_MirR{};
    GpuTex m_MirDepth{};
    std::array<GpuTex, 6> m_Bloom{};

    // Pipelines
    PassPipe m_PipeSpec{};
    PassPipe m_PipeFft{};
    PassPipe m_PipeResolve{};
    PassPipe m_PipeRlow{};
    PassPipe m_PipeRipple{};
    PassPipe m_PipeRipN{};
    PassPipe m_PipeAdv{};
    PassPipe m_PipeDiv{};
    PassPipe m_PipeJac{};
    PassPipe m_PipeGrad{};
    PassPipe m_PipePlk{};
    PassPipe m_PipePart{};
    PassPipe m_PipeSkyBake{};
    PassPipe m_PipeWater{};
    PassPipe m_PipeDown{};
    PassPipe m_PipeUp{};
    PassPipe m_PipeRock{};
    PassPipe m_PipeStar{};
    PassPipe m_PipePartD{};
    PassPipe m_PipeDrop{};
};

} // namespace GameEngine::GlowingPlankton
