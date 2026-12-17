#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32 kWdfDefaultResolution = 32u;
inline constexpr uint32 kWdfMaxCascades = 4u;

enum class WdfPrimitiveType : uint32
{
    Sphere = 0u,
    Box = 1u,
    Capsule = 2u,
    Plane = 3u,
};

/// Single cascade metadata matching WdfCascade in world_df_sample.glsl (32 bytes).
struct alignas(16) WdfCascadeGPU
{
    Mathematics::Vector4 minAndVoxelSize{}; // xyz = minWorld, w = voxelSize
    Mathematics::Vector4 centerAndExtent{}; // xyz = snappedCenter, w = halfExtent
};
static_assert(sizeof(WdfCascadeGPU) == 32, "WdfCascadeGPU must be 32 bytes");

/// Analytical primitive evaluated into the WDF clipmap (64 bytes).
struct alignas(16) WdfPrimitiveGPU
{
    Mathematics::Vector4 centerAndType{};   // xyz = center / plane point, w = bits(WdfPrimitiveType)
    Mathematics::Vector4 extentAndParam{};  // box: halfExtents; sphere: x=radius; capsule: x=r, y=halfH; plane: xyz=normal
    Mathematics::Vector4 invRotationQuat{0.0f, 0.0f, 0.0f, 1.0f}; // (x,y,z,w) inverse orientation
    Mathematics::Vector4 blendAndFlags{};   // x = smoothMinK, y = flags
};
static_assert(sizeof(WdfPrimitiveGPU) == 64, "WdfPrimitiveGPU must be 64 bytes");

/// Trace uniform/storage block matching dfao.comp WdfTraceParamsSSBO (96 bytes).
struct alignas(16) WdfTraceParamsGPU
{
    Mathematics::Matrix4x4 invViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 originAndMaxDist{}; // xyz = referencePos, w = traceMaxDistance
    Mathematics::Vector4 params{};           // x = resolution, y = cascadeCount, z = sdfMaxDist, w = coneBias
};
static_assert(sizeof(WdfTraceParamsGPU) == 96, "WdfTraceParamsGPU must be 96 bytes");

/// Trace uniform/storage block matching sun_far_shadow.comp WdfSunShadowParamsSSBO (96 bytes).
struct alignas(16) WdfSunShadowParamsGPU
{
    Mathematics::Matrix4x4 invViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 sunDirAndTanAngle{}; // xyz = direction TO sun, w = tan(angularRadius)
    Mathematics::Vector4 params{};            // x = resolution, y = cascadeCount, z = sdfMaxDist, w = maxTraceDist
};
static_assert(sizeof(WdfSunShadowParamsGPU) == 96, "WdfSunShadowParamsGPU must be 96 bytes");

/// Compute voxel-snapped concentric WDF cascades centered on `focusPos`.
std::vector<WdfCascadeGPU> ComputeWdfCascades(
    const Mathematics::Vector3& focusPos,
    float baseVoxelSize = 0.25f,
    uint32 resolution = kWdfDefaultResolution,
    uint32 cascadeCount = 2u);

/// Construct an analytical WdfPrimitiveGPU for world_df_update.comp.
WdfPrimitiveGPU MakeWdfSphere(const Mathematics::Vector3& center, float radius, float smoothMinK = 0.0f);
WdfPrimitiveGPU MakeWdfBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents,
                           const Mathematics::Quaternion& rotation = Mathematics::Quaternion::Identity(),
                           float smoothMinK = 0.0f);
WdfPrimitiveGPU MakeWdfCapsule(const Mathematics::Vector3& center, float radius, float halfHeightY,
                               const Mathematics::Quaternion& rotation = Mathematics::Quaternion::Identity(),
                               float smoothMinK = 0.0f);
WdfPrimitiveGPU MakeWdfPlane(const Mathematics::Vector3& point, const Mathematics::Vector3& unitNormal,
                             float smoothMinK = 0.0f);

/// RenderGraph pass suite owning World Distance Field clipmap updates, half/full-res DFAO,
/// and far soft sun-shadow tracing passes.
class WorldDistanceFieldPass final
{
public:
    ~WorldDistanceFieldPass();

    bool Initialize(Rendering::IDevice& device);
    void Shutdown();
    bool IsInitialized() const { return m_Initialized; }

    bool DeclareUpdate(Rendering::RenderGraph::RGFrame& frame,
                       std::span<const WdfCascadeGPU> cascades,
                       std::span<const WdfPrimitiveGPU> primitives,
                       uint32 resolution,
                       float maxDistance,
                       Rendering::RenderGraph::RGBuffer outCascades,
                       Rendering::RenderGraph::RGBuffer outDistanceField);

    bool DeclareDFAO(Rendering::RenderGraph::RGFrame& frame,
                     Rendering::RenderGraph::RGBuffer cascadesBuf,
                     Rendering::RenderGraph::RGBuffer distanceFieldBuf,
                     Rendering::RenderGraph::RGTexture depthTex,
                     Rendering::RenderGraph::RGTexture normalTex,
                     const WdfTraceParamsGPU& traceParams,
                     uint32 outWidth,
                     uint32 outHeight,
                     Rendering::RenderGraph::RGTexture outDfao);

    bool DeclareSunFarShadow(Rendering::RenderGraph::RGFrame& frame,
                             Rendering::RenderGraph::RGBuffer cascadesBuf,
                             Rendering::RenderGraph::RGBuffer distanceFieldBuf,
                             Rendering::RenderGraph::RGTexture depthTex,
                             Rendering::RenderGraph::RGTexture normalTex,
                             const WdfSunShadowParamsGPU& sunParams,
                             uint32 outWidth,
                             uint32 outHeight,
                             Rendering::RenderGraph::RGTexture outShadow);

private:
    struct UpdatePushConstants
    {
        uint32 Resolution = 0u;
        uint32 CascadeCount = 0u;
        uint32 PrimitiveCount = 0u;
        float MaxDistance = 16.0f;
    };
    static_assert(sizeof(UpdatePushConstants) == 16);

    Rendering::IDevice* m_Device = nullptr;
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::DescriptorSetLayoutDesc m_UpdateLayout{};
    Rendering::DescriptorSetLayoutDesc m_TraceLayout{};
    Rendering::ComputePipelineId m_UpdatePipe{};
    Rendering::ComputePipelineId m_DfaoPipe{};
    Rendering::ComputePipelineId m_SunShadowPipe{};
    bool m_Initialized = false;
};

struct WorldDistanceFieldConfig
{
    uint32 resolution = kWdfDefaultResolution;
    uint32 cascadeCount = 2u;
    float baseVoxelSize = 0.25f;
    float maxDistance = 16.0f;
    float traceMaxDistance = 8.0f;
    float coneBias = 0.1f;
    float sunTanAngle = 0.05f;
    bool traceSunShadow = false;
};

/// Per-world GPU clipmap distance field feature driving DFAO and far soft sun-shadow tracing.
class WorldDistanceFieldFeature final : public IRenderFeature
{
public:
    ~WorldDistanceFieldFeature() override;

    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    void SetWorldPrimitives(uint64_t worldId,
                            std::vector<WdfPrimitiveGPU> primitives,
                            const WorldDistanceFieldConfig& config = {});
    void ClearWorld(uint64_t worldId);
    bool HasWorldData(uint64_t worldId) const;

    bool DeclareFrame(Rendering::RenderGraph::RGFrame& frame,
                      Rendering::IDevice& device,
                      uint64_t worldId,
                      uint32_t viewId,
                      const Mathematics::Vector3& focusPos,
                      const Mathematics::Matrix4x4& invViewProj,
                      const Mathematics::Vector3& sunDir,
                      Rendering::RenderGraph::RGTexture depthTex,
                      Rendering::RenderGraph::RGTexture normalTex,
                      uint32_t width,
                      uint32_t height,
                      Rendering::RenderGraph::RGTexture* outDfao = nullptr,
                      Rendering::RenderGraph::RGTexture* outFarShadow = nullptr);

    uint64_t GetDispatchedFrameCount() const { return m_DispatchedFrameCount; }
    void Shutdown();

private:
    struct WorldEntry
    {
        WorldDistanceFieldConfig config{};
        std::vector<WdfPrimitiveGPU> primitives;
    };

    Rendering::IDevice* m_Device = nullptr;
    WorldDistanceFieldPass m_Pass;
    FlatMap<uint64_t, WorldEntry> m_Worlds;
    uint64_t m_DispatchedFrameCount = 0u;
};

} // namespace GameEngine::Engine::Renderer
