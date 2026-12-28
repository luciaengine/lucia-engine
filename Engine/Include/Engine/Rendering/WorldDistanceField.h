#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32 kWdfDefaultResolution = 32u;
inline constexpr uint32 kWdfMaxCascades = 4u;

/// Returns byte size of the packed half2 (2 x float16 per uint32) WDF distance buffer.
inline constexpr size_t WdfDistanceBufferBytes(size_t cascadeCount, uint32 resolution)
{
    const size_t totalVoxels = cascadeCount * static_cast<size_t>(resolution) *
                               static_cast<size_t>(resolution) * static_cast<size_t>(resolution);
    return ((totalVoxels + 1u) / 2u) * sizeof(uint32);
}

enum class WdfPrimitiveType : uint32
{
    Sphere = 0u,
    Box = 1u,
    Capsule = 2u,
    Plane = 3u,
    MeshSdf = 4u,
};

enum class WdfDebugMode : uint8_t
{
    Off = 0,
    DistanceContours = 1,
    DfaoVisibility = 2,
    BentNormals = 3,
    LocalShadowMask = 4,
    Count = 5,
};

struct alignas(16) WdfDebugParamsGPU
{
    Mathematics::Matrix4x4 invViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 params{}; // x = resolution, y = cascadeCount, z = sdfMaxDist, w = debugMode
};
static_assert(sizeof(WdfDebugParamsGPU) == 80, "WdfDebugParamsGPU must be 80 bytes");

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

struct alignas(16) WdfLocalLightGPU
{
    Mathematics::Vector4 posAndRange{};        // xyz = worldPos, w = range
    Mathematics::Vector4 dirAndSourceRadius{}; // xyz = spotDir or 0, w = sourceRadius
};
static_assert(sizeof(WdfLocalLightGPU) == 32, "WdfLocalLightGPU must be 32 bytes");

/// Trace uniform/storage block matching world_df_local_shadow.comp (208 bytes).
struct alignas(16) WdfLocalShadowParamsGPU
{
    Mathematics::Matrix4x4 invViewProj = Mathematics::Matrix4x4::Identity();
    Mathematics::Vector4 params{}; // x = resolution, y = cascadeCount, z = sdfMaxDist, w = lightCount
    WdfLocalLightGPU lights[4]{};
};
static_assert(sizeof(WdfLocalShadowParamsGPU) == 208, "WdfLocalShadowParamsGPU must be 208 bytes");

struct WdfSelectedLocalLights
{
    WdfLocalLightGPU Lights[4]{};
    uint32_t LightIndices[4]{255u, 255u, 255u, 255u};
    uint32_t Count = 0u;
    uint32_t PackedIndices = 0xFFFFFFFFu;
};

struct ExtractedLight;

/// Selects up to 4 nearest point/spot lights for WDF soft shadows (matching LightBuffer indices < 255).
WdfSelectedLocalLights SelectWdfLocalLights(std::span<const ExtractedLight> lights,
                                            const Mathematics::Vector3& focusPos);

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
WdfPrimitiveGPU MakeWdfMeshSdf(const Mathematics::Vector3& center,
                               const Mathematics::Vector3& worldHalfExtents,
                               const Mathematics::Quaternion& rotation,
                               uint32 atlasFloatOffset,
                               uint32 brickResolution,
                               float minScale,
                               float smoothMinK = 0.0f);

/// CPU World Distance Field evaluator matching world_df_update.comp (Sphere, Box, Capsule, Plane, MeshSdf).
float EvaluateWorldDistanceField(std::span<const WdfPrimitiveGPU> primitives,
                                 std::span<const float> meshAtlas,
                                 const Mathematics::Vector3& worldPos,
                                 float maxDistance = 32.0f);

/// Sweeps a sphere of `radius` from `from` to `to` against world SDF primitives via sphere tracing.
bool SweepWorldDistanceField(std::span<const WdfPrimitiveGPU> primitives,
                             std::span<const float> meshAtlas,
                             const Mathematics::Vector3& from,
                             const Mathematics::Vector3& to,
                             float radius,
                             Mathematics::Vector3& outHitPos,
                             Mathematics::Vector3& outHitNormal);

/// Traces a ray against world SDF primitives via sphere tracing (CPU fallback for GI/probes/gameplay).
bool TraceWorldDistanceField(std::span<const WdfPrimitiveGPU> primitives,
                             std::span<const float> meshAtlas,
                             const Mathematics::Vector3& origin,
                             const Mathematics::Vector3& direction,
                             float maxDistance,
                             float& outHitT,
                             Mathematics::Vector3& outHitNormal);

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
                       Rendering::RenderGraph::RGBuffer outDistanceField,
                       std::span<const float> meshAtlas = {},
                       uint32 dirtyCascadeMask = 0xFFFFFFFFu,
                       bool uploadCascades = true);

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

    bool DeclareCombineShadowMask(Rendering::RenderGraph::RGFrame& frame,
                                  Rendering::RenderGraph::RGTexture depthTex,
                                  Rendering::RenderGraph::RGTexture wdfShadowTex,
                                  Rendering::RenderGraph::RGTexture existingMaskTex,
                                  uint32 outWidth,
                                  uint32 outHeight,
                                  Rendering::RenderGraph::RGTexture outMaskTex);

    bool DeclareDfaoComposite(Rendering::RenderGraph::RGFrame& frame,
                              Rendering::RenderGraph::RGTexture dfaoTex,
                              Rendering::RenderGraph::RGTexture existingAoTex,
                              Rendering::RenderGraph::RGTexture depthTex,
                              float intensity,
                              uint32 outWidth,
                              uint32 outHeight,
                              Rendering::RenderGraph::RGTexture outAoTex);

    bool DeclareLocalLightShadows(Rendering::RenderGraph::RGFrame& frame,
                                  Rendering::RenderGraph::RGBuffer cascadesBuf,
                                  Rendering::RenderGraph::RGBuffer distanceFieldBuf,
                                  Rendering::RenderGraph::RGTexture depthTex,
                                  Rendering::RenderGraph::RGTexture normalTex,
                                  const WdfLocalShadowParamsGPU& localParams,
                                  uint32 outWidth,
                                  uint32 outHeight,
                                  Rendering::RenderGraph::RGTexture outLocalShadow);

    bool DeclareDebugOverlay(Rendering::RenderGraph::RGFrame& frame,
                             Rendering::RenderGraph::RGBuffer cascadesBuf,
                             Rendering::RenderGraph::RGBuffer distanceFieldBuf,
                             Rendering::RenderGraph::RGTexture sceneColor,
                             Rendering::RenderGraph::RGTexture depthTex,
                             Rendering::RenderGraph::RGTexture gtaoTex,
                             Rendering::RenderGraph::RGTexture localShadowTex,
                             const WdfDebugParamsGPU& debugParams,
                             uint32 outWidth,
                             uint32 outHeight,
                             Rendering::RenderGraph::RGTexture outColor);

    void RequestPipelines(Rendering::IDevice& device);

private:
    struct UpdatePushConstants
    {
        uint32 Resolution = 0u;
        uint32 CascadeCount = 0u;
        uint32 PrimitiveCount = 0u;
        float MaxDistance = 16.0f;
    };
    static_assert(sizeof(UpdatePushConstants) == 16);

    struct CombinePushConstants
    {
        uint32 HasExistingMask = 0u;
        uint32 Pad0 = 0u;
        uint32 Pad1 = 0u;
        uint32 Pad2 = 0u;
    };
    static_assert(sizeof(CombinePushConstants) == 16);

    struct DfaoCompositePushConstants
    {
        float Intensity = 1.0f;
        uint32 HasAOIn = 0u;
        uint32 Pad0 = 0u;
        uint32 Pad1 = 0u;
    };
    static_assert(sizeof(DfaoCompositePushConstants) == 16);

    Rendering::IDevice* m_Device = nullptr;
    Rendering::SamplerHandle m_LinearSampler{};
    Rendering::SamplerHandle m_PointSampler{};
    Rendering::DescriptorSetLayoutDesc m_UpdateLayout{};
    Rendering::DescriptorSetLayoutDesc m_TraceLayout{};
    Rendering::DescriptorSetLayoutDesc m_CombineLayout{};
    Rendering::DescriptorSetLayoutDesc m_DfaoCompositeLayout{};
    Rendering::DescriptorSetLayoutDesc m_DebugLayout{};
    std::unique_ptr<Rendering::ShaderMeta> m_CombineMeta;
    std::unique_ptr<Rendering::ShaderMeta> m_DfaoCompositeMeta;
    Rendering::ComputePipelineId m_UpdatePipe{};
    Rendering::ComputePipelineId m_DfaoPipe{};
    Rendering::ComputePipelineId m_SunShadowPipe{};
    Rendering::ComputePipelineId m_CombinePipe{};
    Rendering::ComputePipelineId m_DfaoCompositePipe{};
    Rendering::ComputePipelineId m_LocalShadowPipe{};
    Rendering::ComputePipelineId m_DebugPipe{};
    bool m_Initialized = false;
};

struct WdfViewClipmapRG
{
    const Rendering::RenderGraph::RGFrame* Frame = nullptr;
    uint64_t FrameIndex = 0u;
    uint64_t WorldId = 0u;
    uint32_t ViewId = 0u;
    Rendering::RenderGraph::RGBuffer CascadesBuf{};
    Rendering::RenderGraph::RGBuffer DistanceFieldBuf{};
    uint32 Resolution = 0u;
    uint32 CascadeCount = 0u;
    float MaxDistance = 0.0f;
    float BaseVoxelSize = 0.25f;

    bool IsValid() const { return CascadesBuf.IsValid() && DistanceFieldBuf.IsValid(); }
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
                            const WorldDistanceFieldConfig& config = {},
                            std::vector<float> meshAtlas = {});
    void ClearWorld(uint64_t worldId);
    bool HasWorldData(uint64_t worldId) const;
    std::span<const WdfPrimitiveGPU> GetWorldPrimitives(uint64_t worldId) const;
    std::span<const float> GetWorldMeshAtlas(uint64_t worldId) const;

    bool SweepWorld(uint64_t worldId,
                    const Mathematics::Vector3& from,
                    const Mathematics::Vector3& to,
                    float radius,
                    Mathematics::Vector3& outHitPos,
                    Mathematics::Vector3& outHitNormal) const;

    bool TraceRay(uint64_t worldId,
                  const Mathematics::Vector3& origin,
                  const Mathematics::Vector3& direction,
                  float maxDistance,
                  float& outHitT,
                  Mathematics::Vector3& outHitNormal) const;

    /// Estimates unoccluded sky visibility in [0, 1] via 6-cone hemisphere sphere tracing.
    float EstimateSkyVisibility(uint64_t worldId,
                                const Mathematics::Vector3& worldPos,
                                float maxDistance = 12.0f) const;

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

    /// Traces soft directional shadows against this world's distance field and packs
    /// them into the persistent R32_UINT prepass-receiver mask format (optionally
    /// combining via min with `existingMaskTex`).
    Rendering::RenderGraph::RGTexture DeclareSunShadowMask(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        uint64_t worldId,
        uint32_t viewId,
        const Mathematics::Vector3& focusPos,
        const Mathematics::Matrix4x4& invViewProj,
        const Mathematics::Vector3& sunDir,
        float sunTanAngle,
        float maxTraceDistance,
        Rendering::RenderGraph::RGTexture depthTex,
        Rendering::RenderGraph::RGTexture existingMaskTex = {},
        Rendering::RenderGraph::RGTexture normalTex = {});

    /// Ensures the shared per-(frame, world, view) WDF clipmap is built once and reused across
    /// DFAO, directional SDF shadows, local-light shadows, and Gaussian splats.
    WdfViewClipmapRG EnsureViewClipmap(Rendering::RenderGraph::RGFrame& frame,
                                       Rendering::IDevice& device,
                                       uint64_t worldId,
                                       uint32_t viewId,
                                       const Mathematics::Vector3& focusPos,
                                       float maxTraceDistance);

    WdfViewClipmapRG FindViewClipmap(const Rendering::RenderGraph::RGFrame& frame,
                                     uint64_t worldId,
                                     uint32_t viewId) const;

    /// Traces DFAO + bent normals against the shared view clipmap and composites into rgba16f.
    Rendering::RenderGraph::RGTexture DeclareDfaoOverlay(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        uint64_t worldId,
        uint32_t viewId,
        const Mathematics::Vector3& focusPos,
        const Mathematics::Matrix4x4& invViewProj,
        Rendering::RenderGraph::RGTexture depthTex,
        Rendering::RenderGraph::RGTexture existingAoTex,
        float intensity,
        float maxTraceDistance,
        uint32_t width,
        uint32_t height,
        Rendering::RenderGraph::RGTexture normalTex = {});

    Rendering::RenderGraph::RGTexture EnsureEmptyReceiverMask(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        uint32_t viewId);

    Rendering::RenderGraph::RGTexture DeclareLocalLightShadows(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        uint64_t worldId,
        uint32_t viewId,
        const Mathematics::Vector3& focusPos,
        const Mathematics::Matrix4x4& invViewProj,
        const WdfSelectedLocalLights& selectedLights,
        float maxTraceDistance,
        Rendering::RenderGraph::RGTexture depthTex,
        Rendering::RenderGraph::RGTexture normalTex = {});

    Rendering::RenderGraph::RGTexture DeclareDebugOverlay(
        Rendering::RenderGraph::RGFrame& frame,
        Rendering::IDevice& device,
        uint64_t worldId,
        uint32_t viewId,
        const Mathematics::Vector3& focusPos,
        const Mathematics::Matrix4x4& invViewProj,
        Rendering::RenderGraph::RGTexture sceneColor,
        Rendering::RenderGraph::RGTexture depthTex,
        Rendering::RenderGraph::RGTexture gtaoTex,
        uint32_t width,
        uint32_t height,
        Rendering::RenderGraph::RGTexture explicitOut = {});

    void RequestPipelines(Rendering::IDevice& device);

    WdfDebugMode GetDebugMode() const { return m_DebugMode; }
    void SetDebugMode(WdfDebugMode mode) { m_DebugMode = mode; }

    uint64_t GetDispatchedFrameCount() const { return m_DispatchedFrameCount; }
    uint64_t GetClipmapBuildCount() const { return m_ClipmapBuildCount; }
    uint64_t GetClipmapCacheHitCount() const { return m_ClipmapCacheHitCount; }
    void Shutdown();

private:
    struct WorldEntry
    {
        WorldDistanceFieldConfig config{};
        std::vector<WdfPrimitiveGPU> primitives;
        std::vector<float> meshAtlas;
        uint64_t contentHash = 0u;
    };

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // WdfCascadeGPU is 16-byte aligned for GPU upload
#endif
    struct PersistentClipmapState
    {
        uint64_t WorldId = 0u;
        uint64_t ContentHash = 0u;
        uint64_t MeshAtlasHash = 0u;
        uint32 Resolution = 0u;
        uint32 CascadeCount = 0u;
        float MaxDistance = 0.0f;
        Rendering::BufferHandle LastCascadesHandle{};
        Rendering::BufferHandle LastDfHandle{};
        WdfCascadeGPU LastCascades[kWdfMaxCascades]{};
        std::vector<WdfPrimitiveGPU> LastPrimitives;
        bool Initialized = false;
    };
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

    struct ViewLocalShadowRG
    {
        const Rendering::RenderGraph::RGFrame* Frame = nullptr;
        uint64_t FrameIndex = 0u;
        Rendering::RenderGraph::RGTexture Mask{};
    };

    Rendering::IDevice* m_Device = nullptr;
    WorldDistanceFieldPass m_Pass;
    FlatMap<uint64_t, WorldEntry> m_Worlds;
    FlatMap<uint64_t, WdfViewClipmapRG> m_ViewClipmaps;
    FlatMap<uint64_t, PersistentClipmapState> m_PersistentClipmaps;
    FlatMap<uint64_t, ViewLocalShadowRG> m_LastLocalShadows;
    WdfDebugMode m_DebugMode = WdfDebugMode::Off;
    uint64_t m_DispatchedFrameCount = 0u;
    uint64_t m_ClipmapBuildCount = 0u;
    uint64_t m_ClipmapCacheHitCount = 0u;
};

} // namespace GameEngine::Engine::Renderer
